#pragma once
#include <string>
#include <vector>
#include <cstdint>

namespace TempMail {

enum class ProviderKind {
    GuerrillaMail = 0,
    OneSecMail = 1,
    MailTm = 2
};

inline const char* ProviderName(ProviderKind k) {
    switch (k) {
        case ProviderKind::GuerrillaMail: return "Guerrilla Mail";
        case ProviderKind::OneSecMail: return "1secmail";
        case ProviderKind::MailTm: return "mail.tm";
    }
    return "Unknown";
}

struct MailMessage {
    std::string id;           // provider message id
    std::string from;         // sender address
    std::string subject;
    std::string excerpt;      // snippet / intro
    std::string body;         // full text body (filled on fetch)
    std::string htmlBody;     // full html body (filled on fetch)
    std::string date;         // display date
    std::vector<std::string> codes; // verification codes auto-extracted from the full message
    int64_t timestamp = 0;    // unix seconds
    bool isRead = false;
    bool hasAttachments = false;
};

struct Mailbox {
    std::string address;      // full email address
    std::string login;        // local part
    std::string domain;       // domain part
    std::string password;     // mail.tm only
    std::string token;        // mail.tm JWT or guerrilla sid
    std::string cookie;       // guerrilla PHPSESSID cookie value
    std::string alias;        // guerrilla alias
    int64_t expiresAt = 0;    // unix seconds, 0 = unknown
    ProviderKind provider = ProviderKind::GuerrillaMail;
    bool valid = false;
};

} // namespace TempMail
