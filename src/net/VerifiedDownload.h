#pragma once

// A file downloaded and checked against the size and the SHA-256 its
// release gives, hashed as it arrives: the server's package and the
// application's own installer both come this way.

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>

namespace nibbler {

namespace VerifiedDownload {

struct Progress {
    // The bytes so far, of the file's size: the release's where the server
    // did not say.
    int64_t done = 0;
    int64_t total = 0;
    // Smoothed over the last few seconds.
    double bytesPerSecond = 0;
    // Once, after the last byte: the checks are under way.
    bool checking = false;
};

struct Result {
    bool ok = false;
    bool cancelled = false;
    // Why it failed, in words for the user; empty when it did not.
    std::string error;
};

// Downloads `url` into `path` (UTF-8), replacing what is there, and checks
// it: `size` bytes where that is above 0, the SHA-256 `sha256` (hex) where
// it is not empty. `what` names the file in the error where the download
// fails ("The server package"). `progress` and `cancelled` may be empty;
// `abort`, where given, breaks the download off at once once it is set.
// A file that fails a check stays where it is, for the caller to remove
// with its folder.
Result run(const std::string& url, const std::string& path, int64_t size, const std::string& sha256,
           const std::string& what, const std::function<void(const Progress&)>& progress,
           const std::function<bool()>& cancelled, const std::atomic<bool>* abort = nullptr);

} // namespace VerifiedDownload
} // namespace nibbler
