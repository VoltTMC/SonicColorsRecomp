// HTTPS through WinHTTP (automatic proxy where Windows has it).
#include "../http.h"
#include "../../log.h"
#include "../../version.h"

#include <cstdio>
#include <format>
#include <functional>
#include <vector>
#include <windows.h>
#include <winhttp.h>

namespace
{
std::wstring Wide(const std::string& s)
{
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}

std::string Narrow(const std::wstring& w)
{
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}

struct Handle
{
    HINTERNET h = nullptr;
    ~Handle() { if (h) WinHttpCloseHandle(h); }
};
}   // namespace

bool Http_Fetch(const std::string& url, const std::function<bool(const uint8_t*, size_t)>& sink, std::string& error,
                HttpProgress* progress, uint64_t maxBytes, HttpRange* range)
{
    std::wstring wurl = Wide(url);
    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t host[256], path[4096];
    uc.lpszHostName = host;
    uc.dwHostNameLength = 256;
    uc.lpszUrlPath = path;
    uc.dwUrlPathLength = 4096;
    uc.dwSchemeLength = (DWORD)-1;
    uc.dwExtraInfoLength = (DWORD)-1;
    if (!WinHttpCrackUrl(wurl.c_str(), 0, 0, &uc))
    {
        error = "bad address " + url;
        return false;
    }
    std::wstring target = std::wstring(uc.lpszUrlPath, uc.dwUrlPathLength) +
                          (uc.lpszExtraInfo ? std::wstring(uc.lpszExtraInfo, uc.dwExtraInfoLength) : L"");
    std::wstring agent = L"SonicColorsRecomp/" + Wide(g_version);
    Handle session{ WinHttpOpen(agent.c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                                WINHTTP_NO_PROXY_BYPASS, 0) };
    if (!session.h)   // older Windows (and Wine) without the automatic proxy mode
        session.h = WinHttpOpen(agent.c_str(), WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME,
                                WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session.h)
    {
        error = "cannot use the network (WinHTTP)";
        return false;
    }
    // a part of a file waits 10 s for data, not 30: its connection cannot be interrupted while
    // it waits, and Http_DownloadParallel tries the part again on a new one
    WinHttpSetTimeouts(session.h, 10000, 10000, 15000, range ? 10000 : 30000);
    Handle conn{ WinHttpConnect(session.h, std::wstring(host, uc.dwHostNameLength).c_str(), uc.nPort, 0) };
    bool https = uc.nScheme == INTERNET_SCHEME_HTTPS;
    Handle req{ conn.h ? WinHttpOpenRequest(conn.h, L"GET", target.c_str(), nullptr, WINHTTP_NO_REFERER,
                                            WINHTTP_DEFAULT_ACCEPT_TYPES, https ? WINHTTP_FLAG_SECURE : 0)
                       : nullptr };
    // never follow a redirect from https to plain http (WinHTTP's default, made explicit)
    DWORD policy = WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
    if (req.h) WinHttpSetOption(req.h, WINHTTP_OPTION_REDIRECT_POLICY, &policy, sizeof(policy));
    // a part of the file: the header goes along on redirects
    std::wstring rangeHeader = range ? std::format(L"Range: bytes={}-{}", range->first, range->last) : std::wstring();
    if (!req.h ||
        !WinHttpSendRequest(req.h, range ? rangeHeader.c_str() : WINHTTP_NO_ADDITIONAL_HEADERS, range ? (DWORD)-1L : 0,
                            WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(req.h, nullptr))
    {
        error = std::format("cannot reach {} (error {})", std::string(url.substr(0, url.find('/', 8))), GetLastError());
        return false;
    }
    DWORD status = 0, len = sizeof(status);
    WinHttpQueryHeaders(req.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                        &status, &len, WINHTTP_NO_HEADER_INDEX);
    if (range)
    {
        wchar_t effective[4096] = {};
        DWORD n = sizeof(effective) - sizeof(wchar_t);   // stays null-terminated
        if (WinHttpQueryOption(req.h, WINHTTP_OPTION_URL, effective, &n)) range->effectiveUrl = Narrow(std::wstring(effective));
        if (status == 200)
        {
            range->acceptsRanges = false;   // the whole file: not wanted
            error = std::format("{} does not send parts of files", url);
            return false;
        }
        wchar_t buf[128];
        n = sizeof(buf);
        uint64_t first = 0, last = 0, total = 0;
        if (status == 206 &&
            (!WinHttpQueryHeaders(req.h, WINHTTP_QUERY_CUSTOM, L"Content-Range", buf, &n, WINHTTP_NO_HEADER_INDEX) ||
             !Http_ParseContentRange(Narrow(std::wstring(buf, n / sizeof(wchar_t))), first, last, total) ||
             first != range->first || last > range->last))
        {
            error = std::format("{} sent another part of the file than the one asked for", url);
            return false;
        }
        range->total = total;
    }
    if (status != (range ? 206u : 200u))
    {
        error = std::format("{} answered with status {}", url, status);
        return false;
    }
    uint64_t length = 0;
    {
        wchar_t buf[32];
        DWORD n = sizeof(buf);
        if (WinHttpQueryHeaders(req.h, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX, buf, &n,
                                WINHTTP_NO_HEADER_INDEX))
            length = _wcstoui64(buf, nullptr, 10);
    }
    auto tooLarge = [&] { error = std::format("{} is larger than {} MB", url, maxBytes >> 20); return false; };
    if (length > maxBytes) return tooLarge();
    if (progress && !range) progress->total = length;
    uint64_t received = 0;
    std::vector<uint8_t> chunk(1 << 16);
    for (;;)
    {
        if (progress && progress->cancel)
        {
            error = "canceled";
            return false;
        }
        DWORD got = 0;
        if (!WinHttpReadData(req.h, chunk.data(), (DWORD)chunk.size(), &got))
        {
            error = std::format("download from {} interrupted (error {})", url, GetLastError());
            return false;
        }
        if (got == 0) break;
        received += got;
        if (received > maxBytes) return tooLarge();
        if (!sink(chunk.data(), got))
        {
            error = "cannot write the download";
            return false;
        }
        if (progress) progress->done += got;
    }
    return true;
}
