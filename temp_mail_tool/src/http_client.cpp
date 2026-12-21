#include "http_client.h"
#include <windows.h>
#include <winhttp.h>
#include <algorithm>
#include <sstream>

#pragma comment(lib, "winhttp.lib")

namespace TempMail {

std::string UrlEncode(const std::string& s) {
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    out.reserve(s.size() * 3);
    for (unsigned char c : s) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
            out += static_cast<char>(c);
        } else {
            out += '%';
            out += hex[(c >> 4) & 0xF];
            out += hex[c & 0xF];
        }
    }
    return out;
}

bool ParseUrl(const std::string& url, std::string& host, std::string& path, bool& useHttps) {
    useHttps = false;
    std::string rest = url;
    if (rest.rfind("https://", 0) == 0) { useHttps = true; rest = rest.substr(8); }
    else if (rest.rfind("http://", 0) == 0) { rest = rest.substr(7); }
    else return false;
    size_t slash = rest.find('/');
    if (slash == std::string::npos) { host = rest; path = "/"; }
    else { host = rest.substr(0, slash); path = rest.substr(slash); }
    if (host.empty()) return false;
    return true;
}

static std::wstring ToWide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    if (n <= 0) return {};
    std::wstring w(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n);
    w.pop_back();
    return w;
}

static std::string FromWide(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string s(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, s.data(), n, nullptr, nullptr);
    s.pop_back();
    return s;
}

HttpResponse HttpClient::Get(const std::string& url,
                             const std::vector<std::pair<std::string, std::string>>& headers,
                             const std::string& cookieHeader) {
    return Request("GET", url, "", "", headers, cookieHeader);
}

HttpResponse HttpClient::Post(const std::string& url,
                              const std::string& body,
                              const std::string& contentType,
                              const std::vector<std::pair<std::string, std::string>>& headers,
                              const std::string& cookieHeader) {
    return Request("POST", url, body, contentType, headers, cookieHeader);
}

HttpResponse HttpClient::Delete(const std::string& url,
                                const std::vector<std::pair<std::string, std::string>>& headers,
                                const std::string& cookieHeader) {
    return Request("DELETE", url, "", "", headers, cookieHeader);
}

HttpResponse HttpClient::Request(const std::string& method,
                                 const std::string& url,
                                 const std::string& body,
                                 const std::string& contentType,
                                 const std::vector<std::pair<std::string, std::string>>& headers,
                                 const std::string& cookieHeader) {
    HttpResponse resp;
    std::string host, path;
    bool https = false;
    if (!ParseUrl(url, host, path, https)) {
        resp.error = "Invalid URL: " + url;
        return resp;
    }

    HINTERNET hSession = WinHttpOpen(ToWide(userAgent_).c_str(),
                                     WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                     WINHTTP_NO_PROXY_NAME,
                                     WINHTTP_NO_PROXY_BYPASS,
                                     0);
    if (!hSession) {
        resp.error = "WinHttpOpen failed (err " + std::to_string(GetLastError()) + ")";
        return resp;
    }
    WinHttpSetTimeouts(hSession, timeoutMs_, timeoutMs_, timeoutMs_, timeoutMs_);

    HINTERNET hConnect = WinHttpConnect(hSession, ToWide(host).c_str(),
                                        https ? INTERNET_DEFAULT_HTTPS_PORT : INTERNET_DEFAULT_HTTP_PORT, 0);
    if (!hConnect) {
        resp.error = "WinHttpConnect failed (err " + std::to_string(GetLastError()) + ")";
        WinHttpCloseHandle(hSession);
        return resp;
    }

    DWORD flags = https ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET hRequest = WinHttpOpenRequest(hConnect, ToWide(method).c_str(),
                                            ToWide(path).c_str(), nullptr,
                                            WINHTTP_NO_REFERER,
                                            WINHTTP_DEFAULT_ACCEPT_TYPES,
                                            flags);
    if (!hRequest) {
        resp.error = "WinHttpOpenRequest failed (err " + std::to_string(GetLastError()) + ")";
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return resp;
    }

    // Build extra headers block
    std::wstring extraHeaders;
    auto appendHeader = [&](const std::string& name, const std::string& value) {
        extraHeaders += ToWide(name) + L": " + ToWide(value) + L"\r\n";
    };
    if (!contentType.empty() && (method == "POST" || method == "PUT")) {
        appendHeader("Content-Type", contentType);
    }
    for (auto& h : headers) appendHeader(h.first, h.second);
    if (!cookieHeader.empty()) appendHeader("Cookie", cookieHeader);
    appendHeader("Accept", "application/json, text/plain, */*");

    const LPCWSTR headerBlock = extraHeaders.empty()
                                    ? WINHTTP_NO_ADDITIONAL_HEADERS
                                    : extraHeaders.c_str();
    const LPVOID requestBody = body.empty()
                                   ? WINHTTP_NO_REQUEST_DATA
                                   : const_cast<char*>(body.data());
    const DWORD bodyLength = static_cast<DWORD>(body.size());
    BOOL ok = WinHttpSendRequest(hRequest,
                                 headerBlock,
                                 static_cast<DWORD>(extraHeaders.size()),
                                 requestBody,
                                 bodyLength,
                                 bodyLength,
                                 0);
    if (!ok) {
        resp.error = "WinHttpSendRequest failed (err " + std::to_string(GetLastError()) + ")";
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return resp;
    }
    if (!WinHttpReceiveResponse(hRequest, nullptr)) {
        resp.error = "WinHttpReceiveResponse failed (err " + std::to_string(GetLastError()) + ")";
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return resp;
    }

    DWORD status = 0;
    DWORD statusSize = sizeof(status);
    WinHttpQueryHeaders(hRequest,
                        WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        nullptr, &status, &statusSize, nullptr);
    resp.status = static_cast<int>(status);

    // Capture Set-Cookie
    {
        LPVOID buf = nullptr;
        DWORD bufSize = 0;
        if (WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_SET_COOKIE, nullptr, buf, &bufSize, nullptr) ||
            GetLastError() == ERROR_INSUFFICIENT_BUFFER) {
            buf = new char[bufSize];
            if (WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_SET_COOKIE, nullptr, buf, &bufSize, nullptr)) {
                resp.setCookie = FromWide(static_cast<wchar_t*>(buf));
            }
            delete[] static_cast<char*>(buf);
        }
    }

    std::string data;
    DWORD bytesRead = 0;
    do {
        DWORD avail = 0;
        if (!WinHttpQueryDataAvailable(hRequest, &avail)) break;
        if (avail == 0) break;
        std::string chunk(avail, 0);
        if (!WinHttpReadData(hRequest, chunk.data(), avail, &bytesRead)) break;
        chunk.resize(bytesRead);
        data += chunk;
    } while (bytesRead > 0);

    resp.body = data;
    resp.ok = (resp.status >= 200 && resp.status < 300);
    if (!resp.ok) {
        resp.error = "HTTP " + std::to_string(resp.status);
        if (!data.empty()) {
            const size_t previewLength = std::min<size_t>(data.size(), 400);
            resp.error += ": " + data.substr(0, previewLength);
        }
    }

    WinHttpCloseHandle(hRequest);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
    return resp;
}

} // namespace TempMail
