#include "providers.h"
#include "code_extractor.h"
#include <nlohmann/json.hpp>
#include <random>
#include <sstream>

using nlohmann::json;

namespace TempMail {

// ---------- helpers ----------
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

static std::string JsonString(const json& value, const char* key, const std::string& fallback = "") {
    if (!value.is_object() || !value.contains(key) || value[key].is_null()) return fallback;
    const auto& field = value[key];
    if (field.is_string()) return field.get<std::string>();
    if (field.is_number() || field.is_boolean()) return field.dump();
    return fallback;
}

static bool JsonBool(const json& value, const char* key, bool fallback = false) {
    if (!value.is_object() || !value.contains(key)) return fallback;
    const auto& field = value[key];
    if (field.is_boolean()) return field.get<bool>();
    if (field.is_number_integer()) return field.get<int>() != 0;
    return fallback;
}

// ================= Guerrilla =================
std::string GuerrillaProvider::BuildUrl(const std::string& func, const std::string& extraQuery) {
    std::ostringstream ss;
    ss << "https://api.guerrillamail.com/ajax.php?f=" << UrlEncode(func)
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
    if (!r.ok) { error = "Guerrilla get_email_address failed: " + r.error; return false; }
    json j;
    if (!ParseJson(r.body, j, error)) return false;
    if (!j.contains("email_addr")) { error = "Guerrilla response missing email_addr"; return false; }

    out = Mailbox{};
    out.provider = ProviderKind::GuerrillaMail;
    out.address = JsonString(j, "email_addr");
    out.alias = JsonString(j, "alias");
    out.token = JsonString(j, "sid_token");
    out.cookie = ExtractSessionCookie(r.setCookie);
    if (out.cookie.empty() && !out.token.empty()) out.cookie = "PHPSESSID=" + out.token;
    if (out.cookie.empty()) { error = "Guerrilla response did not include a session cookie"; return false; }
    if (j.contains("s_time_expires")) {
        const std::string expires = JsonString(j, "s_time_expires");
        try { if (!expires.empty()) out.expiresAt = std::stoll(expires); } catch (...) {}
    }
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
    std::string url = BuildUrl("get_email_list", "offset=0&seq=0&sid_token=" + UrlEncode(box.token));
    HttpResponse r = http_.Get(url, {}, box.cookie);
    if (!r.ok) { error = "Guerrilla get_email_list failed: " + r.error; return false; }
    json j;
    if (!ParseJson(r.body, j, error)) return false;
    out.clear();
    if (!j.contains("list") || !j["list"].is_array()) return true; // empty inbox
    for (auto& m : j["list"]) {
        MailMessage msg;
        msg.id = JsonString(m, "mail_id");
        msg.from = JsonString(m, "mail_from");
        msg.subject = JsonString(m, "mail_subject");
        msg.excerpt = JsonString(m, "mail_excerpt");
        msg.date = JsonString(m, "mail_date");
        if (m.contains("mail_timestamp")) {
            if (m["mail_timestamp"].is_number()) msg.timestamp = m["mail_timestamp"].get<int64_t>();
            else if (m["mail_timestamp"].is_string()) {
                try { msg.timestamp = std::stoll(m["mail_timestamp"].get<std::string>()); } catch (...) {}
            }
        }
        msg.isRead = JsonBool(m, "mail_read", false);
        out.push_back(msg);
    }
    return true;
}

bool GuerrillaProvider::FetchMessage(const Mailbox& box, MailMessage& msg, std::string& error) {
    std::string url = BuildUrl("fetch_email", "email_id=" + UrlEncode(msg.id) + "&sid_token=" + UrlEncode(box.token));
    HttpResponse r = http_.Get(url, {}, box.cookie);
    if (!r.ok) { error = "Guerrilla fetch_email failed: " + r.error; return false; }
    json j;
    if (!ParseJson(r.body, j, error)) return false;
    // Response shape varies; mail_body may itself contain HTML markup.
    std::string rawBody = JsonString(j, "mail_body");
    if (rawBody.empty()) rawBody = JsonString(j, "body");
    if (rawBody.empty()) rawBody = JsonString(j, "mail_excerpt");
    const bool bodyLooksHtml = rawBody.find('<') != std::string::npos && rawBody.find('>') != std::string::npos;
    if (bodyLooksHtml) {
        msg.htmlBody = rawBody;
        msg.body = StripHtml(rawBody);
    } else {
        msg.body = rawBody;
    }
    if (j.contains("mail_body_html")) msg.htmlBody = JsonString(j, "mail_body_html");
    if (j.contains("mail_subject")) msg.subject = JsonString(j, "mail_subject");
    if (j.contains("mail_from")) msg.from = JsonString(j, "mail_from");
    return true;
}

bool GuerrillaProvider::DeleteMessage(const Mailbox& box, const std::string& messageId, std::string& error) {
    std::string url = BuildUrl("del_email", "email_ids=" + UrlEncode(messageId) + "&sid_token=" + UrlEncode(box.token));
    HttpResponse r = http_.Get(url, {}, box.cookie);
    if (!r.ok) { error = "Guerrilla del_email failed: " + r.error; return false; }
    return true;
}

bool GuerrillaProvider::DeleteMailbox(const Mailbox& box, std::string& error) {
    std::string url = BuildUrl("forget_me", "email_addr=" + UrlEncode(box.address) + "&sid_token=" + UrlEncode(box.token));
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
        msg.id = JsonString(m, "id");
        msg.from = JsonString(m, "from");
        msg.subject = JsonString(m, "subject");
        msg.date = JsonString(m, "date");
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
    msg.body = JsonString(j, "textBody");
    msg.htmlBody = JsonString(j, "htmlBody");
    if (msg.subject.empty()) msg.subject = JsonString(j, "subject");
    if (msg.from.empty()) msg.from = JsonString(j, "from");
    if (msg.date.empty()) msg.date = JsonString(j, "date");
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
    return "tm" + RandomHex(12);
}
std::string MailTmProvider::RandomPassword() {
    return "Tm!" + RandomHex(20) + "a9";
}

bool MailTmProvider::CreateMailbox(Mailbox& out, std::string& error) {
    // 1) GET /domains
    HttpResponse rd = http_.Get("https://api.mail.tm/domains");
    if (!rd.ok) { error = "mail.tm GET /domains failed: " + rd.error; return false; }
    json jd;
    if (!ParseJson(rd.body, jd, error)) return false;
    std::vector<std::string> activeDomains;
    if (jd.contains("hydra:member") && jd["hydra:member"].is_array()) {
        for (const auto& item : jd["hydra:member"]) {
            if (!item.is_object()) continue;
            const std::string candidate = JsonString(item, "domain");
            const bool active = JsonBool(item, "isActive", true);
            const bool isPrivate = JsonBool(item, "isPrivate", false);
            if (!candidate.empty() && active && !isPrivate) activeDomains.push_back(candidate);
        }
    }
    if (activeDomains.empty()) { error = "mail.tm returned no active public domains"; return false; }

    std::string login;
    std::string password;
    std::string address;
    std::string domain;
    bool accountCreated = false;
    for (size_t attempt = 0; attempt < 3; ++attempt) {
        domain = activeDomains[attempt % activeDomains.size()];
        login = RandomLogin();
        password = RandomPassword();
        address = login + "@" + domain;
        json acc = {{"address", address}, {"password", password}};
        HttpResponse ra = http_.Post("https://api.mail.tm/accounts", acc.dump(), "application/json");
        if (ra.ok) { accountCreated = true; break; }
        if (ra.status != 409 && ra.status != 422) {
            error = "mail.tm POST /accounts failed: " + ra.error;
            return false;
        }
    }
    if (!accountCreated) { error = "mail.tm could not create a unique account after 3 attempts"; return false; }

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
        msg.id = JsonString(m, "id");
        if (m.contains("from") && m["from"].is_object()) msg.from = JsonString(m["from"], "address");
        msg.subject = JsonString(m, "subject");
        msg.excerpt = JsonString(m, "intro");
        msg.date = JsonString(m, "createdAt");
        msg.isRead = JsonBool(m, "seen", false);
        msg.hasAttachments = JsonBool(m, "hasAttachments", false);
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
    msg.body = JsonString(j, "text");
    if (j.contains("html")) {
        const auto& html = j["html"];
        if (html.is_array() && !html.empty() && html[0].is_string()) msg.htmlBody = html[0].get<std::string>();
        else if (html.is_string()) msg.htmlBody = html.get<std::string>();
    }
    if (msg.subject.empty()) msg.subject = JsonString(j, "subject");
    if (j.contains("from") && j["from"].is_object() && msg.from.empty()) msg.from = JsonString(j["from"], "address");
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
