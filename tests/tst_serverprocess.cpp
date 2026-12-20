#define NIBBLER_TEST_SUITE "TestServerProcess"
// Before anything that brings in windows.h: winsock2 has to come first.
#include "LoopbackHttpServer.h"

#include "NibblerTest.h"
#include "TempDir.h"

#include "core/MainThread.h"
#include "core/utils/Paths.h"
#include "core/utils/WideString.h"
#include "net/HttpClient.h"
#include "server/ServerProcess.h"

#ifdef _WIN32
#include <tlhelp32.h>
#else
#include "server/ConsoleProgram.h"
#include "server/ProcessTableLinux.h"

#include <csignal>
#include <cstdlib>
#include <iostream>

#include <sys/stat.h>
#endif

#include <chrono>
#include <cwctype>
#include <filesystem>
#include <functional>
#include <string>
#include <thread>
#include <vector>

// The real server is never started here: it takes the GPU. These cases
// start tests/fake_nibbler in its place, copied to bin\nibbler.exe (on
// Linux bin/nibbler) of an installation of their own, as the server is told
// by its image's name.

using namespace nibbler;
using nibbler::test::LoopbackHttpServer;
using nibbler::test::TempDir;

namespace {

constexpr int64_t kMiB = 1 << 20;

const char* const kSwitches[] = { "FAKE_NIBBLER_READ", "FAKE_NIBBLER_UNBUFFERED", "FAKE_NIBBLER_DELAY_MS",
                                  "FAKE_NIBBLER_FAIL", "FAKE_NIBBLER_EXIT_AFTER_MS", "FAKE_NIBBLER_HELP",
                                  "FAKE_NIBBLER_PLAN" };

// Sets one of the fake's switches in this process's environment, which
// the server it starts inherits; empty removes it.
void setSwitch(const char* name, const std::string& value)
{
#ifdef _WIN32
    SetEnvironmentVariableW(toWide(name).c_str(), value.empty() ? nullptr : toWide(value).c_str());
#else
    if (value.empty())
        ::unsetenv(name);
    else
        ::setenv(name, value.c_str(), 1);
#endif
}

// The server's program as messages name it.
#ifdef _WIN32
const char* const kServerProgram = "nibbler.exe";
const char* const kThisProgram = "tst_serverprocess.exe";
#else
const char* const kServerProgram = "nibbler";
const char* const kThisProgram = "tst_serverprocess";
#endif

// Runs the main thread's queue until `done` holds, or `ms` have passed.
bool waitFor(const std::function<bool()>& done, int ms)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (true) {
        MainThread::drain();
        if (done())
            return true;
        if (std::chrono::steady_clock::now() >= deadline)
            return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
}

// A port of the system's choosing that nothing listens on, so that runs
// at once do not collide.
#ifdef _WIN32
int freePort()
{
    WSADATA data;
    WSAStartup(MAKEWORD(2, 2), &data);
    const SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in address = {};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int port = 0;
    if (s != INVALID_SOCKET && bind(s, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0) {
        int length = sizeof(address);
        getsockname(s, reinterpret_cast<sockaddr*>(&address), &length);
        port = ntohs(address.sin_port);
    }
    if (s != INVALID_SOCKET)
        closesocket(s);
    WSACleanup();
    return port;
}

bool isAlive(int pid)
{
    const HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, static_cast<DWORD>(pid));
    if (!process)
        return false;
    const bool alive = WaitForSingleObject(process, 0) == WAIT_TIMEOUT;
    CloseHandle(process);
    return alive;
}

bool waitGone(int pid, int ms)
{
    const HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, static_cast<DWORD>(pid));
    if (!process)
        return true;
    const bool gone = WaitForSingleObject(process, static_cast<DWORD>(ms)) == WAIT_OBJECT_0;
    CloseHandle(process);
    return gone;
}

std::wstring lowered(std::wstring text)
{
    for (wchar_t& c : text)
        c = static_cast<wchar_t>(std::towlower(c));
    return text;
}

// Ends every nibbler.exe that runs from under `folder` -- the fakes a case
// started and did not get to stop, having failed first -- and nothing
// else: a nibbler.exe anywhere else, a real server, is never touched.
void endFakesUnder(const std::string& folder)
{
    std::wstring wide = toWide(Paths::toNative(folder));
    // As the process's image path has it: the long form.
    std::wstring longForm(32768, L'\0');
    const DWORD length = GetLongPathNameW(wide.c_str(), longForm.data(), static_cast<DWORD>(longForm.size()));
    if (length > 0 && length < longForm.size())
        wide.assign(longForm.data(), length);
    const std::wstring prefix = lowered(wide) + L"\\";

    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE)
        return;
    PROCESSENTRY32W entry = {};
    entry.dwSize = sizeof(entry);
    for (BOOL more = Process32FirstW(snapshot, &entry); more; more = Process32NextW(snapshot, &entry)) {
        if (_wcsicmp(entry.szExeFile, L"nibbler.exe") != 0)
            continue;
        const HANDLE process = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION,
                                           FALSE, entry.th32ProcessID);
        if (!process)
            continue;
        std::wstring path(32768, L'\0');
        DWORD size = static_cast<DWORD>(path.size());
        if (QueryFullProcessImageNameW(process, 0, path.data(), &size)) {
            path.resize(size);
            if (lowered(path).rfind(prefix, 0) == 0) {
                TerminateProcess(process, 1);
                WaitForSingleObject(process, 5000);
            }
        }
        CloseHandle(process);
    }
    CloseHandle(snapshot);
}
#else
int freePort()
{
    const int s = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    sockaddr_in address = {};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int port = 0;
    if (s >= 0 && ::bind(s, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0) {
        socklen_t length = sizeof(address);
        ::getsockname(s, reinterpret_cast<sockaddr*>(&address), &length);
        port = ntohs(address.sin_port);
    }
    if (s >= 0)
        ::close(s);
    return port;
}

// Running, and not a zombie waiting for its parent.
bool isAlive(int pid)
{
    if (pid <= 0 || ::kill(pid, 0) != 0)
        return false;
    std::string stat;
    if (!Paths::readFile("/proc/" + std::to_string(pid) + "/stat", &stat))
        return false;
    const size_t close = stat.rfind(')');
    return close == std::string::npos || close + 2 >= stat.size() || stat[close + 2] != 'Z';
}

bool waitGone(int pid, int ms)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (isAlive(pid)) {
        if (std::chrono::steady_clock::now() >= deadline)
            return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return true;
}

// Ends every fake that runs from under `folder`, and nothing else.
void endFakesUnder(const std::string& folder)
{
    const std::string prefix = folder + "/";
    for (const int pid : ProcessTable::named("nibbler")) {
        if (ProcessTable::executable(pid).rfind(prefix, 0) != 0)
            continue;
        ::kill(pid, SIGKILL);
        waitGone(pid, 5000);
    }
}
#endif

bool writeFile(const std::string& path, int64_t size)
{
    Paths::makePath(Paths::parentDir(path));
    std::FILE* file = Paths::openFile(path, "wb");
    if (!file)
        return false;
    const std::string block(static_cast<size_t>(kMiB), 'n');
    bool ok = true;
    for (int64_t left = size; left > 0 && ok; left -= kMiB)
        ok = std::fwrite(block.data(), 1, static_cast<size_t>(std::min(left, kMiB)), file)
             == static_cast<size_t>(std::min(left, kMiB));
    return std::fclose(file) == 0 && ok;
}

// A server installation in a folder of its own, its nibbler.exe the fake,
// with model files of `modelBytes` in all. The folder's name has a space,
// which the server's command line has to quote.
class Install
{
public:
    explicit Install(int64_t modelBytes = 0) : m_dir("nibbler srvproc")
    {
        layout = ServerLayout(m_dir.path());
        std::error_code error;
        Paths::makePath(layout.binDir());
        Paths::makePath(layout.modelsDir());
        std::filesystem::copy_file(Paths::toFsPath(FAKE_NIBBLER_EXE), Paths::toFsPath(layout.exe()), error);
        ready = m_dir.isValid() && !error;
        // Three files in two folders, as the real ones lie.
        if (modelBytes > 0) {
            const int64_t third = modelBytes / 3;
            ready = ready && writeFile(layout.modelsDir() + "/qwen4-nvfp4/model-00001-of-00002.safetensors", third)
                    && writeFile(layout.modelsDir() + "/qwen4-nvfp4/model-00002-of-00002.safetensors", third)
                    && writeFile(layout.modelsDir() + "/dflash2/model.safetensors", modelBytes - 2 * third);
        }
        this->modelBytes = modelBytes;
    }

    // Before the folder goes: a program that runs from it cannot be
    // deleted.
    ~Install() { endFakesUnder(m_dir.path()); }

    Install(const Install&) = delete;
    Install& operator=(const Install&) = delete;

    std::string logText(int port) const
    {
        std::string text;
        Paths::readFile(layout.logFile(port), &text);
        return text;
    }

    ServerLayout layout;
    int64_t modelBytes = 0;
    bool ready = false;

private:
    TempDir m_dir;
};

// Starts the fake as the Start Menu would: not through ServerProcess.
#ifdef _WIN32
int launchElsewhere(const ServerLayout& layout, int port)
{
    std::wstring line = L"\"" + toWide(Paths::toNative(layout.exe())) + L"\" --port " + std::to_wstring(port)
                      + L" --models \"" + toWide(Paths::toNative(layout.modelsDir())) + L"\"";
    STARTUPINFOW startup = {};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION info = {};
    if (!CreateProcessW(nullptr, line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr,
                        &startup, &info))
        return 0;
    CloseHandle(info.hThread);
    CloseHandle(info.hProcess);
    return static_cast<int>(info.dwProcessId);
}
#else
// A shell starts it in the background and ends, so it is not this
// process's child -- as one started by start-nibbler.sh is not.
int launchElsewhere(const ServerLayout& layout, int port)
{
    const ConsoleProgram::Result result = ConsoleProgram::run(
        ConsoleProgram::systemProgram("sh"),
        { "-c", "\"$0\" --port \"$1\" --models \"$2\" </dev/null >/dev/null 2>&1 & echo $!", layout.exe(),
          std::to_string(port), layout.modelsDir() });
    return result.ok() ? std::atoi(result.output.c_str()) : 0;
}
#endif

bool answersHealth(int port, int ms)
{
    return waitFor([port] {
        Http::Options options;
        options.timeoutMs = 1000;
        return Http::get("http://127.0.0.1:" + std::to_string(port) + "/health", options).status == 200;
    }, ms);
}

ServerSettings settingsFor(int port)
{
    ServerSettings settings;
    settings.port = port;
    settings.ctx = 4096;
    settings.slots = 2;
    return settings;
}

// Every status the object reports, in order.
struct Recorder {
    std::vector<ServerStatus> seen;
    ScopedConnection connection;

    explicit Recorder(ServerProcess& process)
        : connection(process.statusChanged.connect([this](const ServerStatus& s) { seen.push_back(s); }))
    {
    }
};

bool contains(const std::string& text, const std::string& part)
{
    return text.find(part) != std::string::npos;
}

} // namespace

NIBBLER_INIT_TEST_CASE()
{
#ifdef _WIN32
    // Every process this run starts goes into a job that ends them with
    // the run, however it ends: no fake survives the tests, not even
    // after a crash. Nesting under a job of the caller's own may be
    // refused; the cases end their fakes themselves as well.
    static const HANDLE job = CreateJobObjectW(nullptr, nullptr);
    if (job) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = {};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
        AssignProcessToJobObject(job, GetCurrentProcess());
    }
#endif
    // On Linux the server runs in a session of its own and outlives what
    // started it, so the cases end their fakes themselves (Install).
    NIBBLER_VERIFY(Paths::isFile(FAKE_NIBBLER_EXE));
}

NIBBLER_CLEANUP()
{
    for (const char* name : kSwitches)
        setSwitch(name, "");
    MainThread::drain();
}

// ---------------------------------------------------------------------
// LoadProgress
// ---------------------------------------------------------------------

// The bytes read against the files' size, up to 90 %; then "Getting
// ready" creeping on, never quite to the end.
NIBBLER_TEST_CASE(loadProgressFollowsTheReads)
{
    LoadProgress progress(1000 * kMiB, 20);
    LoadProgress::Estimate e = progress.update(0.5, 2 * kMiB);
    NIBBLER_COMPARE(e.phase, std::string("Starting the server"));
    NIBBLER_COMPARE(e.progress, 0.0);
    e = progress.update(1.0, 100 * kMiB);
    NIBBLER_COMPARE(e.phase, std::string("Loading the model"));
    NIBBLER_COMPARE(e.progress, 0.09);
    e = progress.update(2.0, 500 * kMiB);
    NIBBLER_COMPARE(e.progress, 0.45);
    e = progress.update(3.0, 1000 * kMiB);
    NIBBLER_COMPARE(e.phase, std::string("Getting ready"));
    NIBBLER_COMPARE(e.progress, 0.9);
    const double soon = progress.update(6.0, 1000 * kMiB).progress;
    NIBBLER_VERIFY(soon > 0.9 && soon < 0.99);
    const double late = progress.update(600.0, 1000 * kMiB).progress;
    NIBBLER_VERIFY(late > soon && late <= 0.99);
    NIBBLER_VERIFY(!progress.byTime());
}

// No reads a few seconds in -- a loader that maps its files -- and the
// time against the last start's duration takes over.
NIBBLER_TEST_CASE(loadProgressFallsBackOnTime)
{
    LoadProgress progress(1000 * kMiB, 20);
    LoadProgress::Estimate e = progress.update(3.0, 0);
    NIBBLER_COMPARE(e.phase, std::string("Starting the server"));
    NIBBLER_VERIFY(!progress.byTime());
    // The grace is the longer of 5 s and 30 % of the last start.
    e = progress.update(6.0, 0);
    NIBBLER_VERIFY(progress.byTime());
    NIBBLER_COMPARE(e.phase, std::string("Loading the model"));
    NIBBLER_COMPARE(e.progress, 0.27);
    e = progress.update(10.0, 0);
    NIBBLER_COMPARE(e.progress, 0.45);
    e = progress.update(20.0, 0);
    NIBBLER_COMPARE(e.phase, std::string("Getting ready"));
    NIBBLER_COMPARE(e.progress, 0.9);
    // Reads that come late change nothing now.
    e = progress.update(21.0, 900 * kMiB);
    NIBBLER_COMPARE(e.phase, std::string("Getting ready"));
    NIBBLER_VERIFY(e.progress > 0.9);
}

// Without the files' size, or without the counters, it is time from the
// start; without a last start, 20 s.
NIBBLER_TEST_CASE(loadProgressWithoutBytesUsesTime)
{
    NIBBLER_COMPARE(LoadProgress::kDefaultLoadSeconds, 20.0);
    LoadProgress unsized(0, 0);
    NIBBLER_VERIFY(unsized.byTime());
    LoadProgress::Estimate e = unsized.update(5.0, 12345);
    NIBBLER_COMPARE(e.phase, std::string("Loading the model"));
    NIBBLER_COMPARE(e.progress, 0.225);

    LoadProgress uncounted(1000 * kMiB, 10);
    e = uncounted.update(1.0, -1);
    NIBBLER_VERIFY(uncounted.byTime());
    NIBBLER_COMPARE(e.progress, 0.09);
}

// Reads that stop past half the files end the loading, though the bytes
// fall short of the size given; short of half, a pause is only a pause.
NIBBLER_TEST_CASE(loadProgressStalledReadsEndTheLoading)
{
    LoadProgress progress(1000 * kMiB, 20);
    progress.update(1.0, 100 * kMiB);
    LoadProgress::Estimate e = progress.update(2.0, 700 * kMiB);
    NIBBLER_COMPARE(e.progress, 0.63);
    e = progress.update(4.9, 700 * kMiB);
    NIBBLER_COMPARE(e.phase, std::string("Loading the model"));
    e = progress.update(5.0, 700 * kMiB);
    NIBBLER_COMPARE(e.phase, std::string("Getting ready"));
    NIBBLER_COMPARE(e.progress, 0.9);

    LoadProgress early(1000 * kMiB, 20);
    early.update(1.0, 100 * kMiB);
    e = early.update(10.0, 100 * kMiB);
    NIBBLER_COMPARE(e.phase, std::string("Loading the model"));
    NIBBLER_COMPARE(e.progress, 0.09);
}

// Whatever comes in, the bar never moves back.
NIBBLER_TEST_CASE(loadProgressNeverGoesBack)
{
    LoadProgress progress(1000 * kMiB, 20);
    NIBBLER_COMPARE(progress.update(1.0, 500 * kMiB).progress, 0.45);
    NIBBLER_COMPARE(progress.update(2.0, 400 * kMiB).progress, 0.45);
    NIBBLER_COMPARE(progress.update(1.5, 600 * kMiB).progress, 0.54);
    progress.update(3.0, 1000 * kMiB);
    NIBBLER_COMPARE(progress.update(4.0, 10 * kMiB).phase, std::string("Getting ready"));
}

// ---------------------------------------------------------------------
// ServerProcess with the fake server
// ---------------------------------------------------------------------

// A start: Starting with the progress of the model files' reads, Running
// once /health answers; the arguments and the log as the server's own
// start script makes them; then a stop.
NIBBLER_TEST_CASE(startLoadsThenRuns)
{
    Install install(24 * kMiB);
    NIBBLER_VERIFY(install.ready);
    // 24 pieces 40 ms apart, about a second of reading; then a while
    // getting ready.
    setSwitch("FAKE_NIBBLER_READ", "40");
    setSwitch("FAKE_NIBBLER_DELAY_MS", "800");

    ServerProcess process;
    Recorder recorder(process);
    ServerSettings settings = settingsFor(freePort());
    settings.apiKey = "a key with spaces";
    settings.kvGib = 1.5;
    // A W4 file outside the models folder, so the reads stay the model's.
    settings.w4File = install.layout.root + "/w4 own/dense-nvfp4.safetensors";
    NIBBLER_VERIFY(writeFile(settings.w4File, kMiB));
    process.setLayout(install.layout);
    process.setSettings(settings);
    process.setExpectedLoadBytes(install.modelBytes);
    process.setPreviousLoadSeconds(5);

    process.start();
    NIBBLER_COMPARE(process.status().state, ServerState::Starting);
    NIBBLER_COMPARE(process.status().phase, std::string("Starting the server"));
    NIBBLER_VERIFY(process.status().startedHere);
    NIBBLER_VERIFY(waitFor([&] { return process.status().state != ServerState::Starting; }, 30000));
    NIBBLER_COMPARE(process.status().error, std::string());
    NIBBLER_COMPARE(process.status().state, ServerState::Running);

    const ServerStatus running = process.status();
    NIBBLER_VERIFY(running.pid != 0);
    NIBBLER_VERIFY(isAlive(running.pid));
    NIBBLER_VERIFY(running.startedHere);
    NIBBLER_VERIFY(running.loadSeconds > 1.0);
    NIBBLER_COMPARE(running.loadProgress, -1.0);
    NIBBLER_VERIFY(running.phase.empty());

    // The progress rose and never fell, through both phases.
    bool loading = false;
    bool gettingReady = false;
    double last = 0;
    for (const ServerStatus& s : recorder.seen) {
        if (s.state != ServerState::Starting)
            continue;
        NIBBLER_VERIFY(s.loadProgress >= last);
        NIBBLER_VERIFY(s.loadProgress <= 0.99);
        last = s.loadProgress;
        if (s.phase == "Loading the model" && s.loadProgress > 0 && s.loadProgress <= 0.9)
            loading = true;
        if (s.phase == "Getting ready")
            gettingReady = true;
    }
    NIBBLER_VERIFY(loading);
    NIBBLER_VERIFY(gettingReady);

    // It took the key: its routes want it.
    const std::string slots = "http://127.0.0.1:" + std::to_string(settings.port) + "/slots";
    NIBBLER_COMPARE(Http::get(slots).status, 401);
    Http::Options withKey;
    withKey.headers.push_back({ "Authorization", "Bearer a key with spaces" });
    NIBBLER_COMPARE(Http::get(slots, withKey).status, 200);

    // Its output in the log, the models folder as it was given.
    const std::string log = install.logText(settings.port);
    NIBBLER_VERIFY(contains(log, "nibbler: model files: " + Paths::toNative(install.layout.modelsDir())));
    // The W4 file settings.json names, given apart (a space in its path).
    NIBBLER_VERIFY(contains(log, ", side file " + Paths::toNative(settings.w4File) + " (--w4-file)"));
    NIBBLER_VERIFY(contains(log, "nibbler: engine, fake on http://127.0.0.1:" + std::to_string(settings.port)));

    // One request at work, by /slots, with the key.
    int busy = -2;
    process.queryBusy([&busy](int n) { busy = n; });
    NIBBLER_VERIFY(waitFor([&] { return busy != -2; }, 10000));
    NIBBLER_COMPARE(busy, 1);

    process.stop();
    NIBBLER_COMPARE(process.status().state, ServerState::Stopping);
    NIBBLER_COMPARE(process.status().phase, std::string("Stopping"));
    NIBBLER_VERIFY(waitFor([&] { return process.status().state != ServerState::Stopping; }, 30000));
    NIBBLER_COMPARE(process.status().state, ServerState::Stopped);
    NIBBLER_COMPARE(process.status().pid, 0);
    NIBBLER_COMPARE(process.status().loadSeconds, running.loadSeconds);
    NIBBLER_VERIFY(waitGone(running.pid, 5000));

    // A server that is gone answers no questions.
    busy = -2;
    process.queryBusy([&busy](int n) { busy = n; });
    NIBBLER_VERIFY(waitFor([&] { return busy != -2; }, 10000));
    NIBBLER_COMPARE(busy, -1);
}

// The settings the server takes, each where it is set: asked of the
// server itself (its --help) before it is started, the 8-bit prompt path
// in its environment.
NIBBLER_TEST_CASE(startPassesTheOptionsTheServerTakes)
{
    Install install;
    NIBBLER_VERIFY(install.ready);
    setSwitch("NIBBLER_PROMPT_K8", "");

    ServerProcess process;
    ServerSettings settings = settingsFor(freePort());
    settings.alias = "my-model";
    settings.images = false;
    settings.thinkingLoop = 0;
    settings.answerRoom = 300;
    settings.lateSystemAsUser = true;
    settings.allowedHosts = { "a.local", "*" };
    settings.trustedOrigins = { "https://example.com" };
    settings.buildInfo = "my build";
    settings.promptK8 = "on";
    settings.promptChunk = 16384;
    settings.kv8 = true;
    settings.promptR16 = true;
    settings.promptHc2 = true;
    settings.promptGdnc = true;
    settings.promptK4x2 = true;
    settings.promptA16 = true;
    settings.promptK8Min = 0;
    settings.copyWide = true;
    settings.snapStride = true;
    settings.hostCacheGib = 8;
    settings.qsaKey16 = true;
    settings.promptSliceMs = 600;
    process.setLayout(install.layout);
    process.setSettings(settings);
    process.start();
    NIBBLER_VERIFY(waitFor([&] { return process.status().state != ServerState::Starting; }, 30000));
    NIBBLER_COMPARE(process.status().error, std::string());
    NIBBLER_COMPARE(process.status().state, ServerState::Running);

    const std::string log = install.logText(settings.port);
    NIBBLER_VERIFY(contains(log, "fake: arguments: --port [" + std::to_string(settings.port) + "]"));
    for (const char* part : { " --alias [my-model]", " --no-vision", " --thinking-loop [0]",
                              " --answer-room [300]", " --late-system-as-user",
                              " --allowed-host [a.local] --allowed-host [*]",
                              " --trusted-origin [https://example.com]", " --build-info [my build]",
                              " --prompt-chunk [16384]", " --kv8", " --prompt-r16 --prompt-hc2",
                              " --prompt-gdnc", " --prompt-k4x2", " --prompt-a16",
                              " --prompt-k8-min [0]", " --copy-wide [128]",
                              " --snap-stride [8192]", " --host-cache-gib [8]", " --qsa-key16",
                              " --prompt-slice-ms [600]" }) {
        NIBBLER_DATA_ROW(part);
        NIBBLER_VERIFY(contains(log, part));
    }
    NIBBLER_VERIFY(contains(log, "fake: NIBBLER_PROMPT_K8=1"));

    process.stop();
    NIBBLER_VERIFY(waitFor([&] { return process.status().state == ServerState::Stopped; }, 30000));

    // Off is 0; unset, the server's environment is the application's.
    // Pictures on, but none from links: --no-image-fetch, which the fake
    // takes as the server after 0.2.1 does.
    settings.promptK8 = "off";
    settings.images = true;
    settings.imageFetch = false;
    // Larger prompt chunks off: nothing passed, the server's own 8192.
    settings.promptChunk = 0;
    // The 16-bit cache: no --kv8.
    settings.kv8 = false;
    // 32-bit streams and the token-by-token scan: neither flag. The faster
    // hyper-connections stay on, and go with the streams they read.
    settings.promptR16 = false;
    settings.promptGdnc = false;
    // Experts' inputs in 8-bit: --no-prompt-k4x2, the newest server's
    // default being on. Attention in two passes: no flag.
    settings.promptK4x2 = false;
    settings.promptA16 = false;
    // Short prompts on the 4-bit path, the server's 4096: no flag.
    settings.promptK8Min.reset();
    // Narrow copy rounds, the server's own: no option.
    settings.copyWide = false;
    // No snapshots along reads, no RAM cache, no index copy: none of them.
    settings.snapStride = false;
    settings.hostCacheGib = 0;
    settings.qsaKey16 = false;
    // No prompt slices: the server's own, no option.
    settings.promptSliceMs = 0;
    process.setSettings(settings);
    process.start();
    NIBBLER_VERIFY(waitFor([&] { return process.status().state != ServerState::Starting; }, 30000));
    NIBBLER_COMPARE(process.status().state, ServerState::Running);
    NIBBLER_VERIFY(contains(install.logText(settings.port), "fake: NIBBLER_PROMPT_K8=0"));
    NIBBLER_VERIFY(contains(install.logText(settings.port), " --no-image-fetch"));
    NIBBLER_VERIFY(!contains(install.logText(settings.port), "--prompt-chunk"));
    NIBBLER_VERIFY(!contains(install.logText(settings.port), "--kv8"));
    NIBBLER_VERIFY(!contains(install.logText(settings.port), "--prompt-r16"));
    NIBBLER_VERIFY(settings.promptHc2);
    NIBBLER_VERIFY(!contains(install.logText(settings.port), "--prompt-hc2"));
    NIBBLER_VERIFY(!contains(install.logText(settings.port), "--prompt-gdnc"));
    NIBBLER_VERIFY(contains(install.logText(settings.port), " --no-prompt-k4x2"));
    NIBBLER_VERIFY(!contains(install.logText(settings.port), " --prompt-k4x2"));
    NIBBLER_VERIFY(!contains(install.logText(settings.port), "--prompt-a16"));
    NIBBLER_VERIFY(!contains(install.logText(settings.port), "--prompt-k8-min"));
    NIBBLER_VERIFY(!contains(install.logText(settings.port), "--copy-wide"));
    NIBBLER_VERIFY(!contains(install.logText(settings.port), "--snap-stride"));
    NIBBLER_VERIFY(!contains(install.logText(settings.port), "--host-cache-gib"));
    NIBBLER_VERIFY(!contains(install.logText(settings.port), "--qsa-key16"));
    NIBBLER_VERIFY(!contains(install.logText(settings.port), "--prompt-slice-ms"));
    process.stop();
    NIBBLER_VERIFY(waitFor([&] { return process.status().state == ServerState::Stopped; }, 30000));

    settings.promptK8.clear();
    process.setSettings(settings);
    process.start();
    NIBBLER_VERIFY(waitFor([&] { return process.status().state != ServerState::Starting; }, 30000));
    NIBBLER_COMPARE(process.status().state, ServerState::Running);
    NIBBLER_VERIFY(!contains(install.logText(settings.port), "NIBBLER_PROMPT_K8"));
    process.stop();
    NIBBLER_VERIFY(waitFor([&] { return process.status().state == ServerState::Stopped; }, 30000));
}

// The two-term experts off, to a 0.4.1 server, which has no
// --no-prompt-k4x2 and would end at it: nothing passed (off is its
// default), and it starts. On, it is given --prompt-k4x2.
NIBBLER_TEST_CASE(aServerWithoutTheOffSwitchIsNotGivenIt)
{
    Install install;
    NIBBLER_VERIFY(install.ready);
    setSwitch("FAKE_NIBBLER_HELP", "0.4.1");

    ServerProcess process;
    ServerSettings settings = settingsFor(freePort());
    settings.promptK4x2 = false;
    process.setLayout(install.layout);
    process.setSettings(settings);
    process.start();
    NIBBLER_VERIFY(waitFor([&] { return process.status().state != ServerState::Starting; }, 30000));
    NIBBLER_COMPARE(process.status().error, std::string());
    NIBBLER_COMPARE(process.status().state, ServerState::Running);
    NIBBLER_VERIFY(!contains(install.logText(settings.port), "prompt-k4x2"));
    process.stop();
    NIBBLER_VERIFY(waitFor([&] { return process.status().state == ServerState::Stopped; }, 30000));

    settings.promptK4x2 = true;
    process.setSettings(settings);
    process.start();
    NIBBLER_VERIFY(waitFor([&] { return process.status().state != ServerState::Starting; }, 30000));
    NIBBLER_COMPARE(process.status().state, ServerState::Running);
    NIBBLER_VERIFY(contains(install.logText(settings.port), " --prompt-k4x2"));
    NIBBLER_VERIFY(!contains(install.logText(settings.port), "--no-prompt-k4x2"));
    process.stop();
    NIBBLER_VERIFY(waitFor([&] { return process.status().state == ServerState::Stopped; }, 30000));
}

// The faster hyper-connections on, to the 0.4.2 server, which has no
// --prompt-hc2 and would end at it: not passed, and it starts, with the
// 16-bit streams it does take.
NIBBLER_TEST_CASE(the042ServerIsNotGivenTheFasterHyperConnections)
{
    Install install;
    NIBBLER_VERIFY(install.ready);
    setSwitch("FAKE_NIBBLER_HELP", "0.4.2");

    ServerProcess process;
    ServerSettings settings = settingsFor(freePort());
    settings.promptR16 = true;
    settings.promptHc2 = true;
    process.setLayout(install.layout);
    process.setSettings(settings);
    process.start();
    NIBBLER_VERIFY(waitFor([&] { return process.status().state != ServerState::Starting; }, 30000));
    NIBBLER_COMPARE(process.status().error, std::string());
    NIBBLER_COMPARE(process.status().state, ServerState::Running);
    const std::string log = install.logText(settings.port);
    NIBBLER_VERIFY(contains(log, " --prompt-r16"));
    NIBBLER_VERIFY(!contains(log, "--prompt-hc2"));
    process.stop();
    NIBBLER_VERIFY(waitFor([&] { return process.status().state == ServerState::Stopped; }, 30000));
}

// The prompt slices on, to a server from 0.4.3 to 0.4.6, which has no
// --prompt-slice-ms and would end at it: not passed, and it starts.
NIBBLER_TEST_CASE(aServerBeforeThePromptSlicesIsNotGivenThem)
{
    Install install;
    NIBBLER_VERIFY(install.ready);
    setSwitch("FAKE_NIBBLER_HELP", "0.4.6");

    ServerProcess process;
    ServerSettings settings = settingsFor(freePort());
    settings.promptSliceMs = 600;
    settings.qsaKey16 = true;
    process.setLayout(install.layout);
    process.setSettings(settings);
    process.start();
    NIBBLER_VERIFY(waitFor([&] { return process.status().state != ServerState::Starting; }, 30000));
    NIBBLER_COMPARE(process.status().error, std::string());
    NIBBLER_COMPARE(process.status().state, ServerState::Running);
    const std::string log = install.logText(settings.port);
    NIBBLER_VERIFY(contains(log, " --qsa-key16"));
    NIBBLER_VERIFY(!contains(log, "--prompt-slice-ms"));
    process.stop();
    NIBBLER_VERIFY(waitFor([&] { return process.status().state == ServerState::Stopped; }, 30000));
}

// A server from before pictures ends at --no-vision: it is not given it,
// and starts.
NIBBLER_TEST_CASE(anOldServerIsGivenOnlyWhatItTakes)
{
    Install install;
    NIBBLER_VERIFY(install.ready);
    setSwitch("FAKE_NIBBLER_HELP", "old");

    ServerProcess process;
    ServerSettings settings = settingsFor(freePort());
    settings.images = false;
    settings.alias = "kept";
    settings.promptChunk = 16384;
    settings.kv8 = true;
    settings.promptR16 = true;
    settings.promptHc2 = true;
    settings.promptGdnc = true;
    settings.promptK4x2 = true;
    settings.promptA16 = true;
    settings.promptK8Min = 0;
    settings.copyWide = true;
    settings.snapStride = true;
    settings.hostCacheGib = 8;
    settings.qsaKey16 = true;
    process.setLayout(install.layout);
    process.setSettings(settings);
    process.start();
    NIBBLER_VERIFY(waitFor([&] { return process.status().state != ServerState::Starting; }, 30000));
    NIBBLER_COMPARE(process.status().error, std::string());
    NIBBLER_COMPARE(process.status().state, ServerState::Running);
    const std::string log = install.logText(settings.port);
    NIBBLER_VERIFY(contains(log, " --alias [kept]"));
    NIBBLER_VERIFY(!contains(log, "--no-vision"));
    NIBBLER_VERIFY(!contains(log, "--prompt-chunk"));
    NIBBLER_VERIFY(!contains(log, "--kv8"));
    NIBBLER_VERIFY(!contains(log, "--prompt-r16"));
    NIBBLER_VERIFY(!contains(log, "--prompt-hc2"));
    NIBBLER_VERIFY(!contains(log, "--prompt-gdnc"));
    NIBBLER_VERIFY(!contains(log, "--prompt-k4x2"));
    NIBBLER_VERIFY(!contains(log, "--prompt-a16"));
    NIBBLER_VERIFY(!contains(log, "--prompt-k8-min"));
    NIBBLER_VERIFY(!contains(log, "--copy-wide"));
    NIBBLER_VERIFY(!contains(log, "--snap-stride"));
    NIBBLER_VERIFY(!contains(log, "--host-cache-gib"));
    NIBBLER_VERIFY(!contains(log, "--qsa-key16"));

    process.stop();
    NIBBLER_VERIFY(waitFor([&] { return process.status().state == ServerState::Stopped; }, 30000));

    // Told it takes them, it is given them, and ends at the first: what
    // the question before the start is there to keep from happening.
    const ServerOptions wrong = ServerOptions::fromText("--port --ctx --slots --host --models --no-vision --alias");
    process.setServerOptions(wrong);
    process.start();
    NIBBLER_VERIFY(waitFor([&] { return process.status().state != ServerState::Starting; }, 30000));
    NIBBLER_COMPARE(process.status().state, ServerState::Failed);
}

// The real loader reads past the cache, overlapped, through a completion
// port. Such reads show in the process's counter as well: the bar follows
// the bytes, not the time.
NIBBLER_TEST_CASE(unbufferedReadsShowTheProgress)
{
    Install install(24 * kMiB);
    NIBBLER_VERIFY(install.ready);
    setSwitch("FAKE_NIBBLER_READ", "40");
    setSwitch("FAKE_NIBBLER_UNBUFFERED", "1");
    setSwitch("FAKE_NIBBLER_DELAY_MS", "500");

    ServerProcess process;
    Recorder recorder(process);
    process.setLayout(install.layout);
    process.setSettings(settingsFor(freePort()));
    process.setExpectedLoadBytes(install.modelBytes);
    // A last start of ten minutes: by the time, the bar would hardly move
    // in the seconds this takes, and would not get ready at all.
    process.setPreviousLoadSeconds(600);
    process.start();
    NIBBLER_VERIFY(waitFor([&] { return process.status().state != ServerState::Starting; }, 30000));
    NIBBLER_COMPARE(process.status().error, std::string());
    NIBBLER_COMPARE(process.status().state, ServerState::Running);

    double loaded = 0;
    bool gettingReady = false;
    for (const ServerStatus& s : recorder.seen) {
        if (s.state == ServerState::Starting && s.phase == "Loading the model")
            loaded = std::max(loaded, s.loadProgress);
        if (s.state == ServerState::Starting && s.phase == "Getting ready")
            gettingReady = true;
    }
    NIBBLER_VERIFY(loaded >= 0.3);
    NIBBLER_VERIFY(gettingReady);
    process.stop();
    NIBBLER_VERIFY(waitFor([&] { return process.status().state == ServerState::Stopped; }, 30000));
}

// A start overwrites the log of the start before. A W4 file that is not
// there is left out: the server takes the models folder's.
NIBBLER_TEST_CASE(startEmptiesTheLog)
{
    Install install;
    NIBBLER_VERIFY(install.ready);
    const int port = freePort();
    Paths::makePath(install.layout.logsDir());
    NIBBLER_VERIFY(Paths::writeFileAtomically(install.layout.logFile(port), "an old start's line\n"));

    ServerProcess process;
    process.setLayout(install.layout);
    ServerSettings settings = settingsFor(port);
    settings.w4File = install.layout.root + "/no such file.safetensors";
    process.setSettings(settings);
    process.start();
    NIBBLER_VERIFY(waitFor([&] { return process.status().state != ServerState::Starting; }, 30000));
    NIBBLER_COMPARE(process.status().state, ServerState::Running);
    NIBBLER_VERIFY(!contains(install.logText(port), "an old start's line"));
    NIBBLER_VERIFY(contains(install.logText(port), "nibbler: model files:"));
    NIBBLER_VERIFY(!contains(install.logText(port), "--w4-file"));
    process.stop();
    NIBBLER_VERIFY(waitFor([&] { return process.status().state == ServerState::Stopped; }, 30000));
}

// A server already serving the port is adopted, not started twice; a stop
// ends it all the same.
NIBBLER_TEST_CASE(startAdoptsARunningServer)
{
    Install install;
    NIBBLER_VERIFY(install.ready);
    const int port = freePort();
    const int pid = launchElsewhere(install.layout, port);
    NIBBLER_VERIFY(pid != 0);
    NIBBLER_VERIFY(answersHealth(port, 10000));

    ServerProcess process;
    process.setLayout(install.layout);
    process.setSettings(settingsFor(port));
    process.start();
    NIBBLER_VERIFY(waitFor([&] { return process.status().state != ServerState::Starting; }, 10000));
    NIBBLER_COMPARE(process.status().state, ServerState::Running);
    NIBBLER_COMPARE(process.status().pid, pid);
    NIBBLER_VERIFY(!process.status().startedHere);
    // Nothing was launched, so nothing wrote a log.
    NIBBLER_VERIFY(!Paths::isFile(install.layout.logFile(port)));

    process.stop();
    NIBBLER_VERIFY(waitFor([&] { return process.status().state != ServerState::Stopping; }, 30000));
    NIBBLER_COMPARE(process.status().state, ServerState::Stopped);
    NIBBLER_VERIFY(waitGone(pid, 5000));
}

// refresh() finds a server started elsewhere; one that then ends without
// being asked to has failed, and a refresh keeps the reason.
NIBBLER_TEST_CASE(refreshAdoptsAndWatches)
{
    Install install;
    NIBBLER_VERIFY(install.ready);
    const int port = freePort();
    ServerProcess process;
    Recorder recorder(process);
    process.setLayout(install.layout);
    process.setSettings(settingsFor(port));

    // Nothing there: nothing changes.
    process.refresh();
    waitFor([] { return false; }, 300);
    NIBBLER_COMPARE(process.status().state, ServerState::Stopped);
    NIBBLER_VERIFY(recorder.seen.empty());

    const int pid = launchElsewhere(install.layout, port);
    NIBBLER_VERIFY(pid != 0);
    NIBBLER_VERIFY(answersHealth(port, 10000));
    process.refresh();
    NIBBLER_VERIFY(waitFor([&] { return process.status().state == ServerState::Running; }, 10000));
    NIBBLER_COMPARE(process.status().pid, pid);
    NIBBLER_VERIFY(!process.status().startedHere);
    // Again: nothing changes.
    process.refresh();
    waitFor([] { return false; }, 300);
    NIBBLER_COMPARE(process.status().state, ServerState::Running);

    // Ended by something else.
    endFakesUnder(install.layout.root);
    NIBBLER_VERIFY(waitFor([&] { return process.status().state == ServerState::Failed; }, 10000));
    NIBBLER_VERIFY(contains(process.status().error, "stopped unexpectedly"));
    NIBBLER_COMPARE(process.status().pid, 0);
    process.refresh();
    waitFor([] { return false; }, 300);
    NIBBLER_COMPARE(process.status().state, ServerState::Failed);
}

// Another program on the port: a start says which and starts nothing.
NIBBLER_TEST_CASE(startRefusesAPortAnotherProgramHolds)
{
    LoopbackHttpServer other([](const LoopbackHttpServer::Request&) { return LoopbackHttpServer::Reply(); });
    NIBBLER_VERIFY(other.isListening());
    Install install;
    NIBBLER_VERIFY(install.ready);

    ServerProcess process;
    process.setLayout(install.layout);
    process.setSettings(settingsFor(other.port()));
    process.start();
    NIBBLER_VERIFY(waitFor([&] { return process.status().state != ServerState::Starting; }, 10000));
    NIBBLER_COMPARE(process.status().state, ServerState::Failed);
    const std::string& error = process.status().error;
    NIBBLER_VERIFY(contains(error, "Port " + std::to_string(other.port())));
#ifdef _WIN32
    NIBBLER_VERIFY(contains(error, std::string(kThisProgram) + " (PID " + std::to_string(GetCurrentProcessId()) + ")"));
#else
    NIBBLER_VERIFY(contains(error, std::string(kThisProgram) + " (PID " + std::to_string(::getpid()) + ")"));
#endif
    NIBBLER_VERIFY(!Paths::isFile(install.layout.logFile(other.port())));
}

// A stop never ends a program that is not the server, though it holds
// the port: here, this test itself.
NIBBLER_TEST_CASE(stopLeavesAnotherProgramAlone)
{
    LoopbackHttpServer other([](const LoopbackHttpServer::Request&) {
        LoopbackHttpServer::Reply reply;
        reply.body = "still here";
        return reply;
    });
    Install install;
    NIBBLER_VERIFY(install.ready);

    ServerProcess process;
    process.setLayout(install.layout);
    process.setSettings(settingsFor(other.port()));
    process.stop();
    NIBBLER_COMPARE(process.status().state, ServerState::Stopping);
    NIBBLER_VERIFY(waitFor([&] { return process.status().state != ServerState::Stopping; }, 10000));
    NIBBLER_COMPARE(process.status().state, ServerState::Stopped);
    NIBBLER_COMPARE(Http::get(other.url("/")).body, std::string("still here"));
}

// The server's own words on why it cannot start come back in the error.
NIBBLER_TEST_CASE(failingStartReportsTheServersMessage)
{
    Install install;
    NIBBLER_VERIFY(install.ready);
    setSwitch("FAKE_NIBBLER_FAIL", "update the NVIDIA driver to 616.41 or later");

    ServerProcess process;
    process.setLayout(install.layout);
    process.setSettings(settingsFor(freePort()));
    process.start();
    NIBBLER_VERIFY(waitFor([&] { return process.status().state != ServerState::Starting; }, 30000));
    NIBBLER_COMPARE(process.status().state, ServerState::Failed);
    const std::string& error = process.status().error;
    // The server's sentence first, as the status line shows the first
    // line; then what happened and the log.
    NIBBLER_VERIFY(error.rfind("Update the NVIDIA driver to 616.41 or later.\n\n", 0) == 0);
    NIBBLER_VERIFY(contains(error, "stopped while it was starting (exit code 1)"));
    NIBBLER_VERIFY(contains(error, "nibbler: update the NVIDIA driver to 616.41 or later"));
    NIBBLER_COMPARE(process.status().pid, 0);
}

// An out-of-memory start says what the application can change.
NIBBLER_TEST_CASE(anOutOfMemoryStartSaysWhatHelps)
{
    Install install;
    NIBBLER_VERIFY(install.ready);
    setSwitch("FAKE_NIBBLER_FAIL", "the engine did not start: kern::draft_screen_build(...): out of memory (2)");

    ServerProcess process;
    process.setLayout(install.layout);
    process.setSettings(settingsFor(freePort()));
    process.start();
    NIBBLER_VERIFY(waitFor([&] { return process.status().state != ServerState::Starting; }, 30000));
    NIBBLER_COMPARE(process.status().state, ServerState::Failed);
    const std::string& error = process.status().error;
    NIBBLER_VERIFY(error.rfind("The server ran out of memory while it was starting (kern::draft_screen_build(...): "
                               "out of memory (2)). A smaller conversation cache can help: Settings > Model and "
                               "memory > Conversation cache.\n\n",
                               0)
                   == 0);
}

// The server's reason, from its log's lines.
NIBBLER_TEST_CASE(theServersReasonIsFoundInItsLog)
{
    // The engine's refusal, with the notes a log written at the end puts
    // after it.
    NIBBLER_COMPARE(serverStartReason("nibbler: model files: C:\\Nibbler\\models (--models)\n"
                                      "nibbler: the engine did not start: not enough free memory (RAM) for the "
                                      "model: only 17.5 GiB of the 30.5 GiB that Windows has are free\n"
                                      "nibbler: vision: tower on the GPU\n"),
                    std::string("Not enough free memory (RAM) for the model: only 17.5 GiB of the 30.5 GiB that "
                                "Windows has are free."));
    // A "did not start" line wins over a later plain one.
    NIBBLER_COMPARE(serverStartReason("nibbler: the vision tower did not start: no GPU (start with --no-vision to "
                                      "serve text only)\nnibbler: no sockets\n"),
                    std::string("No GPU (start with --no-vision to serve text only)."));
    // A plain one, as the server's other refusals; a sentence that ends
    // with a full stop keeps one.
    NIBBLER_COMPARE(serverStartReason("load 1.0 s\nnibbler: --prompt-chunk must be 64, 256, 1024, 4096, 8192 or "
                                      "16384\n"),
                    std::string("--prompt-chunk must be 64, 256, 1024, 4096, 8192 or 16384."));
    NIBBLER_COMPARE(serverStartReason("nibbler: the engine did not start: the model does not fit.\n"),
                    std::string("The model does not fit."));
    // A heading of lines below it loses its colon.
    NIBBLER_COMPARE(serverStartReason("nibbler: the engine did not start: placement check failed:\n"
                                      "  spilled 0.33 GiB\n"),
                    std::string("Placement check failed."));
    // Only notes, or nothing of the server's: no reason.
    NIBBLER_COMPARE(serverStartReason("nibbler: model files: here\nnibbler: engine, x on http://127.0.0.1:8085, "
                                      "context 4096\nnibbler: stopping\n"),
                    std::string());
    NIBBLER_COMPARE(serverStartReason(""), std::string());
    NIBBLER_COMPARE(serverStartReason("engine: the start ran out of memory; starting again\n"), std::string());
}

// No server installed: said so, nothing started.
NIBBLER_TEST_CASE(missingServerFails)
{
    TempDir empty("nibbler-srvproc-empty");
    ServerProcess process;
    process.setLayout(ServerLayout(empty.path()));
    process.setSettings(settingsFor(freePort()));
    process.start();
    NIBBLER_VERIFY(waitFor([&] { return process.status().state != ServerState::Starting; }, 10000));
    NIBBLER_COMPARE(process.status().state, ServerState::Failed);
    NIBBLER_VERIFY(contains(process.status().error, std::string("there is no ") + kServerProgram + " in"));

    // Failed, a start may be tried again.
    process.start();
    NIBBLER_COMPARE(process.status().state, ServerState::Starting);
    NIBBLER_VERIFY(waitFor([&] { return process.status().state == ServerState::Failed; }, 10000));
}

// A server that dies while it runs has failed, with its last words.
NIBBLER_TEST_CASE(serverDyingWhileRunningFails)
{
    Install install;
    NIBBLER_VERIFY(install.ready);
    setSwitch("FAKE_NIBBLER_EXIT_AFTER_MS", "1500");

    ServerProcess process;
    process.setLayout(install.layout);
    process.setSettings(settingsFor(freePort()));
    process.start();
    NIBBLER_VERIFY(waitFor([&] { return process.status().state != ServerState::Starting; }, 30000));
    NIBBLER_COMPARE(process.status().state, ServerState::Running);
    const int pid = process.status().pid;
    NIBBLER_VERIFY(waitFor([&] { return process.status().state != ServerState::Running; }, 30000));
    NIBBLER_COMPARE(process.status().state, ServerState::Failed);
    const std::string& error = process.status().error;
    NIBBLER_VERIFY(contains(error, "stopped unexpectedly (exit code 3)"));
    NIBBLER_VERIFY(contains(error, "fake engine failure after 1500 ms"));
    NIBBLER_VERIFY(!isAlive(pid));
}

// A stop while the server loads cancels the start and ends the server.
NIBBLER_TEST_CASE(stopWhileStartingEndsTheServer)
{
    Install install;
    NIBBLER_VERIFY(install.ready);
    setSwitch("FAKE_NIBBLER_DELAY_MS", "60000");

    ServerProcess process;
    Recorder recorder(process);
    process.setLayout(install.layout);
    process.setSettings(settingsFor(freePort()));
    process.start();
    NIBBLER_VERIFY(waitFor([&] { return process.status().pid != 0; }, 10000));
    const int pid = process.status().pid;
    NIBBLER_COMPARE(process.status().state, ServerState::Starting);
    NIBBLER_VERIFY(isAlive(pid));

    process.stop();
    NIBBLER_COMPARE(process.status().state, ServerState::Stopping);
    NIBBLER_VERIFY(waitFor([&] { return process.status().state != ServerState::Stopping; }, 30000));
    NIBBLER_COMPARE(process.status().state, ServerState::Stopped);
    NIBBLER_VERIFY(waitGone(pid, 5000));
    for (const ServerStatus& s : recorder.seen) {
        NIBBLER_VERIFY(s.state != ServerState::Running);
        NIBBLER_VERIFY(s.state != ServerState::Failed);
    }
    // A start's progress that was on its way when the stop came is not
    // reported after it.
    NIBBLER_COMPARE(recorder.seen.back().state, ServerState::Stopped);
}

// The object goes, the server stays: the next one finds it and can stop
// it.
NIBBLER_TEST_CASE(serverOutlivesTheObject)
{
    Install install;
    NIBBLER_VERIFY(install.ready);
    const int port = freePort();
    int pid = 0;
    {
        ServerProcess process;
        process.setLayout(install.layout);
        process.setSettings(settingsFor(port));
        process.start();
        NIBBLER_VERIFY(waitFor([&] { return process.status().state != ServerState::Starting; }, 30000));
        NIBBLER_COMPARE(process.status().state, ServerState::Running);
        pid = process.status().pid;
    }
    MainThread::drain();
    NIBBLER_VERIFY(isAlive(pid));

    ServerProcess again;
    again.setLayout(install.layout);
    again.setSettings(settingsFor(port));
    again.refresh();
    NIBBLER_VERIFY(waitFor([&] { return again.status().state == ServerState::Running; }, 10000));
    NIBBLER_COMPARE(again.status().pid, pid);
    NIBBLER_VERIFY(!again.status().startedHere);
    again.stop();
    NIBBLER_VERIFY(waitFor([&] { return again.status().state == ServerState::Stopped; }, 30000));
    NIBBLER_VERIFY(waitGone(pid, 5000));
}

// Destroyed while its server loads: the object goes at once, the server
// goes on.
NIBBLER_TEST_CASE(destroyedWhileStarting)
{
    Install install;
    NIBBLER_VERIFY(install.ready);
    setSwitch("FAKE_NIBBLER_DELAY_MS", "60000");
    int pid = 0;
    const auto began = std::chrono::steady_clock::now();
    {
        ServerProcess process;
        process.setLayout(install.layout);
        process.setSettings(settingsFor(freePort()));
        process.start();
        NIBBLER_VERIFY(waitFor([&] { return process.status().pid != 0; }, 10000));
        pid = process.status().pid;
    }
    NIBBLER_VERIFY(std::chrono::steady_clock::now() - began < std::chrono::seconds(10));
    MainThread::drain();
    NIBBLER_VERIFY(isAlive(pid));
    // Install's destructor ends it.
}

// The model folder of settings.json reaches the server as --model-dir,
// beside --models; one that is not there is not passed.
NIBBLER_TEST_CASE(startPassesTheModelFolder)
{
    Install install;
    NIBBLER_VERIFY(install.ready);
    const std::string folder = Paths::parentDir(install.layout.root) + "/my models/checkpoint";
    NIBBLER_VERIFY(Paths::makePath(folder));

    ServerProcess process;
    ServerSettings settings = settingsFor(freePort());
    settings.modelDir = Paths::toNative(folder);
    process.setLayout(install.layout);
    process.setSettings(settings);
    process.start();
    NIBBLER_VERIFY(waitFor([&] { return process.status().state != ServerState::Starting; }, 30000));
    NIBBLER_COMPARE(process.status().error, std::string());
    NIBBLER_COMPARE(process.status().state, ServerState::Running);
    std::string log = install.logText(settings.port);
    NIBBLER_VERIFY(contains(log, " --models [" + Paths::toNative(install.layout.modelsDir()) + "]"));
    NIBBLER_VERIFY(contains(log, " --model-dir [" + Paths::toNative(folder) + "]"));
    process.stop();
    NIBBLER_VERIFY(waitFor([&] { return process.status().state == ServerState::Stopped; }, 30000));

    std::error_code gone;
    std::filesystem::remove_all(Paths::toFsPath(folder), gone);
    NIBBLER_VERIFY(!gone);
    settings.port = freePort();
    process.setSettings(settings);
    process.start();
    NIBBLER_VERIFY(waitFor([&] { return process.status().state != ServerState::Starting; }, 30000));
    NIBBLER_COMPARE(process.status().state, ServerState::Running);
    log = install.logText(settings.port);
    NIBBLER_VERIFY(contains(log, "fake: arguments: --port [" + std::to_string(settings.port) + "]"));
    NIBBLER_VERIFY(!contains(log, "--model-dir"));
    process.stop();
    NIBBLER_VERIFY(waitFor([&] { return process.status().state == ServerState::Stopped; }, 30000));
}

#ifndef _WIN32
// ---------------------------------------------------------------------
// nibbler.service, the server's systemd user service, with a stand-in
// for systemctl (and journalctl) first on PATH: its "service" is the fake
// server, started in a session of its own as systemd would start it.
// ---------------------------------------------------------------------

namespace {

// systemctl's stand-in. The state is the folder's: pid (the running main
// process), enabled (UnitFileState), code and status (how the last one
// ended, as systemd would have collected it), calls (every call), journal
// (the server's output), start-fails (a refused start).
const char* const kFakeSystemctl = R"sh(#!/bin/sh
here=$(dirname "$0")
echo "$*" >> "$here/calls"
[ "$1" = --user ] || exit 1
pid=$(cat "$here/pid" 2>/dev/null || echo 0)
case "$2" in
  show)
    if [ "$pid" != 0 ] && kill -0 "$pid" 2>/dev/null; then active=active; else active=inactive; pid=0; fi
    echo "MainPID=$pid"
    echo "ActiveState=$active"
    echo "UnitFileState=$(cat "$here/enabled")"
    echo "ExecMainPID=$(cat "$here/lastpid" 2>/dev/null || echo 0)"
    echo "ExecMainCode=$(cat "$here/code" 2>/dev/null || echo 0)"
    echo "ExecMainStatus=$(cat "$here/status" 2>/dev/null || echo 0)" ;;
  start)
    if [ -f "$here/start-fails" ]; then cat "$here/start-fails" >&2; exit 1; fi
    setsid "$FAKE_SERVICE_EXE" --port "$FAKE_SERVICE_PORT" --models "$FAKE_SERVICE_MODELS" \
        </dev/null >>"$here/journal" 2>&1 &
    echo $! > "$here/pid"
    echo $! > "$here/lastpid" ;;
  stop)
    [ "$pid" != 0 ] && kill -TERM "$pid" 2>/dev/null
    rm -f "$here/pid" ;;
  *) exit 1 ;;
esac
exit 0
)sh";

const char* const kFakeJournalctl = R"sh(#!/bin/sh
cat "$(dirname "$0")/journal" 2>/dev/null
exit 0
)sh";

// Sets an environment variable for one scope, and puts back what was there.
class EnvironmentScope
{
public:
    EnvironmentScope(const char* name, const std::string& value) : m_name(name)
    {
        if (const char* old = std::getenv(name)) {
            m_had = true;
            m_old = old;
        }
        ::setenv(name, value.c_str(), 1);
    }
    ~EnvironmentScope()
    {
        if (m_had)
            ::setenv(m_name, m_old.c_str(), 1);
        else
            ::unsetenv(m_name);
    }
    EnvironmentScope(const EnvironmentScope&) = delete;
    EnvironmentScope& operator=(const EnvironmentScope&) = delete;

private:
    const char* m_name;
    bool m_had = false;
    std::string m_old;
};

bool writeText(const std::string& path, const std::string& text)
{
    return Paths::writeFileAtomically(path, text);
}

std::string readText(const std::string& path)
{
    std::string text;
    Paths::readFile(path, &text);
    return text;
}

// The stand-ins in a folder of their own, first on PATH, and a unit file
// for `layout` (or `execStart`) in a config folder of their own.
class FakeSystemd
{
public:
    FakeSystemd(const Install& install, int port, const std::string& enabled,
                const std::string& execStart = std::string())
        : m_dir("nibbler-systemd")
        , m_path("PATH", m_dir.path() + ":" + (std::getenv("PATH") ? std::getenv("PATH") : "/usr/bin:/bin"))
        , m_config("XDG_CONFIG_HOME", m_dir.path() + "/config")
        , m_exe("FAKE_SERVICE_EXE", install.layout.exe())
        , m_port("FAKE_SERVICE_PORT", std::to_string(port))
        , m_models("FAKE_SERVICE_MODELS", install.layout.modelsDir())
    {
        const std::string start = execStart.empty() ? install.layout.root + "/start-nibbler.sh" : execStart;
        ready = m_dir.isValid() && writeText(m_dir.path() + "/systemctl", kFakeSystemctl)
                && writeText(m_dir.path() + "/journalctl", kFakeJournalctl)
                && ::chmod((m_dir.path() + "/systemctl").c_str(), 0755) == 0
                && ::chmod((m_dir.path() + "/journalctl").c_str(), 0755) == 0
                && writeText(m_dir.path() + "/enabled", enabled + "\n")
                && Paths::makePath(m_dir.path() + "/config/systemd/user")
                && writeText(m_dir.path() + "/config/systemd/user/nibbler.service",
                             "[Service]\nType=exec\nExecStart=\"" + start + "\"\nKillSignal=SIGTERM\n");
    }

    ~FakeSystemd()
    {
        const int pid = mainPid();
        if (pid > 0) {
            ::kill(pid, SIGKILL);
            waitGone(pid, 5000);
        }
    }

    FakeSystemd(const FakeSystemd&) = delete;
    FakeSystemd& operator=(const FakeSystemd&) = delete;

    // Starts the "service" as the session would, not through the object.
    bool startService() const
    {
        return ConsoleProgram::run(m_dir.path() + "/systemctl", { "--user", "start", "nibbler.service" }).ok();
    }

    int mainPid() const { return std::atoi(readText(m_dir.path() + "/pid").c_str()); }
    std::string calls() const { return readText(m_dir.path() + "/calls"); }
    void set(const std::string& name, const std::string& text) const { writeText(m_dir.path() + "/" + name, text); }

    bool ready = false;

private:
    TempDir m_dir;
    EnvironmentScope m_path;
    EnvironmentScope m_config;
    EnvironmentScope m_exe;
    EnvironmentScope m_port;
    EnvironmentScope m_models;
};

int fakesUnder(const std::string& folder)
{
    int count = 0;
    for (const int pid : ProcessTable::named("nibbler"))
        if (ProcessTable::executable(pid).rfind(folder + "/", 0) == 0 && isAlive(pid))
            ++count;
    return count;
}

} // namespace

// The installation's service, enabled (install.sh --autostart): the start
// is systemd's, and so is the stop. The output is the journal's, so the
// log file stays untouched.
NIBBLER_TEST_CASE(anEnabledServiceStartsAndStopsThroughSystemd)
{
    Install install;
    NIBBLER_VERIFY(install.ready);
    const int port = freePort();
    FakeSystemd systemd(install, port, "enabled");
    NIBBLER_VERIFY(systemd.ready);

    ServerProcess process;
    process.setLayout(install.layout);
    process.setSettings(settingsFor(port));
    process.start();
    NIBBLER_VERIFY(waitFor([&] { return process.status().state != ServerState::Starting; }, 30000));
    NIBBLER_COMPARE(process.status().error, std::string());
    NIBBLER_COMPARE(process.status().state, ServerState::Running);
    const int pid = systemd.mainPid();
    NIBBLER_VERIFY(pid > 0);
    NIBBLER_COMPARE(process.status().pid, pid);
    NIBBLER_VERIFY(process.status().startedHere);
    NIBBLER_VERIFY(contains(systemd.calls(), "--user start nibbler.service\n"));
    NIBBLER_VERIFY(!Paths::isFile(install.layout.logFile(port)));
    NIBBLER_COMPARE(fakesUnder(install.layout.root), 1);

    process.stop();
    NIBBLER_VERIFY(waitFor([&] { return process.status().state != ServerState::Stopping; }, 30000));
    NIBBLER_COMPARE(process.status().state, ServerState::Stopped);
    std::cout << systemd.calls();
    NIBBLER_VERIFY(contains(systemd.calls(), "--user stop --no-block nibbler.service\n"));
    NIBBLER_VERIFY(waitGone(pid, 5000));
}

// The service already starting (with the session): its server is taken
// up while it loads, never started a second time, and stopped through
// systemd.
NIBBLER_TEST_CASE(aServiceThatIsStartingIsTakenUp)
{
    Install install;
    NIBBLER_VERIFY(install.ready);
    const int port = freePort();
    FakeSystemd systemd(install, port, "enabled");
    NIBBLER_VERIFY(systemd.ready);
    setSwitch("FAKE_NIBBLER_DELAY_MS", "1500");
    NIBBLER_VERIFY(systemd.startService());
    const int pid = systemd.mainPid();
    NIBBLER_VERIFY(pid > 0);

    ServerProcess process;
    Recorder recorder(process);
    process.setLayout(install.layout);
    process.setSettings(settingsFor(port));
    process.start();
    NIBBLER_VERIFY(waitFor([&] { return process.status().state != ServerState::Starting; }, 30000));
    NIBBLER_COMPARE(process.status().state, ServerState::Running);
    NIBBLER_COMPARE(process.status().pid, pid);
    bool sawStarting = false;
    for (const ServerStatus& s : recorder.seen)
        sawStarting = sawStarting || (s.state == ServerState::Starting && s.pid == pid);
    NIBBLER_VERIFY(sawStarting);
    // One start, the session's.
    const std::string calls = systemd.calls();
    NIBBLER_VERIFY(calls.find("start nibbler.service") == calls.rfind("start nibbler.service"));
    NIBBLER_COMPARE(fakesUnder(install.layout.root), 1);

    process.stop();
    NIBBLER_VERIFY(waitFor([&] { return process.status().state == ServerState::Stopped; }, 30000));
    NIBBLER_VERIFY(contains(systemd.calls(), "stop --no-block nibbler.service"));
    NIBBLER_VERIFY(waitGone(pid, 5000));
}

// The service's server running already, found on its port: adopted, and
// its stop is systemd's; a refresh after it finds nothing.
NIBBLER_TEST_CASE(aRunningServiceIsStoppedThroughSystemd)
{
    Install install;
    NIBBLER_VERIFY(install.ready);
    const int port = freePort();
    FakeSystemd systemd(install, port, "disabled");
    NIBBLER_VERIFY(systemd.ready);
    NIBBLER_VERIFY(systemd.startService());
    const int pid = systemd.mainPid();
    NIBBLER_VERIFY(answersHealth(port, 10000));

    ServerProcess process;
    process.setLayout(install.layout);
    process.setSettings(settingsFor(port));
    process.refresh();
    NIBBLER_VERIFY(waitFor([&] { return process.status().state == ServerState::Running; }, 10000));
    NIBBLER_COMPARE(process.status().pid, pid);
    NIBBLER_VERIFY(!process.status().startedHere);
    process.stop();
    NIBBLER_VERIFY(waitFor([&] { return process.status().state == ServerState::Stopped; }, 30000));
    NIBBLER_VERIFY(contains(systemd.calls(), "stop --no-block nibbler.service"));
    NIBBLER_VERIFY(waitGone(pid, 5000));
}

// The service's server dying: how, as systemd has it, and the journal's
// last lines.
NIBBLER_TEST_CASE(theServicesServerDyingSaysHow)
{
    Install install;
    NIBBLER_VERIFY(install.ready);
    const int port = freePort();
    FakeSystemd systemd(install, port, "enabled");
    NIBBLER_VERIFY(systemd.ready);

    ServerProcess process;
    process.setLayout(install.layout);
    process.setSettings(settingsFor(port));
    process.start();
    NIBBLER_VERIFY(waitFor([&] { return process.status().state != ServerState::Starting; }, 30000));
    NIBBLER_COMPARE(process.status().state, ServerState::Running);
    const int pid = systemd.mainPid();
    systemd.set("code", "2\n");
    systemd.set("status", "9\n");
    ::kill(pid, SIGKILL);
    NIBBLER_VERIFY(waitFor([&] { return process.status().state == ServerState::Failed; }, 10000));
    const std::string error = process.status().error;
    std::cout << "   " << error << '\n';
    NIBBLER_VERIFY(contains(error, "stopped unexpectedly (signal 9"));
    NIBBLER_VERIFY(contains(error, "The server's log ends with:"));
    NIBBLER_VERIFY(contains(error, "nibbler"));
}

// A start that fails in the service: the server's own words, from the
// journal; and a start systemd refuses says so.
NIBBLER_TEST_CASE(aFailingServiceStartSaysWhatTheJournalSays)
{
    Install install;
    NIBBLER_VERIFY(install.ready);
    const int port = freePort();
    FakeSystemd systemd(install, port, "enabled");
    NIBBLER_VERIFY(systemd.ready);
    setSwitch("FAKE_NIBBLER_FAIL", "Not enough memory for the model on this machine.");

    ServerProcess process;
    process.setLayout(install.layout);
    process.setSettings(settingsFor(port));
    process.start();
    NIBBLER_VERIFY(waitFor([&] { return process.status().state != ServerState::Starting; }, 30000));
    NIBBLER_COMPARE(process.status().state, ServerState::Failed);
    std::cout << "   " << process.status().error << '\n';
    NIBBLER_VERIFY(contains(process.status().error, "stopped while it was starting"));
    NIBBLER_VERIFY(contains(process.status().error, "Not enough memory for the model on this machine."));
    setSwitch("FAKE_NIBBLER_FAIL", "");

    systemd.set("start-fails", "Job for nibbler.service failed because the control process exited.\n");
    process.start();
    NIBBLER_VERIFY(waitFor([&] { return process.status().state == ServerState::Failed
                                         && contains(process.status().error, "could not be started"); },
                           10000));
    NIBBLER_VERIFY(contains(process.status().error, "Job for nibbler.service failed"));
    NIBBLER_VERIFY(contains(process.status().error, "journalctl --user -u nibbler.service"));
    NIBBLER_COMPARE(fakesUnder(install.layout.root), 0);
}

// A service that is not enabled, or another installation's: the server is
// started here, as without systemd.
NIBBLER_TEST_CASE(aServiceNotEnabledOrNotThisInstallationsIsLeftAlone)
{
    Install install;
    NIBBLER_VERIFY(install.ready);
    for (const bool other : { false, true }) {
        NIBBLER_DATA_ROW(other ? "another installation's" : "not enabled");
        const int port = freePort();
        FakeSystemd systemd(install, port, other ? "enabled" : "disabled",
                            other ? std::string("/opt/elsewhere/start-nibbler.sh") : std::string());
        NIBBLER_VERIFY(systemd.ready);
        ServerProcess process;
        process.setLayout(install.layout);
        process.setSettings(settingsFor(port));
        process.start();
        NIBBLER_VERIFY(waitFor([&] { return process.status().state != ServerState::Starting; }, 30000));
        NIBBLER_COMPARE(process.status().state, ServerState::Running);
        NIBBLER_VERIFY(!contains(systemd.calls(), "start nibbler.service"));
        NIBBLER_VERIFY(contains(install.logText(port), "fake: arguments: --port"));
        NIBBLER_COMPARE(systemd.mainPid(), 0);
        process.stop();
        NIBBLER_VERIFY(waitFor([&] { return process.status().state == ServerState::Stopped; }, 30000));
        NIBBLER_VERIFY(!contains(systemd.calls(), "stop --no-block"));
    }
}
#endif
