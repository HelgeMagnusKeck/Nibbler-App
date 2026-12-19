#pragma once

#include "core/Object.h"

#include <atomic>
#include <string>
#include <thread>

namespace nibbler {

// Keeps the application to one instance per user, through a named pipe.
// The first process to call tryAcquire() becomes the primary; a later one
// connects to it, which asks the primary to come forward, and exits.
//
// On Linux the pipe is a Unix socket in the abstract namespace, named for
// the user (SingleInstanceGuardLinux.cpp): the kernel lets it go with the
// process, so a crash leaves nothing behind that a file would.
//
// A listener thread accepts the connections and posts each to the main
// thread.
class SingleInstanceGuard : public Object
{
public:
    explicit SingleInstanceGuard(const std::string& serverName);
    ~SingleInstanceGuard() override;

    // True on the primary instance. False when another instance is
    // already running and has been asked to come forward; the caller
    // should then exit at once.
    bool tryAcquire();

    // Emitted on the primary when a later launch asks for it to come
    // forward.
    Signal<> activationRequested;

private:
    void serve();
    std::string socketPath() const;

    std::string m_serverName;
    std::atomic<bool> m_running{false};
    std::thread m_listener;
#ifdef _WIN32
    void* m_stopEvent = nullptr;
    // The pipe's first instance, made by tryAcquire() and the listener
    // thread's from when it starts.
    void* m_pipe = nullptr;
#else
    // The listening socket, and a pipe whose writing end stops the
    // listener.
    int m_socket = -1;
    int m_stop[2] = { -1, -1 };
#endif
};

} // namespace nibbler
