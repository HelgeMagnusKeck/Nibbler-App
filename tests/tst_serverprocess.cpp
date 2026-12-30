#define NIBBLER_TEST_SUITE "TestServerProcess"
// Before anything that brings in windows.h: winsock2 has to come first.
#include "FakeInstallation.h"

#include "NibblerTest.h"

#include "server/ServerProcess.h"

// The real server is never started here: it takes the GPU. These cases
// start the stand-in in its place, from an installation of their own.

using namespace nibbler;
using namespace nibbler::test;

namespace {

// The program as messages name it.
#ifdef _WIN32
const char* const kThisProgram = "tst_serverprocess.exe";
#else
const char* const kThisProgram = "tst_serverprocess";
#endif

// The stand-in with one model, on a port of its own.
struct Install : FakeInstallation {
    Install()
    {
        addKernel("first");
        settings.port = freePort();
        settings.models = { { .name = "first", .dir = addModelFolder("model"), .kernel = "first" } };
        settings.save(layout.settingsFile());
    }

    ServerSettings settings;
};

ServerSettings settingsFor(int port)
{
    ServerSettings settings;
    settings.port = port;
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

} // namespace

NIBBLER_INIT_TEST_CASE()
{
    MainThread::adopt();
    endChildrenWithThisRun();
    NIBBLER_VERIFY(Paths::isFile(FAKE_NIBBLER_EXE));
}

NIBBLER_CLEANUP()
{
    clearSwitches();
    MainThread::drain();
}

// Started with its settings file, its output in the log, an old one gone;
// and stopped again.
NIBBLER_TEST_CASE(itStartsWithItsSettingsAndStops)
{
    Install install;
    install.write(install.layout.logFile(), "an old start's line\n");
    ServerProcess process;
    Recorder recorder(process);
    process.setLayout(install.layout);
    process.setSettings(install.settings);
    process.start();
    NIBBLER_COMPARE(process.status().state, ServerState::Starting);
    NIBBLER_VERIFY(waitFor([&] { return process.status().state != ServerState::Starting; }));
    NIBBLER_COMPARE(process.status().state, ServerState::Running);
    NIBBLER_VERIFY(process.status().startedHere);
    NIBBLER_VERIFY(!contains(install.logText(), "an old start's line"));
    NIBBLER_VERIFY(contains(install.logText(), "fake: arguments: --settings"));
    NIBBLER_VERIFY(!contains(install.logText(), "--no-load-at-start"));
    process.stop();
    NIBBLER_VERIFY(waitFor([&] { return process.status().state == ServerState::Stopped; }));
}

// Without its default model, where another one is to be loaded.
NIBBLER_TEST_CASE(itStartsWithoutAModelWhereAsked)
{
    Install install;
    ServerProcess process;
    process.setLayout(install.layout);
    process.setSettings(install.settings);
    process.start(false);
    NIBBLER_VERIFY(waitFor([&] { return process.status().state == ServerState::Running; }));
    NIBBLER_VERIFY(contains(install.logText(), "--no-load-at-start"));
    process.stop();
    NIBBLER_VERIFY(waitFor([&] { return process.status().state == ServerState::Stopped; }));
}

// A server already serving the port is adopted, not started twice; a stop
// ends it all the same.
NIBBLER_TEST_CASE(startAdoptsARunningServer)
{
    Install install;
    const int port = install.settings.port;
    const int pid = install.launchElsewhere();
    NIBBLER_VERIFY(pid != 0);
    NIBBLER_VERIFY(answersHealth(port, 10000));

    ServerProcess process;
    process.setLayout(install.layout);
    process.setSettings(install.settings);
    process.start();
    NIBBLER_VERIFY(waitFor([&] { return process.status().state != ServerState::Starting; }, 10000));
    NIBBLER_COMPARE(process.status().state, ServerState::Running);
    NIBBLER_COMPARE(process.status().pid, pid);
    NIBBLER_VERIFY(!process.status().startedHere);
    // Nothing was launched, so nothing wrote a log.
    NIBBLER_VERIFY(!Paths::isFile(install.layout.logFile()));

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
    const int port = install.settings.port;
    ServerProcess process;
    Recorder recorder(process);
    process.setLayout(install.layout);
    process.setSettings(install.settings);

    // Nothing there: nothing changes.
    process.refresh();
    waitFor([] { return false; }, 300);
    NIBBLER_COMPARE(process.status().state, ServerState::Stopped);
    NIBBLER_VERIFY(recorder.seen.empty());

    const int pid = install.launchElsewhere();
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
    NIBBLER_VERIFY(!Paths::isFile(install.layout.logFile()));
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
    setSwitch("FAKE_NIBBLER_FAIL", "update the NVIDIA driver to 616.41 or later");

    ServerProcess process;
    process.setLayout(install.layout);
    process.setSettings(install.settings);
    process.start();
    NIBBLER_VERIFY(waitFor([&] { return process.status().state != ServerState::Starting; }, 30000));
    NIBBLER_COMPARE(process.status().state, ServerState::Failed);
    const std::string& error = process.status().error;
    // The server's sentence first, as the status line shows the first
    // line; then what happened and the log.
    NIBBLER_VERIFY(error.rfind("Update the NVIDIA driver to 616.41 or later.\n\n", 0) == 0);
    NIBBLER_VERIFY(contains(error, "stopped while it was starting (exit code 1)"));
    NIBBLER_VERIFY(contains(error, "error: update the NVIDIA driver to 616.41 or later"));
    NIBBLER_COMPARE(process.status().pid, 0);
}

// The server's reason, from its log's lines: the last error it names.
NIBBLER_TEST_CASE(theServersReasonIsFoundInItsLog)
{
    NIBBLER_COMPARE(serverStartReason("fake: something\nerror: the port 8085 is taken\n"),
                    std::string("The port 8085 is taken."));
    NIBBLER_COMPARE(serverStartReason("error: one\nerror: two.\nstopping\n"), std::string("Two."));
    NIBBLER_COMPARE(serverStartReason("nibbler 1.0.0 is ready\n"), std::string());
    NIBBLER_COMPARE(serverStartReason(""), std::string());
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
    NIBBLER_VERIFY(contains(process.status().error, "there is no "));

    // Failed, a start may be tried again.
    process.start();
    NIBBLER_COMPARE(process.status().state, ServerState::Starting);
    NIBBLER_VERIFY(waitFor([&] { return process.status().state == ServerState::Failed; }, 10000));
}

// A server that dies while it runs has failed, with its last words.
NIBBLER_TEST_CASE(serverDyingWhileRunningFails)
{
    Install install;
    setSwitch("FAKE_NIBBLER_EXIT_AFTER_MS", "1500");

    ServerProcess process;
    process.setLayout(install.layout);
    process.setSettings(install.settings);
    process.start();
    NIBBLER_VERIFY(waitFor([&] { return process.status().state != ServerState::Starting; }, 30000));
    NIBBLER_COMPARE(process.status().state, ServerState::Running);
    const int pid = process.status().pid;
    NIBBLER_VERIFY(waitFor([&] { return process.status().state != ServerState::Running; }, 30000));
    NIBBLER_COMPARE(process.status().state, ServerState::Failed);
    const std::string& error = process.status().error;
    NIBBLER_VERIFY(contains(error, "stopped unexpectedly (exit code 3)"));
    NIBBLER_VERIFY(contains(error, "something broke"));
    NIBBLER_VERIFY(!isAlive(pid));
}

// A stop while the server loads cancels the start and ends the server.
NIBBLER_TEST_CASE(stopWhileStartingEndsTheServer)
{
    Install install;
    setSwitch("FAKE_NIBBLER_DELAY_MS", "60000");

    ServerProcess process;
    Recorder recorder(process);
    process.setLayout(install.layout);
    process.setSettings(install.settings);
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

// A server with a clean stop (Windows: its stop event; Linux: SIGTERM) is
// asked for it and ends by itself, writing what it keeps across a restart.
NIBBLER_TEST_CASE(aStopAsksTheServerForItsCleanStop)
{
    Install install;

    ServerProcess process;
    process.setLayout(install.layout);
    const ServerSettings settings = install.settings;
    process.setSettings(settings);
    process.start();
    NIBBLER_VERIFY(waitFor([&] { return process.status().state != ServerState::Starting; }, 30000));
    NIBBLER_COMPARE(process.status().state, ServerState::Running);
    const int pid = process.status().pid;

    process.stop();
    NIBBLER_VERIFY(waitFor([&] { return process.status().state != ServerState::Stopping; }, 30000));
    NIBBLER_COMPARE(process.status().state, ServerState::Stopped);
    NIBBLER_COMPARE(process.status().error, std::string());
    NIBBLER_VERIFY(waitGone(pid, 5000));
    NIBBLER_VERIFY(contains(install.logText(), "fake: clean stop"));
}

// One that does not end within the time its clean stop has is killed, as
// one without a clean stop is.
NIBBLER_TEST_CASE(aServerThatIgnoresItsCleanStopIsKilled)
{
    Install install;
    setSwitch("FAKE_NIBBLER_STOP", "ignore");

    ServerProcess process;
    process.setLayout(install.layout);
    process.setCleanStopSeconds(1);
    const ServerSettings settings = install.settings;
    process.setSettings(settings);
    process.start();
    NIBBLER_VERIFY(waitFor([&] { return process.status().state != ServerState::Starting; }, 30000));
    NIBBLER_COMPARE(process.status().state, ServerState::Running);
    const int pid = process.status().pid;

    const auto began = std::chrono::steady_clock::now();
    process.stop();
    NIBBLER_VERIFY(waitFor([&] { return process.status().state != ServerState::Stopping; }, 20000));
    NIBBLER_COMPARE(process.status().state, ServerState::Stopped);
    NIBBLER_COMPARE(process.status().error, std::string());
    NIBBLER_VERIFY(waitGone(pid, 5000));
    // It had its second first.
    NIBBLER_VERIFY(std::chrono::steady_clock::now() - began >= std::chrono::milliseconds(900));
    NIBBLER_VERIFY(!contains(install.logText(), "fake: clean stop"));
}

// The object goes, the server stays: the next one finds it and can stop
// it.
NIBBLER_TEST_CASE(serverOutlivesTheObject)
{
    Install install;
    const int port = install.settings.port;
    int pid = 0;
    {
        ServerProcess process;
        process.setLayout(install.layout);
        process.setSettings(install.settings);
        process.start();
        NIBBLER_VERIFY(waitFor([&] { return process.status().state != ServerState::Starting; }, 30000));
        NIBBLER_COMPARE(process.status().state, ServerState::Running);
        pid = process.status().pid;
    }
    MainThread::drain();
    NIBBLER_VERIFY(isAlive(pid));

    ServerProcess again;
    again.setLayout(install.layout);
    again.setSettings(install.settings);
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
    setSwitch("FAKE_NIBBLER_DELAY_MS", "60000");
    int pid = 0;
    const auto began = std::chrono::steady_clock::now();
    {
        ServerProcess process;
        process.setLayout(install.layout);
        process.setSettings(install.settings);
        process.start();
        NIBBLER_VERIFY(waitFor([&] { return process.status().pid != 0; }, 10000));
        pid = process.status().pid;
    }
    NIBBLER_VERIFY(std::chrono::steady_clock::now() - began < std::chrono::seconds(10));
    MainThread::drain();
    NIBBLER_VERIFY(isAlive(pid));
    // Install's destructor ends it.
}
