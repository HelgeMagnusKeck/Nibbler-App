// SingleInstanceGuard on Linux: one instance per user through a Unix
// socket in the abstract namespace. The primary listens on it; a later
// launch connects, hangs up, and so asks the primary to come forward.

#include "SingleInstanceGuard.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstring>
#include <string>
#include <thread>

#include <cerrno>
#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

namespace nibbler {

namespace {

// How long a second launch keeps trying while the primary's queue of
// connections is full, and how long the primary gives one launch to hang
// up. Either takes milliseconds when it works.
constexpr int kBusyWaitMs = 2000;
constexpr int kHangUpTimeoutMs = 2000;

// The address of `name` in the abstract namespace: a zero byte, then the
// name, and no file anywhere.
socklen_t abstractAddress(const std::string& name, sockaddr_un* address)
{
    std::memset(address, 0, sizeof(*address));
    address->sun_family = AF_UNIX;
    const size_t length = std::min(name.size(), sizeof(address->sun_path) - 1);
    std::memcpy(address->sun_path + 1, name.data(), length);
    return static_cast<socklen_t>(offsetof(sockaddr_un, sun_path) + 1 + length);
}

// Whether the process at the other end of `socket` runs as this user. The
// abstract namespace is shared by every user of the machine: another one
// could put up a socket of the name, and is neither talked to nor heard.
bool peerIsThisUser(int socket)
{
    ucred credentials {};
    socklen_t size = sizeof(credentials);
    return ::getsockopt(socket, SOL_SOCKET, SO_PEERCRED, &credentials, &size) == 0
        && credentials.uid == ::getuid();
}

// Waits for the launch connected on `client` to hang up, which is all a
// launch of this application does. False where that is not what happens:
// the guard stopping, anything written, or not in time.
bool awaitHangUp(int client, int stop)
{
    pollfd waits[2] = { { client, POLLIN, 0 }, { stop, POLLIN, 0 } };
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(kHangUpTimeoutMs);
    for (;;) {
        const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(
                              deadline - std::chrono::steady_clock::now())
                              .count();
        if (left <= 0)
            return false;
        const int ready = ::poll(waits, 2, static_cast<int>(left));
        if (ready < 0 && errno == EINTR)
            continue;
        if (ready <= 0 || (waits[1].revents & POLLIN))
            return false;
        char byte = 0;
        const ssize_t read = ::recv(client, &byte, sizeof(byte), 0);
        if (read < 0 && errno == EINTR)
            continue;
        return read == 0;
    }
}

} // namespace

SingleInstanceGuard::SingleInstanceGuard(const std::string& serverName)
    : m_serverName(serverName)
{
}

SingleInstanceGuard::~SingleInstanceGuard()
{
    m_running = false;
    if (m_stop[1] >= 0) {
        const char byte = 1;
        [[maybe_unused]] const ssize_t written = ::write(m_stop[1], &byte, 1);
    }
    if (m_listener.joinable())
        m_listener.join();
    for (int& fd : m_stop) {
        if (fd >= 0)
            ::close(fd);
        fd = -1;
    }
    if (m_socket >= 0)
        ::close(m_socket);
}

std::string SingleInstanceGuard::socketPath() const
{
    // Per user: two users' instances are two applications.
    return m_serverName + "." + std::to_string(::getuid());
}

bool SingleInstanceGuard::tryAcquire()
{
    sockaddr_un address {};
    const socklen_t length = abstractAddress(socketPath(), &address);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(kBusyWaitMs);

    for (;;) {
        // A live primary answers the connection.
        const int client = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
        if (client < 0)
            return true;
        if (::connect(client, reinterpret_cast<const sockaddr*>(&address), length) == 0) {
            const bool ours = peerIsThisUser(client);
            ::close(client);
            // Someone else's socket of the name: run alone rather than not
            // at all.
            return !ours;
        }
        const int connectError = errno;
        ::close(client);
        if (connectError == EAGAIN && std::chrono::steady_clock::now() < deadline) {
            // A primary with its queue full of other launches.
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            continue;
        }
        if (connectError != ECONNREFUSED && connectError != ENOENT)
            break;

        // No primary: become it -- unless another launch has, since the
        // probe, and then go to that one.
        const int server = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
        if (server < 0)
            break;
        if (::bind(server, reinterpret_cast<const sockaddr*>(&address), length) == 0
            && ::listen(server, 16) == 0) {
            if (::pipe2(m_stop, O_CLOEXEC) != 0) {
                ::close(server);
                return true;
            }
            m_socket = server;
            m_running = true;
            m_listener = std::thread([this] { serve(); });
            return true;
        }
        const int bindError = errno;
        ::close(server);
        if (bindError != EADDRINUSE || std::chrono::steady_clock::now() >= deadline)
            break;
    }
    // A primary that does not answer in time, or a socket that cannot be
    // had: a second window rather than none.
    return true;
}

void SingleInstanceGuard::serve()
{
    while (m_running) {
        pollfd waits[2] = { { m_socket, POLLIN, 0 }, { m_stop[0], POLLIN, 0 } };
        const int ready = ::poll(waits, 2, -1);
        if (ready < 0 && errno == EINTR)
            continue;
        if (ready < 0 || (waits[1].revents & POLLIN))
            break;
        if (!(waits[0].revents & POLLIN))
            continue;
        const int client = ::accept4(m_socket, nullptr, nullptr, SOCK_CLOEXEC);
        if (client < 0)
            continue;
        const bool hungUp = peerIsThisUser(client) && awaitHangUp(client, m_stop[0]);
        ::close(client);
        if (hungUp)
            postSelf([this] { activationRequested.emit(); });
    }
}

} // namespace nibbler
