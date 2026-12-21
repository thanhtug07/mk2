#pragma once
#include "models.h"
#include "http_client.h"
#include <string>
#include <vector>

namespace TempMail {

// Provider interface: one implementation per temp-mail API.
// All network calls are synchronous; the UI calls them on a worker thread.
class IMailProvider {
public:
    virtual ~IMailProvider() = default;
    virtual ProviderKind Kind() const = 0;
    virtual const char* Name() const = 0;

    // Create a new mailbox (or return the current one for session-based APIs).
    virtual bool CreateMailbox(Mailbox& out, std::string& error) = 0;
    // List messages in the mailbox.
    virtual bool ListMessages(const Mailbox& box, std::vector<MailMessage>& out, std::string& error) = 0;
    // Fetch full body of one message (fills body/htmlBody).
    virtual bool FetchMessage(const Mailbox& box, MailMessage& msg, std::string& error) = 0;
    // Delete one message.
    virtual bool DeleteMessage(const Mailbox& box, const std::string& messageId, std::string& error) = 0;
    // Delete/forget the mailbox itself.
    virtual bool DeleteMailbox(const Mailbox& box, std::string& error) = 0;
};

// --- Guerrilla Mail (https://www.guerrillamail.com/GuerrillaMailAPI.html) ---
// Base: https://api.guerrillamail.com/ajax.php?f=<func>&ip=127.0.0.1&agent=...
// Session via PHPSESSID cookie. No API key. Address expires ~60 min.
class GuerrillaProvider : public IMailProvider {
public:
    explicit GuerrillaProvider(HttpClient& http) : http_(http) {}
    ProviderKind Kind() const override { return ProviderKind::GuerrillaMail; }
    const char* Name() const override { return "Guerrilla Mail"; }
    bool CreateMailbox(Mailbox& out, std::string& error) override;
    bool ListMessages(const Mailbox& box, std::vector<MailMessage>& out, std::string& error) override;
    bool FetchMessage(const Mailbox& box, MailMessage& msg, std::string& error) override;
    bool DeleteMessage(const Mailbox& box, const std::string& messageId, std::string& error) override;
    bool DeleteMailbox(const Mailbox& box, std::string& error) override;

    // Pure helpers (testable without network):
    static std::string BuildUrl(const std::string& func, const std::string& extraQuery = "");
    static std::string ExtractSessionCookie(const std::string& setCookieHeader);
private:
    HttpClient& http_;
};

// --- 1secmail (https://www.1secmail.com/api/v1/) ---
// No API key. genRandomMailbox / getDomainList / getMessages / readMessage.
// Addresses are permanent mailboxes (no expiry); messages kept ~30 days.
class OneSecMailProvider : public IMailProvider {
public:
    explicit OneSecMailProvider(HttpClient& http) : http_(http) {}
    ProviderKind Kind() const override { return ProviderKind::OneSecMail; }
    const char* Name() const override { return "1secmail"; }
    bool CreateMailbox(Mailbox& out, std::string& error) override;
    bool ListMessages(const Mailbox& box, std::vector<MailMessage>& out, std::string& error) override;
    bool FetchMessage(const Mailbox& box, MailMessage& msg, std::string& error) override;
    bool DeleteMessage(const Mailbox& box, const std::string& messageId, std::string& error) override;
    bool DeleteMailbox(const Mailbox& box, std::string& error) override;

    static std::string BuildUrl(const std::string& action, const std::string& extraQuery = "");
private:
    HttpClient& http_;
};

// --- mail.tm (https://docs.mail.tm/) ---
// No API key. Flow: GET /domains -> POST /accounts -> POST /token -> GET /messages.
// Rate limit 8 QPS per IP. Addresses are temporary accounts.
class MailTmProvider : public IMailProvider {
public:
    explicit MailTmProvider(HttpClient& http) : http_(http) {}
    ProviderKind Kind() const override { return ProviderKind::MailTm; }
    const char* Name() const override { return "mail.tm"; }
    bool CreateMailbox(Mailbox& out, std::string& error) override;
    bool ListMessages(const Mailbox& box, std::vector<MailMessage>& out, std::string& error) override;
    bool FetchMessage(const Mailbox& box, MailMessage& msg, std::string& error) override;
    bool DeleteMessage(const Mailbox& box, const std::string& messageId, std::string& error) override;
    bool DeleteMailbox(const Mailbox& box, std::string& error) override;

    static std::string RandomLogin();
    static std::string RandomPassword();
private:
    HttpClient& http_;
};

} // namespace TempMail
