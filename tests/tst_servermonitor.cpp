#define NIBBLER_TEST_SUITE "TestServerMonitor"
// Before anything that brings in windows.h: winsock2 has to come first.
#include "LoopbackHttpServer.h"

#include "NibblerTest.h"

#include "core/MainThread.h"
#include "server/ServerMonitor.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <functional>
#include <string>
#include <thread>

using namespace nibbler;
using nibbler::test::LoopbackHttpServer;

namespace {

// Runs the main thread's queue until `done` holds, or `ms` have passed.
bool waitFor(const std::function<bool()>& done, int ms)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (true) {
        MainThread::drain();
        if (done())
            return true;
        if (std::chrono::steady_clock::now() >= deadline)
            return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
}

// Lets `ms` pass with the main thread's queue run meanwhile.
void idle(int ms)
{
    waitFor([] { return false; }, ms);
}

// A server whose totals grow by the same step at every read of /metrics --
// 100 tokens written, 400 read -- with one slot of four at work, and two
// requests waiting. With `apiKey` set, the routes want it, as the real
// server's do.
class CountingServer
{
public:
    explicit CountingServer(std::string apiKey = {})
        : m_apiKey(std::move(apiKey))
        , m_http([this](const LoopbackHttpServer::Request& r) { return answer(r); })
    {
    }

    LoopbackHttpServer& http() { return m_http; }
    int port() const { return m_http.port(); }

private:
    LoopbackHttpServer::Reply answer(const LoopbackHttpServer::Request& r)
    {
        LoopbackHttpServer::Reply reply;
        reply.contentType = "application/json";
        if (!m_apiKey.empty() && r.header("authorization") != "Bearer " + m_apiKey) {
            reply.status = 401;
            reply.body = R"({"error": {"message": "invalid api key"}})";
        } else if (r.path == "/metrics") {
            const long long n = ++m_polls;
            reply.body = "{\"requests\": [], \"totals\": {\"since\": 1765400000, \"requests\": "
                       + std::to_string(n) + ", \"prompt\": " + std::to_string(500 * n)
                       + ", \"reused\": " + std::to_string(100 * n) + ", \"written\": "
                       + std::to_string(100 * n)
                       + "}, \"engine\": {\"slots\": 4, \"queued\": 2, \"rounds\": 0}}";
        } else if (r.path == "/slots") {
            reply.body = R"([{"id": 0, "is_processing": true, "generated": 10, "prompt_tokens": 300,
                             "prefill_done": 300, "reused": 300},
                            {"id": 1, "is_processing": false, "generated": 0, "reused": null},
                            {"id": 2, "is_processing": false, "generated": 0, "reused": null},
                            {"id": 3, "is_processing": false, "generated": 0, "reused": null}])";
        } else {
            reply.status = 404;
        }
        return reply;
    }

    const std::string m_apiKey;
    std::atomic<long long> m_polls { 0 };
    // Last: its threads answer through the members above.
    LoopbackHttpServer m_http;
};

// A port that nothing listens on.
int closedPort()
{
    LoopbackHttpServer gone([](const LoopbackHttpServer::Request&) { return LoopbackHttpServer::Reply(); });
    return gone.port();
}

} // namespace

// The speeds of every poll in the history, the counts beside them.
NIBBLER_TEST_CASE(pollsFillTheHistory)
{
    CountingServer server;
    NIBBLER_VERIFY(server.http().isListening());
    ServerMonitor monitor;
    int updates = 0;
    monitor.updated.connect(&monitor, [&updates](const ServerStats&) { ++updates; });
    monitor.setEndpoint(server.port(), "");
    monitor.start(50);
    NIBBLER_VERIFY(monitor.isRunning());

    NIBBLER_VERIFY(waitFor([&] { return monitor.stats().writeHistory.size() >= 4; }, 15000));
    const ServerStats& stats = monitor.stats();
    NIBBLER_VERIFY(stats.reachable);
    NIBBLER_COMPARE(stats.slots, 4);
    NIBBLER_COMPARE(stats.queued, 2);
    NIBBLER_COMPARE(stats.running, 1);
    NIBBLER_VERIFY(stats.requests >= 5);
    // The first poll only set where the counters stood.
    NIBBLER_COMPARE(static_cast<size_t>(updates), stats.writeHistory.size() + 1);
    NIBBLER_COMPARE(stats.readHistory.size(), stats.writeHistory.size());

    double peak = 0;
    for (size_t i = 0; i < stats.writeHistory.size(); ++i) {
        NIBBLER_VERIFY(stats.writeHistory[i].has_value());
        NIBBLER_VERIFY(stats.readHistory[i].has_value());
        NIBBLER_VERIFY(*stats.writeHistory[i] > 0);
        // 400 read to 100 written at every poll, over the same time.
        NIBBLER_VERIFY(std::abs(*stats.readHistory[i] / *stats.writeHistory[i] - 4.0) < 1e-9);
        peak = std::max(peak, *stats.writeHistory[i]);
    }
    NIBBLER_COMPARE(stats.peakWrite, peak);
    NIBBLER_COMPARE(stats.writeTokS, *stats.writeHistory.back());
    NIBBLER_VERIFY(stats.peakRead >= stats.readTokS);

    // /metrics before /slots, every time, and no key where none was given.
    const auto requests = server.http().requests();
    NIBBLER_VERIFY(requests.size() >= 2);
    NIBBLER_COMPARE(requests[0].path, std::string("/metrics"));
    NIBBLER_COMPARE(requests[1].path, std::string("/slots"));
    for (const auto& request : requests)
        NIBBLER_VERIFY(request.header("authorization").empty());
    monitor.stop();
}

// A server that does not answer leaves a gap in the history, and one that
// answers again is measured from its next poll.
NIBBLER_TEST_CASE(unreachablePollsLeaveGaps)
{
    ServerMonitor monitor;
    monitor.setEndpoint(closedPort(), "");
    monitor.start(20);
    NIBBLER_VERIFY(waitFor([&] { return monitor.stats().writeHistory.size() >= 2; }, 20000));
    {
        const ServerStats& stats = monitor.stats();
        NIBBLER_VERIFY(!stats.reachable);
        NIBBLER_COMPARE(stats.writeTokS, 0.0);
        NIBBLER_COMPARE(stats.running, 0);
        for (size_t i = 0; i < stats.writeHistory.size(); ++i) {
            NIBBLER_VERIFY(!stats.writeHistory[i].has_value());
            NIBBLER_VERIFY(!stats.readHistory[i].has_value());
        }
        NIBBLER_COMPARE(stats.peakWrite, 0.0);
    }

    CountingServer server;
    monitor.setEndpoint(server.port(), "");
    NIBBLER_VERIFY(waitFor([&] {
        const auto& history = monitor.stats().writeHistory;
        return !history.empty() && history.back().has_value();
    }, 20000));
    const ServerStats& stats = monitor.stats();
    NIBBLER_VERIFY(stats.reachable);
    NIBBLER_VERIFY(!stats.writeHistory.front().has_value());
    NIBBLER_VERIFY(stats.peakWrite > 0);
    NIBBLER_COMPARE(stats.readHistory.size(), stats.writeHistory.size());
    monitor.stop();
}

// The API key goes as a Bearer token; a server that refuses it is not
// reachable.
NIBBLER_TEST_CASE(apiKeyIsSentAsBearer)
{
    CountingServer server("s3cret key");
    ServerMonitor monitor;
    int updates = 0;
    monitor.updated.connect(&monitor, [&updates](const ServerStats&) { ++updates; });
    monitor.setEndpoint(server.port(), "wrong");
    monitor.start(20);
    NIBBLER_VERIFY(waitFor([&] { return updates >= 2; }, 10000));
    NIBBLER_VERIFY(!monitor.stats().reachable);
    NIBBLER_VERIFY(!monitor.stats().writeHistory.back().has_value());

    monitor.setEndpoint(server.port(), "s3cret key");
    NIBBLER_VERIFY(waitFor([&] { return monitor.stats().reachable; }, 10000));
    const int at = server.http().requestCount();
    NIBBLER_VERIFY(waitFor([&] { return server.http().requestCount() >= at + 4; }, 10000));
    monitor.stop();
    const auto requests = server.http().requests();
    NIBBLER_COMPARE(requests.back().header("authorization"), std::string("Bearer s3cret key"));
    NIBBLER_COMPARE(requests[static_cast<size_t>(at)].header("authorization"),
                    std::string("Bearer s3cret key"));
}

// After stop() nothing more is asked or reported; a new start() begins
// with an empty history.
NIBBLER_TEST_CASE(stopEndsThePolling)
{
    CountingServer server;
    ServerMonitor monitor;
    int updates = 0;
    monitor.updated.connect(&monitor, [&updates](const ServerStats&) { ++updates; });
    monitor.setEndpoint(server.port(), "");
    monitor.start(20);
    NIBBLER_VERIFY(waitFor([&] { return updates >= 3; }, 10000));

    monitor.stop();
    NIBBLER_VERIFY(!monitor.isRunning());
    const int reported = updates;
    // A poll under way may still reach the server; it is not reported.
    idle(300);
    const int asked = server.http().requestCount();
    idle(500);
    NIBBLER_COMPARE(server.http().requestCount(), asked);
    NIBBLER_COMPARE(updates, reported);
    monitor.stop();

    monitor.start(20);
    NIBBLER_VERIFY(monitor.isRunning());
    NIBBLER_VERIFY(monitor.stats().writeHistory.empty());
    NIBBLER_VERIFY(waitFor([&] { return updates > reported; }, 10000));
    monitor.stop();
}

// The history keeps the last minute's polls and no more.
NIBBLER_TEST_CASE(historyKeepsTheLastPolls)
{
    CountingServer server;
    ServerMonitor monitor;
    int updates = 0;
    monitor.updated.connect(&monitor, [&updates](const ServerStats&) { ++updates; });
    monitor.setEndpoint(server.port(), "");
    monitor.start(10);
    NIBBLER_VERIFY(waitFor([&] { return updates >= static_cast<int>(ServerMonitor::kHistory) + 6; }, 60000));
    NIBBLER_COMPARE(monitor.stats().writeHistory.size(), ServerMonitor::kHistory);
    NIBBLER_COMPARE(monitor.stats().readHistory.size(), ServerMonitor::kHistory);
    monitor.stop();
}

// Destroyed while polling a server that does not answer: it returns, its
// worker joined.
NIBBLER_TEST_CASE(destroyedWhilePolling)
{
    const auto began = std::chrono::steady_clock::now();
    {
        ServerMonitor monitor;
        monitor.setEndpoint(closedPort(), "");
        monitor.start(20);
        idle(100);
    }
    // At most a request's timeout.
    NIBBLER_VERIFY(std::chrono::steady_clock::now() - began < std::chrono::seconds(10));
    MainThread::drain();
}
