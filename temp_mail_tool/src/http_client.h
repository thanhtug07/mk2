#pragma once
#include <string>
#include <vector>
#include <utility>

namespace TempMail {

struct HttpResponse {
    bool ok = false;
    int status = 0;
    std::string body;
    std::string setCookie; // raw Set-Cookie header value(s)
    std::string error;     // human-readable error when ok==false
};

// Minimal HTTP client built on WinHTTP (Windows) — no extra dependencies.
// Synchronous; callers run it on a worker thread to avoid blocking the UI.
class HttpClient {
public:
    HttpClient() = default;

    // GET with optional headers and cookies. cookieHeader is sent as "Cookie: ...".
    HttpResponse Get(const std::string& url,
                     const std::vector<std::pair<std::string, std::string>>& headers = {},
                     const std::string& cookieHeader = "");

    // POST with body and content-type. headers may include Authorization etc.
    HttpResponse Post(const std::string& url,
                      const std::string& body,
                      const std::string& contentType = "application/json",
                      const std::vector<std::pair<std::string, std::string>>& headers = {},
                      const std::string& cookieHeader = "");

    // DELETE with optional headers.
    HttpResponse Delete(const std::string& url,
                        const std::vector<std::pair<std::string, std::string>>& headers = {},
                        const std::string& cookieHeader = "");

    void SetUserAgent(const std::string& ua) { userAgent_ = ua; }
    void SetTimeoutMs(int ms) { timeoutMs_ = ms; }

private:
    HttpResponse Request(const std::string& method,
                         const std::string& url,
                         const std::string& body,
                         const std::string& contentType,
                         const std::vector<std::pair<std::string, std::string>>& headers,
                         const std::string& cookieHeader);

    std::string userAgent_ = "TempMailTool/1.0 (Windows)";
    int timeoutMs_ = 15000;
};

// URL-encode a query value (for building API URLs).
std::string UrlEncode(const std::string& s);

// Parse "https://host/path?query" into host, path+query. Returns false on failure.
bool ParseUrl(const std::string& url, std::string& host, std::string& path, bool& useHttps);

} // namespace TempMail
