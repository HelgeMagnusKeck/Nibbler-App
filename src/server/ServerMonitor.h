#pragma once

#include "core/Object.h"
#include "ServerApi.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace nibbler {

// The conversation cache's counters (/metrics, engine.cache) since the
// model was loaded: conversations held, requests looked up in it and of
// them resumed (hits), prompt tokens not read again, and conversations
// evicted for room.
struct CacheCounts {
    int64_t conversations = 0;
    int64_t lookups = 0;
    int64_t hits = 0;
    int64_t tokensReused = 0;
    int64_t evictions = 0;

    bool operator==(const CacheCounts&) const = default;

    // Of a /metrics body; nothing where no model is loaded.
    static std::optional<CacheCounts> fromMetrics(std::string_view metricsJson);
};

// What the server reports about its work, for the tray's small
// dashboards.
struct ServerStats {
    // Whether the last poll was answered.
    bool reachable = false;
    // Tokens per second written and read at the last poll; 0 while idle,
    // unreachable, or at a poll that has no speed yet (SpeedMeter).
    double writeTokS = 0;
    double readTokS = 0;
    // Requests being worked on, of the server's slots, and waiting for one.
    int running = 0;
    int slots = 0;
    int queued = 0;
    // Requests finished since the server started (totals.requests).
    int64_t requests = 0;
    // The conversation cache's counters, while a model is loaded.
    std::optional<CacheCounts> cache;
    // Every model of the server, as it has them now.
    std::vector<ServerModel> models;
    // The speeds of the last kHistory polls, oldest first, nullopt for a
    // poll the server did not answer. A poll that only sets where the
    // counters stand -- the first one, or the first after a restart --
    // adds nothing, as on the server's own dashboard.
    std::vector<std::optional<double>> writeHistory;
    std::vector<std::optional<double>> readHistory;
    // The highest speeds in the history, for the charts' scale.
    double peakWrite = 0;
    double peakRead = 0;
};

// Polls a running server's /metrics, /slots and /api/models and turns
// them into speeds (SpeedMeter), counts and the models' states.
//
// The requests run on a worker thread of its own, and every poll's
// outcome comes back to the main thread, where stats() and `updated`
// live. stop() does not wait for a poll under way: the worker is let go
// and joined later, by the next start() that finds it finished or by the
// destructor, so a server that does not answer never holds up the UI.
// What a let-go worker still reports is dropped.
class ServerMonitor : public Object
{
public:
    // How many polls the history keeps: a minute at the default interval.
    static constexpr size_t kHistory = 60;

    ServerMonitor();
    // Stops the polling and joins every worker it ever had.
    ~ServerMonitor() override;

    // Taken up by the next poll; the speeds start over.
    void setEndpoint(const ServerEndpoint& endpoint);

    // Polls /metrics, then /slots (SpeedMeter says why in that order) and
    // the models, every `intervalMs` from the start of one poll to the next, until
    // stop(). A start() while polling starts over. The stats start empty.
    void start(int intervalMs = 1000);
    void stop();
    bool isRunning() const { return m_worker != nullptr; }

    // The stats after the last poll. Main thread.
    const ServerStats& stats() const { return m_stats; }

    // After every poll, on the main thread.
    Signal<ServerStats> updated;

private:
    struct Poll;
    struct Worker;

    void apply(const Poll& poll);
    // Joins the let-go workers that have finished; never waits.
    void reapFinished();

    ServerEndpoint m_endpoint;
    // Which worker's polls are current: bumped by every start() and
    // stop(), so a let-go worker's last poll is not taken for news.
    uint64_t m_generation = 0;
    std::unique_ptr<Worker> m_worker;
    std::vector<std::unique_ptr<Worker>> m_retired;
    ServerStats m_stats;
};

} // namespace nibbler
