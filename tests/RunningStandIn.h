#pragma once

// The stand-in server (tests/fake_nibbler) running as if started by hand,
// for tests of what the application does beside a running server: a free
// port, the stand-in launched on it from an installation, and ended at the
// end. Windows only, as the tests that use it. Include it before anything
// that brings in windows.h (it brings in winsock2).

#include "LoopbackHttpServer.h"

#include "core/utils/Paths.h"
#include "core/utils/WideString.h"

#include <string>

namespace nibbler::test {

// A port of the system's choosing that nothing listens on now.
inline int freePort()
{
    LoopbackHttpServer probe([](const LoopbackHttpServer::Request&) { return LoopbackHttpServer::Reply(); });
    return probe.port();
}

// The installation's nibbler.exe (the stand-in) started on `port` with
// `modelsDir`, not through the application; ended with the object.
class RunningStandIn
{
public:
    RunningStandIn(const std::string& exe, int port, const std::string& modelsDir)
    {
        std::wstring line = L"\"" + toWide(Paths::toNative(exe)) + L"\" --port " + std::to_wstring(port)
                          + L" --models \"" + toWide(Paths::toNative(modelsDir)) + L"\"";
        STARTUPINFOW startup = {};
        startup.cb = sizeof(startup);
        PROCESS_INFORMATION info = {};
        if (CreateProcessW(nullptr, line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr,
                           &startup, &info)) {
            CloseHandle(info.hThread);
            m_process = info.hProcess;
            pid = static_cast<int>(info.dwProcessId);
        }
    }
    ~RunningStandIn()
    {
        if (!m_process)
            return;
        if (WaitForSingleObject(m_process, 0) == WAIT_TIMEOUT) {
            TerminateProcess(m_process, 1);
            WaitForSingleObject(m_process, 5000);
        }
        CloseHandle(m_process);
    }
    RunningStandIn(const RunningStandIn&) = delete;
    RunningStandIn& operator=(const RunningStandIn&) = delete;

    int pid = 0;

private:
    HANDLE m_process = nullptr;
};

} // namespace nibbler::test
