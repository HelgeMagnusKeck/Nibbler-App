#pragma once

#include "core/Object.h"
#include "server/ServerApi.h"
#include "server/ServerLayout.h"
#include "server/ServerSettings.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

namespace nibbler {

enum class ServerState { Stopped, Starting, Running, Stopping, Failed };

struct ServerStatus {
    ServerState state = ServerState::Stopped;
    // Why it failed, in words, when Failed: the server's own reason where
    // its log has one (serverStartReason()) as the first line, then what
    // happened and the log's last lines.
    std::string error;
    // The server's process; 0 when none is known.
    int pid = 0;
    // Started by this object, rather than found running.
    bool startedHere = false;

    bool operator==(const ServerStatus&) const = default;
};

// The server's own words for why it did not start: the last "error: ..."
// line of its log's end (`logText`), begun with a capital and ended with a
// full stop; "" where it has none.
std::string serverStartReason(std::string_view logText);

// Starts, stops and watches the server of one installation: the program,
// which answers a moment after its start; the models are loaded and
// unloaded over HTTP while it runs (ServerApi).
//
// start() launches <root>/bin/nibbler --settings <root>/settings.json
// without a window, its output in <root>/logs/server.log; a server of this
// installation found on the port is adopted instead, and a port another
// program holds is refused, with that program's name. stop() ends this
// installation's server and never anything else: it asks for a clean stop
// (the event Local\nibbler-stop-<pid>; SIGTERM on Linux), which saves the
// conversations and lets a model that is being loaded load to its end, and
// ends the process where that takes longer than kCleanStopSeconds. Once
// running, the server is watched: one that ends unasked is Failed.
//
// Everything that waits runs on a worker thread of this object's, one task
// at a time; the status lives on the main thread. The server outlives this
// object, and the next run's refresh() finds it again.
class ServerProcess : public Object
{
public:
    // How long a start may take: it reads the kernels and opens the port.
    static constexpr int kStartTimeoutSeconds = 60;
    // How long a stop waits before the process is ended: a model may be on
    // its way into the memory, and conversations on theirs to the disk.
    static constexpr int kCleanStopSeconds = 180;
    // How long it waits once the process was ended.
    static constexpr int kKillWaitSeconds = 15;

    ServerProcess();
    // Joins the worker, which gives up what it waits for at once.
    ~ServerProcess() override;

    // What the next task goes by.
    void setLayout(const ServerLayout& layout) { m_layout = layout; }
    void setSettings(const ServerSettings& settings) { m_settings = settings; }
    // 0 for kCleanStopSeconds. For the tests.
    void setCleanStopSeconds(int seconds) { m_cleanStopSeconds = seconds; }

    // Starting, then Running, or Failed with the reason. Nothing while it
    // starts, runs or stops. With `loadModel` the server loads its default
    // model as its settings say; without, none.
    void start(bool loadModel = true);
    // Stopping, then Stopped. Asked while no server is known to run, it
    // still looks for one.
    void stop();
    // Looks again: a server of this installation on the port is adopted,
    // and with none a Running one is Stopped; a Failed one keeps its
    // reason. Nothing while it starts or stops.
    void refresh();

    const ServerStatus& status() const { return m_status; }
    Signal<ServerStatus> statusChanged;

private:
    enum class Task { Start, Stop, Refresh };
    class Worker;

    void issue(Task task);
    // A change the worker posted for the task `command`; dropped where a
    // later one has replaced that.
    void applyStatus(uint64_t command, const std::function<void(ServerStatus&)>& change);
    void setStatus(const ServerStatus& status);

    ServerLayout m_layout;
    ServerSettings m_settings;
    bool m_loadModel = true;
    int m_cleanStopSeconds = 0;
    ServerStatus m_status;
    uint64_t m_lastCommand = 0;
    std::unique_ptr<Worker> m_worker;
};

} // namespace nibbler
