#pragma once
#include <string>

namespace TempMail {

// Copy UTF-8 text to the Windows clipboard. Returns true on success.
bool CopyToClipboard(const std::string& text);

} // namespace TempMail
