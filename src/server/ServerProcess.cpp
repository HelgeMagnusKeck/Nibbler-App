#include "ServerProcess.h"

#include "core/MainThread.h"
#include "core/logging/LogCategories.h"
#include "core/utils/Paths.h"
#include "core/utils/StringUtils.h"
#include "core/utils/WideString.h"
#include "net/HttpClient.h"
#include "server/ConsoleProgram.h"
#include "server/ServerCommand.h"
#include "server/ServerMemory.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cmath>
#include <deque>
#include <filesystem>
#include <mutex>
#include <thread>
#include <utility>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2ipdef.h>
#include <windows.h>
#include <iphlpapi.h>
#else
#include "server/ProcessTableLinux.h"
#include "server/UserServiceLinux.h"

#include <cerrno>
#include <csignal>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <sys/eventfd.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;
#endif

namespace nibbler {

namespace {

using Clock = std::chrono::steady_clock;

// ---------------------------------------------------------------------
// LoadProgress's numbers
// ---------------------------------------------------------------------

// The bar's share for the loading itself; the rest is "Getting ready".
constexpr double kLoadShare = 0.9;
// Where "Getting ready" creeps towards: short of the end, which only the
// first answer of /health reaches.
constexpr double kReadyLimit = 0.99;
// Reads that stop this long past half the files mean the loading is
// over, though the bytes fall short of the files' size: the loader may
// skip a file, or the size given may be a little off. Shorter pauses
// happen between the files.
constexpr double kStallSeconds = 3.0;

// ---------------------------------------------------------------------
// The worker's timing
// ---------------------------------------------------------------------

// Between two looks at a starting server: its progress and whether it
// listens yet.
constexpr int kStartPollMs = 200;
// For one request of /health or /slots on this PC.
constexpr int kRequestTimeoutMs = 2000;
#ifndef _WIN32
// After SIGKILL, how long the system may take to end the server.
constexpr int kKillWaitMs = 5000;
// After systemctl --user start, how long systemd may take to name the
// service's main process.
constexpr int kServiceStartWaitMs = 5000;
// The service's journal lines read for a start that failed.
constexpr size_t kJournalLines = 40;
#endif

const char* const kPhaseStarting = "Starting the server";
const char* const kPhaseLoading = "Loading the model";
const char* const kPhaseReady = "Getting ready";
const char* const kPhaseStopping = "Stopping";

double secondsSince(Clock::time_point then)
{
    return std::chrono::duration<double>(Clock::now() - then).count();
}

// ---------------------------------------------------------------------
// Windows
// ---------------------------------------------------------------------

#ifdef _WIN32
using Pid = DWORD;
using ExitCode = DWORD;
// A process as the worker holds it, and the event that wakes the worker.
using ProcessRef = HANDLE;
using Wake = HANDLE;

// A kernel handle, closed with the object.
struct Handle {
    HANDLE h = nullptr;

    Handle() = default;
    explicit Handle(HANDLE handle) : h(handle == INVALID_HANDLE_VALUE ? nullptr : handle) {}
    ~Handle() { reset(); }
    Handle(Handle&& other) noexcept : h(std::exchange(other.h, nullptr)) {}
    Handle& operator=(Handle&& other) noexcept
    {
        if (this != &other) {
            reset();
            h = std::exchange(other.h, nullptr);
        }
        return *this;
    }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;

    void reset()
    {
        if (h)
            CloseHandle(h);
        h = nullptr;
    }
    explicit operator bool() const { return h != nullptr; }
};

// What Windows says about `code`, for a message to a person.
std::string systemMessage(DWORD code)
{
    const DWORD flags = FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM
                      | FORMAT_MESSAGE_IGNORE_INSERTS;
    wchar_t* text = nullptr;
    // In English where Windows has it, as the rest of the application
    // speaks; in the system's language otherwise.
    DWORD length = FormatMessageW(flags, nullptr, code, MAKELANGID(LANG_ENGLISH, SUBLANG_ENGLISH_US),
                                  reinterpret_cast<LPWSTR>(&text), 0, nullptr);
    if (length == 0)
        length = FormatMessageW(flags, nullptr, code, 0, reinterpret_cast<LPWSTR>(&text), 0, nullptr);
    std::string message = length ? trimmed(fromWide(std::wstring_view(text, length))) : std::string();
    LocalFree(text);
    while (!message.empty() && message.back() == '.')
        message.pop_back();
    const unsigned long number = code;
    return message.empty() ? format("system error %lu", number)
                           : format("%s (system error %lu)", message.c_str(), number);
}

std::string exitCodeText(DWORD code)
{
    const unsigned long number = code;
    // An NTSTATUS, as a crash leaves, reads as one.
    return code >= 0xC0000000u ? format("exit code 0x%08lX", number) : format("exit code %lu", number);
}

std::string imagePath(HANDLE process)
{
    std::wstring buffer(32768, L'\0');
    DWORD size = static_cast<DWORD>(buffer.size());
    if (!QueryFullProcessImageNameW(process, 0, buffer.data(), &size))
        return {};
    buffer.resize(size);
    return fromWide(buffer);
}

std::string imageName(const std::string& path)
{
    const size_t slash = path.find_last_of("\\/");
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

// The server is told by its image's name, as the server's own scripts
// tell it: an installation can be anywhere, and one started from the Start
// Menu is the same program as one started here.
bool isServerImage(const std::string& path)
{
    return toLower(imageName(path)) == "nibbler.exe";
}

std::string imagePathOf(DWORD pid)
{
    const Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
    return process ? imagePath(process.h) : std::string();
}

// A program as a message names it: "python.exe (PID 1234)".
std::string describeProcess(DWORD pid)
{
    const unsigned long number = pid;
    // The System process holds the ports that the kernel's own HTTP
    // server (http.sys) hands out, and cannot be opened.
    if (pid == 4)
        return "Windows (the System process, PID 4)";
    const std::string path = imagePathOf(pid);
    if (path.empty())
        return format("another program (PID %lu)", number);
    return format("%s (PID %lu)", imageName(path).c_str(), number);
}

// The tables keep a port in network byte order in a DWORD's low half.
int tablePort(DWORD value)
{
    return static_cast<int>(((value & 0xff) << 8) | ((value >> 8) & 0xff));
}

// A TCP table of `family`'s listeners. False when it could not be read.
bool listenerTable(ULONG family, std::vector<unsigned char>* buffer)
{
    DWORD size = 0;
    DWORD result = GetExtendedTcpTable(nullptr, &size, FALSE, family, TCP_TABLE_OWNER_PID_LISTENER, 0);
    // The table can grow between the call that sizes it and the one that
    // fills it.
    for (int attempt = 0; attempt < 4 && result == ERROR_INSUFFICIENT_BUFFER; ++attempt) {
        buffer->resize(static_cast<size_t>(size) + 4096);
        size = static_cast<DWORD>(buffer->size());
        result = GetExtendedTcpTable(buffer->data(), &size, FALSE, family,
                                     TCP_TABLE_OWNER_PID_LISTENER, 0);
    }
    return result == NO_ERROR;
}

// Who listens on a port, on any of this PC's addresses, IPv4 or IPv6.
struct PortOwners {
    // Every nibbler.exe listening on it.
    std::vector<DWORD> servers;
    // The first other program listening on it; 0 for none.
    DWORD other = 0;
    // False when the system's tables could not be read: then nothing is
    // known, rather than nothing listening.
    bool known = true;

    bool serves(DWORD pid) const
    {
        return std::find(servers.begin(), servers.end(), pid) != servers.end();
    }
};

PortOwners portOwners(int port)
{
    PortOwners owners;
    std::vector<DWORD> pids;
    const auto add = [&pids](DWORD pid) {
        if (std::find(pids.begin(), pids.end(), pid) == pids.end())
            pids.push_back(pid);
    };
    std::vector<unsigned char> buffer;
    if (listenerTable(AF_INET, &buffer)) {
        const auto* table = reinterpret_cast<const MIB_TCPTABLE_OWNER_PID*>(buffer.data());
        for (DWORD i = 0; i < table->dwNumEntries; ++i)
            if (tablePort(table->table[i].dwLocalPort) == port)
                add(table->table[i].dwOwningPid);
    } else {
        owners.known = false;
    }
    if (listenerTable(AF_INET6, &buffer)) {
        const auto* table = reinterpret_cast<const MIB_TCP6TABLE_OWNER_PID*>(buffer.data());
        for (DWORD i = 0; i < table->dwNumEntries; ++i)
            if (tablePort(table->table[i].dwLocalPort) == port)
                add(table->table[i].dwOwningPid);
    } else {
        owners.known = false;
    }
    for (DWORD pid : pids) {
        if (isServerImage(imagePathOf(pid)))
            owners.servers.push_back(pid);
        else if (owners.other == 0)
            owners.other = pid;
    }
    return owners;
}

std::string lastSystemMessage()
{
    return systemMessage(GetLastError());
}

Wake makeWake()
{
    // Auto-reset: every wait below checks for a command after it wakes,
    // so a signal one of them takes is never lost to the others.
    return CreateEventW(nullptr, FALSE, FALSE, nullptr);
}

void closeWake(Wake wake)
{
    CloseHandle(wake);
}

void signalWake(Wake wake)
{
    SetEvent(wake);
}

// Until the wake is signalled, or `ms` have passed (-1: no limit).
void waitWake(Wake wake, int ms)
{
    WaitForSingleObject(wake, ms < 0 ? INFINITE : static_cast<DWORD>(ms));
}

enum class Woke { Process, Wake, Timeout, Failed };

// Until `process` ends, the wake is signalled, or `ms` have passed (-1: no
// limit).
Woke waitProcessOrWake(ProcessRef process, Wake wake, int ms)
{
    HANDLE handles[] = { process, wake };
    const DWORD woke = WaitForMultipleObjects(2, handles, FALSE, ms < 0 ? INFINITE : static_cast<DWORD>(ms));
    if (woke == WAIT_OBJECT_0)
        return Woke::Process;
    if (woke == WAIT_OBJECT_0 + 1)
        return Woke::Wake;
    return woke == WAIT_TIMEOUT ? Woke::Timeout : Woke::Failed;
}

bool hasEnded(ProcessRef process)
{
    return WaitForSingleObject(process, 0) == WAIT_OBJECT_0;
}

bool exitCodeOf(ProcessRef process, ExitCode* code)
{
    return GetExitCodeProcess(process, code) != FALSE;
}

// What the process has read so far, in bytes; -1 where it cannot be told.
int64_t bytesRead(ProcessRef process)
{
    IO_COUNTERS io = {};
    return GetProcessIoCounters(process, &io) ? static_cast<int64_t>(io.ReadTransferCount) : -1;
}

// Ends it at once.
bool killProcess(ProcessRef process)
{
    return TerminateProcess(process, 1) != FALSE;
}

// Asks the server `pid` for its clean stop, as its stop script does: the
// event Local\nibbler-stop-<pid> its newer servers wait on (session-local,
// so this logon session's programs alone can set it). False where it has
// none: an older server of either kind.
bool askToStop(Pid pid)
{
    const std::wstring name = L"Local\\nibbler-stop-" + std::to_wstring(pid);
    const Handle event(OpenEventW(EVENT_MODIFY_STATE, FALSE, name.c_str()));
    return event && SetEvent(event.h) != FALSE;
}

// A handle to watch a process by (`toStop`: to end it as well); empty
// where it cannot be opened.
Handle openProcess(Pid pid, bool toStop)
{
    return Handle(OpenProcess((toStop ? PROCESS_TERMINATE : 0) | SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION,
                              FALSE, pid));
}
#else
// ---------------------------------------------------------------------
// Linux
// ---------------------------------------------------------------------

using Pid = int;
// What waitpid says: the exit status, or minus the signal that ended it.
using ExitCode = int;
// The eventfd that wakes the worker.
using Wake = int;

// The pid of a listener of another user's, which /proc does not name.
constexpr Pid kForeignPid = -1;

// A process as the worker holds it: a pidfd, which stays this process
// whatever pid the system hands out later, and its pid; `child` for the
// server this application started, whose exit status is its to collect.
struct ProcessRef {
    int fd = -1;
    Pid pid = 0;
    bool child = false;

    ProcessRef() = default;
    ProcessRef(std::nullptr_t) {}
    ProcessRef(int f, Pid p, bool c) : fd(f), pid(p), child(c) {}
    explicit operator bool() const { return fd >= 0; }
};

// A pidfd, closed with the object. A child that has ended is collected
// then, so it does not linger as a zombie.
struct Handle {
    ProcessRef h;

    Handle() = default;
    explicit Handle(ProcessRef process) : h(process) {}
    ~Handle() { reset(); }
    Handle(Handle&& other) noexcept : h(std::exchange(other.h, ProcessRef())) {}
    Handle& operator=(Handle&& other) noexcept
    {
        if (this != &other) {
            reset();
            h = std::exchange(other.h, ProcessRef());
        }
        return *this;
    }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;

    void reset()
    {
        if (h.child && h.pid > 0) {
            int status = 0;
            waitpid(h.pid, &status, WNOHANG);
        }
        if (h.fd >= 0)
            close(h.fd);
        h = ProcessRef();
    }
    explicit operator bool() const { return h.fd >= 0; }
};

std::string systemMessage(int code)
{
    const std::string message = std::strerror(code);
    return format("%s (errno %d)", message.c_str(), code);
}

std::string lastSystemMessage()
{
    return systemMessage(errno);
}

std::string exitCodeText(ExitCode code)
{
    if (code < 0) {
        const char* name = strsignal(-code);
        return name ? format("signal %d, %s", -code, name) : format("signal %d", -code);
    }
    return format("exit code %d", code);
}

std::string imageName(const std::string& path)
{
    const size_t slash = path.find_last_of('/');
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

// The server is told by its program's name, as the server's own scripts
// tell it.
bool isServerImage(const std::string& path)
{
    return imageName(path) == "nibbler";
}

std::string imagePathOf(Pid pid)
{
    return pid > 0 ? ProcessTable::executable(pid) : std::string();
}

bool hasEnded(ProcessRef process)
{
    pollfd entry = { process.fd, POLLIN, 0 };
    return poll(&entry, 1, 0) > 0 && (entry.revents & (POLLIN | POLLHUP | POLLERR)) != 0;
}

std::string imagePath(ProcessRef process)
{
    // A process that has ended may have left its pid to another.
    return process && !hasEnded(process) ? imagePathOf(process.pid) : std::string();
}

// A program as a message names it: "python3 (PID 1234)".
std::string describeProcess(Pid pid)
{
    if (pid == kForeignPid)
        return "a program of another user";
    std::string name = imageName(imagePathOf(pid));
    if (name.empty() && Paths::readFile(format("/proc/%d/comm", pid), &name))
        name = trimmed(name);
    if (name.empty())
        return format("another program (PID %d)", pid);
    return format("%s (PID %d)", name.c_str(), pid);
}

// Who listens on a port, on any of this machine's addresses, IPv4 or IPv6.
struct PortOwners {
    // Every nibbler listening on it.
    std::vector<Pid> servers;
    // The first other program listening on it; 0 for none, kForeignPid
    // for another user's.
    Pid other = 0;
    // False when /proc's tables could not be read.
    bool known = true;

    bool serves(Pid pid) const
    {
        return std::find(servers.begin(), servers.end(), pid) != servers.end();
    }
};

PortOwners portOwners(int port)
{
    PortOwners owners;
    std::vector<int> pids = ProcessTable::listeners(port, &owners.known);
    std::sort(pids.begin(), pids.end());
    pids.erase(std::unique(pids.begin(), pids.end()), pids.end());
    for (const int pid : pids) {
        if (pid > 0 && isServerImage(imagePathOf(pid)))
            owners.servers.push_back(pid);
        else if (owners.other == 0)
            owners.other = pid > 0 ? pid : kForeignPid;
    }
    return owners;
}

// The last lines of the server's log, read from the end.
std::string logTail(const std::string& path, size_t maxLines = 8)
{
    const int file = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (file < 0)
        return {};
    constexpr int64_t kMaxBytes = 8192;
    const off_t size = lseek(file, 0, SEEK_END);
    const int64_t start = size > 0 ? std::max<int64_t>(0, size - kMaxBytes) : 0;
    std::string text;
    if (size > 0 && lseek(file, start, SEEK_SET) == start) {
        text.resize(static_cast<size_t>(size - start));
        const ssize_t got = read(file, text.data(), text.size());
        text.resize(got > 0 ? static_cast<size_t>(got) : 0);
    }
    close(file);
    // A piece from the middle begins part-way through a line: it goes.
    if (start > 0) {
        const size_t newline = text.find('\n');
        text.erase(0, newline == std::string::npos ? text.size() : newline + 1);
    }
    text = Paths::asUtf8(std::move(text));

    std::vector<std::string> lines;
    for (const std::string& line : split(text, '\n')) {
        std::string clean = trimmed(line);
        if (!clean.empty())
            lines.push_back(std::move(clean));
    }
    if (lines.size() > maxLines)
        lines.erase(lines.begin(), lines.end() - static_cast<ptrdiff_t>(maxLines));
    std::string out;
    for (const std::string& line : lines)
        out += (out.empty() ? "" : "\n") + line;
    return out;
}

Wake makeWake()
{
    // A counter that one read empties: every wait below checks for a
    // command after it wakes, so a signal one of them takes is never lost.
    return eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
}

void closeWake(Wake wake)
{
    if (wake >= 0)
        close(wake);
}

void signalWake(Wake wake)
{
    const uint64_t one = 1;
    [[maybe_unused]] const ssize_t written = write(wake, &one, sizeof(one));
}

void drainWake(Wake wake)
{
    uint64_t count = 0;
    [[maybe_unused]] const ssize_t got = read(wake, &count, sizeof(count));
}

void waitWake(Wake wake, int ms)
{
    pollfd entry = { wake, POLLIN, 0 };
    if (poll(&entry, 1, ms) > 0)
        drainWake(wake);
}

enum class Woke { Process, Wake, Timeout, Failed };

Woke waitProcessOrWake(ProcessRef process, Wake wake, int ms)
{
    pollfd entries[2] = { { process.fd, POLLIN, 0 }, { wake, POLLIN, 0 } };
    int ready = 0;
    do {
        ready = poll(entries, 2, ms);
    } while (ready < 0 && errno == EINTR);
    if (ready < 0)
        return Woke::Failed;
    if (ready == 0)
        return Woke::Timeout;
    if (entries[0].revents & (POLLIN | POLLHUP))
        return Woke::Process;
    if (entries[1].revents & POLLIN) {
        drainWake(wake);
        return Woke::Wake;
    }
    return Woke::Failed;
}

// The exit status of the server this application started; another
// process's is not this one's to read.
bool exitCodeOf(ProcessRef process, ExitCode* code)
{
    if (!process.child)
        return false;
    int status = 0;
    if (waitpid(process.pid, &status, WNOHANG) != process.pid)
        return false;
    *code = WIFSIGNALED(status) ? -WTERMSIG(status) : WIFEXITED(status) ? WEXITSTATUS(status) : 0;
    return true;
}

// What the process has read so far ("rchar" of /proc/<pid>/io, which this
// user can read of its own processes); -1 where it cannot be told.
int64_t bytesRead(ProcessRef process)
{
    std::string io;
    if (!process || !Paths::readFile(format("/proc/%d/io", process.pid), &io))
        return -1;
    const size_t at = io.find("rchar:");
    if (at == std::string::npos)
        return -1;
    return std::strtoll(io.c_str() + at + 6, nullptr, 10);
}

bool sendSignal(ProcessRef process, int signal)
{
    return syscall(SYS_pidfd_send_signal, process.fd, signal, nullptr, 0) == 0;
}

bool killProcess(ProcessRef process)
{
    return sendSignal(process, SIGKILL);
}

Handle openProcess(Pid pid, bool toStop)
{
    // A pidfd may both watch and signal.
    (void)toStop;
    const long fd = pid > 0 ? syscall(SYS_pidfd_open, pid, 0) : -1;
    return fd >= 0 ? Handle(ProcessRef(static_cast<int>(fd), pid, false)) : Handle();
}
#endif

#ifdef _WIN32
// The last lines of the server's log: where it says, for people, why it
// did not start. Read from the end, as a log can be long.
std::string logTail(const std::string& path, size_t maxLines = 8)
{
    const Handle file(CreateFileW(toWide(Paths::toNative(path)).c_str(), GENERIC_READ,
                                  FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                  OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    LARGE_INTEGER size = {};
    if (!file || !GetFileSizeEx(file.h, &size))
        return {};
    constexpr int64_t kMaxBytes = 8192;
    const int64_t start = std::max<int64_t>(0, size.QuadPart - kMaxBytes);
    LARGE_INTEGER at = {};
    at.QuadPart = start;
    if (!SetFilePointerEx(file.h, at, nullptr, FILE_BEGIN))
        return {};
    std::string text(static_cast<size_t>(size.QuadPart - start), '\0');
    DWORD read = 0;
    if (!text.empty() && !ReadFile(file.h, text.data(), static_cast<DWORD>(text.size()), &read, nullptr))
        return {};
    text.resize(read);
    // A piece from the middle of the file begins part-way through a line,
    // perhaps part-way through a character: the line goes, so what is
    // left reads as the text it was written as.
    if (start > 0) {
        const size_t newline = text.find('\n');
        text.erase(0, newline == std::string::npos ? text.size() : newline + 1);
    }
    text = Paths::asUtf8(std::move(text));

    std::vector<std::string> lines;
    for (const std::string& line : split(text, '\n')) {
        std::string clean = trimmed(line);
        if (!clean.empty())
            lines.push_back(std::move(clean));
    }
    if (lines.size() > maxLines)
        lines.erase(lines.begin(), lines.end() - static_cast<ptrdiff_t>(maxLines));
    std::string out;
    for (const std::string& line : lines)
        out += (out.empty() ? "" : "\n") + line;
    return out;
}
#endif

// The last `count` lines of `text`.
std::string lastLines(const std::string& text, size_t count)
{
    size_t at = text.size();
    for (size_t found = 0; found < count && at > 0; ++found) {
        const size_t newline = text.rfind('\n', at - 1);
        if (newline == std::string::npos) {
            at = 0;
            break;
        }
        at = newline;
    }
    return at == 0 ? text : text.substr(at + 1);
}

std::string withTail(std::string what, const std::string& tail)
{
    if (!tail.empty())
        what += "\n\nThe server's log ends with:\n" + tail;
    return what;
}

std::string withLogTail(std::string what, const std::string& logPath)
{
    return withTail(std::move(what), logTail(logPath));
}

// A start that ended: the server's own reason first, where its log has
// one -- looked for further up than the tail shown, as the notes a log
// written at the end may come after it -- then what was seen and the
// log's last lines. `log` is the log's last 40 lines.
std::string startFailureFrom(const std::string& what, const std::string& log)
{
    std::string reason = serverStartReason(log);
    const std::string text = withTail(what, lastLines(log, 8));
    if (reason.empty())
        return text;
    // A CUDA error's words, said plainly, with what the application can
    // change about it.
    if (reason.find("out of memory") != std::string::npos)
        reason = "The server ran out of memory while it was starting (" + reason.substr(0, reason.size() - 1)
                 + "). A smaller conversation cache can help: Settings > Model and memory > Conversation "
                   "cache.";
    return reason + "\n\n" + text;
}

std::string startFailure(const std::string& what, const std::string& logPath)
{
    return startFailureFrom(what, logTail(logPath, 40));
}

// The environment the server starts with: the application's own, with
// NIBBLER_PROMPT_K8 set where the settings choose the prompt path
// (ServerCommand::promptK8Value()). Empty where nothing changes, for the
// application's own to be inherited as it is.
#ifdef _WIN32
std::wstring environmentFor(const ServerSettings& settings)
{
    const std::string value = ServerCommand::promptK8Value(settings);
    if (value.empty())
        return {};
    const std::wstring name = L"NIBBLER_PROMPT_K8";
    std::wstring block;
    if (wchar_t* strings = GetEnvironmentStringsW()) {
        for (const wchar_t* entry = strings; *entry; entry += wcslen(entry) + 1) {
            const std::wstring line = entry;
            // The one being set goes; names are case-blind on Windows.
            if (line.size() > name.size() && line[name.size()] == L'='
                && _wcsnicmp(line.c_str(), name.c_str(), name.size()) == 0)
                continue;
            block += line;
            block += L'\0';
        }
        FreeEnvironmentStringsW(strings);
    }
    block += name + L"=" + toWide(value);
    block += L'\0';
    block += L'\0';
    return block;
}
#else
// The application's environment with NIBBLER_PROMPT_K8 set where the
// settings choose the prompt path, else as it is.
std::vector<std::string> environmentFor(const ServerSettings& settings)
{
    const std::string value = ServerCommand::promptK8Value(settings);
    const std::string prefix = "NIBBLER_PROMPT_K8=";
    std::vector<std::string> entries;
    for (char** entry = environ; entry && *entry; ++entry) {
        if (!value.empty() && std::strncmp(*entry, prefix.c_str(), prefix.size()) == 0)
            continue;
        entries.emplace_back(*entry);
    }
    if (!value.empty())
        entries.push_back(prefix + value);
    return entries;
}
#endif

// Where the server answers from this PC: the loopback address when it
// listens on every address or on that one, else the address it listens
// on, which is all it answers on then.
std::string localHost(const std::string& listen)
{
    if (listen.empty() || listen == "0.0.0.0" || listen == "127.0.0.1" || listen == "localhost")
        return "127.0.0.1";
    if (listen == "::" || listen == "[::]")
        return "[::1]";
    if (listen.find(':') != std::string::npos && listen.front() != '[')
        return "[" + listen + "]";
    return listen;
}

struct Launched {
    Handle process;
    Pid pid = 0;
    std::string error;
};

// Starts the server without a window, its output and errors both in its
// log, emptied first as the server's start script does per start.
#ifdef _WIN32
// `exePath` with the whole command line `commandLine` (the program first),
// in `folder`, its output in `logPath`; `environment` a block for
// CreateProcessW, or empty for the application's own.
Launched launchProgram(const std::string& exePath, const std::string& workingDir,
                       const std::string& commandLine, const std::string& logPath,
                       std::wstring environment)
{
    Launched out;
    SECURITY_ATTRIBUTES inheritable = { sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE };

    Paths::makePath(Paths::parentDir(logPath));
    // Shared for reading, so the log's tail can be read while the server
    // writes it.
    Handle log(CreateFileW(toWide(Paths::toNative(logPath)).c_str(), GENERIC_WRITE,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, &inheritable,
                           CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!log) {
        // A window the start script left open still holds it, say. The
        // server is worth more than its log: it starts without one.
        logWarning(lcServer) << "the server's log could not be written:" << loggablePath(logPath)
                             << systemMessage(GetLastError());
        log = Handle(CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                 &inheritable, OPEN_EXISTING, 0, nullptr));
    }
    Handle input(CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &inheritable,
                             OPEN_EXISTING, 0, nullptr));
    if (!log || !input) {
        out.error = "The server could not be started: " + systemMessage(GetLastError()) + ".";
        return out;
    }

    // Only these two handles go to the server. Every other inheritable
    // handle of the application's -- a socket, a file -- would otherwise
    // go with them and stay open as long as the server runs.
    HANDLE inherited[] = { log.h, input.h };
    SIZE_T attributesSize = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attributesSize);
    std::vector<unsigned char> attributesBuffer(attributesSize);
    auto* attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributesBuffer.data());
    if (!InitializeProcThreadAttributeList(attributes, 1, 0, &attributesSize)
        || !UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherited,
                                      sizeof(inherited), nullptr, nullptr)) {
        out.error = "The server could not be started: " + systemMessage(GetLastError()) + ".";
        return out;
    }

    STARTUPINFOEXW startup = {};
    startup.StartupInfo.cb = sizeof(startup);
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdInput = input.h;
    startup.StartupInfo.hStdOutput = log.h;
    startup.StartupInfo.hStdError = log.h;
    startup.lpAttributeList = attributes;

    const std::wstring exe = toWide(Paths::toNative(exePath));
    const std::wstring folder = toWide(Paths::toNative(workingDir));
    std::wstring line = toWide(commandLine);
    void* environmentBlock = environment.empty() ? nullptr : environment.data();
    const DWORD flags = CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT
                      | (environment.empty() ? 0 : CREATE_UNICODE_ENVIRONMENT);
    PROCESS_INFORMATION info = {};
    // Out of the application's job, where it has one and lets go: the
    // server outlives the application, and a job that ends its processes
    // with it would take the server along. A job that does not let go
    // keeps it.
    BOOL started = CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, TRUE,
                                  flags | CREATE_BREAKAWAY_FROM_JOB, environmentBlock,
                                  folder.c_str(), &startup.StartupInfo, &info);
    if (!started && GetLastError() == ERROR_ACCESS_DENIED)
        started = CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, TRUE, flags,
                                 environmentBlock, folder.c_str(), &startup.StartupInfo, &info);
    const DWORD error = started ? 0 : GetLastError();
    DeleteProcThreadAttributeList(attributes);
    if (!started) {
        out.error = "The server could not be started: " + systemMessage(error) + ".";
        return out;
    }
    CloseHandle(info.hThread);
    out.process = Handle(info.hProcess);
    out.pid = info.dwProcessId;
    return out;
}

Launched launch(const ServerLayout& layout, const ServerSettings& settings,
                const ServerOptions& options)
{
    return launchProgram(layout.exe(), layout.binDir(), ServerCommand::commandLine(layout, settings, options, false),
                         layout.logFile(settings.port), environmentFor(settings));
}

// Another server program (ServerProgram): its arguments as given, the
// application's environment as it is.
Launched launch(const ServerProgram& program)
{
    std::string line = "\"" + Paths::toNative(program.exe) + "\"";
    for (const std::string& argument : program.arguments)
        line += " " + ConsoleProgram::quoteArgument(argument);
    return launchProgram(program.exe, program.workingDir, line, program.logFile, std::wstring());
}
#else
// Starts the server in a session of its own -- it outlives the
// application, and a terminal's hang-up or Ctrl+C does not reach it --
// with its output and errors both in its log, emptied first as the
// server's start script does per start, and none of the application's
// other open files: `exe` with `arguments` (the program first) in `folder`.
Launched launchProgram(const std::string& exe, const std::string& folder, std::vector<std::string> arguments,
                       const std::string& logPath, std::vector<std::string> environment)
{
    Launched out;
    Paths::makePath(Paths::parentDir(logPath));
    int log = open(logPath.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (log < 0) {
        logWarning(lcServer) << "the server's log could not be written:" << loggablePath(logPath)
                             << systemMessage(errno);
        log = open("/dev/null", O_WRONLY | O_CLOEXEC);
    }
    if (log < 0) {
        out.error = "The server could not be started: " + systemMessage(errno) + ".";
        return out;
    }

    std::vector<char*> argv;
    for (std::string& argument : arguments)
        argv.push_back(argument.data());
    argv.push_back(nullptr);
    std::vector<char*> envp;
    for (std::string& entry : environment)
        envp.push_back(entry.data());
    envp.push_back(nullptr);

    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_addopen(&actions, 0, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_adddup2(&actions, log, 1);
    posix_spawn_file_actions_adddup2(&actions, log, 2);
    posix_spawn_file_actions_addchdir_np(&actions, folder.c_str());
    posix_spawn_file_actions_addclosefrom_np(&actions, 3);

    posix_spawnattr_t attributes;
    posix_spawnattr_init(&attributes);
    sigset_t none;
    sigemptyset(&none);
    sigset_t all;
    sigfillset(&all);
    posix_spawnattr_setsigmask(&attributes, &none);
    posix_spawnattr_setsigdefault(&attributes, &all);
    posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETSID | POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF);

    pid_t pid = 0;
    const int error = posix_spawn(&pid, exe.c_str(), &actions, &attributes, argv.data(), envp.data());
    posix_spawnattr_destroy(&attributes);
    posix_spawn_file_actions_destroy(&actions);
    close(log);
    if (error != 0) {
        out.error = "The server could not be started: " + systemMessage(error) + ".";
        return out;
    }
    // Our child, not yet collected: its pid cannot be anyone else's yet.
    const long fd = syscall(SYS_pidfd_open, pid, 0);
    if (fd < 0) {
        const int code = errno;
        kill(pid, SIGKILL);
        int status = 0;
        waitpid(pid, &status, 0);
        out.error = "The server could not be watched: " + systemMessage(code) + ".";
        return out;
    }
    out.process = Handle(ProcessRef(static_cast<int>(fd), pid, true));
    out.pid = pid;
    return out;
}

Launched launch(const ServerLayout& layout, const ServerSettings& settings,
                const ServerOptions& options)
{
    std::vector<std::string> arguments = ServerCommand::arguments(layout, settings, options, false);
    arguments.insert(arguments.begin(), layout.exe());
    return launchProgram(layout.exe(), layout.binDir(), std::move(arguments), layout.logFile(settings.port),
                         environmentFor(settings));
}

// Another server program (ServerProgram): its arguments as given, the
// application's environment as it is (no prompt path set: an empty
// settings' environment is the application's).
Launched launch(const ServerProgram& program)
{
    std::vector<std::string> arguments = program.arguments;
    arguments.insert(arguments.begin(), program.exe);
    return launchProgram(program.exe, program.workingDir, std::move(arguments), program.logFile,
                         environmentFor(ServerSettings()));
}
#endif

// The status of a server that is not running; how long the last start
// took is kept.
void makeStopped(ServerStatus& status)
{
    const double loadSeconds = status.loadSeconds;
    status = ServerStatus();
    status.loadSeconds = loadSeconds;
}

// Whether /slots says a slot is working; the server writes a bool.
int busySlots(const std::string& body)
{
    const nlohmann::json slots = nlohmann::json::parse(body, nullptr, false);
    if (!slots.is_array())
        return -1;
    int busy = 0;
    for (const nlohmann::json& slot : slots) {
        if (!slot.is_object())
            continue;
        const auto it = slot.find("is_processing");
        if (it != slot.end() && it->is_boolean() && it->get<bool>())
            ++busy;
    }
    return busy;
}

} // namespace

// ---------------------------------------------------------------------
// LoadProgress
// ---------------------------------------------------------------------

std::string serverStartReason(std::string_view logText)
{
    constexpr std::string_view kPrefix = "nibbler: ";
    constexpr std::string_view kDidNotStart = " did not start: ";
    // The server's notes of its progress, which are no reason.
    constexpr std::string_view kNotes[] = { "model files:", "vision", "built without src/vision", "engine,",
                                            "fake engine", "stopping" };
    std::vector<std::string> lines;
    for (const std::string& line : split(logText, '\n')) {
        std::string clean = trimmed(line);
        if (startsWith(clean, kPrefix))
            lines.push_back(clean.substr(kPrefix.size()));
    }
    std::string reason;
    for (auto it = lines.rbegin(); it != lines.rend() && reason.empty(); ++it) {
        const size_t at = it->find(kDidNotStart);
        if (at != std::string::npos)
            reason = it->substr(at + kDidNotStart.size());
    }
    for (auto it = lines.rbegin(); it != lines.rend() && reason.empty(); ++it) {
        const bool note = std::any_of(std::begin(kNotes), std::end(kNotes),
                                      [&](std::string_view n) { return startsWith(*it, n); });
        if (!note)
            reason = *it;
    }
    reason = trimmed(reason);
    // "placement check failed:" heads lines that follow it in the log.
    while (!reason.empty() && (reason.back() == ':' || reason.back() == ' '))
        reason.pop_back();
    if (reason.empty())
        return {};
    // A sentence's first word gets its capital; a name ("kern::...",
    // "--prompt-chunk") stays as it is.
    const size_t firstEnd = std::min(reason.find(' '), reason.size());
    if (std::all_of(reason.begin(), reason.begin() + static_cast<ptrdiff_t>(firstEnd),
                    [](char c) { return c >= 'a' && c <= 'z'; }))
        reason[0] = static_cast<char>(reason[0] - 'a' + 'A');
    if (reason.back() != '.' && reason.back() != '!' && reason.back() != '?')
        reason += '.';
    return reason;
}

LoadProgress::LoadProgress(int64_t expectedBytes, double previousSeconds)
    : m_expected(std::max<int64_t>(0, expectedBytes))
    , m_previous(previousSeconds > 0 ? previousSeconds : kDefaultLoadSeconds)
    , m_byTime(expectedBytes <= 0)
{
}

LoadProgress::Estimate LoadProgress::update(double seconds, int64_t readBytes)
{
    seconds = std::max(0.0, seconds);
    const auto raise = [this](double progress) {
        m_shown = std::max(m_shown, std::min(progress, kReadyLimit));
    };
    const auto enterReady = [this, seconds] {
        m_stage = Stage::Ready;
        m_readyAt = seconds;
        // Whatever the bar showed, the loading is over now.
        m_readyFrom = std::max(m_shown, kLoadShare);
        m_shown = m_readyFrom;
    };

    if (m_stage != Stage::Ready) {
        if (!m_byTime && readBytes < 0)
            m_byTime = true;
        if (!m_byTime && m_stage == Stage::Waiting) {
            // More than the configuration and the tokenizer, which come
            // first and are small: the model's files are being read.
            const int64_t begun = std::min<int64_t>(64ll << 20, std::max<int64_t>(1, m_expected / 100));
            // Long enough for the start-up before the loading -- the GPU's
            // own -- yet short against a whole start.
            const double grace = std::max(5.0, 0.3 * m_previous);
            if (readBytes >= begun) {
                m_stage = Stage::Loading;
                m_lastRead = readBytes;
                m_lastReadChange = seconds;
            } else if (seconds >= grace) {
                m_byTime = true;
            }
        }
        if (!m_byTime && m_stage == Stage::Loading) {
            if (readBytes != m_lastRead) {
                m_lastRead = readBytes;
                m_lastReadChange = seconds;
            }
            const double fraction = std::min(1.0, static_cast<double>(readBytes) / static_cast<double>(m_expected));
            const bool stalled = fraction >= 0.5 && seconds - m_lastReadChange >= kStallSeconds;
            if (fraction >= 1.0 || stalled)
                enterReady();
            else
                raise(kLoadShare * fraction);
        }
        if (m_byTime && m_stage != Stage::Ready) {
            m_stage = Stage::Loading;
            if (seconds >= m_previous)
                enterReady();
            else
                raise(kLoadShare * seconds / m_previous);
        }
    }
    if (m_stage == Stage::Ready) {
        // Towards the limit and never there: a tenth of the remainder goes
        // in the first few seconds, as long as the last start's tail took.
        const double tau = std::max(2.0, 0.15 * m_previous);
        raise(kReadyLimit - (kReadyLimit - m_readyFrom) * std::exp(-(seconds - m_readyAt) / tau));
    }

    Estimate estimate;
    estimate.progress = m_shown;
    estimate.phase = m_stage == Stage::Waiting ? kPhaseStarting
                   : m_stage == Stage::Loading ? kPhaseLoading
                                               : kPhaseReady;
    return estimate;
}

// ---------------------------------------------------------------------
// The worker
// ---------------------------------------------------------------------

namespace {

// A task for the worker, with the settings as they were when it was
// asked for: the worker never reads the main thread's members.
struct Command {
    int task = 0;
    uint64_t id = 0;
    ServerLayout layout;
    ServerSettings settings;
    ServerOptions options;
    // Another server program, started as it says rather than from the
    // layout and the settings (ServerProcess::setProgram()).
    std::optional<ServerProgram> program;
    int64_t expectedBytes = 0;
    double previousSeconds = 0;
    // How long a stop waits for the clean stop (ServerProcess::setCleanStopSeconds()).
    int cleanStopSeconds = ServerProcess::kCleanStopSeconds;

    // The server's log for `port`.
    std::string logFile(int port) const { return program ? program->logFile : layout.logFile(port); }
    // How long a start may take.
    int startTimeoutSeconds() const
    {
        return program && program->startTimeoutSeconds > 0 ? program->startTimeoutSeconds
                                                            : ServerProcess::kStartTimeoutSeconds;
    }
};

} // namespace

class ServerProcess::Worker
{
public:
    explicit Worker(ServerProcess* owner) : m_owner(owner)
    {
        m_wake = makeWake();
        m_thread = std::thread([this] { run(); });
    }

    ~Worker()
    {
        m_quit = true;
        signalWake(m_wake);
        if (m_thread.joinable())
            m_thread.join();
        closeWake(m_wake);
        // m_child closes with the object: the server goes on without us.
    }

    Worker(const Worker&) = delete;
    Worker& operator=(const Worker&) = delete;

    void push(Command command)
    {
        {
            std::lock_guard lock(m_mutex);
            m_queue.push_back(std::move(command));
            ++m_pending;
        }
        signalWake(m_wake);
    }

private:
    void run()
    {
        while (!m_quit) {
            Command command;
            {
                std::unique_lock lock(m_mutex);
                if (m_queue.empty()) {
                    lock.unlock();
                    waitWake(m_wake, -1);
                    continue;
                }
                command = std::move(m_queue.front());
                m_queue.pop_front();
                --m_pending;
            }
            switch (static_cast<Task>(command.task)) {
            case Task::Start: startServer(command); break;
            case Task::Stop: stopServer(command); break;
            case Task::Refresh: lookAgain(command); break;
            }
        }
    }

    // Whether the task at hand should give way: another one waits, or the
    // object is going.
    bool interrupted() const { return m_quit || m_pending > 0; }

    // Waits `ms`, or less when a task arrives. True when the task at hand
    // should give way.
    bool pause(int ms)
    {
        if (interrupted())
            return true;
        waitWake(m_wake, ms);
        return interrupted();
    }

    void publish(uint64_t id, std::function<void(ServerStatus&)> change)
    {
        ServerProcess* owner = m_owner;
        owner->postSelf([owner, id, change = std::move(change)] { owner->applyStatus(id, change); });
    }

    void fail(uint64_t id, const std::string& error, Pid pid = 0)
    {
        publish(id, [error, pid](ServerStatus& s) {
            makeStopped(s);
            s.state = ServerState::Failed;
            s.error = error;
            s.pid = static_cast<int>(pid);
        });
    }

    void forgetChildIfEnded()
    {
        if (m_child && hasEnded(m_child.h)) {
            m_child.reset();
            m_childPid = 0;
        }
    }

    void startServer(const Command& c)
    {
        const int port = c.settings.port;
        const std::string exe = c.program ? c.program->exe : c.layout.exe();
        if ((!c.program && c.layout.root.empty()) || exe.empty() || !Paths::isFile(exe)) {
            logWarning(lcServer) << "no server to start:" << loggablePath(exe) << "is missing";
            fail(c.id, format("The Nibbler server is not installed: there is no %s in %s.",
                              imageName(exe.empty() ? std::string(kServerExeName) : exe).c_str(),
                              Paths::toNative(c.program ? Paths::parentDir(exe) : c.layout.binDir()).c_str()));
            return;
        }
        forgetChildIfEnded();
        if (m_child) {
            // Ours from before, still there -- a stop that timed out: go
            // on with it rather than start a second one.
            resumeChild(c);
            return;
        }

        const PortOwners owners = portOwners(port);
        if (!owners.servers.empty()) {
            adopt(c, owners, port);
            return;
        }
        if (owners.other != 0) {
            const std::string who = describeProcess(owners.other);
            logWarning(lcServer) << format("port %d is in use by %s: not starting", port, who.c_str());
            fail(c.id, format("Port %d is in use by %s. Close that program, or give the server another port.",
                              port, who.c_str()));
            return;
        }
#ifndef _WIN32
        if (!c.program && startThroughService(c))
            return;
#endif
        if (c.program) {
            ServerProgram program = *c.program;
            if (program.resolve)
                program.resolve(program);
            launchChild(c, launch(program), program.commandForLog);
            return;
        }

        if (c.settings.w4 && !c.settings.w4File.empty() && !Paths::isFile(c.settings.w4File))
            logWarning(lcServer) << "the W4 file settings.json names is missing:" << loggablePath(c.settings.w4File)
                                 << "- the models folder's is used";
        if (!c.settings.modelDir.empty()) {
            std::error_code missing;
            if (!std::filesystem::is_directory(Paths::toFsPath(c.settings.modelDir), missing))
                logWarning(lcServer) << "the model folder settings.json names is missing:"
                                     << loggablePath(c.settings.modelDir) << "- the models folder's is used";
        }
        // What the server takes, asked of it now where the application has
        // not yet: an option it does not know would end it at once.
        ServerOptions options = c.options;
        if (!options.known) {
            std::string why;
            options = ServerOptions::probe(c.layout.exe(), &why);
            if (!options.known)
                logWarning(lcServer) << "the server's options could not be read (" << why
                                     << "); only the basic ones are passed";
        }
        // A server that sizes its cache without asking what the GPU can map
        // (no --plan) gets a cache of a set size where its own choice would
        // not fit; the settings saved stay as they are.
        ServerSettings settings = c.settings;
        if (const double gib = ServerMemory::legacyCacheGib(ServerMemory::read(), settings, options); gib > 0) {
            settings.kvGib = gib;
            logInfo(lcServer) << format("this server would take more conversation snapshots than the GPU can "
                                        "map here: started with a %s GiB cache (--kv-gib), which keeps them "
                                        "to 32",
                                        ServerCommand::numberText(gib).c_str());
        }
        for (const std::string& option : ServerCommand::leftOut(settings, options))
            logWarning(lcServer) << "this server does not take" << option << "- its setting is left out";
        const std::string promptK8 = ServerCommand::promptK8Value(settings);
        logInfo(lcServer) << "starting"
                          << loggablePath(ServerCommand::commandLine(c.layout, settings, options, true))
                          << (promptK8.empty() ? std::string() : "with NIBBLER_PROMPT_K8=" + promptK8);
        launchChild(c, launch(c.layout, settings, options), std::string());
    }

    // The launch's outcome taken on: this object's child from now on,
    // awaited until it answers. `line` the command line, where not logged
    // yet.
    void launchChild(const Command& c, Launched launched, const std::string& line)
    {
        const int port = c.settings.port;
        if (!line.empty())
            logInfo(lcServer) << "starting" << loggablePath(line);
        if (!launched.process) {
            logWarning(lcServer) << launched.error;
            fail(c.id, launched.error);
            return;
        }
        m_child = std::move(launched.process);
        m_childPid = launched.pid;
#ifndef _WIN32
        m_childService = false;
#endif
        m_childPort = port;
        m_childListen = c.settings.listen;
        m_childLaunched = Clock::now();
        logInfo(lcServer) << format("the server is starting (PID %lu), its log in",
                                    static_cast<unsigned long>(m_childPid))
                          << loggablePath(c.logFile(port));
        awaitReady(c, true);
    }

    // This object's own server, found still there by a later task: judged
    // by the port it was started with, whatever the settings say now.
    void resumeChild(const Command& c)
    {
        const PortOwners owners = portOwners(m_childPort);
        if (owners.serves(m_childPid)) {
            adopt(c, owners, m_childPort);
            return;
        }
        const Pid pid = m_childPid;
        logInfo(lcServer) << format("the server started earlier (PID %lu) is still loading",
                                    static_cast<unsigned long>(pid));
        publish(c.id, [pid](ServerStatus& s) {
            s.state = ServerState::Starting;
            s.loadProgress = std::max(0.0, s.loadProgress);
            s.phase = kPhaseLoading;
            s.error.clear();
            s.pid = static_cast<int>(pid);
            s.startedHere = true;
        });
        awaitReady(c, false);
    }

    // Waits for this object's own server to answer, with its progress
    // meanwhile. `fresh` for a start that began with the launch, whose
    // duration is the next start's estimate; one taken up later is not.
    void awaitReady(const Command& c, bool fresh)
    {
        const int port = m_childPort;
        const Pid pid = m_childPid;
        const std::string logPath = c.logFile(port);
        const std::string host = localHost(m_childListen);
        LoadProgress progress(c.expectedBytes, c.previousSeconds);
        double shown = -1;
        std::string phase;

        while (true) {
            // A stop takes over from here and ends the half-started
            // server; a closing application leaves it to load.
            if (interrupted())
                return;
            const double seconds = secondsSince(m_childLaunched);

            if (hasEnded(m_child.h)) {
                ExitCode code = 0;
#ifdef _WIN32
                exitCodeOf(m_child.h, &code);
                const std::string how = exitCodeText(code);
#else
                const bool known = exitCodeOf(m_child.h, &code) || (m_childService && serviceExit(pid, &code));
                const std::string how = known ? exitCodeText(code) : std::string("its exit code is in the journal");
#endif
                m_child.reset();
                m_childPid = 0;
                logWarning(lcServer) << "the server ended while starting," << how;
                fail(c.id, startFailureOf(format("The server stopped while it was starting (%s).", how.c_str()),
                                          logPath));
                return;
            }
            if (seconds >= c.startTimeoutSeconds()) {
                // Whatever it is doing, it holds the GPU's memory.
                logWarning(lcServer) << "the server did not answer within" << c.startTimeoutSeconds()
                                     << "s; ending it";
#ifndef _WIN32
                // The service's server through systemd, which would start it
                // again after a kill.
                if (!m_childService || !UserService::stop(nullptr))
#endif
                killProcess(m_child.h);
                waitForEnd(m_child.h, kStopTimeoutSeconds * 1000);
                m_child.reset();
                m_childPid = 0;
                fail(c.id, withLogTailOf(format("The server did not answer within %d s, and has been stopped.",
                                                c.startTimeoutSeconds()),
                                         logPath));
                return;
            }

            const int64_t read = bytesRead(m_child.h);
            const bool wasByTime = progress.byTime();
            const LoadProgress::Estimate estimate = progress.update(seconds, read);
            if (!wasByTime && progress.byTime())
                logInfo(lcServer) << "the server's reads do not show its progress; estimating it by time";
            if (estimate.phase != phase || estimate.progress - shown >= 0.005) {
                if (estimate.phase != phase)
                    logDebug(lcServer) << format("start: %s after %.1f s, %lld bytes read",
                                                 estimate.phase.c_str(), seconds,
                                                 static_cast<long long>(read));
                phase = estimate.phase;
                shown = estimate.progress;
                publish(c.id, [estimate, pid](ServerStatus& s) {
                    s.state = ServerState::Starting;
                    s.loadProgress = estimate.progress;
                    s.phase = estimate.phase;
                    s.error.clear();
                    s.pid = static_cast<int>(pid);
                    s.startedHere = true;
                });
            }

            // /health is asked only once the server listens: until then a
            // connection is refused, and Windows takes two seconds to say
            // so.
            const PortOwners owners = portOwners(port);
            if (!owners.known || owners.serves(pid)) {
                Http::Options options;
                options.timeoutMs = kRequestTimeoutMs;
                options.cancelled = [this] { return interrupted(); };
                const Http::Response health = Http::get(format("http://%s:%d/health", host.c_str(), port), options);
                if (health.status == 200) {
                    const double took = secondsSince(m_childLaunched);
                    logInfo(lcServer) << "the server answers on port" << port << "after"
                                      << format("%.1f", took) << "s";
                    publish(c.id, [pid, took, fresh](ServerStatus& s) {
                        s.state = ServerState::Running;
                        s.loadProgress = -1;
                        s.phase.clear();
                        s.error.clear();
                        s.pid = static_cast<int>(pid);
                        s.startedHere = true;
                        if (fresh)
                            s.loadSeconds = took;
                    });
                    watch(c, m_child.h, pid, port);
                    return;
                }
            }
            pause(kStartPollMs);
        }
    }

    // Takes a nibbler.exe found serving `port` as Running, and watches it.
    void adopt(const Command& c, const PortOwners& owners, int port)
    {
        // This object's own, where it is one of them.
        const bool ours = m_child && owners.serves(m_childPid);
        const Pid pid = ours ? m_childPid : owners.servers.front();
        logInfo(lcServer) << format("the server is running on port %d (PID %lu, started %s)", port,
                                    static_cast<unsigned long>(pid), ours ? "here" : "elsewhere");
        publish(c.id, [pid, ours](ServerStatus& s) {
            s.state = ServerState::Running;
            s.loadProgress = -1;
            s.phase.clear();
            s.error.clear();
            s.pid = static_cast<int>(pid);
            s.startedHere = ours;
        });
        if (ours) {
            watch(c, m_child.h, pid, port);
            return;
        }
#ifndef _WIN32
        // The service's server, started with the session: watched as this
        // object's own, so its end is told from the journal and a stop goes
        // through systemd.
        if (UserService::isFor(c.layout)) {
            const UserService::State service = UserService::query();
            if (service.running() && service.mainPid == pid) {
                if (Handle process = openProcess(pid, false)) {
                    logInfo(lcServer) << "it is nibbler.service's server";
                    m_child = std::move(process);
                    m_childPid = pid;
                    m_childService = true;
                    m_childSince = std::time(nullptr);
                    m_childPort = port;
                    m_childListen = c.settings.listen;
                    m_childLaunched = Clock::now();
                    watch(c, m_child.h, pid, port);
                    return;
                }
            }
        }
#endif
        // Without a handle -- another account's server -- the port is
        // watched instead.
        const Handle process = openProcess(pid, false);
        watch(c, process.h, pid, port);
    }

    // Until the server ends or another task comes. One that ends without
    // being asked to has failed: crashed, run out of memory, or been ended
    // by something else.
    void watch(const Command& c, ProcessRef process, Pid pid, int port)
    {
        while (true) {
            if (interrupted())
                return;
            bool ended = false;
            ExitCode code = 0;
            bool codeKnown = false;
            if (process) {
                const Woke woke = waitProcessOrWake(process, m_wake, -1);
                if (woke == Woke::Process) {
                    ended = true;
                    codeKnown = exitCodeOf(process, &code);
                } else if (woke != Woke::Wake) {
                    // A wait that cannot be made: the port tells instead.
                    process = nullptr;
                }
            } else {
                if (pause(1000))
                    return;
                const PortOwners owners = portOwners(port);
                ended = owners.known && !owners.serves(pid);
            }
            if (!ended)
                continue;

#ifndef _WIN32
            const bool service = m_child && pid == m_childPid && m_childService;
            if (!codeKnown && service)
                codeKnown = serviceExit(pid, &code);
#endif
            if (m_child && pid == m_childPid) {
                m_child.reset();
                m_childPid = 0;
            }
            const std::string how = codeKnown ? " (" + exitCodeText(code) + ")" : std::string();
            logWarning(lcServer) << format("the server on port %d ended by itself%s", port, how.c_str());
#ifdef _WIN32
            fail(c.id, withLogTail("The server stopped unexpectedly" + how + ".", c.logFile(port)));
#else
            const std::string what = "The server stopped unexpectedly" + how + ".";
            fail(c.id, service ? withTail(what, UserService::journalTail(m_childSince, 8))
                               : withLogTail(what, c.logFile(port)));
#endif
            return;
        }
    }

    // Waits for `process` to end, up to `ms`. Only a closing application
    // cuts it short: a task that arrives meanwhile waits its turn.
    bool waitForEnd(ProcessRef process, int ms)
    {
        const Clock::time_point deadline = Clock::now() + std::chrono::milliseconds(ms);
        while (!m_quit) {
            const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - Clock::now()).count();
            if (left <= 0)
                return hasEnded(process);
            const Woke woke = waitProcessOrWake(process, m_wake, static_cast<int>(left));
            if (woke == Woke::Process)
                return true;
            if (woke == Woke::Timeout)
                return false;
            if (woke == Woke::Failed)
                return hasEnded(process);
        }
        return false;
    }

    void stopServer(const Command& c)
    {
        const int port = c.settings.port;
        forgetChildIfEnded();
        const PortOwners owners = portOwners(port);
        std::vector<Pid> targets = owners.servers;
        // Ours too while it loads: it does not listen yet.
        if (m_child && !owners.serves(m_childPid))
            targets.push_back(m_childPid);
#ifndef _WIN32
        // The service's server is stopped through systemd, as stop-nibbler.sh
        // stops it, so systemd neither counts it as failed nor starts it
        // again; this installation's service, while it loads, too.
        const UserService::State service = UserService::query();
        const Pid serviceMain = service.running() ? service.mainPid : 0;
        if (serviceMain > 0 && std::find(targets.begin(), targets.end(), serviceMain) == targets.end()
            && UserService::isFor(c.layout))
            targets.push_back(serviceMain);
#endif

        if (targets.empty()) {
            if (owners.other != 0)
                logInfo(lcServer) << format("port %d belongs to %s, not to the server: nothing to stop",
                                            port, describeProcess(owners.other).c_str());
            else
                logInfo(lcServer) << "no server runs on port" << port;
            publish(c.id, makeStopped);
            return;
        }

        for (const Pid pid : targets) {
            const bool ours = m_child && pid == m_childPid;
            Handle opened;
            ProcessRef process = m_child.h;
            if (!ours) {
                opened = openProcess(pid, true);
                process = opened.h;
                if (!process) {
                    const std::string why = lastSystemMessage();
                    logWarning(lcServer) << format("the server (PID %lu) could not be stopped:",
                                                   static_cast<unsigned long>(pid))
                                         << why;
                    fail(c.id, format("The server (PID %lu) could not be stopped: %s.",
                                      static_cast<unsigned long>(pid), why.c_str()),
                         pid);
                    return;
                }
            }
            // Asked again of the handle that is about to end it: the PID
            // may have been given to another program since the table was
            // read, and nothing but the server is ever ended here.
            const std::string image = imagePath(process);
#ifdef _WIN32
            if (!isServerImage(image)) {
#else
            // The service's main process may still be its start script.
            const bool viaService = pid == serviceMain;
            if (!isServerImage(image) && !viaService) {
#endif
                logWarning(lcServer) << format("PID %lu is not the server now but",
                                               static_cast<unsigned long>(pid))
                                     << loggablePath(image) << "- left alone";
                continue;
            }
            logInfo(lcServer) << format("stopping the server on port %d (PID %lu)", port,
                                        static_cast<unsigned long>(pid));
#ifdef _WIN32
            // Its clean stop where it has one (the newer servers' stop
            // event), as its stop script asks for it: it ends the requests
            // and writes the conversations it keeps across a restart. Killed
            // where it has none, or has not ended in time; a closing
            // application leaves it to end by itself.
            bool ended = false;
            if (askToStop(pid)) {
                logInfo(lcServer) << "asked it for its clean stop (its stop event)";
                ended = waitForEnd(process, c.cleanStopSeconds * 1000);
                if (!ended && !m_quit)
                    logWarning(lcServer) << format("the server (PID %lu) did not end within %d s of its stop "
                                                   "event; killing it",
                                                   static_cast<unsigned long>(pid), c.cleanStopSeconds);
            }
            if (m_quit)
                return;
            if (!ended && !killProcess(process) && !hasEnded(process)) {
                const std::string why = lastSystemMessage();
#else
            // SIGTERM, the server's own way to stop (it ends the requests
            // and closes), as its stop script sends it, or systemd's stop,
            // which sends it; SIGKILL below where it does not end in time.
            std::string why;
            if (!askToEnd(process, viaService, &why) && !hasEnded(process)) {
#endif
                logWarning(lcServer) << format("the server (PID %lu) could not be stopped:",
                                               static_cast<unsigned long>(pid))
                                     << why;
                fail(c.id, format("The server (PID %lu) could not be stopped: %s.",
                                  static_cast<unsigned long>(pid), why.c_str()),
                     pid);
                return;
            }
#ifdef _WIN32
            if (!ended)
                ended = waitForEnd(process, kStopTimeoutSeconds * 1000);
            const int waited = kStopTimeoutSeconds;
#else
            // Its conversations kept across a restart may be on their way to
            // the disk: as long as on Windows before SIGKILL.
            bool ended = waitForEnd(process, c.cleanStopSeconds * 1000);
            if (!ended && !m_quit) {
                logWarning(lcServer) << format("the server (PID %d) did not end within %d s of SIGTERM; killing it",
                                               pid, c.cleanStopSeconds);
                killProcess(process);
                ended = waitForEnd(process, kKillWaitMs);
            }
            const int waited = c.cleanStopSeconds;
#endif
            if (!ended) {
                if (m_quit)
                    return;
                logWarning(lcServer) << format("the server (PID %lu) did not stop within %d s",
                                               static_cast<unsigned long>(pid), waited);
                fail(c.id, format("The server (PID %lu) did not stop within %d s.",
                                  static_cast<unsigned long>(pid), waited),
                     pid);
                return;
            }
            if (ours) {
                m_child.reset();
                m_childPid = 0;
            }
        }
        logInfo(lcServer) << "the server on port" << port << "has stopped";
        publish(c.id, makeStopped);
    }

    // A start's failure with the server's last words: its log, or the
    // journal for the service's server.
    std::string startFailureOf(const std::string& what, const std::string& logPath) const
    {
#ifndef _WIN32
        if (m_childService)
            return startFailureFrom(what, UserService::journalTail(m_childSince, kJournalLines));
#endif
        return startFailure(what, logPath);
    }

    std::string withLogTailOf(const std::string& what, const std::string& logPath) const
    {
#ifndef _WIN32
        if (m_childService)
            return withTail(what, UserService::journalTail(m_childSince, 8));
#endif
        return withLogTail(what, logPath);
    }

#ifndef _WIN32
    // nibbler.service, where it is this installation's: a server it is
    // starting already is taken up rather than started a second time, and
    // where the user has it start with the session (install.sh
    // --autostart) the start is the service's, as start-nibbler.sh
    // --service makes it. True when the start went to the service (or
    // failed there); false to start the server here.
    bool startThroughService(const Command& c)
    {
        if (!UserService::isFor(c.layout))
            return false;
        UserService::State service = UserService::query();
        if (!service.reachable)
            return false;
        const bool running = service.running();
        if (!running && !service.enabled())
            return false;
        const std::time_t since = std::time(nullptr);
        if (running) {
            logInfo(lcServer) << "nibbler.service is" << service.active
                              << "already: taking up its server rather than starting another";
        } else {
            logInfo(lcServer) << "starting the server as nibbler.service (systemctl --user start), as this "
                                 "installation starts it with the user's session";
            std::string why;
            if (!UserService::start(&why)) {
                logWarning(lcServer) << "nibbler.service could not be started:" << why;
                fail(c.id, format("The server's service could not be started: %s. Its output: journalctl --user "
                                  "-u nibbler.service",
                                  why.c_str()));
                return true;
            }
        }
        // Its main process is the server, once start-nibbler.sh has
        // replaced itself with it.
        const Clock::time_point asked = Clock::now();
        while (service.mainPid <= 0 && secondsSince(asked) * 1000 < kServiceStartWaitMs) {
            if (pause(100))
                return true;
            service = UserService::query();
            // Started and ended already.
            if (!service.running() && service.lastPid > 0)
                break;
        }
        Handle process = openProcess(service.mainPid, false);
        if (!process) {
            std::string what = "The server's service started no server.";
            if (service.lastPid > 0) {
                const std::string how = service.lastCode > 0
                    ? exitCodeText(service.lastCode == 1 ? service.lastStatus : -service.lastStatus)
                    : std::string("its exit code is in the journal");
                what = format("The server stopped while it was starting (%s).", how.c_str());
            }
            logWarning(lcServer) << "nibbler.service has no server process:" << what;
            fail(c.id, startFailureFrom(what, UserService::journalTail(since, kJournalLines)));
            return true;
        }
        m_child = std::move(process);
        m_childPid = service.mainPid;
        m_childService = true;
        m_childSince = since;
        m_childPort = c.settings.port;
        m_childListen = c.settings.listen;
        m_childLaunched = Clock::now();
        logInfo(lcServer) << format("the server is starting as nibbler.service (PID %d); its output is in the "
                                    "journal (journalctl --user -u nibbler.service)",
                                    m_childPid);
        awaitReady(c, !running);
        return true;
    }

    // How the service's last main process ended, where systemd has it for
    // `pid` (it may take a moment to collect it).
    bool serviceExit(Pid pid, ExitCode* code)
    {
        for (int tries = 0; tries < 10; ++tries) {
            const UserService::State service = UserService::query();
            if (service.lastPid == pid && service.lastCode > 0) {
                *code = service.lastCode == 1 ? service.lastStatus : -service.lastStatus;
                return true;
            }
            if (m_quit)
                break;
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        return false;
    }

    // Asks the server to end: through systemd where it is the service's,
    // else with SIGTERM. False with the reason.
    bool askToEnd(ProcessRef process, bool viaService, std::string* why)
    {
        if (viaService) {
            logInfo(lcServer) << "it is nibbler.service's server: stopping it through systemd (systemctl --user stop)";
            if (UserService::stop(why))
                return true;
            logWarning(lcServer) << "systemctl --user stop nibbler.service failed (" << *why << "); sending SIGTERM";
        }
        if (sendSignal(process, SIGTERM))
            return true;
        *why = lastSystemMessage();
        return false;
    }
#endif

    void lookAgain(const Command& c)
    {
        forgetChildIfEnded();
        if (m_child) {
            resumeChild(c);
            return;
        }
        const PortOwners owners = portOwners(c.settings.port);
        if (!owners.servers.empty()) {
            adopt(c, owners, c.settings.port);
            return;
        }
        // Nothing there: a running server has gone, and a failed one keeps
        // its reason until the next start.
        publish(c.id, [](ServerStatus& s) {
            if (s.state != ServerState::Failed)
                makeStopped(s);
        });
    }

    ServerProcess* m_owner;
    std::thread m_thread;
    Wake m_wake {};
    std::mutex m_mutex;
    std::deque<Command> m_queue;
    std::atomic<int> m_pending { 0 };
    std::atomic<bool> m_quit { false };

    // The worker thread's alone: the server this object started, while it
    // runs, and the port and address it was started with.
    Handle m_child;
    Pid m_childPid = 0;
    int m_childPort = 0;
    std::string m_childListen;
    Clock::time_point m_childLaunched;
#ifndef _WIN32
    // The server is nibbler.service's (started or taken up here), its
    // output in the journal since this time.
    bool m_childService = false;
    std::time_t m_childSince = 0;
#endif
};

// ---------------------------------------------------------------------
// ServerProcess
// ---------------------------------------------------------------------

// A /slots request on a thread of its own, joined once it is done.
struct ServerProcess::Query {
    std::thread thread;
    std::atomic<bool> done { false };

    ~Query()
    {
        if (thread.joinable())
            thread.join();
    }
};

ServerProcess::ServerProcess() = default;

ServerProcess::~ServerProcess()
{
    m_worker.reset();
    m_queries.clear();
}

void ServerProcess::setLayout(const ServerLayout& layout)
{
    m_layout = layout;
}

void ServerProcess::setSettings(const ServerSettings& settings)
{
    m_settings = settings;
}

void ServerProcess::setServerOptions(const ServerOptions& options)
{
    m_options = options;
}

void ServerProcess::setProgram(std::optional<ServerProgram> program)
{
    m_program = std::move(program);
}

void ServerProcess::setExpectedLoadBytes(int64_t bytes)
{
    m_expectedBytes = bytes;
}

void ServerProcess::setPreviousLoadSeconds(double seconds)
{
    m_previousSeconds = seconds;
}

void ServerProcess::setCleanStopSeconds(int seconds)
{
    m_cleanStopSeconds = seconds;
}

void ServerProcess::issue(Task task)
{
    Command command;
    command.task = static_cast<int>(task);
    command.id = ++m_lastCommand;
    command.layout = m_layout;
    command.settings = m_settings;
    command.options = m_options;
    command.program = m_program;
    command.expectedBytes = m_expectedBytes;
    command.previousSeconds = m_previousSeconds;
    command.cleanStopSeconds = m_cleanStopSeconds > 0 ? m_cleanStopSeconds : kCleanStopSeconds;
    // Made with the first task: an object that is never asked for one has
    // no thread.
    if (!m_worker)
        m_worker = std::make_unique<Worker>(this);
    m_worker->push(std::move(command));
}

void ServerProcess::start()
{
    const ServerState state = m_status.state;
    if (state == ServerState::Starting || state == ServerState::Running || state == ServerState::Stopping)
        return;
    issue(Task::Start);
    ServerStatus next;
    next.state = ServerState::Starting;
    next.loadProgress = 0;
    next.phase = kPhaseStarting;
    next.startedHere = true;
    next.loadSeconds = m_status.loadSeconds;
    setStatus(next);
}

void ServerProcess::stop()
{
    if (m_status.state == ServerState::Stopping)
        return;
    issue(Task::Stop);
    ServerStatus next = m_status;
    next.state = ServerState::Stopping;
    next.loadProgress = -1;
    next.phase = kPhaseStopping;
    next.error.clear();
    setStatus(next);
}

void ServerProcess::refresh()
{
    const ServerState state = m_status.state;
    if (state == ServerState::Starting || state == ServerState::Stopping)
        return;
    issue(Task::Refresh);
}

void ServerProcess::applyStatus(uint64_t command, const std::function<void(ServerStatus&)>& change)
{
    // The main thread moved on -- a stop asked for while the start's last
    // progress was on its way -- and the newer task has the say.
    if (command != m_lastCommand)
        return;
    ServerStatus next = m_status;
    change(next);
    setStatus(next);
}

void ServerProcess::setStatus(const ServerStatus& status)
{
    if (status == m_status)
        return;
    m_status = status;
    statusChanged.emit(m_status);
}

void ServerProcess::queryBusy(std::function<void(int busySlots)> done)
{
    for (auto it = m_queries.begin(); it != m_queries.end();) {
        if ((*it)->done)
            it = m_queries.erase(it);
        else
            ++it;
    }

    const std::string url = format("http://%s:%d/slots", localHost(m_settings.listen).c_str(), m_settings.port);
    const std::string apiKey = m_settings.apiKey;
    auto query = std::make_unique<Query>();
    Query* q = query.get();
    // The thread does not touch this object: `done` is posted with the
    // object's lifetime flag, and the object joins the thread when it goes.
    q->thread = std::thread([q, url, apiKey, alive = lifetime(), done = std::move(done)] {
        Http::Options options;
        options.timeoutMs = kRequestTimeoutMs;
        if (!apiKey.empty())
            options.headers.push_back({ "Authorization", "Bearer " + apiKey });
        const Http::Response response = Http::get(url, options);
        const int busy = response.ok() ? busySlots(response.body) : -1;
        MainThread::post([alive, done, busy] {
            if (*alive && done)
                done(busy);
        });
        q->done = true;
    });
    m_queries.push_back(std::move(query));
}

} // namespace nibbler
