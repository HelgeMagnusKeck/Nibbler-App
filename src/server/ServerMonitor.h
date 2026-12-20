#pragma once

#include "core/Object.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace nibbler {

// The conversation cache's counters, as servers after 0.4.6 report them
// in /metrics (engine.cache), since the server started: conversations
// held and of them idle, requests matched against the cache (lookups)
// and of them resumed (hits), prompt tokens not read again, conversations
// evicted for room, resume points in use of the pool, resume points
// taken, and conversations kept in pinned RAM with their saves and
// restores (hostCacheGib).
struct CacheCounts {
    int64_t conversations = 0;
    int64_t idle = 0;
    int64_t lookups = 0;
    int64_t hits = 0;
    int64_t tokensReused = 0;
    int64_t evictions = 0;
    int64_t snapshotsUsed = 0;
    int64_t snapshots = 0;
    int64_t snapshotsTaken = 0;
    int64_t hostConversations = 0;
    int64_t hostSaves = 0;
    int64_t hostRestores = 0;

    bool operator==(const CacheCounts&) const = default;

    // Of a /metrics body; nothing where it has no engine.cache object (an
    // older server) or is no JSON.
    static std::optional<CacheCounts> fromMetrics(std::string_view metricsJson);
};

// What the server reports about its work, for the tray's small
// dashboards.
struct ServerStats {
    // Whether the last poll was answered: both routes with 2xx.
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
    // The conversation cache's counters, where the server reports them.
    std::optional<CacheCounts> cache;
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

// Polls a running server's /metrics and /slots and turns them into
// speeds (SpeedMeter) and counts.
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

    // http://127.0.0.1:<port>, with `apiKey` as a Bearer token when it is
    // not empty: the server asks for it on these routes when it was
    // started with one. Taken up by the next poll; the speeds start over.
    void setEndpoint(int port, const std::string& apiKey);

    // Polls /metrics, then /slots (SpeedMeter says why in that order),
    // every `intervalMs` from the start of one poll to the next, until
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

    int m_port = 0;
    std::string m_apiKey;
    // Which worker's polls are current: bumped by every start() and
    // stop(), so a let-go worker's last poll is not taken for news.
    uint64_t m_generation = 0;
    std::unique_ptr<Worker> m_worker;
    std::vector<std::unique_ptr<Worker>> m_retired;
    ServerStats m_stats;
};

} // namespace nibbler
