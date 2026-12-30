#include "ServerProcess.h"

#include "core/MainThread.h"
#include "core/logging/LogCategories.h"
#include "core/utils/Paths.h"
#include "core/utils/StringUtils.h"
#include "core/utils/WideString.h"
#include "net/HttpClient.h"
#include "server/ConsoleProgram.h"

#include <algorithm>
#include <atomic>
#include <chrono>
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

#include <cerrno>
#include <csignal>
#include <cstring>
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
// The worker's timing
// ---------------------------------------------------------------------

// Between two looks at a starting server: whether it listens yet.
constexpr int kStartPollMs = 50;
// For one request of /health on this PC.
constexpr int kRequestTimeoutMs = 2000;
// Whether `path` is the program `exe`, whatever each is spelled like.
bool isSameProgram(const std::string& path, const std::string& exe)
{
    if (path.empty() || exe.empty())
        return false;
    std::error_code error;
    return ServerLayout::same(path, exe)
        || (std::filesystem::equivalent(Paths::toFsPath(path), Paths::toFsPath(exe), error) && !error);
}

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
    if (toLower(imageName(path)) == kServerExeName)
        return format("another server, %s (PID %lu)", path.c_str(), number);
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
    // This installation's servers listening on it.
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

PortOwners portOwners(int port, const std::string& exe)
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
        if (isSameProgram(imagePathOf(pid), exe))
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

// Ends it at once.
bool killProcess(ProcessRef process)
{
    return TerminateProcess(process, 1) != FALSE;
}

// Asks the server `pid` for its clean stop: its event, which this logon
// session's programs alone can set. False where it has none.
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
    const std::string path = imagePathOf(pid);
    std::string name = imageName(path);
    if (name == kServerExeName)
        return format("another server, %s (PID %d)", path.c_str(), pid);
    if (name.empty() && Paths::readFile(format("/proc/%d/comm", pid), &name))
        name = trimmed(name);
    if (name.empty())
        return format("another program (PID %d)", pid);
    return format("%s (PID %d)", name.c_str(), pid);
}

// Who listens on a port, on any of this machine's addresses, IPv4 or IPv6.
struct PortOwners {
    // This installation's servers listening on it.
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

PortOwners portOwners(int port, const std::string& exe)
{
    PortOwners owners;
    std::vector<int> pids = ProcessTable::listeners(port, &owners.known);
    std::sort(pids.begin(), pids.end());
    pids.erase(std::unique(pids.begin(), pids.end()), pids.end());
    for (const int pid : pids) {
        if (pid > 0 && isSameProgram(imagePathOf(pid), exe))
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


// A start that ended: the server's own reason first, where its log has
// one, then what was seen and the log's last lines.
std::string startFailure(const std::string& what, const std::string& logPath)
{
    const std::string log = logTail(logPath, 40);
    const std::string reason = serverStartReason(log);
    const std::string text = withTail(what, lastLines(log, 8));
    return reason.empty() ? text : reason + "\n\n" + text;
}

struct Launched {
    Handle process;
    Pid pid = 0;
    std::string error;
};

// Starts the server without a window, its output and errors both in its
// log, emptied first.
#ifdef _WIN32
Launched launch(const ServerLayout& layout, bool loadModel)
{
    const std::string logPath = layout.logFile();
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

    const std::wstring exe = toWide(Paths::toNative(layout.exe()));
    const std::wstring folder = toWide(Paths::toNative(layout.binDir()));
    std::wstring line = toWide(ConsoleProgram::quoteArgument(Paths::toNative(layout.exe())) + " --settings "
                               + ConsoleProgram::quoteArgument(Paths::toNative(layout.settingsFile()))
                               + (loadModel ? "" : " --no-load-at-start"));
    const DWORD flags = CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT;
    PROCESS_INFORMATION info = {};
    // Out of the application's job, where it has one and lets go: the
    // server outlives the application, and a job that ends its processes
    // with it would take the server along. A job that does not let go
    // keeps it.
    BOOL started = CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, TRUE,
                                  flags | CREATE_BREAKAWAY_FROM_JOB, nullptr,
                                  folder.c_str(), &startup.StartupInfo, &info);
    if (!started && GetLastError() == ERROR_ACCESS_DENIED)
        started = CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, TRUE, flags,
                                 nullptr, folder.c_str(), &startup.StartupInfo, &info);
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

#else
// Starts the server in a session of its own -- it outlives the
// application, and a terminal's hang-up or Ctrl+C does not reach it --
// with its output and errors both in its log, emptied first, and none of
// the application's other open files.
Launched launch(const ServerLayout& layout, bool loadModel)
{
    Launched out;
    const std::string logPath = layout.logFile();
    const std::string exe = layout.exe();
    const std::string folder = layout.binDir();
    std::vector<std::string> arguments { exe, "--settings", layout.settingsFile() };
    if (!loadModel)
        arguments.push_back("--no-load-at-start");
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
    const int error = posix_spawn(&pid, exe.c_str(), &actions, &attributes, argv.data(), environ);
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

#endif

} // namespace

std::string serverStartReason(std::string_view logText)
{
    constexpr std::string_view kPrefix = "error: ";
    std::string reason;
    for (const std::string& line : split(logText, '\n')) {
        const std::string clean = trimmed(line);
        if (startsWith(clean, kPrefix))
            reason = trimmed(std::string_view(clean).substr(kPrefix.size()));
    }
    return asSentence(std::move(reason));
}

// ---------------------------------------------------------------------
// The worker
// ---------------------------------------------------------------------

namespace {

// A task for the worker, with everything as it was when it was asked for:
// the worker never reads the main thread's members.
struct Command {
    int task = 0;
    uint64_t id = 0;
    ServerLayout layout;
    ServerEndpoint endpoint;
    bool loadModel = true;
    int cleanStopSeconds = ServerProcess::kCleanStopSeconds;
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

    void publish(uint64_t id, const ServerStatus& status)
    {
        ServerProcess* owner = m_owner;
        owner->postSelf([owner, id, status] { owner->applyStatus(id, [&status](ServerStatus& s) { s = status; }); });
    }

    void fail(uint64_t id, const std::string& error, Pid pid = 0)
    {
        ServerStatus status;
        status.state = ServerState::Failed;
        status.error = error;
        status.pid = static_cast<int>(pid);
        publish(id, status);
    }

    void stopped(uint64_t id) { publish(id, ServerStatus()); }

    void running(uint64_t id, Pid pid, bool here)
    {
        ServerStatus status;
        status.state = ServerState::Running;
        status.pid = static_cast<int>(pid);
        status.startedHere = here;
        publish(id, status);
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
        const std::string exe = c.layout.exe();
        if (c.layout.root.empty() || !Paths::isFile(exe)) {
            fail(c.id, "The server is not installed: there is no " + Paths::toNative(exe) + ".");
            return;
        }
        forgetChildIfEnded();
        if (m_child) {
            // Ours from before, still there after a stop that timed out:
            // go on with it rather than start a second one.
            awaitReady(c);
            return;
        }
        const PortOwners owners = portOwners(c.endpoint.port, exe);
        if (!owners.servers.empty()) {
            adopt(c, owners);
            return;
        }
        if (owners.other != 0) {
            const std::string who = describeProcess(owners.other);
            logWarning(lcServer) << format("port %d is in use by", c.endpoint.port) << loggablePath(who);
            fail(c.id, format("Port %d is in use by %s. Close that program, or give the server another port.",
                              c.endpoint.port, who.c_str()));
            return;
        }
        Launched launched = launch(c.layout, c.loadModel);
        if (!launched.process) {
            logWarning(lcServer) << launched.error;
            fail(c.id, launched.error);
            return;
        }
        m_child = std::move(launched.process);
        m_childPid = launched.pid;
        logInfo(lcServer) << format("the server is starting (PID %lu), its log in",
                                    static_cast<unsigned long>(m_childPid))
                          << loggablePath(c.layout.logFile());
        ServerStatus status;
        status.state = ServerState::Starting;
        status.pid = static_cast<int>(m_childPid);
        status.startedHere = true;
        publish(c.id, status);
        awaitReady(c);
    }

    // Waits for this object's own server to answer.
    void awaitReady(const Command& c)
    {
        const Pid pid = m_childPid;
        const std::string logPath = c.layout.logFile();
        const Clock::time_point began = Clock::now();
        while (true) {
            if (interrupted())
                return;
            if (hasEnded(m_child.h)) {
                ExitCode code = 0;
                const std::string how = exitCodeOf(m_child.h, &code) ? " (" + exitCodeText(code) + ")" : std::string();
                m_child.reset();
                m_childPid = 0;
                logWarning(lcServer) << "the server ended while starting" + how;
                fail(c.id, startFailure("The server stopped while it was starting" + how + ".", logPath));
                return;
            }
            if (secondsSince(began) >= kStartTimeoutSeconds) {
                logWarning(lcServer) << "the server did not answer in time; ending it";
                killProcess(m_child.h);
                waitForEnd(m_child.h, kKillWaitSeconds * 1000);
                m_child.reset();
                m_childPid = 0;
                fail(c.id, startFailure(format("The server did not answer within %d s, and has been stopped.",
                                               kStartTimeoutSeconds),
                                        logPath));
                return;
            }
            // Asked only once it listens: until then a connection is
            // refused, and Windows takes two seconds to say so.
            const PortOwners owners = portOwners(c.endpoint.port, c.layout.exe());
            if (!owners.known || owners.serves(pid)) {
                Http::Options options;
                options.timeoutMs = kRequestTimeoutMs;
                options.cancelled = [this] { return interrupted(); };
                if (Http::get(c.endpoint.url("/health"), options).status != 0) {
                    logInfo(lcServer) << format("the server answers on port %d after %.1f s", c.endpoint.port,
                                                secondsSince(began));
                    running(c.id, pid, true);
                    watch(c, m_child.h, pid);
                    return;
                }
            }
            pause(kStartPollMs);
        }
    }

    // Takes this installation's server found on the port as Running, and
    // watches it.
    void adopt(const Command& c, const PortOwners& owners)
    {
        const bool ours = m_child && owners.serves(m_childPid);
        const Pid pid = ours ? m_childPid : owners.servers.front();
        logInfo(lcServer) << format("the server runs on port %d (PID %lu, started %s)", c.endpoint.port,
                                    static_cast<unsigned long>(pid), ours ? "here" : "elsewhere");
        running(c.id, pid, ours);
        if (ours) {
            watch(c, m_child.h, pid);
            return;
        }
        // Without a handle -- another account's -- the port is watched
        // instead.
        const Handle process = openProcess(pid, false);
        watch(c, process.h, pid);
    }

    // Until the server ends or another task comes. One that ends without
    // being asked to has failed.
    void watch(const Command& c, ProcessRef process, Pid pid)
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
                const PortOwners owners = portOwners(c.endpoint.port, c.layout.exe());
                ended = owners.known && !owners.serves(pid);
            }
            if (!ended)
                continue;
            if (m_child && pid == m_childPid) {
                m_child.reset();
                m_childPid = 0;
            }
            // Its clean stop, asked for by someone else: the stop script,
            // say.
            if (codeKnown && code == 0) {
                logInfo(lcServer) << "the server was stopped from elsewhere";
                stopped(c.id);
                return;
            }
            const std::string how = codeKnown ? " (" + exitCodeText(code) + ")" : std::string();
            logWarning(lcServer) << "the server ended by itself" + how;
            fail(c.id, startFailure("The server stopped unexpectedly" + how + ".", c.layout.logFile()));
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
        forgetChildIfEnded();
        const PortOwners owners = portOwners(c.endpoint.port, c.layout.exe());
        std::vector<Pid> targets = owners.servers;
        // Ours too while it does not listen yet.
        if (m_child && !owners.serves(m_childPid))
            targets.push_back(m_childPid);
        for (const Pid pid : targets) {
            const unsigned long number = static_cast<unsigned long>(pid);
            const bool ours = m_child && pid == m_childPid;
            Handle opened;
            ProcessRef process = m_child.h;
            if (!ours) {
                opened = openProcess(pid, true);
                process = opened.h;
                if (!process) {
                    fail(c.id, format("The server (PID %lu) could not be stopped: %s.", number,
                                      lastSystemMessage().c_str()),
                         pid);
                    return;
                }
                // Asked again of the handle that is about to end it: the
                // PID may be another program's by now.
                if (!isSameProgram(imagePath(process), c.layout.exe()))
                    continue;
            }
            logInfo(lcServer) << format("stopping the server on port %d (PID %lu)", c.endpoint.port, number);
#ifdef _WIN32
            bool ended = askToStop(pid) && waitForEnd(process, c.cleanStopSeconds * 1000);
#else
            bool ended = sendSignal(process, SIGTERM) && waitForEnd(process, c.cleanStopSeconds * 1000);
#endif
            if (m_quit)
                return;
            if (!ended) {
                logWarning(lcServer) << format("the server (PID %lu) did not end when asked to; ending it", number);
                killProcess(process);
                ended = waitForEnd(process, kKillWaitSeconds * 1000);
            }
            if (m_quit)
                return;
            if (!ended) {
                fail(c.id, format("The server (PID %lu) could not be stopped.", number), pid);
                return;
            }
            if (ours) {
                m_child.reset();
                m_childPid = 0;
            }
        }
        logInfo(lcServer) << (targets.empty() ? "no server runs here" : "the server has stopped");
        stopped(c.id);
    }

    void lookAgain(const Command& c)
    {
        forgetChildIfEnded();
        if (m_child) {
            awaitReady(c);
            return;
        }
        const PortOwners owners = portOwners(c.endpoint.port, c.layout.exe());
        if (!owners.servers.empty()) {
            adopt(c, owners);
            return;
        }
        ServerProcess* owner = m_owner;
        const uint64_t id = c.id;
        owner->postSelf([owner, id] {
            owner->applyStatus(id, [](ServerStatus& s) {
                if (s.state != ServerState::Failed)
                    s = ServerStatus();
            });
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
    // runs.
    Handle m_child;
    Pid m_childPid = 0;
};

// ---------------------------------------------------------------------
// ServerProcess
// ---------------------------------------------------------------------

ServerProcess::ServerProcess() = default;

ServerProcess::~ServerProcess()
{
    m_worker.reset();
}

void ServerProcess::issue(Task task)
{
    Command command;
    command.task = static_cast<int>(task);
    command.id = ++m_lastCommand;
    command.layout = m_layout;
    command.endpoint = { ServerEndpoint::localHost(m_settings.host), m_settings.port, m_settings.apiKey };
    command.loadModel = m_loadModel;
    command.cleanStopSeconds = m_cleanStopSeconds > 0 ? m_cleanStopSeconds : kCleanStopSeconds;
    // Made with the first task: an object that is never asked for one has
    // no thread.
    if (!m_worker)
        m_worker = std::make_unique<Worker>(this);
    m_worker->push(std::move(command));
}

void ServerProcess::start(bool loadModel)
{
    const ServerState state = m_status.state;
    if (state == ServerState::Starting || state == ServerState::Running || state == ServerState::Stopping)
        return;
    m_loadModel = loadModel;
    issue(Task::Start);
    ServerStatus next;
    next.state = ServerState::Starting;
    next.startedHere = true;
    setStatus(next);
}

void ServerProcess::stop()
{
    if (m_status.state == ServerState::Stopping)
        return;
    issue(Task::Stop);
    ServerStatus next = m_status;
    next.state = ServerState::Stopping;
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
    // The main thread moved on, and the newer task has the say.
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

} // namespace nibbler
