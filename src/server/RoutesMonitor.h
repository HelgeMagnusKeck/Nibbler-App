#pragma once

// Polls the server's /api/routes, about twenty times a second, for the
// Model view page: off the main thread, as ServerMonitor polls its status.

#include "core/Object.h"
#include "core/Signal.h"
#include "server/ExpertRoutes.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace nibbler {

// Asks http://127.0.0.1:<port>/api/routes?since=<seq> over and over, each
// time with the `next` the last answer gave (0 at the start: the newest
// tokens only), and hands every answer to the main thread as `received`.
//
// The pace follows the answers: every kIntervalMs while the server answers
// the route; every kUnsupportedIntervalMs where it answers 404 -- a server
// from before the route, which will not grow it while it runs; every
// kRetryIntervalMs where nothing answers, starting over from 0 when it
// does, as a server started again counts its tokens from the start.
//
// As ServerMonitor's, stop() does not wait for a request under way: the
// worker is let go, joined later, and what it still reports is dropped.
class RoutesMonitor : public Object
{
public:
    static constexpr int kIntervalMs = 50;
    static constexpr int kUnsupportedIntervalMs = 5000;
    static constexpr int kRetryIntervalMs = 1000;

    RoutesMonitor();
    // Stops and joins every worker it ever had.
    ~RoutesMonitor() override;

    // The server's port and API key (a Bearer token where not empty).
    // Taken up by the next request; the seq starts over.
    void setEndpoint(int port, const std::string& apiKey);
    int port() const { return m_port; }

    // Starts polling; a start() while polling starts over.
    void start();
    void stop();
    bool isRunning() const { return m_worker != nullptr; }

    // Every answer, on the main thread.
    Signal<RoutesReply> received;

private:
    struct Worker;

    void reapFinished();

    int m_port = 0;
    std::string m_apiKey;
    // Bumped by every start() and stop(), so a let-go worker's last answer
    // is not taken for news.
    uint64_t m_generation = 0;
    std::unique_ptr<Worker> m_worker;
    std::vector<std::unique_ptr<Worker>> m_retired;
};

} // namespace nibbler
