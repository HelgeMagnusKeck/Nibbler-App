#include "ServerProcess.h"

#include "core/MainThread.h"
#include "core/logging/LogCategories.h"
#include "core/utils/Paths.h"
#include "core/utils/StringUtils.h"
#include "core/utils/WideString.h"
#include "net/HttpClient.h"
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

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2ipdef.h>
#include <windows.h>
#include <iphlpapi.h>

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
constexpr DWORD kStartPollMs = 200;
// For one request of /health or /slots on this PC.
constexpr int kRequestTimeoutMs = 2000;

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

std::string withLogTail(std::string what, const std::string& logPath)
{
    const std::string tail = logTail(logPath);
    if (!tail.empty())
        what += "\n\nThe server's log ends with:\n" + tail;
    return what;
}

// A start that ended: the server's own reason first, where its log has
// one -- looked for further up than the tail shown, as the notes a log
// written at the end may come after it -- then what was seen and the
// log's last lines.
std::string startFailure(const std::string& what, const std::string& logPath)
{
    std::string reason = serverStartReason(logTail(logPath, 40));
    const std::string text = withLogTail(what, logPath);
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

// The environment the server starts with: the application's own, with
// NIBBLER_PROMPT_K8 set where the settings choose the prompt path
// (ServerCommand::promptK8Value()). Empty where nothing changes, for the
// application's own to be inherited as it is.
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
    DWORD pid = 0;
    std::string error;
};

// Starts the server without a window, its output and errors both in its
// log, emptied first as the server's start script does per start.
Launched launch(const ServerLayout& layout, const ServerSettings& settings,
                const ServerOptions& options)
{
    Launched out;
    SECURITY_ATTRIBUTES inheritable = { sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE };

    const std::string logPath = layout.logFile(settings.port);
    Paths::makePath(layout.logsDir());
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
    std::wstring line = toWide(ServerCommand::commandLine(layout, settings, options, false));
    std::wstring environment = environmentFor(settings);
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
    int64_t expectedBytes = 0;
    double previousSeconds = 0;
};

} // namespace

class ServerProcess::Worker
{
public:
    explicit Worker(ServerProcess* owner) : m_owner(owner)
    {
        // Auto-reset: every wait below checks for a command after it wakes,
        // so a signal one of them takes is never lost to the others.
        m_wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        m_thread = std::thread([this] { run(); });
    }

    ~Worker()
    {
        m_quit = true;
        SetEvent(m_wake);
        if (m_thread.joinable())
            m_thread.join();
        CloseHandle(m_wake);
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
        SetEvent(m_wake);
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
                    WaitForSingleObject(m_wake, INFINITE);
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
    bool pause(DWORD ms)
    {
        if (interrupted())
            return true;
        WaitForSingleObject(m_wake, ms);
        return interrupted();
    }

    void publish(uint64_t id, std::function<void(ServerStatus&)> change)
    {
        ServerProcess* owner = m_owner;
        owner->postSelf([owner, id, change = std::move(change)] { owner->applyStatus(id, change); });
    }

    void fail(uint64_t id, const std::string& error, DWORD pid = 0)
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
        if (m_child && WaitForSingleObject(m_child.h, 0) == WAIT_OBJECT_0) {
            m_child.reset();
            m_childPid = 0;
        }
    }

    void startServer(const Command& c)
    {
        const int port = c.settings.port;
        if (c.layout.root.empty() || !Paths::isFile(c.layout.exe())) {
            logWarning(lcServer) << "no server to start:" << loggablePath(c.layout.exe()) << "is missing";
            fail(c.id, format("The Nibbler server is not installed: there is no nibbler.exe in %s.",
                              Paths::toNative(c.layout.binDir()).c_str()));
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

        if (!c.settings.w4File.empty() && !Paths::isFile(c.settings.w4File))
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
        Launched launched = launch(c.layout, settings, options);
        if (!launched.process) {
            logWarning(lcServer) << launched.error;
            fail(c.id, launched.error);
            return;
        }
        m_child = std::move(launched.process);
        m_childPid = launched.pid;
        m_childPort = port;
        m_childListen = c.settings.listen;
        m_childLaunched = Clock::now();
        logInfo(lcServer) << format("the server is starting (PID %lu), its log in",
                                    static_cast<unsigned long>(m_childPid))
                          << loggablePath(c.layout.logFile(port));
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
        const DWORD pid = m_childPid;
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
        const DWORD pid = m_childPid;
        const std::string logPath = c.layout.logFile(port);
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

            if (WaitForSingleObject(m_child.h, 0) == WAIT_OBJECT_0) {
                DWORD code = 0;
                GetExitCodeProcess(m_child.h, &code);
                m_child.reset();
                m_childPid = 0;
                logWarning(lcServer) << "the server ended while starting," << exitCodeText(code);
                fail(c.id, startFailure(format("The server stopped while it was starting (%s).",
                                               exitCodeText(code).c_str()),
                                        logPath));
                return;
            }
            if (seconds >= kStartTimeoutSeconds) {
                // Whatever it is doing, it holds the GPU's memory.
                logWarning(lcServer) << "the server did not answer within" << kStartTimeoutSeconds
                                     << "s; ending it";
                TerminateProcess(m_child.h, 1);
                waitForEnd(m_child.h, kStopTimeoutSeconds * 1000);
                m_child.reset();
                m_childPid = 0;
                fail(c.id, withLogTail(format("The server did not answer within %d s, and has been stopped.",
                                              kStartTimeoutSeconds),
                                       logPath));
                return;
            }

            IO_COUNTERS io = {};
            const int64_t read = GetProcessIoCounters(m_child.h, &io)
                ? static_cast<int64_t>(io.ReadTransferCount)
                : -1;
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
        const DWORD pid = ours ? m_childPid : owners.servers.front();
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
        // Without a handle -- another account's server -- the port is
        // watched instead.
        const Handle process(OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
        watch(c, process.h, pid, port);
    }

    // Until the server ends or another task comes. One that ends without
    // being asked to has failed: crashed, run out of memory, or been ended
    // by something else.
    void watch(const Command& c, HANDLE process, DWORD pid, int port)
    {
        while (true) {
            if (interrupted())
                return;
            bool ended = false;
            DWORD code = 0;
            bool codeKnown = false;
            if (process) {
                HANDLE handles[] = { process, m_wake };
                const DWORD woke = WaitForMultipleObjects(2, handles, FALSE, INFINITE);
                if (woke == WAIT_OBJECT_0) {
                    ended = true;
                    codeKnown = GetExitCodeProcess(process, &code) != FALSE;
                } else if (woke != WAIT_OBJECT_0 + 1) {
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

            if (m_child && pid == m_childPid) {
                m_child.reset();
                m_childPid = 0;
            }
            const std::string how = codeKnown ? " (" + exitCodeText(code) + ")" : std::string();
            logWarning(lcServer) << format("the server on port %d ended by itself%s", port, how.c_str());
            fail(c.id, withLogTail("The server stopped unexpectedly" + how + ".", c.layout.logFile(port)));
            return;
        }
    }

    // Waits for `process` to end, up to `ms`. Only a closing application
    // cuts it short: a task that arrives meanwhile waits its turn.
    bool waitForEnd(HANDLE process, DWORD ms)
    {
        const Clock::time_point deadline = Clock::now() + std::chrono::milliseconds(ms);
        while (!m_quit) {
            const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - Clock::now()).count();
            if (left <= 0)
                return WaitForSingleObject(process, 0) == WAIT_OBJECT_0;
            HANDLE handles[] = { process, m_wake };
            const DWORD woke = WaitForMultipleObjects(2, handles, FALSE, static_cast<DWORD>(left));
            if (woke == WAIT_OBJECT_0)
                return true;
            if (woke == WAIT_TIMEOUT)
                return false;
            if (woke == WAIT_FAILED)
                return WaitForSingleObject(process, 0) == WAIT_OBJECT_0;
        }
        return false;
    }

    void stopServer(const Command& c)
    {
        const int port = c.settings.port;
        forgetChildIfEnded();
        const PortOwners owners = portOwners(port);
        std::vector<DWORD> targets = owners.servers;
        // Ours too while it loads: it does not listen yet.
        if (m_child && !owners.serves(m_childPid))
            targets.push_back(m_childPid);

        if (targets.empty()) {
            if (owners.other != 0)
                logInfo(lcServer) << format("port %d belongs to %s, not to the server: nothing to stop",
                                            port, describeProcess(owners.other).c_str());
            else
                logInfo(lcServer) << "no server runs on port" << port;
            publish(c.id, makeStopped);
            return;
        }

        for (const DWORD pid : targets) {
            const bool ours = m_child && pid == m_childPid;
            Handle opened;
            HANDLE process = m_child.h;
            if (!ours) {
                opened = Handle(OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION,
                                            FALSE, pid));
                process = opened.h;
                if (!process) {
                    const std::string why = systemMessage(GetLastError());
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
            if (!isServerImage(image)) {
                logWarning(lcServer) << format("PID %lu is not the server now but",
                                               static_cast<unsigned long>(pid))
                                     << loggablePath(image) << "- left alone";
                continue;
            }
            logInfo(lcServer) << format("stopping the server on port %d (PID %lu)", port,
                                        static_cast<unsigned long>(pid));
            // The server has no gentler way to be stopped; its own stop
            // script ends it the same way.
            if (!TerminateProcess(process, 1) && WaitForSingleObject(process, 0) != WAIT_OBJECT_0) {
                const std::string why = systemMessage(GetLastError());
                logWarning(lcServer) << format("the server (PID %lu) could not be stopped:",
                                               static_cast<unsigned long>(pid))
                                     << why;
                fail(c.id, format("The server (PID %lu) could not be stopped: %s.",
                                  static_cast<unsigned long>(pid), why.c_str()),
                     pid);
                return;
            }
            if (!waitForEnd(process, kStopTimeoutSeconds * 1000)) {
                if (m_quit)
                    return;
                logWarning(lcServer) << format("the server (PID %lu) did not stop within %d s",
                                               static_cast<unsigned long>(pid), kStopTimeoutSeconds);
                fail(c.id, format("The server (PID %lu) did not stop within %d s.",
                                  static_cast<unsigned long>(pid), kStopTimeoutSeconds),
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
    HANDLE m_wake = nullptr;
    std::mutex m_mutex;
    std::deque<Command> m_queue;
    std::atomic<int> m_pending { 0 };
    std::atomic<bool> m_quit { false };

    // The worker thread's alone: the server this object started, while it
    // runs, and the port and address it was started with.
    Handle m_child;
    DWORD m_childPid = 0;
    int m_childPort = 0;
    std::string m_childListen;
    Clock::time_point m_childLaunched;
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

void ServerProcess::setExpectedLoadBytes(int64_t bytes)
{
    m_expectedBytes = bytes;
}

void ServerProcess::setPreviousLoadSeconds(double seconds)
{
    m_previousSeconds = seconds;
}

void ServerProcess::issue(Task task)
{
    Command command;
    command.task = static_cast<int>(task);
    command.id = ++m_lastCommand;
    command.layout = m_layout;
    command.settings = m_settings;
    command.options = m_options;
    command.expectedBytes = m_expectedBytes;
    command.previousSeconds = m_previousSeconds;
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
