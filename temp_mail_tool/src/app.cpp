#include "app.h"
#include "code_extractor.h"
#include "clipboard.h"
#include <imgui.h>
#include <ctime>
#include <algorithm>

namespace TempMail {

App::App()
    : guerrilla_(http_), oneSec_(http_), mailTm_(http_) {
    statusText_ = "Press New to create a temporary address";
}

App::~App() { Stop(); }

IMailProvider* App::ActiveProvider() {
    switch (provider_) {
        case ProviderKind::GuerrillaMail: return &guerrilla_;
        case ProviderKind::OneSecMail: return &oneSec_;
        case ProviderKind::MailTm: return &mailTm_;
    }
    return &guerrilla_;
}

void App::Start() {
    if (running_.exchange(true)) return;
    pollThread_ = std::thread([this] { PollLoop(); });
    pollThread_.detach();
}

void App::Stop() {
    running_ = false;
    if (pollThread_.joinable()) pollThread_.join();
}

void App::Toast(const std::string& msg) {
    std::lock_guard<std::mutex> lk(mu_);
    toast_ = msg;
    toastTimer_ = 2.5f;
}

void App::PollLoop() {
    int64_t lastRefresh = 0;
    while (running_) {
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
        if (!running_) break;
        bool shouldRefresh = false;
        {
            std::lock_guard<std::mutex> lk(mu_);
            shouldRefresh = autoRefresh_ && box_.valid && !busy_;
        }
        int64_t now = std::time(nullptr);
        if (shouldRefresh && (now - lastRefresh >= refreshIntervalSec_)) {
            lastRefresh = now;
            DoRefresh();
        }
    }
}

void App::DoNewAddress() {
    IMailProvider* p = ActiveProvider();
    Mailbox box;
    std::string err;
    if (!p->CreateMailbox(box, err)) {
        Toast("Failed: " + err);
        return;
    }
    {
        std::lock_guard<std::mutex> lk(mu_);
        box_ = box;
        messages_.clear();
        selectedId_.clear();
        detailLoaded_ = false;
        createdAt_ = std::time(nullptr);
        expiresAt_ = box.expiresAt;
        if (expiresAt_ == 0 && box.provider == ProviderKind::GuerrillaMail) {
            expiresAt_ = createdAt_ + 3600; // guerrilla ~60 min
        }
        statusText_ = "Address created: " + box.address;
    }
    Toast("New address: " + box.address);
    DoRefresh();
}

void App::DoRefresh() {
    Mailbox boxCopy;
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (!box_.valid) return;
        boxCopy = box_;
    }
    IMailProvider* p = ActiveProvider();
    std::vector<MailMessage> msgs;
    std::string err;
    if (!p->ListMessages(boxCopy, msgs, err)) {
        Toast("Refresh failed: " + err);
        return;
    }
    std::lock_guard<std::mutex> lk(mu_);
    messages_ = msgs;
    statusText_ = "Inbox: " + std::to_string(msgs.size()) + " message(s)";
}

void App::DoFetchMessage(const std::string& id) {
    Mailbox boxCopy;
    MailMessage msg;
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (!box_.valid) return;
        boxCopy = box_;
        for (auto& m : messages_) if (m.id == id) { msg = m; break; }
    }
    IMailProvider* p = ActiveProvider();
    std::string err;
    if (!p->FetchMessage(boxCopy, msg, err)) {
        Toast("Fetch failed: " + err);
        return;
    }
    std::lock_guard<std::mutex> lk(mu_);
    selectedDetail_ = msg;
    detailLoaded_ = true;
    // update list entry
    for (auto& m : messages_) if (m.id == id) { m.body = msg.body; m.htmlBody = msg.htmlBody; m.isRead = true; break; }
}

void App::DoDeleteMessage(const std::string& id) {
    Mailbox boxCopy;
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (!box_.valid) return;
        boxCopy = box_;
    }
    IMailProvider* p = ActiveProvider();
    std::string err;
    if (!p->DeleteMessage(boxCopy, id, err)) {
        Toast("Delete failed: " + err);
        return;
    }
    std::lock_guard<std::mutex> lk(mu_);
    messages_.erase(std::remove_if(messages_.begin(), messages_.end(),
        [&](const MailMessage& m){ return m.id == id; }), messages_.end());
    if (selectedId_ == id) { selectedId_.clear(); detailLoaded_ = false; }
    Toast("Message deleted");
}

void App::DoDeleteMailbox() {
    Mailbox boxCopy;
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (!box_.valid) return;
        boxCopy = box_;
    }
    IMailProvider* p = ActiveProvider();
    std::string err;
    p->DeleteMailbox(boxCopy, err); // best-effort; some providers don't support it
    std::lock_guard<std::mutex> lk(mu_);
    box_ = Mailbox{};
    messages_.clear();
    selectedId_.clear();
    detailLoaded_ = false;
    expiresAt_ = 0;
    statusText_ = "Address deleted";
    Toast("Address deleted");
}

void App::RequestNewAddress() {
    std::thread([this] {
        {
            std::lock_guard<std::mutex> lk(mu_);
            busy_ = true;
        }
        DoNewAddress();
        {
            std::lock_guard<std::mutex> lk(mu_);
            busy_ = false;
        }
    }).detach();
}

void App::RequestRefresh() {
    std::thread([this] { DoRefresh(); }).detach();
}

void App::RequestDeleteMailbox() {
    std::thread([this] { DoDeleteMailbox(); }).detach();
}

void App::RequestFetchMessage(const std::string& id) {
    std::thread([this, id] { DoFetchMessage(id); }).detach();
}

void App::RequestDeleteMessage(const std::string& id) {
    std::thread([this, id] { DoDeleteMessage(id); }).detach();
}

void App::SetProvider(ProviderKind k) {
    std::lock_guard<std::mutex> lk(mu_);
    provider_ = k;
    box_ = Mailbox{};
    messages_.clear();
    selectedId_.clear();
    detailLoaded_ = false;
    expiresAt_ = 0;
    statusText_ = std::string("Provider: ") + ProviderName(k) + " — press New";
}

// ---------- UI helpers ----------
static void StyleButton(ImVec4 bg, ImVec4 hover, ImVec4 active) {
    ImGui::PushStyleColor(ImGuiCol_Button, bg);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, hover);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, active);
}
static void PopButton() { ImGui::PopStyleColor(3); }

void App::RenderCodeChips(const std::string& text) {
    std::string plain = StripHtml(text);
    auto codes = ExtractCodes(plain);
    if (codes.empty()) return;
    ImGui::TextDisabled("Codes found (tap to copy):");
    for (auto& c : codes) {
        ImGui::SameLine();
        std::string label = c;
        if (ImGui::SmallButton(label.c_str())) {
            if (CopyToClipboard(c)) Toast("Copied code: " + c);
            else Toast("Copy failed");
        }
    }
    ImGui::NewLine();
}

void App::RenderLeftPanel() {
    ImGui::BeginChild("LeftPanel", ImVec2(340, 0), true);

    std::unique_lock<std::mutex> lk(mu_);
    ImGui::Text("Your temporary address");
    ImGui::SameLine(ImGui::GetWindowWidth() - 70);
    // countdown
    std::string timer = "--:--";
    if (box_.valid && expiresAt_ > 0) {
        int64_t left = expiresAt_ - std::time(nullptr);
        if (left < 0) left = 0;
        int mm = static_cast<int>(left / 60);
        int ss = static_cast<int>(left % 60);
        char buf[16];
        snprintf(buf, sizeof(buf), "%02d:%02d", mm, ss);
        timer = buf;
    }
    ImGui::TextDisabled("%s", timer.c_str());

    // address field
    ImGui::PushItemWidth(-1);
    std::string addr = box_.valid ? box_.address : "(no address yet)";
    ImGui::InputText("##addr", const_cast<char*>(addr.c_str()), addr.size() + 1, ImGuiInputTextFlags_ReadOnly);
    ImGui::PopItemWidth();

    // buttons row: trash | New | Copy
    bool hasAddr = box_.valid;
    if (ImGui::Button("X", ImVec2(36, 0))) { if (hasAddr) RequestDeleteMailbox(); }
    ImGui::SameLine();
    if (ImGui::Button("New", ImVec2(80, 0))) RequestNewAddress();
    ImGui::SameLine();
    StyleButton(ImVec4(0.12f, 0.48f, 1.0f, 1.0f), ImVec4(0.20f, 0.56f, 1.0f, 1.0f), ImVec4(0.08f, 0.40f, 0.90f, 1.0f));
    if (ImGui::Button("Copy", ImVec2(-1, 0))) {
        if (hasAddr) {
            if (CopyToClipboard(box_.address)) Toast("Copied address");
            else Toast("Copy failed");
        }
    }
    PopButton();

    ImGui::Spacing();
    ImGui::TextWrapped("Get a free 10-minute inbox without signing up. Create a free account for 30-minute inboxes and the option to save one address for up to 6 hours.");
    ImGui::Separator();

    // provider selector
    ImGui::Text("Provider");
    const char* providers[] = {"Guerrilla Mail", "1secmail", "mail.tm"};
    int cur = static_cast<int>(provider_);
    if (ImGui::Combo("##provider", &cur, providers, 3)) {
        lk.unlock();
        SetProvider(static_cast<ProviderKind>(cur));
        lk.lock();
    }
    ImGui::Checkbox("Auto-refresh", &autoRefresh_);
    ImGui::SameLine();
    ImGui::PushItemWidth(80);
    ImGui::SliderInt("every (s)", &refreshIntervalSec_, 2, 30);
    ImGui::PopItemWidth();

    ImGui::Separator();
    ImGui::TextDisabled("How it works");
    ImGui::TextColored(ImVec4(0.2f, 0.6f, 1.0f, 1.0f), "1");
    ImGui::SameLine(); ImGui::TextWrapped("Copy the address and use it in any sign-up form.");
    ImGui::TextColored(ImVec4(0.2f, 0.8f, 0.4f, 1.0f), "2");
    ImGui::SameLine(); ImGui::TextWrapped("Codes arrive here automatically.");
    ImGui::TextColored(ImVec4(1.0f, 0.7f, 0.2f, 1.0f), "3");
    ImGui::SameLine(); ImGui::TextWrapped("Tap a code to copy it.");

    ImGui::Separator();
    if (ImGui::Button("Report", ImVec2(90, 0))) Toast("Report: open the provider website");
    ImGui::SameLine();
    if (ImGui::Button("Idea", ImVec2(90, 0))) Toast("Idea: suggest a provider in the repo");
    ImGui::SameLine();
    if (ImGui::Button("Support", ImVec2(90, 0))) Toast("Support: see README for API docs");

    ImGui::EndChild();
}

void App::RenderMessageDetail() {
    if (!detailLoaded_) return;
    ImGui::Separator();
    ImGui::Text("Message");
    ImGui::TextDisabled("From: %s", selectedDetail_.from.c_str());
    ImGui::TextDisabled("Subject: %s", selectedDetail_.subject.c_str());
    ImGui::TextDisabled("Date: %s", selectedDetail_.date.c_str());
    RenderCodeChips(selectedDetail_.body.empty() ? selectedDetail_.htmlBody : selectedDetail_.body);
    std::string body = selectedDetail_.body.empty() ? StripHtml(selectedDetail_.htmlBody) : selectedDetail_.body;
    ImGui::BeginChild("MsgBody", ImVec2(0, 160), true);
    ImGui::TextWrapped("%s", body.c_str());
    ImGui::EndChild();
    if (ImGui::Button("Copy body")) {
        if (CopyToClipboard(body)) Toast("Copied body");
    }
    ImGui::SameLine();
    if (ImGui::Button("Delete message")) RequestDeleteMessage(selectedDetail_.id);
}

void App::RenderRightPanel() {
    ImGui::BeginChild("RightPanel", ImVec2(0, 0), true);
    ImGui::Text("Inbox");
    ImGui::SameLine();
    ImGui::TextColored(ImVec4(0.2f, 0.9f, 0.4f, 1.0f), "*");
    ImGui::SameLine();
    ImGui::TextDisabled("Connecting...");

    // PUBLIC INBOX banner
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.10f, 0.22f, 0.38f, 1.0f));
    ImGui::BeginChild("Banner", ImVec2(0, 44), true);
    ImGui::TextColored(ImVec4(0.4f, 0.7f, 1.0f, 1.0f), "PUBLIC INBOX, ANYONE CAN SEE");
    ImGui::TextDisabled("Use for testing only");
    ImGui::EndChild();
    ImGui::PopStyleColor();

    ImGui::Spacing();

    std::unique_lock<std::mutex> lk(mu_);
    if (!box_.valid) {
        ImGui::TextDisabled("Waiting for emails");
        ImGui::TextDisabled("Create an address on the left to start receiving mail.");
    } else if (messages_.empty()) {
        ImGui::Text("Waiting for emails");
        ImGui::TextDisabled("Codes appear here automatically.");
        ImGui::TextDisabled("Status: %s", statusText_.c_str());
        if (ImGui::Button("Refresh now")) { lk.unlock(); RequestRefresh(); lk.lock(); }
    } else {
        ImGui::TextDisabled("Status: %s", statusText_.c_str());
        if (ImGui::Button("Refresh")) { lk.unlock(); RequestRefresh(); lk.lock(); }
        ImGui::SameLine();
        ImGui::TextDisabled("%zu message(s)", messages_.size());

        // message list
        for (auto& m : messages_) {
            bool selected = (m.id == selectedId_);
            std::string label = (m.isRead ? "  " : "* ") + m.from + " — " + m.subject;
            if (label.size() > 80) label = label.substr(0, 80) + "...";
            if (ImGui::Selectable(label.c_str(), selected)) {
                selectedId_ = m.id;
                std::string fetchId = m.id;
                lk.unlock();
                RequestFetchMessage(fetchId);
                lk.lock();
            }
            if (ImGui::IsItemHovered()) {
                ImGui::BeginTooltip();
                ImGui::Text("%s", m.from.c_str());
                ImGui::Text("%s", m.subject.c_str());
                ImGui::TextDisabled("%s", m.date.c_str());
                if (!m.excerpt.empty()) ImGui::TextWrapped("%s", m.excerpt.c_str());
                ImGui::EndTooltip();
            }
        }
        RenderMessageDetail();
    }

    ImGui::EndChild();
}

void App::Render() {
    // toast
    if (toastTimer_ > 0) {
        toastTimer_ -= ImGui::GetIO().DeltaTime;
        ImGui::SetNextWindowPos(ImVec2(ImGui::GetIO().DisplaySize.x / 2, 20), ImGuiCond_Always, ImVec2(0.5f, 0.0f));
        ImGui::BeginTooltip();
        ImGui::Text("%s", toast_.c_str());
        ImGui::EndTooltip();
    }

    ImGui::Begin("Temp Mail", nullptr, ImGuiWindowFlags_NoCollapse);
    RenderLeftPanel();
    ImGui::SameLine();
    RenderRightPanel();
    ImGui::End();
}

} // namespace TempMail
