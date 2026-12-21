#pragma once
#include <string>
#include <vector>

namespace TempMail {

// Extract verification codes from mail text.
// Pure function, no Windows deps — unit-testable on any platform.
// Strategy (in order):
//  1. Explicit patterns: "code: 123456", "verification code is 123456", "OTP: 123456", etc.
//  2. Standalone 4-8 digit numbers that look like codes (not part of longer digit runs, not years).
// Returns unique codes in order of appearance, max 10.
std::vector<std::string> ExtractCodes(const std::string& text);

// Strip HTML tags and decode common entities, so codes inside HTML mail are found.
std::string StripHtml(const std::string& html);

// Decode HTML entities (&amp; &lt; &#39; etc.) — minimal decoder for mail bodies.
std::string DecodeHtmlEntities(const std::string& s);

} // namespace TempMail
