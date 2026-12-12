#include "HttpClient.h"

#include "core/utils/StringUtils.h"
#include "core/utils/WideString.h"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <thread>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <winhttp.h>

namespace nibbler::Http {

namespace {

// A WinHTTP handle, closed with the object.
struct Handle {
    HINTERNET h = nullptr;
    Handle() = default;
    explicit Handle(HINTERNET handle) : h(handle) {}
    ~Handle()
    {
        if (h)
            WinHttpCloseHandle(h);
    }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    explicit operator bool() const { return h != nullptr; }
};

// One session for the process: it holds the proxy settings and the
// connection pool, and may be shared between threads. Never closed: it
// lives as long as the process, and closing it while a worker still
// reads would pull the handles from under it.
HINTERNET session()
{
    static HINTERNET handle = [] {
        const std::wstring agent = toWide(userAgent());
        // The system's proxy, as the user has it set (Windows 8.1 on).
        return WinHttpOpen(agent.c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                           WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    }();
    return handle;
}

std::string describe(DWORD error)
{
    switch (error) {
    case ERROR_WINHTTP_TIMEOUT: return "the server did not answer in time";
    case ERROR_WINHTTP_NAME_NOT_RESOLVED: return "the server's name could not be found (no internet?)";
    case ERROR_WINHTTP_CANNOT_CONNECT: return "could not connect to the server";
    case ERROR_WINHTTP_CONNECTION_ERROR: return "the connection was broken off";
    case ERROR_WINHTTP_SECURE_FAILURE: return "the secure connection failed";
    case ERROR_WINHTTP_INVALID_URL: return "the address is not valid";
    case ERROR_WINHTTP_UNRECOGNIZED_SCHEME: return "the address is not http or https";
    case ERROR_WINHTTP_REDIRECT_FAILED: return "a redirect could not be followed";
    case ERROR_WINHTTP_INVALID_SERVER_RESPONSE: return "the server's answer was not valid";
    case ERROR_WINHTTP_OPERATION_CANCELLED: return "cancelled";
    case ERROR_DISK_FULL:
    case ERROR_HANDLE_DISK_FULL: return "the disk is full";
    default: return format("system error %lu", static_cast<unsigned long>(error));
    }
}

struct Target {
    bool https = false;
    std::wstring host;
    INTERNET_PORT port = 0;
    std::wstring path;
};

bool crack(const std::string& url, Target* out, std::string* error)
{
    const std::wstring wide = toWide(url);
    URL_COMPONENTS parts = {};
    parts.dwStructSize = sizeof(parts);
    parts.dwHostNameLength = static_cast<DWORD>(-1);
    parts.dwUrlPathLength = static_cast<DWORD>(-1);
    parts.dwExtraInfoLength = static_cast<DWORD>(-1);
    if (wide.empty() || !WinHttpCrackUrl(wide.c_str(), static_cast<DWORD>(wide.size()), 0, &parts)) {
        *error = "the address is not valid";
        return false;
    }
    if (parts.nScheme != INTERNET_SCHEME_HTTP && parts.nScheme != INTERNET_SCHEME_HTTPS) {
        *error = "the address is not http or https";
        return false;
    }
    out->https = parts.nScheme == INTERNET_SCHEME_HTTPS;
    out->host.assign(parts.lpszHostName, parts.dwHostNameLength);
    out->port = parts.nPort;
    out->path.assign(parts.lpszUrlPath, parts.dwUrlPathLength);
    if (parts.lpszExtraInfo)
        out->path.append(parts.lpszExtraInfo, parts.dwExtraInfoLength);
    if (out->path.empty())
        out->path = L"/";
    return true;
}

// The raw response headers, one per line, the status line dropped.
std::vector<Header> readHeaders(HINTERNET request)
{
    DWORD size = 0;
    WinHttpQueryHeaders(request, WINHTTP_QUERY_RAW_HEADERS_CRLF, WINHTTP_HEADER_NAME_BY_INDEX,
                        nullptr, &size, WINHTTP_NO_HEADER_INDEX);
    std::vector<Header> headers;
    if (size == 0)
        return headers;
    std::wstring raw(size / sizeof(wchar_t), L'\0');
    if (!WinHttpQueryHeaders(request, WINHTTP_QUERY_RAW_HEADERS_CRLF, WINHTTP_HEADER_NAME_BY_INDEX,
                             raw.data(), &size, WINHTTP_NO_HEADER_INDEX))
        return headers;
    raw.resize(size / sizeof(wchar_t));
    bool first = true;
    for (const std::string& line : split(fromWide(raw), '\n')) {
        const std::string text = trimmed(line);
        if (first) {
            first = false;
            continue;
        }
        const size_t colon = text.find(':');
        if (text.empty() || colon == std::string::npos)
            continue;
        headers.push_back({ trimmed(std::string_view(text).substr(0, colon)),
                            trimmed(std::string_view(text).substr(colon + 1)) });
    }
    return headers;
}

std::string headerOf(const std::vector<Header>& headers, const std::string& name)
{
    const std::string wanted = toLower(name);
    for (const Header& h : headers)
        if (toLower(h.name) == wanted)
            return h.value;
    return {};
}

int64_t toInt64(const std::string& text, int64_t fallback)
{
    if (text.empty())
        return fallback;
    char* end = nullptr;
    const long long value = std::strtoll(text.c_str(), &end, 10);
    return end && *end == '\0' && value >= 0 ? value : fallback;
}

// Breaks a request off once `abort` is set: closing its handle from
// another thread is the one way to end a WinHTTP call that waits on the
// network, which then fails at once. Looks every few milliseconds, on a
// thread of its own, until it is destroyed; the request's handle is then
// let go of if it was closed here.
class AbortWatch
{
public:
    AbortWatch(const std::atomic<bool>* abort, Handle* request)
        : m_request(request)
    {
        HINTERNET handle = request->h;
        m_thread = std::thread([this, abort, handle] {
            std::unique_lock<std::mutex> lock(m_mutex);
            while (!m_done) {
                if (abort->load()) {
                    m_fired = true;
                    WinHttpCloseHandle(handle);
                    return;
                }
                m_wake.wait_for(lock, std::chrono::milliseconds(20));
            }
        });
    }

    ~AbortWatch()
    {
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_done = true;
        }
        m_wake.notify_all();
        m_thread.join();
        // Closed already: the handle's owner must not close it again.
        if (m_fired)
            m_request->h = nullptr;
    }

    // Whether the request was broken off. Read on the calling thread.
    bool fired() const
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_fired;
    }

    AbortWatch(const AbortWatch&) = delete;
    AbortWatch& operator=(const AbortWatch&) = delete;

private:
    Handle* m_request;
    std::thread m_thread;
    mutable std::mutex m_mutex;
    std::condition_variable m_wake;
    bool m_done = false;
    bool m_fired = false;
};

// A request sent and its response's head received: what get() and
// download() share. The watch goes before the handles it watches.
struct Exchange {
    Handle connection;
    Handle request;
    std::unique_ptr<AbortWatch> watch;
    int status = 0;
    std::vector<Header> headers;
    std::string error;

    bool aborted() const { return watch && watch->fired(); }
};

// Sends a request -- a GET, or a POST of `body` -- and receives its
// answer's head.
bool open(const std::string& url, const Options& options, const std::vector<Header>& extra,
          Exchange* x, const std::string* body = nullptr)
{
    Target target;
    if (!crack(url, &target, &x->error))
        return false;
    if (!session()) {
        x->error = describe(GetLastError());
        return false;
    }
    x->connection.h = WinHttpConnect(session(), target.host.c_str(), target.port, 0);
    if (!x->connection) {
        x->error = describe(GetLastError());
        return false;
    }
    x->request.h = WinHttpOpenRequest(x->connection.h, body ? L"POST" : L"GET",
                                      target.path.c_str(), nullptr,
                                      WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                      target.https ? WINHTTP_FLAG_SECURE : 0);
    if (!x->request) {
        x->error = describe(GetLastError());
        return false;
    }
    const int t = std::max(1000, options.timeoutMs);
    WinHttpSetTimeouts(x->request.h, t, t, t, t);
    if (options.abort)
        x->watch = std::make_unique<AbortWatch>(options.abort, &x->request);

    std::wstring lines;
    for (const auto* list : { &options.headers, &extra })
        for (const Header& h : *list)
            lines += toWide(h.name + ": " + h.value + "\r\n");
    if (!lines.empty())
        WinHttpAddRequestHeaders(x->request.h, lines.c_str(), static_cast<DWORD>(-1),
                                 WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE);

    void* data = body ? const_cast<char*>(body->data()) : WINHTTP_NO_REQUEST_DATA;
    const DWORD length = body ? static_cast<DWORD>(body->size()) : 0;
    if (!WinHttpSendRequest(x->request.h, WINHTTP_NO_ADDITIONAL_HEADERS, 0, data, length, length, 0)
        || !WinHttpReceiveResponse(x->request.h, nullptr)) {
        x->error = x->aborted() ? std::string("cancelled") : describe(GetLastError());
        return false;
    }
    DWORD status = 0;
    DWORD size = sizeof(status);
    WinHttpQueryHeaders(x->request.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX);
    x->status = static_cast<int>(status);
    x->headers = readHeaders(x->request.h);
    return true;
}

// The piece a read takes at most.
constexpr DWORD kReadChunk = 1u << 20;

// "bytes 100-999/1000" -> 1000; -1 where it does not say.
int64_t totalFromContentRange(const std::string& value)
{
    const size_t slash = value.rfind('/');
    if (slash == std::string::npos)
        return -1;
    return toInt64(trimmed(std::string_view(value).substr(slash + 1)), -1);
}

// "bytes 100-999/1000" -> 100; -1 where it does not say.
int64_t startFromContentRange(const std::string& value)
{
    const std::string text = trimmed(value);
    const size_t space = text.find(' ');
    const size_t dash = text.find('-');
    if (space == std::string::npos || dash == std::string::npos || dash < space)
        return -1;
    return toInt64(trimmed(std::string_view(text).substr(space + 1, dash - space - 1)), -1);
}

// The next piece of the body, as much as has arrived up to kReadChunk;
// none at its end. Waiting for what has arrived rather than for a whole
// chunk keeps the progress and `cancelled` coming on a slow link: a read
// of a full megabyte would wait for all of it.
bool readSome(HINTERNET request, char* buffer, DWORD* read)
{
    *read = 0;
    DWORD available = 0;
    if (!WinHttpQueryDataAvailable(request, &available))
        return false;
    if (available == 0)
        return true;
    return WinHttpReadData(request, buffer, std::min(available, kReadChunk), read) != FALSE;
}

// Whether the call was asked to end: `cancelled` between reads, or the
// abort flag.
bool stopAsked(const Options& options)
{
    return (options.abort && options.abort->load()) || (options.cancelled && options.cancelled());
}

} // namespace

std::string userAgent()
{
    return std::string("Nibbler/") + APP_VERSION;
}

std::string Response::header(const std::string& name) const
{
    return headerOf(headers, name);
}

Response get(const std::string& url, const Options& options)
{
    Response r;
    Exchange x;
    if (!open(url, options, {}, &x)) {
        r.cancelled = x.aborted();
        r.error = x.error;
        return r;
    }
    r.status = x.status;
    r.headers = std::move(x.headers);

    std::unique_ptr<char[]> buffer(new char[kReadChunk]);
    while (true) {
        if (stopAsked(options)) {
            r.cancelled = true;
            r.error = "cancelled";
            r.status = 0;
            return r;
        }
        DWORD read = 0;
        if (!readSome(x.request.h, buffer.get(), &read)) {
            r.cancelled = x.aborted();
            r.error = r.cancelled ? std::string("cancelled") : describe(GetLastError());
            r.status = 0;
            return r;
        }
        if (read == 0)
            break;
        if (r.body.size() + read > options.maxBodyBytes) {
            r.error = "the answer is larger than expected";
            r.status = 0;
            return r;
        }
        r.body.append(buffer.get(), read);
    }
    return r;
}

Response postStream(const std::string& url, const std::string& body,
                    const StreamOptions& options)
{
    Response r;
    Exchange x;
    if (!open(url, options, { { "Content-Type", "application/json" } }, &x, &body)) {
        r.cancelled = x.aborted();
        r.error = x.error;
        return r;
    }
    r.status = x.status;
    r.headers = std::move(x.headers);

    std::unique_ptr<char[]> buffer(new char[kReadChunk]);
    while (true) {
        if (stopAsked(options)) {
            r.cancelled = true;
            r.error = "cancelled";
            return r;
        }
        DWORD read = 0;
        if (!readSome(x.request.h, buffer.get(), &read)) {
            r.cancelled = x.aborted();
            r.error = r.cancelled ? std::string("cancelled") : describe(GetLastError());
            return r;
        }
        if (read == 0)
            break;
        if (r.ok()) {
            if (options.onData)
                options.onData(buffer.get(), read);
        } else if (r.body.size() + read <= options.maxBodyBytes) {
            r.body.append(buffer.get(), read);
        }
    }
    return r;
}

DownloadResult download(const std::string& url, const std::string& path,
                        const DownloadOptions& options)
{
    DownloadResult result;
    result.size = std::max<int64_t>(0, options.offset);

    std::vector<Header> extra;
    if (options.offset > 0)
        extra.push_back({ "Range", format("bytes=%lld-", static_cast<long long>(options.offset)) });

    Exchange x;
    if (!open(url, options, extra, &x)) {
        result.cancelled = x.aborted();
        result.error = x.error;
        return result;
    }
    // Broken off as the answer arrived: its head may be gone with it.
    if (x.aborted() || stopAsked(options)) {
        result.cancelled = true;
        result.error = "cancelled";
        return result;
    }
    result.status = x.status;
    if (x.status < 200 || x.status >= 300) {
        result.error = x.status == 416 ? "the server has no more of the file to send"
                                       : format("the server answered %d", x.status);
        return result;
    }
    // A part from elsewhere in the file would be written in the wrong
    // place.
    if (x.status == 206
        && startFromContentRange(headerOf(x.headers, "Content-Range")) != options.offset) {
        result.error = "the server sent another part of the file than the one asked for";
        return result;
    }

    // Opened only now: a request that failed leaves the file as it was.
    HANDLE file = CreateFileW(toWide(path).c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                              OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        result.error = "the file could not be written: " + describe(GetLastError());
        return result;
    }

    const bool partial = x.status == 206;
    int64_t done = partial ? options.offset : 0;
    if (partial) {
        result.total = totalFromContentRange(headerOf(x.headers, "Content-Range"));
    } else {
        const int64_t length = toInt64(headerOf(x.headers, "Content-Length"), -1);
        result.total = length;
        if (options.offset > 0 && options.onRestart)
            options.onRestart();
    }
    // Anything past where this write starts goes: a stale tail would
    // otherwise survive a shorter body.
    LARGE_INTEGER at;
    at.QuadPart = done;
    SetFilePointerEx(file, at, nullptr, FILE_BEGIN);
    SetEndOfFile(file);
    result.size = done;

    std::unique_ptr<char[]> buffer(new char[kReadChunk]);
    bool failed = false;
    while (true) {
        if (stopAsked(options)) {
            result.cancelled = true;
            result.error = "cancelled";
            failed = true;
            break;
        }
        DWORD read = 0;
        if (!readSome(x.request.h, buffer.get(), &read)) {
            result.cancelled = x.aborted();
            result.error = result.cancelled ? std::string("cancelled") : describe(GetLastError());
            failed = true;
            break;
        }
        if (read == 0)
            break;
        DWORD written = 0;
        if (!WriteFile(file, buffer.get(), read, &written, nullptr) || written != read) {
            result.error = "the file could not be written: " + describe(GetLastError());
            failed = true;
            break;
        }
        done += read;
        result.size = done;
        if (options.onData)
            options.onData(buffer.get(), read);
        if (options.onProgress)
            options.onProgress(done, result.total);
    }
    CloseHandle(file);

    if (failed)
        return result;
    if (result.total >= 0 && done != result.total) {
        result.error = "the download ended early";
        return result;
    }
    result.ok = true;
    return result;
}

} // namespace nibbler::Http
