// Polls the server's /api/routes on a thread of its own and hands each
// answer to the main thread (RoutesMonitor.h).

#include "RoutesMonitor.h"

#include "core/logging/LogCategories.h"
#include "net/HttpClient.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <utility>

namespace nibbler {

namespace {

using Clock = std::chrono::steady_clock;

// The server answers the route from memory; a second is a server that is
// gone or hung.
constexpr int kRequestTimeoutMs = 1000;

} // namespace

struct RoutesMonitor::Worker {
    std::thread thread;
    std::mutex mutex;
    std::condition_variable wake;
    // Asked by the requests between reads, so a stop cuts one short.
    std::atomic<bool> stopping { false };
    std::atomic<bool> finished { false };
    // Guarded by `mutex`.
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

RoutesMonitor::RoutesMonitor() = default;

RoutesMonitor::~RoutesMonitor()
{
    stop();
    m_retired.clear();
}

void RoutesMonitor::setEndpoint(int port, const std::string& apiKey)
{
    if (port == m_port && apiKey == m_apiKey)
        return;
    m_port = port;
    m_apiKey = apiKey;
    if (m_worker) {
        std::lock_guard lock(m_worker->mutex);
        m_worker->port = port;
        m_worker->apiKey = apiKey;
        m_worker->endpointChanged = true;
    }
}

void RoutesMonitor::start()
{
    stop();
    reapFinished();

    const uint64_t generation = ++m_generation;
    auto worker = std::make_unique<Worker>();
    worker->port = m_port;
    worker->apiKey = m_apiKey;
    Worker* w = worker.get();

    // The thread reaches this object only through postSelf(), whose work
    // runs on the main thread while the object lives; the destructor joins
    // every worker before the members go.
    w->thread = std::thread([this, w, generation] {
        int64_t since = 0;
        RoutesReply::Status last = RoutesReply::Status::Ok;
        bool first = true;
        Clock::time_point next = Clock::now();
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
                    since = 0;
                }
            }
            const Clock::time_point began = Clock::now();

            Http::Options options;
            options.timeoutMs = kRequestTimeoutMs;
            // Not `abort`, which watches each request from a thread of its
            // own: twenty threads a second for a second's timeout at most.
            options.cancelled = [w] { return w->stopping.load(); };
            if (!apiKey.empty())
                options.headers.push_back({ "Authorization", "Bearer " + apiKey });
            const std::string url = "http://127.0.0.1:" + std::to_string(port) + "/api/routes?since="
                                  + std::to_string(since);
            const Http::Response response = Http::get(url, options);
            if (w->stopping)
                break;

            auto reply = std::make_shared<RoutesReply>(parseRoutes(response.status, response.body));
            int interval = kIntervalMs;
            switch (reply->status) {
            case RoutesReply::Status::Ok:
                since = reply->next;
                break;
            case RoutesReply::Status::Unsupported:
                interval = kUnsupportedIntervalMs;
                break;
            case RoutesReply::Status::Unreachable:
            case RoutesReply::Status::Invalid:
                // A server that comes back may have started again, its
                // count from the start.
                since = 0;
                interval = kRetryIntervalMs;
                break;
            }
            if (first || reply->status != last) {
                if (reply->status == RoutesReply::Status::Unsupported)
                    logInfo(lcServer) << "the server on port" << port << "does not report expert routes";
                else if (reply->status == RoutesReply::Status::Invalid)
                    logInfo(lcServer) << "the server's expert routes could not be read:" << reply->error;
                last = reply->status;
                first = false;
            }

            postSelf([this, reply, generation] {
                if (generation == m_generation)
                    received.emit(*reply);
            });

            next = std::max(began + std::chrono::milliseconds(interval), Clock::now());
        }
        w->finished = true;
    });
    m_worker = std::move(worker);
}

void RoutesMonitor::stop()
{
    if (!m_worker)
        return;
    ++m_generation;
    m_worker->requestStop();
    m_retired.push_back(std::move(m_worker));
    reapFinished();
}

void RoutesMonitor::reapFinished()
{
    m_retired.erase(std::remove_if(m_retired.begin(), m_retired.end(),
                                   [](const std::unique_ptr<Worker>& w) { return w->finished.load(); }),
                    m_retired.end());
}

} // namespace nibbler
