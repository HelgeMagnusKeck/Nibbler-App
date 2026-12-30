#pragma once

// An installation of the server for one test, with the stand-in
// (tests/fake_nibbler) as its program, kernels of the test's making and
// model folders: what the application finds, asks, starts and stops. Every
// server that runs from it is ended with the object. Include it before
// anything that brings in windows.h (it brings in winsock2).

#include "LoopbackHttpServer.h"

#include "TempDir.h"

#include "core/MainThread.h"
#include "core/Timer.h"
#include "core/utils/Paths.h"
#include "core/utils/Sha256.h"
#include "core/utils/WideString.h"
#include "net/HttpClient.h"
#include "server/ConsoleProgram.h"
#include "server/Kernels.h"
#include "server/ServerLayout.h"
#include "server/ServerSettings.h"

#ifdef _WIN32
#include <tlhelp32.h>
#else
#include "server/ProcessTableLinux.h"

#include <csignal>
#include <sys/stat.h>
#endif

#include <nlohmann/json.hpp>

#include <chrono>
#include <cwctype>
#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <thread>
#include <vector>

namespace nibbler::test {

inline bool contains(const std::string& text, const std::string& part)
{
    return text.find(part) != std::string::npos;
}

// Runs the main thread's queue and timers until `done` holds, or `ms` have passed.
inline bool waitFor(const std::function<bool()>& done, int ms = 20000)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (true) {
        Timer::tick();
        MainThread::drain();
        if (done())
            return true;
        if (std::chrono::steady_clock::now() >= deadline)
            return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
}

// Sets a variable of this process's environment, which the server it
// starts inherits; empty removes it.
inline void setSwitch(const char* name, const std::string& value)
{
#ifdef _WIN32
    SetEnvironmentVariableW(toWide(name).c_str(), value.empty() ? nullptr : toWide(value).c_str());
    _wputenv_s(toWide(name).c_str(), toWide(value).c_str());
#else
    if (value.empty())
        ::unsetenv(name);
    else
        ::setenv(name, value.c_str(), 1);
#endif
}

inline void clearSwitches()
{
    for (const char* name : { "FAKE_NIBBLER_FAIL", "FAKE_NIBBLER_DELAY_MS", "FAKE_NIBBLER_EXIT_AFTER_MS",
                              "FAKE_NIBBLER_STOP", "FAKE_NIBBLER_STOP_MS" })
        setSwitch(name, "");
}

#ifdef _WIN32
// Every process this run starts goes into a job that ends them with the
// run, however it ends: no stand-in survives the tests.
inline void endChildrenWithThisRun()
{
    static const HANDLE job = CreateJobObjectW(nullptr, nullptr);
    if (!job)
        return;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = {};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
    AssignProcessToJobObject(job, GetCurrentProcess());
}

inline bool isAlive(int pid)
{
    const HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, static_cast<DWORD>(pid));
    if (!process)
        return false;
    const bool alive = WaitForSingleObject(process, 0) == WAIT_TIMEOUT;
    CloseHandle(process);
    return alive;
}

inline bool waitGone(int pid, int ms)
{
    const HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, static_cast<DWORD>(pid));
    if (!process)
        return true;
    const bool gone = WaitForSingleObject(process, static_cast<DWORD>(ms)) == WAIT_OBJECT_0;
    CloseHandle(process);
    return gone;
}

inline std::wstring lowered(std::wstring text)
{
    for (wchar_t& c : text)
        c = static_cast<wchar_t>(std::towlower(c));
    return text;
}

// Ends every nibbler.exe that runs from under `folder` -- the fakes a case
// started and did not get to stop, having failed first -- and nothing
// else: a nibbler.exe anywhere else, a real server, is never touched.
inline void endFakesUnder(const std::string& folder)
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
inline void endChildrenWithThisRun() {}

// Running, and not a zombie waiting for its parent.
inline bool isAlive(int pid)
{
    if (pid <= 0 || ::kill(pid, 0) != 0)
        return false;
    std::string stat;
    if (!Paths::readFile("/proc/" + std::to_string(pid) + "/stat", &stat))
        return false;
    const size_t close = stat.rfind(')');
    return close == std::string::npos || close + 2 >= stat.size() || stat[close + 2] != 'Z';
}

inline bool waitGone(int pid, int ms)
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
inline void endFakesUnder(const std::string& folder)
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

// A package's files, by their path in it, and what they hold.
using PackedFiles = std::map<std::string, std::string>;
#ifdef _WIN32
inline const char* const kPackageEnding = ".zip";
#else
inline const char* const kPackageEnding = ".tar.gz";
#endif

// `files` in one folder, `top`, packed by the system's tar. The archive's
// path; empty where tar failed.
inline std::string pack(const TempDir& dir, const std::string& top, const PackedFiles& files)
{
    static int made = 0;
    const std::string base = Paths::fromFsPath(std::filesystem::path(dir.path())) + "/packed-" + std::to_string(++made);
    for (const auto& [path, text] : files) {
        const std::string file = base + "/" + top + "/" + path;
        Paths::makePath(Paths::parentDir(file));
        Paths::writeFileAtomically(file, text);
#ifndef _WIN32
        if (Paths::fileName(file) == kServerExeName)
            ::chmod(file.c_str(), 0755);
#endif
    }
    ConsoleProgram::Options options;
    options.workingDir = base;
    const std::string name = std::string("package") + kPackageEnding;
#ifdef _WIN32
    const auto tar = ConsoleProgram::run(ConsoleProgram::systemProgram("tar.exe"), { "-a", "-cf", name, top }, options);
#else
    const auto tar = ConsoleProgram::run(ConsoleProgram::systemProgram("tar"), { "-czf", name, top }, options);
#endif
    return tar.ok() ? base + "/" + name : std::string();
}

// The server's package as a release has it: one top folder and SHA256SUMS
// over everything. `tamper` changes the files after the sums were made.
inline std::string packServer(const TempDir& dir, const PackedFiles& files,
                              const std::function<void(PackedFiles&)>& tamper = {})
{
    PackedFiles all = files;
    std::string sums;
    for (const auto& [path, text] : files)
        sums += Sha256::hex(text.data(), text.size()) + "  " + path + "\n";
    all["SHA256SUMS"] = sums;
    if (tamper)
        tamper(all);
    return pack(dir, "top", all);
}

class FakeInstallation
{
public:
    using Json = nlohmann::ordered_json;

    // The folder's name has a space, which the command line has to quote.
    // `program` false: an empty folder.
    explicit FakeInstallation(bool program = true) : dir("nibbler install")
    {
        layout = ServerLayout(dir.path() + "/server");
        if (program)
            install();
    }
    // Before the folder goes: a program that runs from it cannot be
    // deleted.
    ~FakeInstallation() { endFakesUnder(dir.path()); }
    FakeInstallation(const FakeInstallation&) = delete;
    FakeInstallation& operator=(const FakeInstallation&) = delete;

    void install(const std::string& version = "1.0.0")
    {
        std::error_code error;
        Paths::makePath(layout.binDir());
        std::filesystem::copy_file(Paths::toFsPath(FAKE_NIBBLER_EXE), Paths::toFsPath(layout.exe()),
                                   std::filesystem::copy_options::overwrite_existing, error);
        write(layout.packageFile(), Json { { "name", "nibbler" }, { "version", version }, { "interface", 1 },
                                           { "platform", Kernels::platform() }, { "kernels", Json::array() } }.dump());
    }

    static void write(const std::string& path, const std::string& text)
    {
        Paths::makePath(Paths::parentDir(path));
        Paths::writeFileAtomically(path, text);
    }

    // An option as --describe prints it.
    static Json option(const std::string& name, const std::string& key, const std::string& kind, const Json& preset,
                       const std::string& help, bool changesOutput = false, const std::vector<std::string>& choices = {},
                       const std::string& section = "")
    {
        return { { "name", name }, { "key", key }, { "help", help }, { "kind", kind }, { "default", preset },
                 { "choices", choices }, { "changes_output", changesOutput }, { "section", section } };
    }

    // The files of a kernel's folder: one of the stand-in (`its`:
    // tests/fake_nibbler), with context and slots before the options given.
    // `card`: its model.json, null for none. `its` may name its "version",
    // the "interface" it is made for, and that it "decidesContext" where
    // none is set.
    static PackedFiles kernelFiles(const std::string& name, Json its = Json::object(), const Json& card = nullptr)
    {
        its["name"] = name;
        its["version"] = its.value("version", "1.0.0");
        const std::string context = its.value("decidesContext", false) ? "" : std::to_string(its.value("context", 4096));
        Json options = { option("context", "context", "integer", context, "tokens of each conversation"),
                         option("slots", "slots", "integer", std::to_string(its.value("slots", 2)), "requests at once") };
        for (const Json& more : its.value("options", Json::array()))
            options.push_back(more);
        its["options"] = options;
        PackedFiles files;
        files["fake.json"] = its.dump();
        files[kKernelFileName] = "a stand-in's kernel " + its["version"].get<std::string>();
        files["package.json"] = Json { { "name", "nibbler-kernel" }, { "kernel", name }, { "version", its["version"] },
                                       { "commit", "abc" }, { "interface", its.value("interface", 1) },
                                       { "platform", Kernels::platform() } }.dump();
        if (!card.is_null())
            files["model.json"] = card.dump();
        return files;
    }

    // Such a kernel in the installation; `packaged`: one the server's
    // package brought.
    void addKernel(const std::string& name, const Json& its = Json::object(), const Json& card = nullptr,
                   bool packaged = true)
    {
        for (const auto& [file, text] : kernelFiles(name, its, card))
            write(layout.kernelsDir() + "/" + name + "/" + file, text);
        std::string text;
        Paths::readFile(layout.packageFile(), &text);
        Json package = Json::parse(text, nullptr, false);
        if (!packaged || !package.is_object())
            return;
        package["kernels"].push_back({ { "name", name }, { "version", its.value("version", "1.0.0") } });
        write(layout.packageFile(), package.dump());
    }
    // A kernel's file in the installation, as text.
    std::string kernelText(const std::string& name, const std::string& file = kKernelFileName) const
    {
        std::string text;
        Paths::readFile(layout.kernelsDir() + "/" + name + "/" + file, &text);
        return text;
    }

    // The text of a model's file, and a file entry of model.json for it.
    static std::string weights(const std::string& name) { return "the bytes of " + name + "\n"; }
    static Json file(const std::string& name)
    {
        const std::string text = weights(name);
        return { { "name", name }, { "size", text.size() }, { "sha256", Sha256::hex(text.data(), text.size()) },
                 { "repo", "example/test" }, { "commit", "abc" }, { "path", name } };
    }
    // A model.json with the model's own part of config.json and
    // weights.bin, and those given.
    static Json card(const std::string& kernel, const std::string& title, const std::vector<Json>& parts = {})
    {
        Json all = { { { "name", "model" }, { "title", "Model" }, { "folder", kernel + "-model" }, { "required", true },
                       { "files", { file("config.json"), file("weights.bin") } } } };
        for (const Json& part : parts)
            all.push_back(part);
        return { { "format", 1 }, { "kernel", kernel }, { "title", title }, { "about", "A model for the tests." },
                 { "license", { { "name", "MIT" }, { "url", "https://example.com" } } },
                 { "memory", { { "gpu_gib", 1 }, { "ram_gib", 1 } } }, { "parts", all } };
    }

    // The download host of those files: a LoopbackHttpServer's handler.
    static LoopbackHttpServer::Reply hosted(const LoopbackHttpServer::Request& request)
    {
        LoopbackHttpServer::Reply reply;
        const std::string from = "/example/test/resolve/abc/";
        if (request.path.rfind(from, 0) == 0)
            reply.body = weights(request.path.substr(from.size()));
        else
            reply.status = 404;
        return reply;
    }

    // A package with the stand-in in it, for the interface `api`, and the
    // kernels here that came with one.
    std::string package(const std::string& version, int api = 1) const
    {
        PackedFiles files;
        Paths::readFile(FAKE_NIBBLER_EXE, &files[std::string("bin/") + kServerExeName]);
        std::string text;
        Paths::readFile(layout.packageFile(), &text);
        Json package = Json::parse(text, nullptr, false);
        for (const Json& kernel : package["kernels"]) {
            const std::string name = kernel["name"];
            for (const char* file : { "fake.json", kKernelFileName, "package.json", "model.json" })
                if (const std::string its = kernelText(name, file); !its.empty())
                    files["bin/kernels/" + name + "/" + file] = its;
        }
        package["version"] = version;
        package["interface"] = api;
        files["package.json"] = package.dump();
        return packServer(dir, files);
    }

    // A folder of a model of card()'s, complete.
    std::string addModelFolder(const std::string& name)
    {
        const std::string folder = dir.path() + "/" + name;
        for (const char* its : { "config.json", "weights.bin" })
            write(folder + "/" + its, weights(its));
        return ServerLayout::normalized(folder);
    }

    // The kernels "first" and "second" with a model of each in the
    // settings: "first" is the default, loads in `loadMs` and has routes;
    // the port is a free one.
    ServerSettings twoModels(int loadMs = 0)
    {
        addKernel("first", { { "abilities", { "routes" } }, { "loadMs", loadMs }, { "context", 8192 }, { "slots", 4 },
                             { "fixedGib", 2.0 }, { "poolGib", 0.5 }, { "pinnedGib", 0.25 }, { "layers", 2 },
                             { "experts", 8 }, { "topK", 2 },
                             { "options", { option("fast-reads", "fastReads", "flag", "on", "reads faster"),
                                            option("effort", "effort", "choice", "low", "how hard it thinks", true,
                                                   { "none", "low", "high" }) } } },
                  card("first", "First model"));
        addKernel("second", { { "fixedGib", 1.0 } }, card("second", "Second model"));
        ServerSettings settings;
        settings.port = freePort();
        settings.models = { { .name = "first", .dir = addModelFolder("first files"), .kernel = "first" },
                            { .name = "second", .dir = addModelFolder("second files"), .kernel = "second" } };
        settings.save(layout.settingsFile());
        return settings;
    }

    std::string logText() const
    {
        std::string text;
        Paths::readFile(layout.logFile(), &text);
        return text;
    }

    // Starts the server as the Start menu would: not through the
    // application. Its PID; 0 where it did not start.
    int launchElsewhere() const
    {
#ifdef _WIN32
        std::wstring line = L"\"" + toWide(Paths::toNative(layout.exe())) + L"\" --settings \""
                          + toWide(Paths::toNative(layout.settingsFile())) + L"\"";
        STARTUPINFOW startup = {};
        startup.cb = sizeof(startup);
        PROCESS_INFORMATION info = {};
        if (!CreateProcessW(nullptr, line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &startup,
                            &info))
            return 0;
        CloseHandle(info.hThread);
        CloseHandle(info.hProcess);
        return static_cast<int>(info.dwProcessId);
#else
        // A shell starts it in the background and ends, so it is not this
        // process's child.
        const ConsoleProgram::Result result = ConsoleProgram::run(
            ConsoleProgram::systemProgram("sh"),
            { "-c", "\"$0\" --settings \"$1\" </dev/null >/dev/null 2>&1 & echo $!", layout.exe(), layout.settingsFile() });
        return result.ok() ? std::atoi(result.output.c_str()) : 0;
#endif
    }

    TempDir dir;
    ServerLayout layout;
};

inline bool answersHealth(int port, int ms = 10000)
{
    return waitFor([port] {
        Http::Options options;
        options.timeoutMs = 1000;
        return Http::get("http://127.0.0.1:" + std::to_string(port) + "/health", options).status == 200;
    }, ms);
}

} // namespace nibbler::test
