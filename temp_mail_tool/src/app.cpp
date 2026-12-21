#include "app.h"
#include "code_extractor.h"
#include "clipboard.h"
#include <imgui.h>
#include <ctime>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <unordered_map>

namespace TempMail {

namespace {
constexpr size_t kMaxAutoFetchPerRefresh = 5;

void PopulateCodes(MailMessage& message) {
    std::string source = message.subject + "\n" + message.excerpt + "\n" + message.body + "\n" + message.htmlBody;
    message.codes = ExtractCodes(StripHtml(source));
}

bool HasFullBody(const MailMessage& message) {
    return !message.body.empty() || !message.htmlBody.empty();
}
} // namespace

App::App()
    : guerrilla_(http_), oneSec_(http_), mailTm_(http_) {
    statusText_ = "Press New to create a temporary address";
}

App::~App() { Stop(); }

IMailProvider* App::ProviderFor(ProviderKind kind) {
    switch (kind) {
        case ProviderKind::GuerrillaMail: return &guerrilla_;
        case ProviderKind::OneSecMail: return &oneSec_;
        case ProviderKind::MailTm: return &mailTm_;
    }
    return &guerrilla_;
}

void App::Start() {
    if (running_.exchange(true)) return;
    workerThread_ = std::thread([this] { WorkerLoop(); });
    pollThread_ = std::thread([this] { PollLoop(); });
}

void App::Stop() {
    if (running_.exchange(false)) {
        size_t discarded = 0;
        {
            std::lock_guard<std::mutex> lk(taskMu_);
            discarded = tasks_.size();
            tasks_.clear();
        }
        if (discarded) pendingTasks_.fetch_sub(static_cast<unsigned int>(discarded));
    }
    taskCv_.notify_all();
    if (pollThread_.joinable()) pollThread_.join();
    if (workerThread_.joinable()) workerThread_.join();
}

bool App::QueueTask(std::function<void()> task) {
    if (!running_.load()) return false;
    pendingTasks_.fetch_add(1);
    {
        std::lock_guard<std::mutex> lk(taskMu_);
        if (!running_.load()) {
            pendingTasks_.fetch_sub(1);
            return false;
        }
        tasks_.push_back(std::move(task));
    }
    taskCv_.notify_one();
    return true;
}

void App::WorkerLoop() {
    for (;;) {
        std::function<void()> task;
        {
            std::unique_lock<std::mutex> lk(taskMu_);
            taskCv_.wait(lk, [this] { return !running_.load() || !tasks_.empty(); });
            if (!running_.load()) return;
            task = std::move(tasks_.front());
            tasks_.pop_front();
        }
        {
            std::lock_guard<std::mutex> lk(mu_);
            busy_ = true;
        }
        try {
            task();
        } catch (const std::exception& e) {
            Toast(std::string("Task failed: ") + e.what());
        } catch (...) {
            Toast("Task failed: unexpected error");
        }
        {
            std::lock_guard<std::mutex> lk(mu_);
            busy_ = false;
        }
        pendingTasks_.fetch_sub(1);
    }
}

void App::Toast(const std::string& msg) {
    std::lock_guard<std::mutex> lk(toastMu_);
    toast_ = msg;
    toastTimer_ = 3.0f;
}

void App::PollLoop() {
    int64_t lastRefresh = 0;
    while (running_.load()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
        if (!running_.load()) break;

        bool shouldRefresh = false;
        int interval = 5;
        {
            std::lock_guard<std::mutex> lk(mu_);
            interval = refreshIntervalSec_;
            shouldRefresh = autoRefresh_ && box_.valid && !busy_ &&
                !refreshQueued_ && !newAddressQueued_ && pendingTasks_.load() == 0;
        }
        const int64_t now = static_cast<int64_t>(std::time(nullptr));
        if (shouldRefresh && now - lastRefresh >= interval) {
            RequestRefresh();
            lastRefresh = now;
        }
    }
}

void App::DoNewAddress() {
    ProviderKind kind;
    {
        std::lock_guard<std::mutex> lk(mu_);
        kind = provider_;
    }
    IMailProvider* provider = ProviderFor(kind);
    Mailbox box;
    std::string error;
    if (!provider->CreateMailbox(box, error)) {
        Toast("Failed: " + error);
        return;
    }

    {
        std::lock_guard<std::mutex> lk(mu_);
        box_ = box;
        messages_.clear();
        selectedId_.clear();
        selectedDetail_ = MailMessage{};
        detailLoaded_ = false;
        createdAt_ = static_cast<int64_t>(std::time(nullptr));
        expiresAt_ = box.expiresAt;
        if (expiresAt_ == 0 && box.provider == ProviderKind::GuerrillaMail) {
            expiresAt_ = createdAt_ + 3600;
        }
        statusText_ = "Address created: " + box.address;
    }
    Toast("New address: " + box.address);
    DoRefresh();
}

void App::DoRefresh() {
    Mailbox boxCopy;
    ProviderKind kind;
    bool autoFetch = false;
    std::vector<MailMessage> oldMessages;
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (!box_.valid) return;
        boxCopy = box_;
        kind = provider_;
        autoFetch = autoFetchNewMessages_;
        oldMessages = messages_;
    }

    IMailProvider* provider = ProviderFor(kind);
    std::vector<MailMessage> messages;
    std::string error;
    if (!provider->ListMessages(boxCopy, messages, error)) {
        Toast("Refresh failed: " + error);
        return;
    }

    std::unordered_map<std::string, MailMessage> previous;
    previous.reserve(oldMessages.size());
    for (const auto& old : oldMessages) previous.emplace(old.id, old);

    size_t attemptedFetches = 0;
    size_t failedFetches = 0;
    for (auto& message : messages) {
        auto old = previous.find(message.id);
        if (old != previous.end()) {
            if (message.body.empty()) message.body = old->second.body;
            if (message.htmlBody.empty()) message.htmlBody = old->second.htmlBody;
            if (message.codes.empty()) message.codes = old->second.codes;
            message.isRead = message.isRead || old->second.isRead;
        }

        const bool needsFetch = autoFetch && !message.id.empty() &&
            (old == previous.end() || !HasFullBody(message));
        if (needsFetch && attemptedFetches < kMaxAutoFetchPerRefresh) {
            ++attemptedFetches;
            std::string fetchError;
            if (provider->FetchMessage(boxCopy, message, fetchError)) {
                message.isRead = true;
            } else {
                ++failedFetches;
            }
        }
        PopulateCodes(message);
    }

    std::lock_guard<std::mutex> lk(mu_);
    if (provider_ != kind || box_.address != boxCopy.address || !box_.valid) return;
    messages_ = std::move(messages);
    if (detailLoaded_) {
        for (const auto& message : messages_) {
            if (message.id == selectedDetail_.id && HasFullBody(message)) {
                selectedDetail_ = message;
                break;
            }
        }
    }
    statusText_ = "Inbox: " + std::to_string(messages_.size()) + " message(s)";
    if (failedFetches) statusText_ += " — " + std::to_string(failedFetches) + " message(s) not fetched yet";
}

void App::DoFetchMessage(const std::string& id) {
    Mailbox boxCopy;
    ProviderKind kind;
    MailMessage message;
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (!box_.valid) return;
        boxCopy = box_;
        kind = provider_;
        auto it = std::find_if(messages_.begin(), messages_.end(), [&](const MailMessage& item) { return item.id == id; });
        if (it == messages_.end()) return;
        message = *it;
    }

    std::string error;
    if (!ProviderFor(kind)->FetchMessage(boxCopy, message, error)) {
        Toast("Fetch failed: " + error);
        return;
    }
    message.isRead = true;
    PopulateCodes(message);

    std::lock_guard<std::mutex> lk(mu_);
    if (provider_ != kind || box_.address != boxCopy.address) return;
    for (auto& item : messages_) {
        if (item.id == id) {
            item.body = message.body;
            item.htmlBody = message.htmlBody;
            item.codes = message.codes;
            item.isRead = true;
            break;
        }
    }
    if (selectedId_ == id) {
        selectedDetail_ = message;
        detailLoaded_ = true;
    }
}

void App::DoDeleteMessage(const std::string& id) {
    Mailbox boxCopy;
    ProviderKind kind;
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (!box_.valid) return;
        boxCopy = box_;
        kind = provider_;
    }
    std::string error;
    if (!ProviderFor(kind)->DeleteMessage(boxCopy, id, error)) {
        Toast("Delete failed: " + error);
        return;
    }
    {
        std::lock_guard<std::mutex> lk(mu_);
        messages_.erase(std::remove_if(messages_.begin(), messages_.end(),
            [&](const MailMessage& message) { return message.id == id; }), messages_.end());
        if (selectedId_ == id) {
            selectedId_.clear();
            detailLoaded_ = false;
        }
    }
    Toast("Message deleted");
}

void App::DoDeleteMailbox() {
    Mailbox boxCopy;
    ProviderKind kind;
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (!box_.valid) return;
        boxCopy = box_;
        kind = provider_;
    }
    std::string error;
    const bool providerDeleted = ProviderFor(kind)->DeleteMailbox(boxCopy, error);
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (box_.address != boxCopy.address) return;
        box_ = Mailbox{};
        messages_.clear();
        selectedId_.clear();
        selectedDetail_ = MailMessage{};
        detailLoaded_ = false;
        expiresAt_ = 0;
        statusText_ = providerDeleted ? "Address deleted" : "Address cleared locally; provider deletion may be unsupported";
    }
    std::string toast = providerDeleted ? "Address deleted" : "Address cleared locally";
    if (!providerDeleted && !error.empty()) toast += " — " + error;
    Toast(toast);
}

void App::RequestNewAddress() {
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (busy_ || pendingTasks_.load() != 0 || newAddressQueued_) return;
        newAddressQueued_ = true;
    }
    if (!QueueTask([this] {
        try { DoNewAddress(); }
        catch (const std::exception& e) { Toast(std::string("Create failed: ") + e.what()); }
        {
            std::lock_guard<std::mutex> lk(mu_);
            newAddressQueued_ = false;
        }
    })) {
        std::lock_guard<std::mutex> lk(mu_);
        newAddressQueued_ = false;
    }
}

void App::RequestRefresh() {
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (!box_.valid || busy_ || pendingTasks_.load() != 0 || refreshQueued_ || newAddressQueued_) return;
        refreshQueued_ = true;
    }
    if (!QueueTask([this] {
        try { DoRefresh(); }
        catch (const std::exception& e) { Toast(std::string("Refresh failed: ") + e.what()); }
        {
            std::lock_guard<std::mutex> lk(mu_);
            refreshQueued_ = false;
        }
    })) {
        std::lock_guard<std::mutex> lk(mu_);
        refreshQueued_ = false;
    }
}

void App::RequestDeleteMailbox() {
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (!box_.valid || mailboxDeleteQueued_) return;
        mailboxDeleteQueued_ = true;
    }
    if (!QueueTask([this] {
        try { DoDeleteMailbox(); }
        catch (const std::exception& e) { Toast(std::string("Delete failed: ") + e.what()); }
        {
            std::lock_guard<std::mutex> lk(mu_);
            mailboxDeleteQueued_ = false;
        }
    })) {
        std::lock_guard<std::mutex> lk(mu_);
        mailboxDeleteQueued_ = false;
    }
}

void App::RequestFetchMessage(const std::string& id) {
    if (id.empty()) return;
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (!box_.valid || fetchQueued_.count(id)) return;
        fetchQueued_.insert(id);
    }
    if (!QueueTask([this, id] {
        try { DoFetchMessage(id); }
        catch (const std::exception& e) { Toast(std::string("Fetch failed: ") + e.what()); }
        {
            std::lock_guard<std::mutex> lk(mu_);
            fetchQueued_.erase(id);
        }
    })) {
        std::lock_guard<std::mutex> lk(mu_);
        fetchQueued_.erase(id);
    }
}

void App::RequestDeleteMessage(const std::string& id) {
    if (id.empty()) return;
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (!box_.valid || deleteQueued_.count(id)) return;
        deleteQueued_.insert(id);
    }
    if (!QueueTask([this, id] {
        try { DoDeleteMessage(id); }
        catch (const std::exception& e) { Toast(std::string("Delete failed: ") + e.what()); }
        {
            std::lock_guard<std::mutex> lk(mu_);
            deleteQueued_.erase(id);
        }
    })) {
        std::lock_guard<std::mutex> lk(mu_);
        deleteQueued_.erase(id);
    }
}

void App::SetProvider(ProviderKind kind) {
    std::lock_guard<std::mutex> lk(mu_);
    if (busy_ || pendingTasks_.load() != 0) return;
    provider_ = kind;
    box_ = Mailbox{};
    messages_.clear();
    selectedId_.clear();
    selectedDetail_ = MailMessage{};
    detailLoaded_ = false;
    expiresAt_ = 0;
    statusText_ = std::string("Provider: ") + ProviderName(kind) + " — press New";
}

// ---------- UI helpers ----------
static void StyleButton(ImVec4 bg, ImVec4 hover, ImVec4 active) {
    ImGui::PushStyleColor(ImGuiCol_Button, bg);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, hover);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, active);
}
static void PopButton() { ImGui::PopStyleColor(3); }

void App::RenderCodeButtons(const std::vector<std::string>& codes) {
    if (codes.empty()) return;
    ImGui::TextDisabled("Codes:");
    for (const auto& code : codes) {
        ImGui::SameLine();
        if (ImGui::SmallButton(code.c_str())) {
            if (CopyToClipboard(code)) Toast("Copied code: " + code);
            else Toast("Copy failed");
        }
    }
    ImGui::NewLine();
}

void App::RenderCodeChips(const std::string& text) {
    RenderCodeButtons(ExtractCodes(StripHtml(text)));
}

void App::RenderLeftPanel() {
    ImGui::BeginChild("LeftPanel", ImVec2(340, 0), true);
    std::unique_lock<std::mutex> lk(mu_);
    const bool controlsBusy = busy_ || pendingTasks_.load() != 0;

    ImGui::Text("Your temporary address");
    ImGui::SameLine(ImGui::GetWindowWidth() - 70);
    std::string timer = "--:--";
    if (box_.valid && expiresAt_ > 0) {
        int64_t left = expiresAt_ - static_cast<int64_t>(std::time(nullptr));
        if (left < 0) left = 0;
        char buffer[32];
        std::snprintf(buffer, sizeof(buffer), "%02lld:%02lld",
            static_cast<long long>(left / 60), static_cast<long long>(left % 60));
        timer = buffer;
    }
    ImGui::TextDisabled("%s", timer.c_str());

    char addressBuffer[512]{};
    const std::string address = box_.valid ? box_.address : "(no address yet)";
    std::snprintf(addressBuffer, sizeof(addressBuffer), "%s", address.c_str());
    ImGui::PushItemWidth(-1);
    ImGui::InputText("##addr", addressBuffer, sizeof(addressBuffer), ImGuiInputTextFlags_ReadOnly);
    ImGui::PopItemWidth();

    ImGui::BeginDisabled(controlsBusy);
    const bool hasAddress = box_.valid;
    if (ImGui::Button("X", ImVec2(36, 0)) && hasAddress) {
        lk.unlock(); RequestDeleteMailbox(); lk.lock();
    }
    ImGui::SameLine();
    if (ImGui::Button("New", ImVec2(80, 0))) {
        lk.unlock(); RequestNewAddress(); lk.lock();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    StyleButton(ImVec4(0.12f, 0.48f, 1.0f, 1.0f), ImVec4(0.20f, 0.56f, 1.0f, 1.0f), ImVec4(0.08f, 0.40f, 0.90f, 1.0f));
    if (ImGui::Button("Copy", ImVec2(-1, 0))) {
        if (hasAddress) {
            if (CopyToClipboard(address)) Toast("Copied address");
            else Toast("Copy failed");
        }
    }
    PopButton();

    ImGui::Spacing();
    ImGui::TextWrapped("Use a disposable inbox for testing. Public inboxes may be visible to others; do not use for sensitive accounts.");
    ImGui::Separator();

    ImGui::BeginDisabled(controlsBusy);
    ImGui::Text("Provider");
    const char* providers[] = {"Guerrilla Mail", "1secmail", "mail.tm"};
    int currentProvider = static_cast<int>(provider_);
    if (ImGui::Combo("##provider", &currentProvider, providers, 3)) {
        lk.unlock();
        SetProvider(static_cast<ProviderKind>(currentProvider));
        lk.lock();
    }
    ImGui::EndDisabled();
    ImGui::Checkbox("Auto-refresh", &autoRefresh_);
    ImGui::SameLine();
    ImGui::PushItemWidth(80);
    ImGui::SliderInt("every (s)", &refreshIntervalSec_, 2, 30);
    ImGui::PopItemWidth();
    ImGui::Checkbox("Auto-fetch new messages", &autoFetchNewMessages_);

    ImGui::Separator();
    ImGui::TextDisabled("How it works");
    ImGui::TextColored(ImVec4(0.2f, 0.6f, 1.0f, 1.0f), "1");
    ImGui::SameLine(); ImGui::TextWrapped("Copy the address and use it in a sign-up form.");
    ImGui::TextColored(ImVec4(0.2f, 0.8f, 0.4f, 1.0f), "2");
    ImGui::SameLine(); ImGui::TextWrapped("New mail is fetched and scanned for codes automatically.");
    ImGui::TextColored(ImVec4(1.0f, 0.7f, 0.2f, 1.0f), "3");
    ImGui::SameLine(); ImGui::TextWrapped("Tap a code chip to copy it.");

    ImGui::Separator();
    if (ImGui::Button("Report", ImVec2(90, 0))) Toast("Report: see provider documentation in README");
    ImGui::SameLine();
    if (ImGui::Button("Idea", ImVec2(90, 0))) Toast("Idea: suggest a provider in the project repository");
    ImGui::SameLine();
    if (ImGui::Button("Support", ImVec2(90, 0))) Toast("Support: see README for setup and API details");

    ImGui::EndChild();
}

void App::RenderMessageDetail(std::unique_lock<std::mutex>& lock) {
    if (selectedId_.empty()) return;
    ImGui::Separator();
    if (!detailLoaded_ || selectedDetail_.id != selectedId_) {
        ImGui::TextDisabled("Loading message...");
        return;
    }
    ImGui::Text("Message");
    ImGui::TextDisabled("From: %s", selectedDetail_.from.c_str());
    ImGui::TextDisabled("Subject: %s", selectedDetail_.subject.c_str());
    ImGui::TextDisabled("Date: %s", selectedDetail_.date.c_str());
    ImGui::PushID("message-detail");
    RenderCodeButtons(selectedDetail_.codes);
    std::string body = selectedDetail_.body.empty() ? StripHtml(selectedDetail_.htmlBody) : selectedDetail_.body;
    ImGui::BeginChild("MsgBody", ImVec2(0, 160), true);
    ImGui::TextWrapped("%s", body.c_str());
    ImGui::EndChild();
    if (ImGui::Button("Copy body")) {
        if (CopyToClipboard(body)) Toast("Copied body");
    }
    ImGui::SameLine();
    if (ImGui::Button("Delete message")) {
        const std::string id = selectedDetail_.id;
        lock.unlock(); RequestDeleteMessage(id); lock.lock();
    }
    ImGui::PopID();
}

void App::RenderRightPanel() {
    ImGui::BeginChild("RightPanel", ImVec2(0, 0), true);
    std::unique_lock<std::mutex> lk(mu_);
    ImGui::Text("Inbox");
    ImGui::SameLine();
    ImGui::TextColored(box_.valid ? ImVec4(0.2f, 0.9f, 0.4f, 1.0f) : ImVec4(0.8f, 0.65f, 0.2f, 1.0f), "*");
    ImGui::SameLine();
    ImGui::TextDisabled("%s", box_.valid ? "Mailbox active" : "No mailbox yet");

    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.10f, 0.22f, 0.38f, 1.0f));
    ImGui::BeginChild("Banner", ImVec2(0, 44), true);
    ImGui::TextColored(ImVec4(0.4f, 0.7f, 1.0f, 1.0f), "PUBLIC INBOX, ANYONE CAN SEE");
    ImGui::TextDisabled("Use for testing only");
    ImGui::EndChild();
    ImGui::PopStyleColor();
    ImGui::Spacing();

    if (!box_.valid) {
        ImGui::TextDisabled("Waiting for emails");
        ImGui::TextDisabled("Create an address on the left to start receiving mail.");
    } else {
        ImGui::TextDisabled("Status: %s", statusText_.c_str());
        if (ImGui::Button("Refresh now")) {
            lk.unlock(); RequestRefresh(); lk.lock();
        }
        ImGui::SameLine();
        ImGui::TextDisabled("%zu message(s)", messages_.size());
        if (messages_.empty()) {
            ImGui::Text("Waiting for emails");
            ImGui::TextDisabled("New messages and codes appear here automatically.");
        }

        std::string fetchId;
        for (const auto& message : messages_) {
            ImGui::PushID(message.id.c_str());
            const bool selected = (message.id == selectedId_);
            std::string label = (message.isRead ? "  " : "* ") + message.from + " — " + message.subject;
            if (label.size() > 100) label = label.substr(0, 100) + "...";
            const bool clicked = ImGui::Selectable(label.c_str(), selected);
            if (ImGui::IsItemHovered()) {
                ImGui::BeginTooltip();
                ImGui::Text("%s", message.from.c_str());
                ImGui::Text("%s", message.subject.c_str());
                ImGui::TextDisabled("%s", message.date.c_str());
                if (!message.excerpt.empty()) ImGui::TextWrapped("%s", message.excerpt.c_str());
                ImGui::EndTooltip();
            }
            if (!message.codes.empty()) RenderCodeButtons(message.codes);
            if (clicked) {
                selectedId_ = message.id;
                if (HasFullBody(message)) {
                    selectedDetail_ = message;
                    detailLoaded_ = true;
                } else {
                    detailLoaded_ = false;
                    fetchId = message.id;
                }
            }
            ImGui::PopID();
        }
        if (!fetchId.empty()) {
            lk.unlock(); RequestFetchMessage(fetchId); lk.lock();
        }
        RenderMessageDetail(lk);
    }
    ImGui::EndChild();
}

void App::Render() {
    std::string toast;
    {
        std::lock_guard<std::mutex> lk(toastMu_);
        if (toastTimer_ > 0.0f) {
            toastTimer_ -= ImGui::GetIO().DeltaTime;
            toast = toast_;
        }
    }
    if (!toast.empty()) {
        ImGui::SetNextWindowPos(ImVec2(ImGui::GetIO().DisplaySize.x / 2, 20), ImGuiCond_Always, ImVec2(0.5f, 0.0f));
        ImGui::BeginTooltip();
        ImGui::Text("%s", toast.c_str());
        ImGui::EndTooltip();
    }

    // The ImGui root window must track the native client area. Without an
    // explicit size, ImGui shrinks it to the first-frame contents and clips
    // both child panels into a tiny floating card.
    ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f), ImGuiCond_Always);
    ImGui::SetNextWindowSize(io.DisplaySize, ImGuiCond_Always);
    ImGui::Begin("Temp Mail UI", nullptr,
                 ImGuiWindowFlags_NoDecoration |
                 ImGuiWindowFlags_NoMove |
                 ImGuiWindowFlags_NoResize |
                 ImGuiWindowFlags_NoSavedSettings);
    RenderLeftPanel();
    ImGui::SameLine();
    RenderRightPanel();
    ImGui::End();
}

} // namespace TempMail
