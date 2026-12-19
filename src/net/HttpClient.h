#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace nibbler {

// HTTP and HTTPS through the system's own client (WinHTTP): its TLS, its
// certificate store and the proxy the user has set, so nothing about
// either has to be carried here. On Linux the same through libcurl
// (HttpClientLinux.cpp), with the proxy the environment names.
//
// Every call blocks until it is answered, fails or is cancelled: they are
// for worker threads, never the main one. Redirects are followed, as the
// download hosts send them (a release asset and a model file both answer
// with one to where the bytes are).
namespace Http {

struct Header {
    std::string name;
    std::string value;
};

struct Options {
    // For resolving, connecting, sending and each wait for data.
    int timeoutMs = 15000;
    std::vector<Header> headers;
    // Asked between reads, on the calling thread; true ends the call early,
    // as cancelled.
    std::function<bool()> cancelled;
    // A flag another thread may set at any moment, to end the call even
    // while it waits on the network -- for a connection, for the answer, for
    // data -- which `cancelled` cannot reach: while it is given, a watcher
    // looks at it every few milliseconds and breaks the request off once it
    // is set, and the call ends as cancelled at once. It must outlive the
    // call.
    const std::atomic<bool>* abort = nullptr;
    // The most a get() keeps of a body; more fails the call.
    size_t maxBodyBytes = 64u << 20;
};

struct Response {
    // 0 when there was no response: `error` says why.
    int status = 0;
    std::string body;
    // The response's headers, names as sent.
    std::vector<Header> headers;
    std::string error;
    bool cancelled = false;

    bool ok() const { return status >= 200 && status < 300; }
    // The first header of that name, any case; empty when there is none.
    std::string header(const std::string& name) const;
};

// GETs `url` and keeps the body.
Response get(const std::string& url, const Options& options = {});

struct StreamOptions : Options {
    // Each piece of a 2xx answer's body as it arrives -- the events of a
    // stream, as the server writes them. Not kept in the response.
    std::function<void(const char* data, size_t size)> onData;
};

// POSTs `body` (JSON) to `url` and hands a 2xx answer's body to
// `options.onData` piece by piece as it arrives; another status's body is
// kept in the response, for the error it says.
Response postStream(const std::string& url, const std::string& body,
                    const StreamOptions& options);

struct DownloadOptions : Options {
    // Bytes already in the file: asked for from there on with a Range
    // request, and appended. 0 writes the file from its start, replacing
    // what was there.
    int64_t offset = 0;
    // Each piece of the body as it is written, for a hash fed as the bytes
    // arrive.
    std::function<void(const char* data, size_t size)> onData;
    // The server sent the whole body to a range request (it ignores
    // ranges): the file has been emptied and is written from its start, so
    // whatever the caller made of the bytes before the offset -- a hash --
    // has to start over too.
    std::function<void()> onRestart;
    // The bytes in the file so far (offset included) and the file's whole
    // size, -1 while unknown; after every piece written.
    std::function<void(int64_t done, int64_t total)> onProgress;
};

struct DownloadResult {
    bool ok = false;
    bool cancelled = false;
    // The last response's status; 0 when there was none.
    int status = 0;
    std::string error;
    // The file's size when the call ended.
    int64_t size = 0;
    // The whole size, from the response, -1 where it did not say.
    int64_t total = -1;
};

// Downloads `url` into `path` (UTF-8), resuming at `options.offset`.
// Succeeds only with a 2xx status and the whole body received; a
// connection that ends early leaves what came in the file, for the next
// call to resume from. A 206 that does not start at the offset is
// refused before anything is written.
DownloadResult download(const std::string& url, const std::string& path,
                        const DownloadOptions& options = {});

// The User-Agent every request carries: Nibbler and its version.
std::string userAgent();

} // namespace Http
} // namespace nibbler
