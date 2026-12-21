#pragma once
#include "models.h"
#include "http_client.h"
#include "providers.h"
#include <string>
#include <vector>
#include <mutex>
#include <atomic>
#include <thread>
#include <deque>
#include <condition_variable>
#include <functional>
#include <unordered_set>

namespace TempMail {

class App {
public:
    App();
    ~App();

    // Called every frame from the main loop (ImGui context is current).
    void Render();
    void Start();
    void Stop();

    // UI actions enqueue work on one owned worker thread; no detached threads.
    void RequestNewAddress();
    void RequestRefresh();
    void RequestDeleteMailbox();
    void RequestFetchMessage(const std::string& id);
    void RequestDeleteMessage(const std::string& id);
    void SetProvider(ProviderKind k);

private:
    void PollLoop();
    void WorkerLoop();
    bool QueueTask(std::function<void()> task);
    void DoNewAddress();
    void DoRefresh();
    void DoFetchMessage(const std::string& id);
    void DoDeleteMessage(const std::string& id);
    void DoDeleteMailbox();

    void RenderLeftPanel();
    void RenderRightPanel();
    void RenderMessageDetail(std::unique_lock<std::mutex>& lock);
    void RenderCodeChips(const std::string& text);
    void RenderCodeButtons(const std::vector<std::string>& codes);

    IMailProvider* ProviderFor(ProviderKind k);

    HttpClient http_;
    GuerrillaProvider guerrilla_;
    OneSecMailProvider oneSec_;
    MailTmProvider mailTm_;

    // Protects UI and mailbox state. Network work always uses copied snapshots.
    std::mutex mu_;
    Mailbox box_;
    std::vector<MailMessage> messages_;
    std::string selectedId_;
    MailMessage selectedDetail_;
    bool detailLoaded_ = false;
    std::string statusText_ = "Ready";
    bool busy_ = false;
    bool autoRefresh_ = true;
    bool autoFetchNewMessages_ = true;
    int refreshIntervalSec_ = 5;
    ProviderKind provider_ = ProviderKind::GuerrillaMail;
    bool refreshQueued_ = false;
    bool newAddressQueued_ = false;
    bool mailboxDeleteQueued_ = false;
    std::unordered_set<std::string> fetchQueued_;
    std::unordered_set<std::string> deleteQueued_;

    // Single owned worker and poller; Stop() signals and joins both before App dies.
    std::atomic<bool> running_{false};
    std::atomic<unsigned int> pendingTasks_{0};
    std::mutex taskMu_;
    std::condition_variable taskCv_;
    std::deque<std::function<void()>> tasks_;
    std::thread workerThread_;
    std::thread pollThread_;

    // Countdown and toast have independent lifetimes/locks to avoid recursive locking.
    int64_t expiresAt_ = 0;
    int64_t createdAt_ = 0;
    std::mutex toastMu_;
    std::string toast_;
    float toastTimer_ = 0.0f;

    void Toast(const std::string& msg);
};

} // namespace TempMail
