#pragma once

#include "core/Object.h"
#include "server/ServerCommand.h"
#include "server/ServerLayout.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace nibbler {

enum class ServerState { Stopped, Starting, Running, Stopping, Failed };

struct ServerStatus {
    ServerState state = ServerState::Stopped;
    // How far a start has come, 0 to 1, while Starting; -1 otherwise.
    double loadProgress = -1;
    // What a start or a stop is doing, in words: "Starting the server",
    // "Loading the model", "Getting ready" (LoadProgress), "Stopping".
    // Empty in the other states.
    std::string phase;
    // Why it failed, in words, when Failed: the server's own reason where
    // its log has one (serverStartReason()) as the first line, then what
    // happened and the last lines of the server's log. The server writes
    // its start errors for people ("update the NVIDIA driver to 616.41 or
    // later", "not enough free memory ..."), so that line is usually the
    // explanation.
    std::string error;
    // The server's process; 0 when none is known.
    int pid = 0;
    // Started by this object, rather than found running: started from the
    // Start Menu, or by an earlier run of the application.
    bool startedHere = false;
    // How long the last successful start of this object took, from the
    // launch to the first answer of /health: for the next start's estimate
    // (setPreviousLoadSeconds()). Kept through the other states.
    double loadSeconds = 0;

    bool operator==(const ServerStatus&) const = default;
};

// The server's own words for why it did not start, from the end of its
// log (`logText`): the reason in its last "nibbler: ... did not start:
// <why>" line, else its last other "nibbler: <why>" line that is no note
// of its progress ("nibbler: model files: ...", "nibbler: vision: ...",
// which a log written at the end may put after the error). Begun with a
// capital and ended with a full stop, to stand as the first line of
// ServerStatus::error; "" where the log has none.
std::string serverStartReason(std::string_view logText);

// How far a start has come, as far as it can be seen from outside the
// server: it prints nothing while it loads and answers /health only once
// it is ready.
//
// What can be seen is the process's own disk reads (its I/O counters):
// the model files are most of what it reads, so the bytes read against
// the files' size are the loading's progress. That fills the bar up to
// 90 % as "Loading the model"; then, while the server builds what it
// needs on the GPU, "Getting ready" creeps on towards 99 % by time, never
// quite arriving, until /health answers.
//
// Where the reads say nothing -- the files' size is not known, or the
// counter has not moved a few seconds into the start, as with a loader
// that maps its files -- the time since the launch against the last
// start's duration stands in for them.
//
// Pure, so the rules are tested without a server; ServerProcess feeds it
// from its worker thread.
class LoadProgress
{
public:
    struct Estimate {
        double progress = 0;
        std::string phase;
    };

    // `expectedBytes` the model files' size, 0 or less where unknown;
    // `previousSeconds` the last start's duration, 0 or less for none
    // (kDefaultLoadSeconds).
    LoadProgress(int64_t expectedBytes, double previousSeconds);

    // The estimate `seconds` after the launch, the process having read
    // `readBytes` so far: -1 where its counters cannot be read. Never less
    // than the last one, and the phase never goes back.
    Estimate update(double seconds, int64_t readBytes);

    // Whether the time has taken over from the reads.
    bool byTime() const { return m_byTime; }

    // The start's duration assumed when there is no earlier one: the real
    // server takes 15 to 20 s from the launch to its first answer.
    static constexpr double kDefaultLoadSeconds = 20.0;

private:
    enum class Stage { Waiting, Loading, Ready };

    int64_t m_expected = 0;
    double m_previous = kDefaultLoadSeconds;
    Stage m_stage = Stage::Waiting;
    bool m_byTime = false;
    int64_t m_lastRead = 0;
    double m_lastReadChange = 0;
    double m_readyAt = 0;
    double m_readyFrom = 0;
    double m_shown = 0;
};

// A server program started as it is given rather than from an
// installation's layout and settings.json: the Mistral 5 Nano server,
// which lives in a folder of the user's own (MistralServer.h). Its port,
// listen address and key still come from ServerProcess's settings, for
// the polls and the stop.
struct ServerProgram {
    // The program, absolute, forward slashes; where it runs.
    std::string exe;
    std::string workingDir;
    // Its arguments, each as it is to arrive, the program not among them.
    std::vector<std::string> arguments;
    // The command line for the log, the key hidden.
    std::string commandForLog;
    // Its output, emptied at each start.
    std::string logFile;
    // How long a start may take; 0 for ServerProcess::kStartTimeoutSeconds.
    int startTimeoutSeconds = 0;
    // Set where the application did not know yet what the program takes:
    // asks it, on the worker's thread right before the launch, and writes
    // `arguments` and `commandForLog` accordingly.
    std::function<void(ServerProgram&)> resolve;
};

// Starts, stops and watches the Nibbler server (nibbler.exe), which loads
// the model when it starts and frees the GPU's memory when it ends: so
// starting and stopping it is loading and unloading the model.
//
// One server serves a port. start() launches <layout>/bin/nibbler.exe
// with the settings (ServerCommand: only the options that server takes,
// and NIBBLER_PROMPT_K8 in its environment where the settings choose the
// prompt path), without a window, its output in
// logs/nibbler-<port>.log as the server's own start script keeps it; it
// adopts a nibbler.exe it finds already serving the port instead, and
// refuses a port another program holds. A server that does not plan its
// memory itself (no --plan) and would take more snapshots than the GPU
// can map is given a conversation cache of a set size, which keeps them
// to 32 (ServerMemory::legacyCacheGib()); the settings stay as they are. stop() ends whichever nibbler.exe
// serves the port -- and never anything else. Once running, the server is
// watched: one that ends without being asked to is Failed, with its log's
// last lines.
//
// A stop asks for the server's clean stop first, as its stop scripts do:
// on Windows it sets the event Local\nibbler-stop-<pid> the newer servers
// wait on, where there is one; the server ends its requests and, with
// --kv-disk-dir, writes its cached conversations before it ends. One that
// has no such event (older servers of both kinds) or has not ended
// within kCleanStopSeconds is killed.
//
// Everything that waits -- the launch, the polls of /health, the process's
// end -- runs on a worker thread of this object's, one task at a time: a
// stop() during a start cancels the start and ends the half-started
// server. The status lives on the main thread; the worker posts every
// change there.
//
// On Linux the server is bin/nibbler, started with posix_spawn in a
// session of its own (it outlives the application), watched through a
// pidfd, and found on its port through /proc (ProcessTable). stop() sends
// SIGTERM, the server's own way to stop, as stop-nibbler.sh does, and
// SIGKILL where it has not ended within kCleanStopSeconds.
//
// The server's systemd user service (nibbler.service, which install.sh
// writes for the installation, and enables with --autostart) is used as
// the server's scripts use it (UserService): a start finds the service
// starting or running and takes its server up rather than start a second
// one, and where the service is enabled the start is
// `systemctl --user start nibbler.service`; a stop of the service's server
// is `systemctl --user stop`, so systemd neither counts it as failed nor
// starts it again. Its output is then the journal's, not the log file's.
class ServerProcess : public Object
{
public:
    // How long a start may take before it is given up, and the server
    // with it.
    static constexpr int kStartTimeoutSeconds = 180;
    // How long a stop waits for the process to end once killed.
    static constexpr int kStopTimeoutSeconds = 15;
    // How long a clean stop may take before the server is killed: its
    // cached conversations may be on their way to the disk.
    static constexpr int kCleanStopSeconds = 30;

    ServerProcess();
    // Does not stop the server, which lives on without the application
    // and is found again by the next run's refresh(). Joins the threads:
    // the worker gives up what it was waiting for at once.
    ~ServerProcess() override;

    void setLayout(const ServerLayout& layout);
    // The settings the next task goes by: a start starts the server with
    // them, a stop and a refresh look for it on their port.
    void setSettings(const ServerSettings& settings);
    const ServerSettings& settings() const { return m_settings; }
    // The options the installed server takes (its --help), so a start
    // passes it nothing it would refuse. Not known, the start asks the
    // server itself before it launches it.
    void setServerOptions(const ServerOptions& options);
    // Another program to start instead of the layout's (ServerProgram);
    // nothing for the layout's. The settings still say the port, the
    // listen address and the key.
    void setProgram(std::optional<ServerProgram> program);
    const std::optional<ServerProgram>& program() const { return m_program; }
    // The model files' size, for the progress of a start.
    void setExpectedLoadBytes(int64_t bytes);
    // The last start's duration (ServerStatus::loadSeconds), for the
    // estimate where the reads say nothing.
    void setPreviousLoadSeconds(double seconds);
    // How long the next stops wait for a clean stop before they kill the
    // server; 0 for kCleanStopSeconds. For the tests.
    void setCleanStopSeconds(int seconds);

    // Starts the server: Starting, then Running, or Failed with the reason.
    // Nothing while it is starting, running or stopping.
    void start();
    // Stops the server serving the port, or this object's own one while it
    // is still loading: Stopping, then Stopped. Asked while it is not known
    // to run, it still looks for one.
    void stop();
    // Looks again: a nibbler.exe serving the port is adopted as Running,
    // this object's own one still loading goes on Starting, and with none
    // a Running server is Stopped (a Failed one stays Failed, with its
    // reason). Nothing while it is starting or stopping.
    void refresh();

    const ServerStatus& status() const { return m_status; }
    // On every change of the status -- state, progress, phase -- on the
    // main thread.
    Signal<ServerStatus> statusChanged;

    // How many requests the server is working on now (/slots), for the UI
    // to ask before it stops a busy server; -1 when it did not answer.
    // Asked on a thread of its own; `done` runs on the main thread, and
    // only while this object lives.
    void queryBusy(std::function<void(int busySlots)> done);

private:
    enum class Task { Start, Stop, Refresh };
    class Worker;
    struct Query;

    // Hands `task` to the worker, with the settings as they are now.
    void issue(Task task);
    // Applies a change the worker posted for the task `command`; a change
    // from a task that a later one has replaced is dropped.
    void applyStatus(uint64_t command, const std::function<void(ServerStatus&)>& change);
    void setStatus(const ServerStatus& status);

    ServerLayout m_layout;
    ServerSettings m_settings;
    ServerOptions m_options;
    std::optional<ServerProgram> m_program;
    int64_t m_expectedBytes = 0;
    double m_previousSeconds = 0;
    int m_cleanStopSeconds = 0;

    ServerStatus m_status;
    uint64_t m_lastCommand = 0;
    std::unique_ptr<Worker> m_worker;
    std::vector<std::unique_ptr<Query>> m_queries;
};

} // namespace nibbler
