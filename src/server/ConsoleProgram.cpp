#include "ConsoleProgram.h"

#include "core/utils/Paths.h"
#include "core/utils/StringUtils.h"
#include "core/utils/WideString.h"

#include <algorithm>
#include <chrono>
#include <memory>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;
#endif

namespace nibbler::ConsoleProgram {

#ifdef _WIN32
namespace {

// A kernel handle, closed with the object.
class OwnedHandle
{
public:
    OwnedHandle() = default;
    explicit OwnedHandle(HANDLE handle) : m_handle(handle) {}
    ~OwnedHandle() { close(); }
    OwnedHandle(const OwnedHandle&) = delete;
    OwnedHandle& operator=(const OwnedHandle&) = delete;

    HANDLE get() const { return m_handle; }
    HANDLE* out() { return &m_handle; }
    bool isValid() const { return m_handle && m_handle != INVALID_HANDLE_VALUE; }
    void close()
    {
        if (isValid())
            CloseHandle(m_handle);
        m_handle = nullptr;
    }

private:
    HANDLE m_handle = nullptr;
};

std::string describe(DWORD error)
{
    switch (error) {
    case ERROR_FILE_NOT_FOUND:
    case ERROR_PATH_NOT_FOUND: return "the program was not found";
    case ERROR_ACCESS_DENIED: return "access was denied";
    case ERROR_DIRECTORY: return "the folder to run it in does not exist";
    case ERROR_BAD_EXE_FORMAT: return "it is not a program this PC can run";
    default: return format("system error %lu", static_cast<unsigned long>(error));
    }
}

// Reads whatever the pipe holds without waiting for more, keeping up to
// `limit` bytes of it. False once the pipe has ended: every writer gone
// and everything read.
bool drain(HANDLE pipe, std::string* out, size_t limit)
{
    char buffer[16 * 1024];
    while (true) {
        DWORD available = 0;
        if (!PeekNamedPipe(pipe, nullptr, 0, nullptr, &available, nullptr))
            return false;
        if (available == 0)
            return true;
        DWORD read = 0;
        const DWORD wanted = std::min<DWORD>(available, sizeof(buffer));
        if (!ReadFile(pipe, buffer, wanted, &read, nullptr) || read == 0)
            return false;
        if (out->size() < limit)
            out->append(buffer, std::min<size_t>(read, limit - out->size()));
    }
}

} // namespace
#endif

std::string quoteArgument(const std::string& argument)
{
    if (!argument.empty() && argument.find_first_of(" \t\n\v\"") == std::string::npos)
        return argument;

    // Backslashes are literal except before a quote, where each one has
    // to be doubled and the quote escaped -- and before the closing quote
    // added here, where they are doubled too.
    std::string quoted = "\"";
    for (size_t i = 0;; ++i) {
        size_t backslashes = 0;
        while (i < argument.size() && argument[i] == '\\') {
            ++backslashes;
            ++i;
        }
        if (i == argument.size()) {
            quoted.append(backslashes * 2, '\\');
            break;
        }
        if (argument[i] == '"') {
            quoted.append(backslashes * 2 + 1, '\\');
            quoted.push_back('"');
        } else {
            quoted.append(backslashes, '\\');
            quoted.push_back(argument[i]);
        }
    }
    quoted.push_back('"');
    return quoted;
}

#ifdef _WIN32
std::string systemProgram(const std::string& name)
{
    wchar_t folder[MAX_PATH] = {};
    const UINT length = GetSystemDirectoryW(folder, MAX_PATH);
    std::string base = length > 0 && length < MAX_PATH ? fromWide(std::wstring_view(folder, length))
                                                      : std::string("C:/Windows/System32");
    return replaceAll(std::move(base), "\\", "/") + "/" + name;
}

Result run(const std::string& program, const std::vector<std::string>& arguments,
           const Options& options)
{
    Result result;

    const std::string nativeProgram = Paths::toNative(program);
    std::string commandLine = quoteArgument(nativeProgram);
    for (const std::string& argument : arguments)
        commandLine += ' ' + quoteArgument(argument);

    // Both of the program's ends are inheritable, as the handle list
    // below requires; this process's reading end is not.
    SECURITY_ATTRIBUTES inheritable = { sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE };
    OwnedHandle readEnd;
    OwnedHandle writeEnd;
    if (!CreatePipe(readEnd.out(), writeEnd.out(), &inheritable, 64 * 1024)) {
        result.error = "no pipe for its output: " + describe(GetLastError());
        return result;
    }
    SetHandleInformation(readEnd.get(), HANDLE_FLAG_INHERIT, 0);
    OwnedHandle nul(CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE,
                                FILE_SHARE_READ | FILE_SHARE_WRITE, &inheritable, OPEN_EXISTING,
                                0, nullptr));
    if (!nul.isValid()) {
        result.error = "NUL could not be opened: " + describe(GetLastError());
        return result;
    }

    SIZE_T listSize = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &listSize);
    std::unique_ptr<char[]> listStorage(new char[listSize]);
    auto* list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(listStorage.get());
    if (!InitializeProcThreadAttributeList(list, 1, 0, &listSize)) {
        result.error = "the program's handles could not be listed: " + describe(GetLastError());
        return result;
    }
    HANDLE inherited[] = { writeEnd.get(), nul.get() };
    const bool listed = UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                                  inherited, sizeof(inherited), nullptr, nullptr);

    STARTUPINFOEXW startup = {};
    startup.StartupInfo.cb = sizeof(startup);
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    startup.StartupInfo.wShowWindow = SW_HIDE;
    startup.StartupInfo.hStdInput = nul.get();
    startup.StartupInfo.hStdOutput = writeEnd.get();
    startup.StartupInfo.hStdError = options.captureErrors ? writeEnd.get() : nul.get();
    startup.lpAttributeList = list;

    const std::wstring wideProgram = toWide(nativeProgram);
    std::wstring wideCommandLine = toWide(commandLine);
    const std::wstring folder =
        options.workingDir.empty() ? std::wstring() : Paths::toFsPath(options.workingDir).wstring();
    PROCESS_INFORMATION process = {};
    const BOOL created =
        listed
        && CreateProcessW(wideProgram.c_str(), wideCommandLine.data(), nullptr, nullptr, TRUE,
                          CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT, nullptr,
                          folder.empty() ? nullptr : folder.c_str(), &startup.StartupInfo,
                          &process);
    const DWORD createError = GetLastError();
    DeleteProcThreadAttributeList(list);
    // The program has its own copies now. Closing these is what lets the
    // pipe end when the program does.
    writeEnd.close();
    nul.close();
    if (!created) {
        result.error = describe(createError);
        return result;
    }
    CloseHandle(process.hThread);
    OwnedHandle processHandle(process.hProcess);
    result.started = true;

    // The pipe is emptied between short waits rather than by a thread of
    // its own: a program that fills it would otherwise stop until it was
    // read, and these programs say little.
    const auto start = std::chrono::steady_clock::now();
    bool pipeOpen = true;
    while (true) {
        if (pipeOpen)
            pipeOpen = drain(readEnd.get(), &result.output, options.maxOutputBytes);
        if (WaitForSingleObject(processHandle.get(), 20) == WAIT_OBJECT_0)
            break;
        if (options.cancelled && options.cancelled()) {
            result.cancelled = true;
            break;
        }
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - start);
        if (options.timeoutMs > 0 && elapsed.count() >= options.timeoutMs) {
            result.timedOut = true;
            break;
        }
    }

    if (result.cancelled || result.timedOut) {
        TerminateProcess(processHandle.get(), 1);
        WaitForSingleObject(processHandle.get(), 5000);
        result.error = result.cancelled
            ? std::string("cancelled")
            : format("it did not finish within %d s", (options.timeoutMs + 999) / 1000);
    } else {
        DWORD code = 0;
        GetExitCodeProcess(processHandle.get(), &code);
        result.exitCode = code;
    }
    // Whatever it wrote before it ended is in the pipe by now. Read
    // without waiting: a program it started itself may still hold the
    // pipe open, and that one is not waited for.
    if (pipeOpen)
        drain(readEnd.get(), &result.output, options.maxOutputBytes);
    return result;
}
#else

// Linux: posix_spawn, the program in a process group of its own so that
// ending it ends whatever it started too (tar's gzip), its input
// /dev/null, its output a pipe, and every other descriptor of this process
// closed in it.

namespace {

std::string describe(int error)
{
    switch (error) {
    case ENOENT: return "the program was not found";
    case EACCES:
    case EPERM: return "access was denied";
    case ENOEXEC: return "it is not a program this computer can run";
    case ENOTDIR: return "the folder to run it in does not exist";
    default: return format("system error %d (%s)", error, std::strerror(error));
    }
}

// A descriptor, closed with the object.
class OwnedFd
{
public:
    OwnedFd() = default;
    ~OwnedFd() { close(); }
    OwnedFd(const OwnedFd&) = delete;
    OwnedFd& operator=(const OwnedFd&) = delete;

    int get() const { return m_fd; }
    void reset(int fd)
    {
        close();
        m_fd = fd;
    }
    void close()
    {
        if (m_fd >= 0)
            ::close(m_fd);
        m_fd = -1;
    }

private:
    int m_fd = -1;
};

// Reads whatever the pipe holds without waiting for more, keeping up to
// `limit` bytes of it. False once the pipe has ended: every writer gone
// and everything read.
bool drain(int pipe, std::string* out, size_t limit)
{
    char buffer[16 * 1024];
    while (true) {
        const ssize_t read = ::read(pipe, buffer, sizeof(buffer));
        if (read > 0) {
            if (out->size() < limit)
                out->append(buffer, std::min<size_t>(static_cast<size_t>(read), limit - out->size()));
            continue;
        }
        if (read == 0)
            return false;
        if (errno == EINTR)
            continue;
        return errno == EAGAIN || errno == EWOULDBLOCK;
    }
}

} // namespace

std::string systemProgram(const std::string& name)
{
    // The system's own folders, not PATH: these programs are the system's.
    for (const char* folder : { "/usr/bin", "/bin", "/usr/sbin", "/sbin" }) {
        const std::string path = std::string(folder) + "/" + name;
        if (::access(path.c_str(), X_OK) == 0)
            return path;
    }
    return "/usr/bin/" + name;
}

std::string onPath(const std::string& name)
{
    const char* path = std::getenv("PATH");
    if (!path)
        return {};
    for (const std::string& folder : split(path, ':')) {
        // An empty or relative entry would be the current folder.
        if (folder.empty() || folder.front() != '/')
            continue;
        const std::string candidate = folder + "/" + name;
        struct stat info {};
        if (::stat(candidate.c_str(), &info) == 0 && S_ISREG(info.st_mode) && ::access(candidate.c_str(), X_OK) == 0)
            return candidate;
    }
    return {};
}

Result run(const std::string& program, const std::vector<std::string>& arguments,
           const Options& options)
{
    Result result;

    if (!options.workingDir.empty() && !std::filesystem::is_directory(options.workingDir)) {
        result.error = describe(ENOTDIR);
        return result;
    }

    int ends[2] = { -1, -1 };
    if (::pipe2(ends, O_CLOEXEC) != 0) {
        result.error = "no pipe for its output: " + describe(errno);
        return result;
    }
    OwnedFd readEnd;
    OwnedFd writeEnd;
    readEnd.reset(ends[0]);
    writeEnd.reset(ends[1]);
    ::fcntl(readEnd.get(), F_SETFL, ::fcntl(readEnd.get(), F_GETFL) | O_NONBLOCK);

    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_addopen(&actions, 0, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_adddup2(&actions, writeEnd.get(), 1);
    if (options.captureErrors)
        posix_spawn_file_actions_adddup2(&actions, writeEnd.get(), 2);
    else
        posix_spawn_file_actions_addopen(&actions, 2, "/dev/null", O_WRONLY, 0);
    if (!options.workingDir.empty())
        posix_spawn_file_actions_addchdir_np(&actions, options.workingDir.c_str());
    // Two workers starting programs at once would otherwise hand each
    // other's pipes on, and a pipe whose writing end lives on in another
    // program never ends.
    posix_spawn_file_actions_addclosefrom_np(&actions, 3);

    posix_spawnattr_t attributes;
    posix_spawnattr_init(&attributes);
    sigset_t none;
    sigemptyset(&none);
    sigset_t defaults;
    sigemptyset(&defaults);
    for (const int signal : { SIGPIPE, SIGINT, SIGQUIT, SIGTERM, SIGHUP, SIGCHLD })
        sigaddset(&defaults, signal);
    posix_spawnattr_setflags(&attributes,
                             POSIX_SPAWN_SETPGROUP | POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF);
    posix_spawnattr_setpgroup(&attributes, 0);
    posix_spawnattr_setsigmask(&attributes, &none);
    posix_spawnattr_setsigdefault(&attributes, &defaults);

    std::vector<char*> argv;
    argv.push_back(const_cast<char*>(program.c_str()));
    for (const std::string& argument : arguments)
        argv.push_back(const_cast<char*>(argument.c_str()));
    argv.push_back(nullptr);

    pid_t pid = 0;
    const int spawned = ::posix_spawn(&pid, program.c_str(), &actions, &attributes, argv.data(), environ);
    posix_spawn_file_actions_destroy(&actions);
    posix_spawnattr_destroy(&attributes);
    // The program has its own copy now. Closing this one is what lets the
    // pipe end when the program does.
    writeEnd.close();
    if (spawned != 0) {
        result.error = describe(spawned);
        return result;
    }
    result.started = true;

    // The pipe is emptied between short waits rather than by a thread of
    // its own: a program that fills it would otherwise stop until it was
    // read, and these programs say little.
    const auto start = std::chrono::steady_clock::now();
    bool pipeOpen = true;
    int status = 0;
    bool ended = false;
    while (true) {
        if (pipeOpen)
            pipeOpen = drain(readEnd.get(), &result.output, options.maxOutputBytes);
        const pid_t waited = ::waitpid(pid, &status, WNOHANG);
        if (waited == pid || (waited < 0 && errno == ECHILD)) {
            ended = waited == pid;
            break;
        }
        if (options.cancelled && options.cancelled()) {
            result.cancelled = true;
            break;
        }
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - start);
        if (options.timeoutMs > 0 && elapsed.count() >= options.timeoutMs) {
            result.timedOut = true;
            break;
        }
        if (pipeOpen) {
            pollfd wait = { readEnd.get(), POLLIN, 0 };
            ::poll(&wait, 1, 20);
        } else {
            ::usleep(20 * 1000);
        }
    }

    if (result.cancelled || result.timedOut) {
        // The whole group: the program and what it started.
        ::kill(-pid, SIGKILL);
        while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {
        }
        result.error = result.cancelled
            ? std::string("cancelled")
            : format("it did not finish within %d s", (options.timeoutMs + 999) / 1000);
    } else if (ended) {
        if (WIFEXITED(status)) {
            result.exitCode = static_cast<unsigned long>(WEXITSTATUS(status));
        } else if (WIFSIGNALED(status)) {
            // As a shell reports it.
            result.exitCode = 128ul + static_cast<unsigned long>(WTERMSIG(status));
            result.error = format("it ended on signal %d (%s)", WTERMSIG(status), strsignal(WTERMSIG(status)));
        }
    }
    // Whatever it wrote before it ended is in the pipe by now. Read
    // without waiting: a program it started itself may still hold the
    // pipe open, and that one is not waited for.
    if (pipeOpen)
        drain(readEnd.get(), &result.output, options.maxOutputBytes);
    return result;
}
#endif

} // namespace nibbler::ConsoleProgram
