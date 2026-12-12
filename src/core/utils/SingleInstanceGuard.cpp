#include "SingleInstanceGuard.h"

#include <cstdint>
#include <string>

#include <windows.h>

namespace nibbler {

SingleInstanceGuard::SingleInstanceGuard(const std::string& serverName)
    : m_serverName(serverName)
{
}

SingleInstanceGuard::~SingleInstanceGuard()
{
    m_running = false;
    if (m_stopEvent)
        SetEvent(static_cast<HANDLE>(m_stopEvent));
    if (m_listener.joinable())
        m_listener.join();
    if (m_stopEvent)
        CloseHandle(static_cast<HANDLE>(m_stopEvent));
}

std::string SingleInstanceGuard::socketPath() const
{
    return "\\\\.\\pipe\\" + m_serverName;
}

namespace {

// How long a second launch waits while every instance of the pipe is busy
// with other launches, and how long the primary gives one launch to hang
// up. Either takes milliseconds when it works; the bounds are for when it
// does not -- a primary that hangs, a client that connects and stays.
constexpr DWORD kPipeBusyWaitMs = 2000;
constexpr DWORD kHangUpTimeoutMs = 2000;

// One instance of the pipe: inbound, overlapped so that every wait on it
// can wait for the guard to stop as well, and closed to other machines.
// `first` asks for the pipe's first instance, which fails with
// ERROR_ACCESS_DENIED where the pipe is there already: of two launches at
// once only one can become the primary.
HANDLE createPipeInstance(const std::string& pipe, bool first)
{
    DWORD openMode = PIPE_ACCESS_INBOUND | FILE_FLAG_OVERLAPPED;
    if (first)
        openMode |= FILE_FLAG_FIRST_PIPE_INSTANCE;
    return CreateNamedPipeA(pipe.c_str(), openMode,
                            PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT
                                | PIPE_REJECT_REMOTE_CLIENTS,
                            PIPE_UNLIMITED_INSTANCES, 4096, 4096, 0, nullptr);
}

// How an overlapped operation on the pipe came out.
enum class Outcome : std::uint8_t {
    Done,
    Closed,  // the client has closed its end
    Stopped, // the guard is stopping
    Failed,  // anything else, or not in time
};

// Waits for the operation `overlapped` started on `pipe`, for the stop
// event, or for `timeoutMs`. One not finished is cancelled and waited out:
// `overlapped`, and the buffer a read fills, are the caller's and must
// outlive it.
Outcome finish(HANDLE pipe, OVERLAPPED& overlapped, HANDLE stop, DWORD timeoutMs,
               DWORD* bytes)
{
    const HANDLE waits[2] = { overlapped.hEvent, stop };
    const DWORD which = WaitForMultipleObjects(2, waits, FALSE, timeoutMs);
    if (which == WAIT_OBJECT_0) {
        if (GetOverlappedResult(pipe, &overlapped, bytes, FALSE))
            return Outcome::Done;
        return GetLastError() == ERROR_BROKEN_PIPE ? Outcome::Closed : Outcome::Failed;
    }
    CancelIoEx(pipe, &overlapped);
    DWORD ignored = 0;
    GetOverlappedResult(pipe, &overlapped, &ignored, TRUE);
    return which == WAIT_OBJECT_0 + 1 ? Outcome::Stopped : Outcome::Failed;
}

// Waits on the listening instance `pipe` for a launch to connect.
Outcome connectClient(HANDLE pipe, HANDLE event, HANDLE stop)
{
    OVERLAPPED overlapped {};
    overlapped.hEvent = event;
    ResetEvent(event);
    if (ConnectNamedPipe(pipe, &overlapped))
        return Outcome::Done;
    switch (GetLastError()) {
    case ERROR_IO_PENDING: {
        DWORD ignored = 0;
        return finish(pipe, overlapped, stop, INFINITE, &ignored);
    }
    // The launch connected between CreateNamedPipe and here, which leaves
    // the event unsignalled: connected all the same. ERROR_NO_DATA: and has
    // closed its end since, as a launch does at once.
    case ERROR_PIPE_CONNECTED:
    case ERROR_NO_DATA:
        return Outcome::Done;
    default:
        return Outcome::Failed;
    }
}

// Waits for the launch connected to `pipe` to hang up, which is all a
// launch of this application does. False where that is not what happens:
// the guard stopping, an error, anything written, or not in time.
bool awaitHangUp(HANDLE pipe, HANDLE event, HANDLE stop)
{
    OVERLAPPED overlapped {};
    overlapped.hEvent = event;
    ResetEvent(event);
    char byte = 0;
    // Finished at once or pending, finish() has the count: an overlapped
    // handle's ReadFile is not to report it.
    if (!ReadFile(pipe, &byte, sizeof(byte), nullptr, &overlapped)) {
        const DWORD error = GetLastError();
        if (error == ERROR_BROKEN_PIPE)
            return true;
        if (error != ERROR_IO_PENDING)
            return false;
    }
    DWORD read = 0;
    const Outcome outcome = finish(pipe, overlapped, stop, kHangUpTimeoutMs, &read);
    // A write of nothing ends it as hanging up does.
    return outcome == Outcome::Closed || (outcome == Outcome::Done && read == 0);
}

} // namespace

bool SingleInstanceGuard::tryAcquire()
{
    const std::string pipe = socketPath();

    const ULONGLONG deadline = GetTickCount64() + kPipeBusyWaitMs;
    for (;;) {
        // Probe for a live primary. Identification is all it may learn of
        // this account: a pipe of the name put up by some other program
        // cannot act as this user with it.
        const HANDLE client =
            CreateFileA(pipe.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                        SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
        if (client != INVALID_HANDLE_VALUE) {
            // The connection, hung up at once, asks the primary to come
            // forward, and this lets it take the foreground to do so.
            AllowSetForegroundWindow(ASFW_ANY);
            CloseHandle(client);
            return false;
        }
        const DWORD probeError = GetLastError();
        const ULONGLONG now = GetTickCount64();
        if (probeError == ERROR_PIPE_BUSY) {
            // A primary, with every instance taken by other launches: wait
            // for one to come free, and connect again.
            if (now >= deadline)
                break;
            WaitNamedPipeA(pipe.c_str(), static_cast<DWORD>(deadline - now));
            continue;
        }
        // Anything else -- most likely a pipe of the name this account may
        // not write to: run alone.
        if (probeError != ERROR_FILE_NOT_FOUND)
            break;

        // No primary: become it -- unless another launch has, since the
        // probe, and then go to that one.
        const HANDLE first = createPipeInstance(pipe, true);
        if (first != INVALID_HANDLE_VALUE) {
            m_stopEvent = CreateEventA(nullptr, TRUE, FALSE, nullptr);
            if (!m_stopEvent) {
                CloseHandle(first);
                return true;
            }
            m_pipe = first;
            m_running = true;
            m_listener = std::thread([this] { serve(); });
            return true;
        }
        if (GetLastError() != ERROR_ACCESS_DENIED || now >= deadline)
            break;
    }
    // A primary that does not answer in time, or a pipe that cannot be had:
    // a second window rather than none.
    return true;
}

void SingleInstanceGuard::serve()
{
    const std::string pipe = socketPath();
    const HANDLE stop = static_cast<HANDLE>(m_stopEvent);
    HANDLE listening = m_pipe ? static_cast<HANDLE>(m_pipe) : INVALID_HANDLE_VALUE;
    m_pipe = nullptr;
    // For every operation on the pipe in turn: one is under way at a time.
    const HANDLE event = CreateEventA(nullptr, TRUE, FALSE, nullptr);

    while (event && listening != INVALID_HANDLE_VALUE && m_running) {
        const Outcome connected = connectClient(listening, event, stop);
        if (connected != Outcome::Done)
            break;
        // The next instance before this one is served, so that a launch
        // arriving meanwhile finds one to connect to -- rather than none,
        // which it would take for no primary at all.
        const HANDLE client = listening;
        listening = createPipeInstance(pipe, false);

        const bool hungUp = awaitHangUp(client, event, stop);
        DisconnectNamedPipe(client);
        CloseHandle(client);
        if (hungUp)
            postSelf([this] { activationRequested.emit(); });
    }

    if (listening != INVALID_HANDLE_VALUE)
        CloseHandle(listening);
    if (event)
        CloseHandle(event);
}

} // namespace nibbler
