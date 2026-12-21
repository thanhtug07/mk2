#pragma once
#include "models.h"
#include "http_client.h"
#include "providers.h"
#include <string>
#include <vector>
#include <mutex>
#include <atomic>
#include <thread>

namespace TempMail {

class App {
public:
    App();
    ~App();

    // Called every frame from main loop (ImGui context is current).
    void Render();

    // Start background polling thread.
    void Start();
    void Stop();

    // Actions (safe to call from UI thread; network runs on worker).
    void RequestNewAddress();
    void RequestRefresh();
    void RequestDeleteMailbox();
    void RequestFetchMessage(const std::string& id);
    void RequestDeleteMessage(const std::string& id);
    void SetProvider(ProviderKind k);

private:
    void PollLoop();
    void WorkerLoop(); // generic task queue worker
    void DoNewAddress();
    void DoRefresh();
    void DoFetchMessage(const std::string& id);
    void DoDeleteMessage(const std::string& id);
    void DoDeleteMailbox();

    void RenderLeftPanel();
    void RenderRightPanel();
    void RenderMessageDetail();
    void RenderCodeChips(const std::string& text);

    HttpClient http_;
    GuerrillaProvider guerrilla_;
    OneSecMailProvider oneSec_;
    MailTmProvider mailTm_;

    std::mutex mu_;
    Mailbox box_;
    std::vector<MailMessage> messages_;
    std::string selectedId_;
    MailMessage selectedDetail_;
    bool detailLoaded_ = false;
    std::string statusText_ = "Ready";
    bool busy_ = false;
    ProviderKind provider_ = ProviderKind::GuerrillaMail;

    std::atomic<bool> running_{false};
    std::thread pollThread_;

    // countdown
    int64_t expiresAt_ = 0;
    int64_t createdAt_ = 0;

    // UI state
    bool autoRefresh_ = true;
    int refreshIntervalSec_ = 3;
    std::string toast_ = "";
    float toastTimer_ = 0.0f;

    IMailProvider* ActiveProvider();
    void Toast(const std::string& msg);
};

} // namespace TempMail
