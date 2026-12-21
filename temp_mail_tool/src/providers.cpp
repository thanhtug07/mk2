#include "providers.h"
#include <nlohmann/json.hpp>
#include <random>
#include <sstream>
#include <ctime>

using nlohmann::json;

namespace TempMail {

// ---------- helpers ----------
static std::string NowDate() {
    std::time_t t = std::time(nullptr);
    char buf[32];
    std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", std::localtime(&t));
    return buf;
}

static std::string RandomHex(size_t len) {
    static std::mt19937 rng{std::random_device{}()};
    static const char* hex = "0123456789abcdef";
    std::string s;
    s.reserve(len);
    for (size_t i = 0; i < len; ++i) s += hex[rng() % 16];
    return s;
}

static bool ParseJson(const std::string& body, json& out, std::string& error) {
    try {
        out = json::parse(body);
        return true;
    } catch (const std::exception& e) {
        error = std::string("JSON parse error: ") + e.what();
        return false;
    }
}

// ================= Guerrilla =================
std::string GuerrillaProvider::BuildUrl(const std::string& func, const std::string& extraQuery) {
    std::ostringstream ss;
    ss << "https://www.guerrillamail.com/ajax.php?f=" << UrlEncode(func)
       << "&ip=127.0.0.1&agent=TempMailTool";
    if (!extraQuery.empty()) ss << "&" << extraQuery;
    return ss.str();
}

std::string GuerrillaProvider::ExtractSessionCookie(const std::string& setCookieHeader) {
    // Header may contain "PHPSESSID=xxx; path=/" — return "PHPSESSID=xxx"
    size_t pos = setCookieHeader.find("PHPSESSID=");
    if (pos == std::string::npos) return "";
    size_t start = pos;
    size_t end = setCookieHeader.find(';', start);
    if (end == std::string::npos) end = setCookieHeader.size();
    return setCookieHeader.substr(start, end - start);
}

bool GuerrillaProvider::CreateMailbox(Mailbox& out, std::string& error) {
    std::string url = BuildUrl("get_email_address", "lang=en");
    HttpResponse r = http_.Get(url);
    if (!r.ok) { error = "Guerrilla get_email_address failed: " + r.error + " (HTTP " + std::to_string(r.status) + ")"; return false; }
    json j;
    if (!ParseJson(r.body, j, error)) return false;
    if (!j.contains("email_addr")) { error = "Guerrilla response missing email_addr"; return false; }

    out = Mailbox{};
    out.provider = ProviderKind::GuerrillaMail;
    out.address = j["email_addr"].get<std::string>();
    out.alias = j.value("alias", std::string(""));
    out.token = j.value("sid_token", std::string(""));
    out.cookie = ExtractSessionCookie(r.setCookie);
    if (out.cookie.empty() && !out.token.empty()) out.cookie = "PHPSESSID=" + out.token;
    if (j.contains("s_time_expires")) out.expiresAt = j["s_time_expires"].get<int64_t>();
    size_t at = out.address.find('@');
    if (at != std::string::npos) {
        out.login = out.address.substr(0, at);
        out.domain = out.address.substr(at + 1);
    }
    out.valid = !out.address.empty();
    if (!out.valid) { error = "Guerrilla returned empty address"; return false; }
    return true;
}

bool GuerrillaProvider::ListMessages(const Mailbox& box, std::vector<MailMessage>& out, std::string& error) {
    std::string url = BuildUrl("check_email", "seq=0");
    HttpResponse r = http_.Get(url, {}, box.cookie);
    if (!r.ok) { error = "Guerrilla check_email failed: " + r.error; return false; }
    json j;
    if (!ParseJson(r.body, j, error)) return false;
    out.clear();
    if (!j.contains("list") || !j["list"].is_array()) return true; // empty inbox
    for (auto& m : j["list"]) {
        MailMessage msg;
        msg.id = m.value("mail_id", std::string(""));
        // mail_id may be numeric in some responses
        if (m.contains("mail_id") && m["mail_id"].is_number()) msg.id = std::to_string(m["mail_id"].get<int64_t>());
        msg.from = m.value("mail_from", std::string(""));
        msg.subject = m.value("mail_subject", std::string(""));
        msg.excerpt = m.value("mail_excerpt", std::string(""));
        msg.date = m.value("mail_date", std::string(""));
        if (m.contains("mail_timestamp")) {
            if (m["mail_timestamp"].is_number()) msg.timestamp = m["mail_timestamp"].get<int64_t>();
            else if (m["mail_timestamp"].is_string()) {
                try { msg.timestamp = std::stoll(m["mail_timestamp"].get<std::string>()); } catch (...) {}
            }
        }
        msg.isRead = (m.value("mail_read", 0) == 1);
        out.push_back(msg);
    }
    return true;
}

bool GuerrillaProvider::FetchMessage(const Mailbox& box, MailMessage& msg, std::string& error) {
    std::string url = BuildUrl("fetch_email", "email_id=" + UrlEncode(msg.id));
    HttpResponse r = http_.Get(url, {}, box.cookie);
    if (!r.ok) { error = "Guerrilla fetch_email failed: " + r.error; return false; }
    json j;
    if (!ParseJson(r.body, j, error)) return false;
    // Response shape varies: {mail_body: "...", mail_subject: "..."} or nested.
    // Accept several known keys.
    if (j.contains("mail_body")) msg.body = j["mail_body"].get<std::string>();
    else if (j.contains("body")) msg.body = j["body"].get<std::string>();
    else if (j.contains("mail_excerpt")) msg.body = j["mail_excerpt"].get<std::string>();
    if (j.contains("mail_subject")) msg.subject = j["mail_subject"].get<std::string>();
    if (j.contains("mail_from")) msg.from = j["mail_from"].get<std::string>();
    return true;
}

bool GuerrillaProvider::DeleteMessage(const Mailbox& box, const std::string& messageId, std::string& error) {
    std::string url = BuildUrl("del_email", "email_ids=" + UrlEncode(messageId));
    HttpResponse r = http_.Get(url, {}, box.cookie);
    if (!r.ok) { error = "Guerrilla del_email failed: " + r.error; return false; }
    return true;
}

bool GuerrillaProvider::DeleteMailbox(const Mailbox& box, std::string& error) {
    std::string url = BuildUrl("forget_me", "email_addr=" + UrlEncode(box.address));
    HttpResponse r = http_.Get(url, {}, box.cookie);
    if (!r.ok) { error = "Guerrilla forget_me failed: " + r.error; return false; }
    return true;
}

// ================= 1secmail =================
std::string OneSecMailProvider::BuildUrl(const std::string& action, const std::string& extraQuery) {
    std::ostringstream ss;
    ss << "https://www.1secmail.com/api/v1/?action=" << UrlEncode(action);
    if (!extraQuery.empty()) ss << "&" << extraQuery;
    return ss.str();
}

bool OneSecMailProvider::CreateMailbox(Mailbox& out, std::string& error) {
    std::string url = BuildUrl("genRandomMailbox", "count=1");
    HttpResponse r = http_.Get(url);
    if (!r.ok) { error = "1secmail genRandomMailbox failed: " + r.error; return false; }
    json j;
    if (!ParseJson(r.body, j, error)) return false;
    if (!j.is_array() || j.empty()) { error = "1secmail returned no addresses"; return false; }
    out = Mailbox{};
    out.provider = ProviderKind::OneSecMail;
    out.address = j[0].get<std::string>();
    size_t at = out.address.find('@');
    if (at != std::string::npos) {
        out.login = out.address.substr(0, at);
        out.domain = out.address.substr(at + 1);
    }
    out.valid = !out.address.empty();
    if (!out.valid) { error = "1secmail returned empty address"; return false; }
    return true;
}

bool OneSecMailProvider::ListMessages(const Mailbox& box, std::vector<MailMessage>& out, std::string& error) {
    std::string url = BuildUrl("getMessages",
        "login=" + UrlEncode(box.login) + "&domain=" + UrlEncode(box.domain));
    HttpResponse r = http_.Get(url);
    if (!r.ok) { error = "1secmail getMessages failed: " + r.error; return false; }
    json j;
    if (!ParseJson(r.body, j, error)) return false;
    out.clear();
    if (!j.is_array()) return true;
    for (auto& m : j) {
        MailMessage msg;
        msg.id = m.value("id", std::string(""));
        if (m.contains("id") && m["id"].is_number()) msg.id = std::to_string(m["id"].get<int64_t>());
        msg.from = m.value("from", std::string(""));
        msg.subject = m.value("subject", std::string(""));
        msg.date = m.value("date", std::string(""));
        out.push_back(msg);
    }
    return true;
}

bool OneSecMailProvider::FetchMessage(const Mailbox& box, MailMessage& msg, std::string& error) {
    std::string url = BuildUrl("readMessage",
        "login=" + UrlEncode(box.login) + "&domain=" + UrlEncode(box.domain) + "&id=" + UrlEncode(msg.id));
    HttpResponse r = http_.Get(url);
    if (!r.ok) { error = "1secmail readMessage failed: " + r.error; return false; }
    if (r.body == "Message not found") { error = "Message not found"; return false; }
    json j;
    if (!ParseJson(r.body, j, error)) return false;
    msg.body = j.value("textBody", std::string(""));
    msg.htmlBody = j.value("htmlBody", std::string(""));
    msg.subject = j.value("subject", msg.subject);
    msg.from = j.value("from", msg.from);
    msg.date = j.value("date", msg.date);
    return true;
}

bool OneSecMailProvider::DeleteMessage(const Mailbox& box, const std::string& messageId, std::string& error) {
    (void)box; (void)messageId;
    error = "1secmail API has no delete-message endpoint";
    return false;
}

bool OneSecMailProvider::DeleteMailbox(const Mailbox& box, std::string& error) {
    (void)box;
    error = "1secmail mailboxes cannot be deleted (they expire automatically)";
    return false;
}

// ================= mail.tm =================
std::string MailTmProvider::RandomLogin() {
    return "user" + RandomHex(8);
}
std::string MailTmProvider::RandomPassword() {
    return "Tmp!" + RandomHex(10);
}

bool MailTmProvider::CreateMailbox(Mailbox& out, std::string& error) {
    // 1) GET /domains
    HttpResponse rd = http_.Get("https://api.mail.tm/domains");
    if (!rd.ok) { error = "mail.tm GET /domains failed: " + rd.error; return false; }
    json jd;
    if (!ParseJson(rd.body, jd, error)) return false;
    std::string domain;
    if (jd.contains("hydra:member") && jd["hydra:member"].is_array() && !jd["hydra:member"].empty()) {
        domain = jd["hydra:member"][0].value("domain", std::string(""));
    }
    if (domain.empty()) { error = "mail.tm returned no domains"; return false; }

    std::string login = RandomLogin();
    std::string password = RandomPassword();
    std::string address = login + "@" + domain;

    // 2) POST /accounts
    json acc = {{"address", address}, {"password", password}};
    HttpResponse ra = http_.Post("https://api.mail.tm/accounts", acc.dump(), "application/json");
    if (!ra.ok) { error = "mail.tm POST /accounts failed: " + ra.error + " " + ra.body; return false; }

    // 3) POST /token
    json tokReq = {{"address", address}, {"password", password}};
    HttpResponse rt = http_.Post("https://api.mail.tm/token", tokReq.dump(), "application/json");
    if (!rt.ok) { error = "mail.tm POST /token failed: " + rt.error; return false; }
    json jt;
    if (!ParseJson(rt.body, jt, error)) return false;
    if (!jt.contains("token")) { error = "mail.tm token response missing token"; return false; }

    out = Mailbox{};
    out.provider = ProviderKind::MailTm;
    out.address = address;
    out.login = login;
    out.domain = domain;
    out.password = password;
    out.token = jt["token"].get<std::string>();
    out.valid = true;
    return true;
}

bool MailTmProvider::ListMessages(const Mailbox& box, std::vector<MailMessage>& out, std::string& error) {
    std::vector<std::pair<std::string, std::string>> headers = {
        {"Authorization", "Bearer " + box.token}
    };
    HttpResponse r = http_.Get("https://api.mail.tm/messages", headers);
    if (!r.ok) { error = "mail.tm GET /messages failed: " + r.error; return false; }
    json j;
    if (!ParseJson(r.body, j, error)) return false;
    out.clear();
    if (!j.contains("hydra:member") || !j["hydra:member"].is_array()) return true;
    for (auto& m : j["hydra:member"]) {
        MailMessage msg;
        msg.id = m.value("id", std::string(""));
        if (m.contains("from") && m["from"].is_object()) msg.from = m["from"].value("address", std::string(""));
        msg.subject = m.value("subject", std::string(""));
        msg.excerpt = m.value("intro", std::string(""));
        msg.date = m.value("createdAt", std::string(""));
        msg.isRead = m.value("seen", false);
        msg.hasAttachments = m.value("hasAttachments", false);
        out.push_back(msg);
    }
    return true;
}

bool MailTmProvider::FetchMessage(const Mailbox& box, MailMessage& msg, std::string& error) {
    std::vector<std::pair<std::string, std::string>> headers = {
        {"Authorization", "Bearer " + box.token}
    };
    HttpResponse r = http_.Get("https://api.mail.tm/messages/" + msg.id, headers);
    if (!r.ok) { error = "mail.tm GET /messages/{id} failed: " + r.error; return false; }
    json j;
    if (!ParseJson(r.body, j, error)) return false;
    if (j.contains("text")) msg.body = j["text"].get<std::string>();
    if (j.contains("html")) {
        auto& h = j["html"];
        if (h.is_array() && !h.empty()) msg.htmlBody = h[0].get<std::string>();
        else if (h.is_string()) msg.htmlBody = h.get<std::string>();
    }
    if (j.contains("subject")) msg.subject = j["subject"].get<std::string>();
    return true;
}

bool MailTmProvider::DeleteMessage(const Mailbox& box, const std::string& messageId, std::string& error) {
    std::vector<std::pair<std::string, std::string>> headers = {
        {"Authorization", "Bearer " + box.token}
    };
    HttpResponse r = http_.Delete("https://api.mail.tm/messages/" + messageId, headers);
    if (!r.ok && r.status != 204) { error = "mail.tm DELETE failed: " + r.error; return false; }
    return true;
}

bool MailTmProvider::DeleteMailbox(const Mailbox& box, std::string& error) {
    (void)box;
    error = "mail.tm accounts cannot be deleted via public API";
    return false;
}

} // namespace TempMail
