// A download checked against its release's size and SHA-256 (see the
// header).

#include "VerifiedDownload.h"

#include "core/utils/Sha256.h"
#include "core/utils/StringUtils.h"
#include "net/HttpClient.h"

#include <chrono>

namespace nibbler::VerifiedDownload {

namespace {

// The download's speed, smoothed: the bytes of each half second, weighed
// against the speed so far, so the time left that a window works out from
// it does not jump about.
class RateMeter
{
public:
    double update(int64_t bytes)
    {
        const auto now = std::chrono::steady_clock::now();
        if (!m_started) {
            m_started = true;
            m_start = m_windowStart = now;
            m_startBytes = m_windowBytes = bytes;
            return 0;
        }
        const double window = std::chrono::duration<double>(now - m_windowStart).count();
        if (window >= 0.5) {
            const double recent = static_cast<double>(bytes - m_windowBytes) / window;
            m_rate = m_rate > 0 ? 0.7 * m_rate + 0.3 * recent : recent;
            m_windowStart = now;
            m_windowBytes = bytes;
        }
        if (m_rate > 0)
            return m_rate;
        // Before the first half second is over: the average so far.
        const double elapsed = std::chrono::duration<double>(now - m_start).count();
        return elapsed > 0.1 ? static_cast<double>(bytes - m_startBytes) / elapsed : 0;
    }

private:
    bool m_started = false;
    std::chrono::steady_clock::time_point m_start;
    std::chrono::steady_clock::time_point m_windowStart;
    int64_t m_startBytes = 0;
    int64_t m_windowBytes = 0;
    double m_rate = 0;
};

Result failed(std::string error)
{
    Result result;
    result.error = std::move(error);
    return result;
}

} // namespace

Result run(const std::string& url, const std::string& path, int64_t size, const std::string& sha256,
           const std::string& what, const std::function<void(const Progress&)>& progress,
           const std::function<bool()>& cancelled, const std::atomic<bool>* abort)
{
    const auto report = [&progress](const Progress& p) {
        if (progress)
            progress(p);
    };
    const auto isCancelled = [&] { return (cancelled && cancelled()) || (abort && *abort); };

    // Hashed as it arrives, so the check costs no second read.
    Sha256 hash;
    RateMeter rate;
    Http::DownloadOptions options;
    options.cancelled = cancelled;
    options.abort = abort;
    options.onData = [&hash](const char* data, size_t length) { hash.update(data, length); };
    options.onRestart = [&hash] { hash.reset(); };
    options.onProgress = [&](int64_t done, int64_t total) {
        report({ done, total >= 0 ? total : size, rate.update(done), false });
    };
    report({ 0, size, 0, false });
    const Http::DownloadResult download = Http::download(url, path, options);
    if (download.cancelled || (!download.ok && isCancelled())) {
        Result result;
        result.cancelled = true;
        return result;
    }
    if (!download.ok)
        return failed(what + " could not be downloaded: " + download.error + ".");

    report({ download.size, download.size, 0, true });
    if (size > 0 && download.size != size)
        return failed(format("The download has %lld bytes, and the release says %lld. Nothing "
                             "was changed; try again.",
                             static_cast<long long>(download.size), static_cast<long long>(size)));
    if (!sha256.empty()) {
        const std::string actual = hash.finishHex();
        if (actual.empty())
            return failed("The download could not be checked: Windows gave no SHA-256. Nothing "
                          "was changed.");
        if (actual != toLower(sha256))
            return failed("The download is not the file the release names: its SHA-256 differs. "
                          "Nothing was changed; try again.");
    }
    if (isCancelled()) {
        Result result;
        result.cancelled = true;
        return result;
    }
    Result result;
    result.ok = true;
    return result;
}

} // namespace nibbler::VerifiedDownload
