#include "code_extractor.h"
#include <regex>
#include <algorithm>
#include <unordered_set>

namespace TempMail {

std::string DecodeHtmlEntities(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ) {
        if (s[i] == '&') {
            size_t semi = s.find(';', i);
            if (semi != std::string::npos && semi - i <= 10) {
                std::string ent = s.substr(i + 1, semi - i - 1);
                if (ent == "amp") { out += '&'; i = semi + 1; continue; }
                if (ent == "lt") { out += '<'; i = semi + 1; continue; }
                if (ent == "gt") { out += '>'; i = semi + 1; continue; }
                if (ent == "quot") { out += '"'; i = semi + 1; continue; }
                if (ent == "apos" || ent == "#39") { out += '\''; i = semi + 1; continue; }
                if (ent == "nbsp") { out += ' '; i = semi + 1; continue; }
                if (!ent.empty() && ent[0] == '#') {
                    try {
                        int code = std::stoi(ent.substr(1));
                        if (code > 0 && code < 0x110000) {
                            if (code < 0x80) out += static_cast<char>(code);
                            else {
                                // minimal UTF-8 encode for BMP
                                if (code < 0x800) {
                                    out += static_cast<char>(0xC0 | (code >> 6));
                                    out += static_cast<char>(0x80 | (code & 0x3F));
                                } else {
                                    out += static_cast<char>(0xE0 | (code >> 12));
                                    out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
                                    out += static_cast<char>(0x80 | (code & 0x3F));
                                }
                            }
                            i = semi + 1; continue;
                        }
                    } catch (...) {}
                }
            }
        }
        out += s[i++];
    }
    return out;
}

std::string StripHtml(const std::string& html) {
    std::string out;
    out.reserve(html.size());
    bool inTag = false;
    for (size_t i = 0; i < html.size(); ++i) {
        char c = html[i];
        if (c == '<') { inTag = true; out += ' '; continue; }
        if (c == '>') { inTag = false; continue; }
        if (!inTag) out += c;
    }
    return DecodeHtmlEntities(out);
}

std::vector<std::string> ExtractCodes(const std::string& text) {
    std::vector<std::string> result;
    std::unordered_set<std::string> seen;
    auto add = [&](const std::string& code) {
        if (code.size() < 4 || code.size() > 8) return;
        // skip pure years 1900-2099 when they appear as 4-digit — but only if
        // the code is exactly 4 digits and looks like a year; verification
        // codes of 4 digits are still valid, so we keep them unless the
        // surrounding text suggests a date. Simple heuristic: keep all.
        if (seen.insert(code).second) {
            result.push_back(code);
            if (result.size() >= 10) return;
        }
    };

    // 1) Explicit "code is XXXX" / "code: XXXX" / "OTP XXXX" patterns
    static const std::regex explicitRe(
        R"((?:verification\s+code|verify\s+code|security\s+code|confirmation\s+code|otp|code|pin)\s*(?:is|:|=)?\s*[:#]?\s*(\d{4,8}))",
        std::regex_constants::icase);
    std::sregex_iterator it1(text.begin(), text.end(), explicitRe);
    std::sregex_iterator end1;
    for (auto it = it1; it != end1; ++it) {
        add((*it)[1].str());
    }

    // 2) Standalone 4-8 digit sequences (word boundaries, not part of longer runs)
    static const std::regex standaloneRe(R"(\b(\d{4,8})\b)");
    std::sregex_iterator it2(text.begin(), text.end(), standaloneRe);
    std::sregex_iterator end2;
    for (auto it = it2; it != end2; ++it) {
        std::string code = (*it)[1].str();
        // skip if it's part of a longer number (regex \b already handles, but
        // also skip timestamps like 20240101 that are 8 digits starting with 20
        // followed by month/day — keep them anyway; UI shows all candidates)
        add(code);
    }

    return result;
}

} // namespace TempMail
