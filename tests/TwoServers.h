#pragma once

// Both servers on one PC, for the tests of the switch between them: the
// Qwen server's installation and the Mistral 5 Nano server's folder, each
// with the stand-in (tests/fake_nibbler) as its program -- the Nano one
// told so by the file fake-nano beside it -- and the Nano checkpoint's
// files as small placeholders. Every stand-in a case started is ended with
// the object, however the case ends.

#include "TempDir.h"

#include "app/ServerController.h"
#include "core/MainThread.h"
#include "core/Timer.h"
#include "core/settings/SettingsManager.h"
#include "core/utils/Paths.h"
#include "core/utils/Sha256.h"
#include "server/MistralServer.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <windows.h>
#pragma comment(lib, "ws2_32.lib")
#else
#include <arpa/inet.h>
#include <csignal>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <thread>
#include <vector>

namespace nibbler::test {

inline void writeText(const std::string& path, const std::string& content)
{
    const std::filesystem::path fsPath = Paths::toFsPath(path);
    std::filesystem::create_directories(fsPath.parent_path());
    std::ofstream out(fsPath, std::ios::binary);
    out << content;
}

// Runs the main thread's queue until `done`, at most `ms`.
inline bool runUntil(const std::function<bool()>& done, int ms = 30000)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (std::chrono::steady_clock::now() < deadline) {
        // As the frame loop: the main thread's queue, then the timers due.
        MainThread::drain();
        Timer::tick();
        if (done())
            return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    MainThread::drain();
    return done();
}

// A port nothing listens on now.
inline int unusedPort()
{
#ifdef _WIN32
    WSADATA data;
    WSAStartup(MAKEWORD(2, 2), &data);
    const SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
#else
    const int s = ::socket(AF_INET, SOCK_STREAM, 0);
#endif
    sockaddr_in address = {};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int port = 0;
    if (bind(s, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0) {
#ifdef _WIN32
        int length = sizeof(address);
#else
        socklen_t length = sizeof(address);
#endif
        getsockname(s, reinterpret_cast<sockaddr*>(&address), &length);
        port = ntohs(address.sin_port);
    }
#ifdef _WIN32
    closesocket(s);
    WSACleanup();
#else
    ::close(s);
#endif
    return port;
}

inline void endProcess(int pid)
{
    if (pid <= 0)
        return;
#ifdef _WIN32
    const HANDLE process = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, static_cast<DWORD>(pid));
    if (!process)
        return;
    TerminateProcess(process, 1);
    WaitForSingleObject(process, 5000);
    CloseHandle(process);
#else
    ::kill(pid, SIGKILL);
#endif
}

// The Nano checkpoint's files a check looks for, the shard a placeholder.
inline void writeNanoCheckpoint(const std::string& folder, const std::string& shard = "consolidated-00001-of-00001")
{
    writeText(folder + "/params.json", R"({"dim": 4096})");
    writeText(folder + "/tekken.json", R"({"config": {}})");
    writeText(folder + "/" + shard + ".safetensors", std::string(4096, 'w'));
}

class TwoServers
{
public:
    TwoServers()
        : m_dir("nibbler two servers")
        , settings(m_dir.path() + "/settings.db")
    {
        qwenRoot = ModelFolder::normalized(m_dir.path() + "/Qwen");
        nanoFolder = ModelFolder::normalized(m_dir.path() + "/Nano server");
        nanoModel = ModelFolder::normalized(m_dir.path() + "/Nano model");
        qwenPort = unusedPort();
        nanoPort = unusedPort();
        while (nanoPort == qwenPort)
            nanoPort = unusedPort();

        // The Qwen server's installation: the stand-in, its package and
        // settings, and a manifest of one small model file, put in place
        // by the model job (complete()).
        const ServerLayout layout(qwenRoot);
        std::error_code error;
        Paths::makePath(layout.binDir());
        std::filesystem::copy_file(Paths::toFsPath(FAKE_NIBBLER_EXE), Paths::toFsPath(layout.exe()), error);
        bool ok = !error;
        writeText(layout.packageFile(), R"({"version": "0.4.10"})");
        writeText(layout.settingsFile(), "{\"port\": " + std::to_string(qwenPort) + ", \"ctx\": 4096, \"slots\": 2}");
        const std::string weights(8192, 'q');
        writeText(layout.manifestFile(),
                  R"({"format": 1, "files": [{"dir": "test", "name": "weights.bin", "size": )"
                      + std::to_string(weights.size()) + R"(, "sha256": ")" + Sha256::hex(weights.data(), weights.size())
                      + R"(", "source": {"repo": "example/test", "commit": "0123456789abcdef", "path": "weights.bin"}}]})");
        m_source = m_dir.path() + "/source";
        writeText(m_source + "/models/test/weights.bin", weights);
        settings.server()->setInstallFolder(qwenRoot);

        // The Mistral server's folder, its program in bin as a package lays
        // it out, and its checkpoint.
        Paths::makePath(nanoFolder + "/bin");
        std::filesystem::copy_file(Paths::toFsPath(FAKE_NIBBLER_EXE),
                                   Paths::toFsPath(nanoFolder + "/bin/" + kServerExeName), error);
        ok = ok && !error;
        writeText(nanoFolder + "/bin/fake-nano", "");
        writeNanoCheckpoint(nanoModel);
        ready = ok && m_dir.isValid();
    }

    ~TwoServers()
    {
        for (const int pid : m_pids)
            endProcess(pid);
    }

    TwoServers(const TwoServers&) = delete;
    TwoServers& operator=(const TwoServers&) = delete;

    // The Mistral server set up in the application's settings, its port
    // its own.
    void setUpMistral()
    {
        settings.server()->setMistralServerFolder(nanoFolder);
        settings.server()->setMistralModelFolder(nanoModel);
        MistralSettings options;
        options.port = nanoPort;
        options.ctx = 16384;
        options.slots = 2;
        settings.server()->setMistralOptions(options.toJson());
    }

    // The Qwen server's model put in place by the controller's model job.
    bool installQwenModel(ServerController& controller)
    {
        bool finished = false;
        bool ok = false;
        ScopedConnection connection = controller.modelInstallFinished.connect([&](const ModelInstallResult& r) {
            finished = true;
            ok = r.ok;
        });
        if (!controller.installModels(m_source))
            return false;
        return runUntil([&finished] { return finished; }) && ok && controller.installation().ready();
    }

    // Remembers the process that runs now, to end it should the case fail.
    void track(const ServerController& controller)
    {
        if (controller.status().pid > 0)
            m_pids.push_back(controller.status().pid);
    }

    std::string logOfMistral() const
    {
        std::string text;
        Paths::readFile(Paths::appData() + "/logs/mistral-" + std::to_string(nanoPort) + ".log", &text);
        return text;
    }

    std::string path() const { return m_dir.path(); }

    std::string qwenRoot;
    std::string nanoFolder;
    std::string nanoModel;
    int qwenPort = 0;
    int nanoPort = 0;
    bool ready = false;

private:
    TempDir m_dir;

public:
    SettingsManager settings;

private:
    std::string m_source;
    std::vector<int> m_pids;
};

} // namespace nibbler::test
