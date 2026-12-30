#pragma once

// A small HTTP/1.1 server on 127.0.0.1, for tests of what talks HTTP: the
// downloads and the server's status routes, without the internet and
// without the real server.
//
// Each test hands it a handler that answers a request; the server listens
// on a port of the system's choosing, answers every connection on a
// thread of its own, one request per connection (Connection: close), and
// stops with the object. What a handler's Reply can ask for:
//
//   * ranges: a "Range: bytes=N-" request gets 206 and the tail of the
//     body, with Content-Range (unless honourRange is false, when it gets
//     200 and the whole body, as a server that ignores ranges does);
//   * a connection that breaks off: dropAfter sends that many body bytes
//     of what Content-Length promises, then closes;
//   * a slow body: chunkSize and delayMs between the pieces;
//   * a redirect: status 302 with redirectTo as Location.
//
//     LoopbackHttpServer server([](const LoopbackHttpServer::Request& r) {
//         LoopbackHttpServer::Reply reply;
//         reply.body = "hello";
//         return reply;
//     });
//     auto response = Http::get(server.url("/x"));

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdlib>
#include <chrono>
#include <cstdio>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#ifdef _WIN32
#pragma comment(lib, "ws2_32.lib")
#endif

namespace nibbler::test {

class LoopbackHttpServer
{
#ifndef _WIN32
    // A socket is a file descriptor here.
    using SOCKET = int;
    static constexpr int INVALID_SOCKET = -1;
    static void closesocket(int s) { ::close(s); }
#endif

public:
    struct Request {
        std::string method;
        std::string path;   // with the query
        // Names lower-cased.
        std::map<std::string, std::string> headers;
        // What came after the head, as long as its Content-Length says.
        std::string body;
        std::string header(const std::string& lowerName) const
        {
            const auto it = headers.find(lowerName);
            return it != headers.end() ? it->second : std::string();
        }
    };

    struct Reply {
        int status = 200;
        std::string contentType = "application/octet-stream";
        std::string body;
        std::vector<std::pair<std::string, std::string>> headers;
        bool honourRange = true;
        // Body bytes to send before closing the connection; -1 sends all.
        long long dropAfter = -1;
        size_t chunkSize = 64 * 1024;
        int delayMs = 0;
        std::string redirectTo;
    };

    using Handler = std::function<Reply(const Request&)>;

    // `port` 0: one of the system's choosing.
    explicit LoopbackHttpServer(Handler handler, int port = 0) : m_handler(std::move(handler))
    {
#ifdef _WIN32
        WSADATA data;
        WSAStartup(MAKEWORD(2, 2), &data);
        m_listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
#else
        m_listener = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, IPPROTO_TCP);
        // A server started again takes the port at once, with connections of the
        // one before still winding down.
        const int on = 1;
        setsockopt(m_listener, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
#endif
        sockaddr_in address = {};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        address.sin_port = htons(static_cast<unsigned short>(port));
        if (m_listener == INVALID_SOCKET
            || bind(m_listener, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0
            || listen(m_listener, SOMAXCONN) != 0)
            return;
#ifdef _WIN32
        int length = sizeof(address);
#else
        socklen_t length = sizeof(address);
#endif
        getsockname(m_listener, reinterpret_cast<sockaddr*>(&address), &length);
        m_port = ntohs(address.sin_port);
        m_acceptor = std::thread([this] { acceptLoop(); });
    }

    ~LoopbackHttpServer()
    {
        m_stopping = true;
#ifndef _WIN32
        // Wakes the accept() that waits on it, which closing alone does not.
        if (m_listener != INVALID_SOCKET)
            shutdown(m_listener, SHUT_RDWR);
#endif
        if (m_listener != INVALID_SOCKET)
            closesocket(m_listener);
        if (m_acceptor.joinable())
            m_acceptor.join();
        std::vector<std::thread> workers;
        {
            std::lock_guard lock(m_mutex);
            workers.swap(m_workers);
        }
        for (std::thread& t : workers)
            t.join();
#ifdef _WIN32
        WSACleanup();
#endif
    }

    LoopbackHttpServer(const LoopbackHttpServer&) = delete;
    LoopbackHttpServer& operator=(const LoopbackHttpServer&) = delete;

    bool isListening() const { return m_port != 0; }
    int port() const { return m_port; }
    std::string url(const std::string& path) const
    {
        return "http://127.0.0.1:" + std::to_string(m_port) + path;
    }

    // Every request so far, in the order they were read.
    std::vector<Request> requests() const
    {
        std::lock_guard lock(m_mutex);
        return m_requests;
    }
    int requestCount() const
    {
        std::lock_guard lock(m_mutex);
        return static_cast<int>(m_requests.size());
    }

private:
    void acceptLoop()
    {
        while (!m_stopping) {
            SOCKET client = accept(m_listener, nullptr, nullptr);
            if (client == INVALID_SOCKET)
                break;
            std::lock_guard lock(m_mutex);
            m_workers.emplace_back([this, client] { serve(client); });
        }
    }

    static bool sendAll(SOCKET s, const char* data, size_t size)
    {
        while (size > 0) {
#ifdef _WIN32
            const int sent = send(s, data, static_cast<int>(std::min<size_t>(size, 1 << 20)), 0);
#else
            // A peer that has gone is an error here, not a SIGPIPE.
            const ssize_t sent = send(s, data, std::min<size_t>(size, 1 << 20), MSG_NOSIGNAL);
#endif
            if (sent <= 0)
                return false;
            data += sent;
            size -= static_cast<size_t>(sent);
        }
        return true;
    }

    void serve(SOCKET client)
    {
        std::string head;
        char buffer[4096];
        while (head.find("\r\n\r\n") == std::string::npos && head.size() < 65536) {
            const auto got = recv(client, buffer, sizeof(buffer), 0);
            if (got <= 0)
                break;
            head.append(buffer, static_cast<size_t>(got));
        }
        Request request;
        {
            const size_t end = head.find("\r\n");
            const std::string line = head.substr(0, end);
            const size_t a = line.find(' ');
            const size_t b = line.find(' ', a + 1);
            if (a != std::string::npos && b != std::string::npos) {
                request.method = line.substr(0, a);
                request.path = line.substr(a + 1, b - a - 1);
            }
            size_t at = end == std::string::npos ? head.size() : end + 2;
            while (at < head.size()) {
                const size_t next = head.find("\r\n", at);
                if (next == std::string::npos || next == at)
                    break;
                const std::string h = head.substr(at, next - at);
                const size_t colon = h.find(':');
                if (colon != std::string::npos) {
                    std::string name = h.substr(0, colon);
                    std::transform(name.begin(), name.end(), name.begin(),
                                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                    size_t v = colon + 1;
                    while (v < h.size() && h[v] == ' ')
                        ++v;
                    request.headers[name] = h.substr(v);
                }
                at = next + 2;
            }
            // The body: what came with the head, and the rest up to its
            // length.
            const size_t headEnd = head.find("\r\n\r\n");
            const long long length = std::atoll(request.header("content-length").c_str());
            if (headEnd != std::string::npos && length > 0) {
                request.body = head.substr(headEnd + 4);
                while (static_cast<long long>(request.body.size()) < length) {
                    const auto got = recv(client, buffer, sizeof(buffer), 0);
                    if (got <= 0)
                        break;
                    request.body.append(buffer, static_cast<size_t>(got));
                }
                if (static_cast<long long>(request.body.size()) > length)
                    request.body.resize(static_cast<size_t>(length));
            }
        }
        {
            std::lock_guard lock(m_mutex);
            m_requests.push_back(request);
        }

        const Reply reply = m_handler(request);
        int status = reply.status;
        std::string body = reply.body;
        std::string extra;
        long long offset = 0;
        const std::string range = request.header("range");
        if (status == 200 && reply.honourRange && range.rfind("bytes=", 0) == 0) {
            offset = std::atoll(range.c_str() + 6);
            if (offset >= static_cast<long long>(body.size())) {
                status = 416;
                extra += "Content-Range: bytes */" + std::to_string(body.size()) + "\r\n";
                body.clear();
            } else if (offset > 0) {
                status = 206;
                extra += "Content-Range: bytes " + std::to_string(offset) + "-"
                       + std::to_string(body.size() - 1) + "/" + std::to_string(body.size())
                       + "\r\n";
                body = body.substr(static_cast<size_t>(offset));
            }
        }
        if (!reply.redirectTo.empty())
            extra += "Location: " + reply.redirectTo + "\r\n";
        for (const auto& [name, value] : reply.headers)
            extra += name + ": " + value + "\r\n";

        const char* reason = status == 200 ? "OK" : status == 206 ? "Partial Content"
                           : status == 302 ? "Found" : status == 404 ? "Not Found"
                           : status == 416 ? "Range Not Satisfiable" : "Status";
        std::string out = "HTTP/1.1 " + std::to_string(status) + " " + reason + "\r\n";
        out += "Content-Type: " + reply.contentType + "\r\n";
        out += "Content-Length: " + std::to_string(body.size()) + "\r\n";
        out += "Connection: close\r\n" + extra + "\r\n";
        bool alive = sendAll(client, out.data(), out.size());

        if (alive && request.method != "HEAD") {
            const size_t limit = reply.dropAfter >= 0
                ? std::min(body.size(), static_cast<size_t>(reply.dropAfter))
                : body.size();
            const size_t chunk = std::max<size_t>(1, reply.chunkSize);
            for (size_t at = 0; at < limit && alive && !m_stopping; at += chunk) {
                alive = sendAll(client, body.data() + at, std::min(chunk, limit - at));
                if (reply.delayMs > 0)
                    std::this_thread::sleep_for(std::chrono::milliseconds(reply.delayMs));
            }
        }
#ifdef _WIN32
        shutdown(client, SD_BOTH);
#else
        shutdown(client, SHUT_RDWR);
#endif
        closesocket(client);
    }

    Handler m_handler;
    SOCKET m_listener = INVALID_SOCKET;
    int m_port = 0;
    std::atomic<bool> m_stopping { false };
    std::thread m_acceptor;
    mutable std::mutex m_mutex;
    std::vector<std::thread> m_workers;
    std::vector<Request> m_requests;
};

// A port of the system's choosing that nothing listens on now.
inline int freePort()
{
    LoopbackHttpServer probe([](const LoopbackHttpServer::Request&) { return LoopbackHttpServer::Reply(); });
    return probe.port();
}

} // namespace nibbler::test
