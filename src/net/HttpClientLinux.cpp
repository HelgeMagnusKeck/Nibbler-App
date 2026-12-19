// Http on Linux, through libcurl: the system's TLS and certificate store
// as curl is built with them, and the proxy the environment names
// (https_proxy and its kin). The same calls and the same answers as the
// WinHTTP version in HttpClient.cpp.

#include "HttpClient.h"

#include "core/utils/StringUtils.h"

#include <curl/curl.h>

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>

#include <fcntl.h>
#include <unistd.h>

namespace nibbler::Http {

namespace {

// How long a wait for the network lasts at most before `abort` and
// `cancelled` are looked at again.
constexpr int kPollMs = 20;

void initialiseOnce()
{
    static std::once_flag once;
    std::call_once(once, [] { curl_global_init(CURL_GLOBAL_DEFAULT); });
}

std::string describe(CURLcode code)
{
    switch (code) {
    case CURLE_OPERATION_TIMEDOUT: return "the server did not answer in time";
    case CURLE_COULDNT_RESOLVE_HOST:
    case CURLE_COULDNT_RESOLVE_PROXY: return "the server's name could not be found (no internet?)";
    case CURLE_COULDNT_CONNECT: return "could not connect to the server";
    case CURLE_SEND_ERROR:
    case CURLE_RECV_ERROR:
    case CURLE_GOT_NOTHING:
    case CURLE_PARTIAL_FILE:
    case CURLE_HTTP2:
    case CURLE_HTTP2_STREAM: return "the connection was broken off";
    case CURLE_SSL_CONNECT_ERROR:
    case CURLE_PEER_FAILED_VERIFICATION:
    case CURLE_SSL_CERTPROBLEM:
    case CURLE_SSL_CIPHER:
    case CURLE_SSL_CACERT_BADFILE: return "the secure connection failed";
    case CURLE_URL_MALFORMAT: return "the address is not valid";
    case CURLE_UNSUPPORTED_PROTOCOL: return "the address is not http or https";
    case CURLE_TOO_MANY_REDIRECTS: return "a redirect could not be followed";
    case CURLE_WEIRD_SERVER_REPLY: return "the server's answer was not valid";
    case CURLE_ABORTED_BY_CALLBACK: return "cancelled";
    default: return format("network error %d (%s)", static_cast<int>(code), curl_easy_strerror(code));
    }
}

std::string describeErrno(int error)
{
    switch (error) {
    case ENOSPC:
    case EDQUOT: return "the disk is full";
    case EACCES:
    case EPERM: return "access was denied";
    case ENOENT: return "its folder does not exist";
    default: return format("system error %d (%s)", error, std::strerror(error));
    }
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

// Whether the call was asked to end: `cancelled`, or the abort flag.
bool stopAsked(const Options& options)
{
    return (options.abort && options.abort->load()) || (options.cancelled && options.cancelled());
}

// The address checked before curl sees it: curl would take a bare word as
// a host name, and speaks more than HTTP.
bool checkAddress(const std::string& url, std::string* error)
{
    const size_t scheme = url.find("://");
    if (url.empty() || scheme == std::string::npos || scheme == 0
        || url.find_first_of(" \t\r\n") != std::string::npos) {
        *error = "the address is not valid";
        return false;
    }
    const std::string name = toLower(url.substr(0, scheme));
    if (name != "http" && name != "https") {
        *error = "the address is not http or https";
        return false;
    }
    if (scheme + 3 >= url.size() || url[scheme + 3] == '/') {
        *error = "the address is not valid";
        return false;
    }
    return true;
}

// One request: an easy handle in a multi handle of its own, so that every
// wait on the network can be cut short.
class Transfer
{
public:
    Transfer()
    {
        initialiseOnce();
        m_easy = curl_easy_init();
        m_multi = curl_multi_init();
    }
    ~Transfer()
    {
        if (m_multi && m_easy && m_added)
            curl_multi_remove_handle(m_multi, m_easy);
        if (m_easy)
            curl_easy_cleanup(m_easy);
        if (m_multi)
            curl_multi_cleanup(m_multi);
        if (m_list)
            curl_slist_free_all(m_list);
    }
    Transfer(const Transfer&) = delete;
    Transfer& operator=(const Transfer&) = delete;

    bool isValid() const { return m_easy && m_multi; }

    // Each piece of the final answer's body; false stops the transfer.
    std::function<bool(const char*, size_t)> onBody;

    void setup(const std::string& url, const Options& options, const std::vector<Header>& extra,
               const std::string* body)
    {
        curl_easy_setopt(m_easy, CURLOPT_URL, url.c_str());
        curl_easy_setopt(m_easy, CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(m_easy, CURLOPT_FOLLOWLOCATION, 1L);
        curl_easy_setopt(m_easy, CURLOPT_MAXREDIRS, 10L);
        curl_easy_setopt(m_easy, CURLOPT_PROTOCOLS_STR, "http,https");
        curl_easy_setopt(m_easy, CURLOPT_REDIR_PROTOCOLS_STR, "http,https");
        const std::string agent = userAgent();
        curl_easy_setopt(m_easy, CURLOPT_USERAGENT, agent.c_str());
        // For the connection, and for each wait for data: an answer that
        // stops coming for that long has timed out.
        const long t = std::max(1000, options.timeoutMs);
        curl_easy_setopt(m_easy, CURLOPT_CONNECTTIMEOUT_MS, t);
        curl_easy_setopt(m_easy, CURLOPT_LOW_SPEED_LIMIT, 1L);
        curl_easy_setopt(m_easy, CURLOPT_LOW_SPEED_TIME, std::max(1L, t / 1000));
        curl_easy_setopt(m_easy, CURLOPT_HEADERFUNCTION, &Transfer::headerCallback);
        curl_easy_setopt(m_easy, CURLOPT_HEADERDATA, this);
        curl_easy_setopt(m_easy, CURLOPT_WRITEFUNCTION, &Transfer::writeCallback);
        curl_easy_setopt(m_easy, CURLOPT_WRITEDATA, this);

        for (const auto* list : { &options.headers, &extra })
            for (const Header& h : *list)
                m_list = curl_slist_append(m_list, (h.name + ": " + h.value).c_str());
        if (body) {
            // No "Expect: 100-continue" pause before the body.
            m_list = curl_slist_append(m_list, "Expect:");
            curl_easy_setopt(m_easy, CURLOPT_POST, 1L);
            curl_easy_setopt(m_easy, CURLOPT_POSTFIELDS, body->data());
            curl_easy_setopt(m_easy, CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(body->size()));
        }
        if (m_list)
            curl_easy_setopt(m_easy, CURLOPT_HTTPHEADER, m_list);
    }

    // Runs the request to its end. `cancelled` says whether `options` asked
    // it to end.
    CURLcode perform(const Options& options, bool* cancelled)
    {
        *cancelled = false;
        if (curl_multi_add_handle(m_multi, m_easy) != CURLM_OK)
            return CURLE_FAILED_INIT;
        m_added = true;
        int running = 1;
        while (running) {
            if (stopAsked(options)) {
                *cancelled = true;
                return CURLE_ABORTED_BY_CALLBACK;
            }
            if (curl_multi_perform(m_multi, &running) != CURLM_OK)
                return CURLE_FAILED_INIT;
            if (running)
                curl_multi_poll(m_multi, nullptr, 0, kPollMs, nullptr);
        }
        CURLcode result = CURLE_OK;
        int left = 0;
        while (CURLMsg* message = curl_multi_info_read(m_multi, &left))
            if (message->msg == CURLMSG_DONE && message->easy_handle == m_easy)
                result = message->data.result;
        if (result == CURLE_OK && stopAsked(options)) {
            *cancelled = true;
            return CURLE_ABORTED_BY_CALLBACK;
        }
        return result;
    }

    int status() const
    {
        long code = 0;
        curl_easy_getinfo(m_easy, CURLINFO_RESPONSE_CODE, &code);
        return static_cast<int>(code);
    }

    const std::vector<Header>& headers() const { return m_headers; }
    std::vector<Header> takeHeaders() { return std::move(m_headers); }

private:
    static size_t headerCallback(char* data, size_t size, size_t count, void* user)
    {
        auto* self = static_cast<Transfer*>(user);
        const size_t length = size * count;
        const std::string line = trimmed(std::string_view(data, length));
        // A status line begins the headers of a new answer: a redirect's
        // are followed by the next one's.
        if (startsWith(line, "HTTP/")) {
            self->m_headers.clear();
        } else if (const size_t colon = line.find(':'); !line.empty() && colon != std::string::npos) {
            self->m_headers.push_back({ trimmed(std::string_view(line).substr(0, colon)),
                                        trimmed(std::string_view(line).substr(colon + 1)) });
        }
        return length;
    }

    static size_t writeCallback(char* data, size_t size, size_t count, void* user)
    {
        auto* self = static_cast<Transfer*>(user);
        const size_t length = size * count;
        if (self->onBody && !self->onBody(data, length))
            return 0;
        return length;
    }

    CURL* m_easy = nullptr;
    CURLM* m_multi = nullptr;
    curl_slist* m_list = nullptr;
    bool m_added = false;
    std::vector<Header> m_headers;
};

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
    if (!checkAddress(url, &r.error))
        return r;
    Transfer transfer;
    if (!transfer.isValid()) {
        r.error = "the network library could not be started";
        return r;
    }
    bool tooLarge = false;
    transfer.onBody = [&](const char* data, size_t size) {
        if (r.body.size() + size > options.maxBodyBytes) {
            tooLarge = true;
            return false;
        }
        r.body.append(data, size);
        return true;
    };
    transfer.setup(url, options, {}, nullptr);
    bool cancelled = false;
    const CURLcode code = transfer.perform(options, &cancelled);
    if (cancelled) {
        r.cancelled = true;
        r.error = "cancelled";
        r.body.clear();
        return r;
    }
    if (tooLarge) {
        r.error = "the answer is larger than expected";
        r.body.clear();
        return r;
    }
    if (code != CURLE_OK) {
        r.error = describe(code);
        r.body.clear();
        return r;
    }
    r.status = transfer.status();
    r.headers = transfer.takeHeaders();
    return r;
}

Response postStream(const std::string& url, const std::string& body, const StreamOptions& options)
{
    Response r;
    if (!checkAddress(url, &r.error))
        return r;
    Transfer transfer;
    if (!transfer.isValid()) {
        r.error = "the network library could not be started";
        return r;
    }
    transfer.onBody = [&](const char* data, size_t size) {
        // The status is known once the body comes.
        const int status = transfer.status();
        if (status >= 200 && status < 300) {
            if (options.onData)
                options.onData(data, size);
        } else if (r.body.size() + size <= options.maxBodyBytes) {
            r.body.append(data, size);
        }
        return true;
    };
    transfer.setup(url, options, { { "Content-Type", "application/json" } }, &body);
    bool cancelled = false;
    const CURLcode code = transfer.perform(options, &cancelled);
    r.status = transfer.status();
    r.headers = transfer.takeHeaders();
    if (cancelled) {
        r.cancelled = true;
        r.error = "cancelled";
        return r;
    }
    if (code != CURLE_OK)
        r.error = describe(code);
    return r;
}

DownloadResult download(const std::string& url, const std::string& path, const DownloadOptions& options)
{
    DownloadResult result;
    result.size = std::max<int64_t>(0, options.offset);
    if (!checkAddress(url, &result.error))
        return result;
    Transfer transfer;
    if (!transfer.isValid()) {
        result.error = "the network library could not be started";
        return result;
    }

    std::vector<Header> extra;
    if (options.offset > 0)
        extra.push_back({ "Range", format("bytes=%lld-", static_cast<long long>(options.offset)) });

    int file = -1;
    bool begun = false;
    // Set where this side ended the transfer: an answer refused, or a
    // write that failed.
    std::string refusal;
    int64_t done = 0;

    // The answer's head is in: refuses what cannot be written where it
    // belongs, else opens the file -- only now, so a request that failed
    // leaves it as it was -- and cuts it where this write starts.
    const auto begin = [&]() {
        begun = true;
        const int status = transfer.status();
        result.status = status;
        if (status < 200 || status >= 300) {
            refusal = status == 416 ? "the server has no more of the file to send"
                                    : format("the server answered %d", status);
            return false;
        }
        const std::vector<Header>& headers = transfer.headers();
        if (status == 206 && startFromContentRange(headerOf(headers, "Content-Range")) != options.offset) {
            refusal = "the server sent another part of the file than the one asked for";
            return false;
        }
        file = ::open(path.c_str(), O_WRONLY | O_CREAT | O_CLOEXEC, 0644);
        if (file < 0) {
            refusal = "the file could not be written: " + describeErrno(errno);
            return false;
        }
        const bool partial = status == 206;
        done = partial ? options.offset : 0;
        if (partial) {
            result.total = totalFromContentRange(headerOf(headers, "Content-Range"));
        } else {
            result.total = toInt64(headerOf(headers, "Content-Length"), -1);
            if (options.offset > 0 && options.onRestart)
                options.onRestart();
        }
        // Anything past where this write starts goes: a stale tail would
        // otherwise survive a shorter body.
        if (::ftruncate(file, done) != 0 || ::lseek(file, done, SEEK_SET) != done) {
            refusal = "the file could not be written: " + describeErrno(errno);
            return false;
        }
        result.size = done;
        return true;
    };

    transfer.onBody = [&](const char* data, size_t size) {
        if (!begun && !begin())
            return false;
        if (file < 0)
            return false;
        for (size_t written = 0; written < size;) {
            const ssize_t n = ::write(file, data + written, size - written);
            if (n < 0 && errno == EINTR)
                continue;
            if (n <= 0) {
                refusal = "the file could not be written: " + describeErrno(n < 0 ? errno : ENOSPC);
                return false;
            }
            written += static_cast<size_t>(n);
        }
        done += static_cast<int64_t>(size);
        result.size = done;
        if (options.onData)
            options.onData(data, size);
        if (options.onProgress)
            options.onProgress(done, result.total);
        return true;
    };

    transfer.setup(url, options, extra, nullptr);
    bool cancelled = false;
    const CURLcode code = transfer.perform(options, &cancelled);
    // An empty body never reached the writer: its head is judged now.
    if (code == CURLE_OK && !cancelled && !begun)
        begin();
    if (file >= 0)
        ::close(file);

    if (cancelled) {
        result.cancelled = true;
        result.error = "cancelled";
        return result;
    }
    if (!refusal.empty()) {
        result.error = refusal;
        return result;
    }
    if (code != CURLE_OK) {
        if (result.status == 0)
            result.status = transfer.status();
        result.error = describe(code);
        return result;
    }
    if (result.total >= 0 && done != result.total) {
        result.error = "the download ended early";
        return result;
    }
    result.ok = true;
    return result;
}

} // namespace nibbler::Http
