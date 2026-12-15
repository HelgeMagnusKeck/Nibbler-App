#pragma once

#include <optional>
#include <string>

namespace nibbler {

// The server's speeds at one poll: tokens written (generated) and read
// (prompt tokens worked through, the ones reused from the cache left out)
// per second, and the requests running.
struct SpeedSample {
    double writeTokS = 0;
    double readTokS = 0;
    int running = 0;
};

// Speeds from the server's status routes, by the rule its own dashboard
// uses, so that the two never show different numbers for the same server:
//
//     written = totals.written + generated of every processing slot
//     read    = totals.prompt - totals.reused
//               + max(0, prefill_done - reused) of every processing slot
//
// The writing speed is how much its sum grew since the poll before, over
// the time between the two. The totals count the finished requests and the
// slots the running ones, so the sums move while a request runs, not only
// when it ends.
//
// The reading speed is over the reading's own time, where the server gives
// it (a `read_ms` key in its /slots rows, null on an idle one):
//
//     reading ms = totals.prompt_ms + read_ms of every processing slot
//     read speed = growth of `read` / growth of `reading ms`
//
// A slot's read_ms is the engine's time up to the step of the read that
// last moved its prefill_done, so the two move together. Over the time
// between the polls a prompt read in whole chunks of 8,192 tokens (about
// 1.4 s each) read 0 at one poll and 8,000 and more at the next. While a
// chunk is under way neither moves and the last speed holds; with no slot
// reading it is 0. A server without read_ms gets the speed over the time
// between the polls.
//
// /metrics is read before /slots. A request that ends between the two
// reads is then in neither, and the sums dip; each running sum is kept as
// the highest seen, so the dip reads as a pause rather than as tokens
// written twice once the totals have the request. Read the other way
// round, it would be in both.
//
// A server that restarted (totals.since is another time) starts over, as
// does the first poll: neither has a speed yet. Pure, so it is tested
// with hand-made answers; ServerMonitor feeds it from its worker thread.
class SpeedMeter
{
public:
    // Feeds one poll: /metrics' body, then /slots' body, as they were read
    // in that order, the poll taken at `seconds` on a steady clock. A speed
    // from the second poll of the same server run on.
    //
    // A poll whose JSON cannot be read, or whose /metrics has no totals, is
    // ignored, as if it had not happened: the next good poll is measured
    // against the last good one.
    std::optional<SpeedSample> feed(const std::string& metricsJson, const std::string& slotsJson,
                                    double seconds);

    // Forgets the polls so far; the next one only sets where the sums
    // stand. For a server that stopped answering, or another endpoint.
    void reset();

private:
    bool m_started = false;
    // totals.since of the run the sums belong to; nullopt where the server
    // did not say, which the dashboard takes as the same run each time.
    std::optional<double> m_since;
    double m_written = 0;
    double m_read = 0;
    double m_readMs = 0;
    double m_lastReadTokS = 0;
    double m_lastSeconds = 0;
};

} // namespace nibbler
