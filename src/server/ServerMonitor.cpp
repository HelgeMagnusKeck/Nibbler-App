#include "ServerMonitor.h"

#include "core/logging/LogCategories.h"
#include "core/utils/StringUtils.h"
#include "net/HttpClient.h"
#include "server/SpeedMeter.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <utility>

namespace nibbler {

namespace {

using Json = nlohmann::json;
using Clock = std::chrono::steady_clock;

// For each of the two requests. The server answers its status routes from
// a snapshot, in well under a millisecond even while it works; two
// seconds is a server that is gone or hung, not a busy one.
constexpr int kRequestTimeoutMs = 2000;
// The shortest interval start() takes, so a slip of a caller cannot turn
// the monitor into a load on the server.
constexpr int kMinIntervalMs = 10;

int64_t integer(const Json& object, const char* key)
{
    if (!object.is_object())
        return 0;
    const auto it = object.find(key);
    if (it == object.end() || !it->is_number())
        return 0;
    return it->is_number_integer() ? it->get<int64_t>()
                                   : static_cast<int64_t>(it->get<double>());
}

std::optional<CacheCounts> cacheOf(const Json& metrics)
{
    const auto engine = metrics.is_object() ? metrics.find("engine") : metrics.end();
    if (!metrics.is_object() || engine == metrics.end() || !engine->is_object())
        return std::nullopt;
    const auto cache = engine->find("cache");
    if (cache == engine->end() || !cache->is_object())
        return std::nullopt;
    const Json& c = *cache;
    CacheCounts out;
    out.conversations = integer(c, "conversations");
    out.idle = integer(c, "idle");
    out.lookups = integer(c, "lookups");
    out.hits = integer(c, "hits");
    out.tokensReused = integer(c, "tokens_reused");
    out.evictions = integer(c, "evictions");
    out.snapshotsUsed = integer(c, "snapshots_used");
    out.snapshots = integer(c, "snapshots");
    out.snapshotsTaken = integer(c, "snapshots_taken");
    out.hostConversations = integer(c, "host_conversations");
    out.hostSaves = integer(c, "host_saves");
    out.hostRestores = integer(c, "host_restores");
    return out;
}

} // namespace

std::optional<CacheCounts> CacheCounts::fromMetrics(std::string_view metricsJson)
{
    return cacheOf(Json::parse(metricsJson, nullptr, false));
}

// One poll's outcome, handed from the worker to the main thread.
struct ServerMonitor::Poll {
    uint64_t generation = 0;
    bool reachable = false;
    std::optional<SpeedSample> sample;
    int running = 0;
    int slots = 0;
    int queued = 0;
    int64_t requests = 0;
    std::optional<CacheCounts> cache;
};

// A polling thread and what it shares with the main thread.
struct ServerMonitor::Worker {
    std::thread thread;
    std::mutex mutex;
    std::condition_variable wake;
    // Read by the HTTP calls between reads, so a stop cuts a slow answer
    // short; written under `mutex` so the wait below cannot miss it.
    std::atomic<bool> stopping { false };
    std::atomic<bool> finished { false };
    // Guarded by `mutex`: setEndpoint() changes them while it polls.
    int port = 0;
    std::string apiKey;
    bool endpointChanged = false;

    void requestStop()
    {
        {
            std::lock_guard lock(mutex);
            stopping = true;
        }
        wake.notify_all();
    }

    ~Worker()
    {
        requestStop();
        if (thread.joinable())
            thread.join();
    }
};

ServerMonitor::ServerMonitor() = default;

ServerMonitor::~ServerMonitor()
{
    stop();
    // Each joins in its destructor; the ones still in a request take at
    // most the request's timeout.
    m_retired.clear();
}

void ServerMonitor::setEndpoint(int port, const std::string& apiKey)
{
    m_port = port;
    m_apiKey = apiKey;
    if (m_worker) {
        std::lock_guard lock(m_worker->mutex);
        m_worker->port = port;
        m_worker->apiKey = apiKey;
        m_worker->endpointChanged = true;
    }
}

void ServerMonitor::start(int intervalMs)
{
    stop();
    reapFinished();
    m_stats = ServerStats();

    const uint64_t generation = ++m_generation;
    const int interval = std::max(kMinIntervalMs, intervalMs);
    auto worker = std::make_unique<Worker>();
    worker->port = m_port;
    worker->apiKey = m_apiKey;
    Worker* w = worker.get();
    logDebug(lcServer) << "monitoring the server on port" << m_port << "every" << interval << "ms";

    // The thread touches this object only through postSelf(), whose work
    // runs on the main thread and only while the object lives; the
    // destructor joins every worker before the members go.
    w->thread = std::thread([this, w, generation, interval] {
        SpeedMeter meter;
        std::optional<bool> wasReachable;
        const Clock::time_point epoch = Clock::now();
        Clock::time_point next = epoch;
        while (true) {
            int port = 0;
            std::string apiKey;
            {
                std::unique_lock lock(w->mutex);
                w->wake.wait_until(lock, next, [w] { return w->stopping.load(); });
                if (w->stopping)
                    break;
                port = w->port;
                apiKey = w->apiKey;
                if (w->endpointChanged) {
                    w->endpointChanged = false;
                    meter.reset();
                    wasReachable.reset();
                }
            }
            const Clock::time_point began = Clock::now();

            Http::Options options;
            options.timeoutMs = kRequestTimeoutMs;
            options.cancelled = [w] { return w->stopping.load(); };
            if (!apiKey.empty())
                options.headers.push_back({ "Authorization", "Bearer " + apiKey });
            const std::string base = format("http://127.0.0.1:%d", port);

            Poll poll;
            poll.generation = generation;
            const Http::Response metrics = Http::get(base + "/metrics", options);
            Http::Response slots;
            if (metrics.ok() && !w->stopping)
                slots = Http::get(base + "/slots", options);
            if (w->stopping)
                break;

            poll.reachable = metrics.ok() && slots.ok();
            if (poll.reachable) {
                const double seconds = std::chrono::duration<double>(Clock::now() - epoch).count();
                poll.sample = meter.feed(metrics.body, slots.body, seconds);

                const Json m = Json::parse(metrics.body, nullptr, false);
                const Json s = Json::parse(slots.body, nullptr, false);
                if (m.is_object()) {
                    const auto engine = m.find("engine");
                    const auto totals = m.find("totals");
                    if (engine != m.end()) {
                        poll.slots = static_cast<int>(integer(*engine, "slots"));
                        poll.queued = static_cast<int>(integer(*engine, "queued"));
                    }
                    if (totals != m.end())
                        poll.requests = integer(*totals, "requests");
                    poll.cache = cacheOf(m);
                }
                if (s.is_array()) {
                    if (poll.slots == 0)
                        poll.slots = static_cast<int>(s.size());
                    for (const Json& slot : s) {
                        const auto busy = slot.is_object() ? slot.find("is_processing") : slot.end();
                        if (slot.is_object() && busy != slot.end() && busy->is_boolean()
                            && busy->get<bool>())
                            ++poll.running;
                    }
                }
            } else {
                // The dashboard's rule too: a server that comes back is
                // measured from its next poll, not across the gap.
                meter.reset();
            }

            if (wasReachable != poll.reachable) {
                if (poll.reachable) {
                    logInfo(lcServer) << "the server on port" << port << "answers";
                } else {
                    const Http::Response& failed = metrics.ok() ? slots : metrics;
                    const std::string why = failed.status != 0
                        ? format("it answered %d", failed.status)
                        : failed.error;
                    logInfo(lcServer) << "the server on port" << port << "does not answer:" << why;
                }
                wasReachable = poll.reachable;
            }

            postSelf([this, poll] { apply(poll); });

            // From the start of this poll, so the interval does not drift
            // by the time the requests take; a poll that took longer than
            // the interval is followed at once, not by a burst.
            next = std::max(began + std::chrono::milliseconds(interval), Clock::now());
        }
        w->finished = true;
    });
    m_worker = std::move(worker);
}

void ServerMonitor::stop()
{
    if (!m_worker)
        return;
    ++m_generation;
    m_worker->requestStop();
    m_retired.push_back(std::move(m_worker));
    reapFinished();
}

void ServerMonitor::reapFinished()
{
    m_retired.erase(std::remove_if(m_retired.begin(), m_retired.end(),
                                   [](const std::unique_ptr<Worker>& w) { return w->finished.load(); }),
                    m_retired.end());
}

void ServerMonitor::apply(const Poll& poll)
{
    if (poll.generation != m_generation)
        return;

    m_stats.reachable = poll.reachable;
    m_stats.running = poll.running;
    m_stats.slots = poll.slots;
    m_stats.queued = poll.queued;
    m_stats.requests = poll.requests;
    m_stats.cache = poll.reachable ? poll.cache : std::nullopt;
    m_stats.writeTokS = poll.sample ? poll.sample->writeTokS : 0;
    m_stats.readTokS = poll.sample ? poll.sample->readTokS : 0;
    if (!poll.reachable) {
        m_stats.writeHistory.push_back(std::nullopt);
        m_stats.readHistory.push_back(std::nullopt);
    } else if (poll.sample) {
        m_stats.writeHistory.push_back(poll.sample->writeTokS);
        m_stats.readHistory.push_back(poll.sample->readTokS);
    }
    for (auto* history : { &m_stats.writeHistory, &m_stats.readHistory }) {
        if (history->size() > kHistory)
            history->erase(history->begin(), history->end() - static_cast<ptrdiff_t>(kHistory));
    }

    m_stats.peakWrite = 0;
    m_stats.peakRead = 0;
    for (const std::optional<double>& v : m_stats.writeHistory)
        if (v)
            m_stats.peakWrite = std::max(m_stats.peakWrite, *v);
    for (const std::optional<double>& v : m_stats.readHistory)
        if (v)
            m_stats.peakRead = std::max(m_stats.peakRead, *v);

    updated.emit(m_stats);
}

} // namespace nibbler
