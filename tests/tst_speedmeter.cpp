#define NIBBLER_TEST_SUITE "TestSpeedMeter"
#include "NibblerTest.h"

#include "server/SpeedMeter.h"

#include <string>

using namespace nibbler;

namespace {

// /metrics as the server writes it, with the totals that matter here.
std::string metrics(long long written, long long prompt, long long reused, long long since = 1765400000)
{
    return "{\"requests\": [], \"totals\": {\"since\": " + std::to_string(since)
         + ", \"requests\": 3, \"prompt\": " + std::to_string(prompt)
         + ", \"reused\": " + std::to_string(reused) + ", \"written\": " + std::to_string(written)
         + ", \"prompt_ms\": 0, \"decode_ms\": 0}, \"engine\": {\"slots\": 2, \"queued\": 0}}";
}

// A /slots row of a slot at work.
std::string busySlot(int id, long long generated, long long promptTokens, long long prefillDone,
                     long long reused)
{
    return "{\"id\": " + std::to_string(id) + ", \"is_processing\": true, \"state\": \"decoding\", "
         + "\"generated\": " + std::to_string(generated) + ", \"prompt_tokens\": "
         + std::to_string(promptTokens) + ", \"prefill_done\": " + std::to_string(prefillDone)
         + ", \"reused\": " + std::to_string(reused) + "}";
}

// An idle row, as the server writes one: zeros, and null where nothing is
// known.
std::string idleSlot(int id)
{
    return "{\"id\": " + std::to_string(id) + ", \"is_processing\": false, \"state\": \"idle\", "
           "\"generated\": 0, \"prompt_tokens\": 0, \"prefill_done\": 0, \"reused\": null}";
}

std::string slots(const std::string& a, const std::string& b)
{
    return "[" + a + ", " + b + "]";
}

// /metrics of a server that times its reads: the reading ms of the
// finished requests in the totals.
std::string timedMetrics(long long prompt, long long promptMs)
{
    return "{\"requests\": [], \"totals\": {\"since\": 1765400000, \"requests\": 3, \"prompt\": "
         + std::to_string(prompt) + ", \"reused\": 0, \"written\": 0, \"prompt_ms\": "
         + std::to_string(promptMs) + ", \"decode_ms\": 0}, \"engine\": {\"slots\": 2, \"queued\": 0}}";
}

// A slot reading its prompt, on such a server: read_ms is the time up to
// the step that last moved prefill_done.
std::string readingSlot(int id, long long promptTokens, long long prefillDone, long long readMs)
{
    return "{\"id\": " + std::to_string(id) + ", \"is_processing\": true, \"state\": \"prefill\", "
         + "\"generated\": 0, \"prompt_tokens\": " + std::to_string(promptTokens)
         + ", \"prefill_done\": " + std::to_string(prefillDone) + ", \"reused\": 0, \"read_ms\": "
         + std::to_string(readMs) + "}";
}

// An idle row of such a server: read_ms there, null.
std::string timedIdleSlot(int id)
{
    return "{\"id\": " + std::to_string(id) + ", \"is_processing\": false, \"state\": \"idle\", "
           "\"generated\": 0, \"prompt_tokens\": 0, \"prefill_done\": 0, \"reused\": null, "
           "\"read_ms\": null}";
}

} // namespace

// The first poll only sets where the counters stand; an idle server then
// reads 0 both ways.
NIBBLER_TEST_CASE(idleServerReadsZero)
{
    SpeedMeter meter;
    NIBBLER_VERIFY(!meter.feed(metrics(500, 2000, 400), slots(idleSlot(0), idleSlot(1)), 10.0));
    const auto sample = meter.feed(metrics(500, 2000, 400), slots(idleSlot(0), idleSlot(1)), 11.0);
    NIBBLER_VERIFY(sample.has_value());
    NIBBLER_COMPARE(sample->writeTokS, 0.0);
    NIBBLER_COMPARE(sample->readTokS, 0.0);
    NIBBLER_COMPARE(sample->running, 0);
}

// A request writing: the tokens of the running slot count as they come,
// over the time between the polls.
NIBBLER_TEST_CASE(writingCountsTheRunningSlot)
{
    SpeedMeter meter;
    NIBBLER_VERIFY(!meter.feed(metrics(100, 1000, 0), slots(busySlot(0, 20, 300, 300, 0), idleSlot(1)), 1.0));
    const auto sample = meter.feed(metrics(100, 1000, 0), slots(busySlot(0, 80, 300, 300, 0), idleSlot(1)), 3.0);
    NIBBLER_VERIFY(sample.has_value());
    NIBBLER_COMPARE(sample->writeTokS, 30.0);
    // Its prompt was read before the first poll.
    NIBBLER_COMPARE(sample->readTokS, 0.0);
    NIBBLER_COMPARE(sample->running, 1);
}

// Reading: the reused part of a prompt is not read, neither in the
// totals nor in a running slot, and a slot still taking its cached part
// over counts nothing.
NIBBLER_TEST_CASE(readingLeavesTheReusedPartOut)
{
    SpeedMeter meter;
    // 1000 - 400 finished, slot 0 at its cached 1000 of 5000, slot 1 at 50
    // of its cached 100.
    NIBBLER_VERIFY(!meter.feed(metrics(0, 1000, 400),
                               slots(busySlot(0, 0, 5000, 1000, 1000), busySlot(1, 0, 900, 50, 100)), 0.0));
    // A second on: slot 0 has read 2000 more, slot 1 is still in its
    // cached part.
    const auto sample = meter.feed(metrics(0, 1000, 400),
                                   slots(busySlot(0, 0, 5000, 3000, 1000), busySlot(1, 0, 900, 90, 100)), 1.0);
    NIBBLER_VERIFY(sample.has_value());
    NIBBLER_COMPARE(sample->readTokS, 2000.0);
    NIBBLER_COMPARE(sample->writeTokS, 0.0);
    NIBBLER_COMPARE(sample->running, 2);

    // Slot 0 finishes: its 4000 tokens of its own move from the slot to
    // the totals, and only the 2000 it read since the last poll are new.
    const auto after = meter.feed(metrics(0, 1000 + 5000, 400 + 1000),
                                  slots(idleSlot(0), busySlot(1, 0, 900, 90, 100)), 2.0);
    NIBBLER_VERIFY(after.has_value());
    NIBBLER_COMPARE(after->readTokS, 2000.0);
    NIBBLER_COMPARE(after->running, 1);
}

// A prompt read in whole chunks moves prefill_done a chunk at a time,
// about 1.4 s apart. Over the time between 1 s polls that read 0 or 8,000
// and more; over the reading's own time it reads what the chunks took.
NIBBLER_TEST_CASE(chunkedReadIsOverItsOwnTime)
{
    SpeedMeter meter;
    const std::string idle = timedIdleSlot(1);
    NIBBLER_VERIFY(!meter.feed(timedMetrics(0, 0), slots(readingSlot(0, 19000, 0, 0), idle), 0.0));
    // Nothing read yet, no chunk done: no speed to show.
    auto sample = meter.feed(timedMetrics(0, 0), slots(readingSlot(0, 19000, 0, 0), idle), 1.0);
    NIBBLER_VERIFY(sample.has_value());
    NIBBLER_COMPARE(sample->readTokS, 0.0);
    // The first chunk: 8,000 tokens in 1,250 ms, though a poll apart.
    sample = meter.feed(timedMetrics(0, 0), slots(readingSlot(0, 19000, 8000, 1250), idle), 2.0);
    NIBBLER_COMPARE(sample->readTokS, 6400.0);
    // The next chunk under way: the speed holds rather than drop to 0.
    sample = meter.feed(timedMetrics(0, 0), slots(readingSlot(0, 19000, 8000, 1250), idle), 3.0);
    NIBBLER_COMPARE(sample->readTokS, 6400.0);
    sample = meter.feed(timedMetrics(0, 0), slots(readingSlot(0, 19000, 16000, 2500), idle), 4.0);
    NIBBLER_COMPARE(sample->readTokS, 6400.0);
    // The request ends: its last 3,000 tokens and 500 ms move to the
    // totals with the rest, and only they are new.
    sample = meter.feed(timedMetrics(19000, 3000), slots(timedIdleSlot(0), idle), 5.0);
    NIBBLER_COMPARE(sample->readTokS, 6000.0);
    NIBBLER_COMPARE(sample->running, 0);
    // Nothing reading: 0, not the last speed.
    sample = meter.feed(timedMetrics(19000, 3000), slots(timedIdleSlot(0), idle), 6.0);
    NIBBLER_COMPARE(sample->readTokS, 0.0);
}

// A prompt read whole between two polls reads at its own speed, not at
// its tokens over the second between them.
NIBBLER_TEST_CASE(shortReadBetweenPollsIsOverItsOwnTime)
{
    SpeedMeter meter;
    const std::string idle = slots(timedIdleSlot(0), timedIdleSlot(1));
    NIBBLER_VERIFY(!meter.feed(timedMetrics(1000, 200), idle, 0.0));
    const auto sample = meter.feed(timedMetrics(1000 + 4200, 200 + 700), idle, 1.0);
    NIBBLER_VERIFY(sample.has_value());
    NIBBLER_COMPARE(sample->readTokS, 6000.0);
}

// A request that ends between the read of /metrics and that of /slots is
// in neither; the sums dip and must not count it again when the totals
// have it.
NIBBLER_TEST_CASE(requestEndingBetweenTheReadsCountsOnce)
{
    SpeedMeter meter;
    // 100 written before, 30 by the running request.
    NIBBLER_VERIFY(!meter.feed(metrics(100, 0, 0), slots(busySlot(0, 30, 0, 0, 0), idleSlot(1)), 0.0));
    // It wrote 20 more and ended after /metrics was read: the totals do not
    // have it yet, its slot is idle.
    const auto dip = meter.feed(metrics(100, 0, 0), slots(idleSlot(0), idleSlot(1)), 1.0);
    NIBBLER_VERIFY(dip.has_value());
    NIBBLER_COMPARE(dip->writeTokS, 0.0);
    NIBBLER_COMPARE(dip->running, 0);
    // Now the totals have its 50: 20 of them are new.
    const auto next = meter.feed(metrics(150, 0, 0), slots(idleSlot(0), idleSlot(1)), 2.0);
    NIBBLER_VERIFY(next.has_value());
    NIBBLER_COMPARE(next->writeTokS, 20.0);
    // And nothing after.
    const auto still = meter.feed(metrics(150, 0, 0), slots(idleSlot(0), idleSlot(1)), 3.0);
    NIBBLER_VERIFY(still.has_value());
    NIBBLER_COMPARE(still->writeTokS, 0.0);
}

// A restarted server has new totals, smaller ones: it starts over rather
// than read as a negative speed or a jump.
NIBBLER_TEST_CASE(restartStartsOver)
{
    SpeedMeter meter;
    NIBBLER_VERIFY(!meter.feed(metrics(90000, 500000, 1000, 100), slots(idleSlot(0), idleSlot(1)), 0.0));
    NIBBLER_VERIFY(meter.feed(metrics(90000, 500000, 1000, 100), slots(idleSlot(0), idleSlot(1)), 1.0));
    NIBBLER_VERIFY(!meter.feed(metrics(10, 50, 0, 200), slots(idleSlot(0), idleSlot(1)), 2.0));
    const auto sample = meter.feed(metrics(40, 50, 0, 200), slots(idleSlot(0), idleSlot(1)), 3.0);
    NIBBLER_VERIFY(sample.has_value());
    NIBBLER_COMPARE(sample->writeTokS, 30.0);
}

// What cannot be read is skipped as if it had not come: the next good poll
// is measured against the last good one, over the time since that one.
NIBBLER_TEST_CASE(malformedAnswersAreIgnored)
{
    SpeedMeter meter;
    const std::string idle = slots(idleSlot(0), idleSlot(1));
    NIBBLER_VERIFY(!meter.feed(metrics(0, 0, 0), idle, 0.0));
    NIBBLER_VERIFY(!meter.feed("{\"totals\": ", idle, 1.0));
    NIBBLER_VERIFY(!meter.feed(metrics(50, 0, 0), "<html>busy</html>", 2.0));
    NIBBLER_VERIFY(!meter.feed("{\"requests\": []}", idle, 3.0));
    NIBBLER_VERIFY(!meter.feed("[1, 2]", idle, 3.5));
    const auto sample = meter.feed(metrics(100, 0, 0), idle, 4.0);
    NIBBLER_VERIFY(sample.has_value());
    NIBBLER_COMPARE(sample->writeTokS, 25.0);

    // A /slots that is JSON but no list counts as no slots, as on the
    // server's dashboard, and fields of the wrong kind as 0.
    const auto odd = meter.feed(metrics(100, 0, 0),
                                "[{\"is_processing\": true, \"generated\": \"many\"}, 7, null]", 5.0);
    NIBBLER_VERIFY(odd.has_value());
    NIBBLER_COMPARE(odd->writeTokS, 0.0);
    NIBBLER_COMPARE(odd->running, 1);
    const auto object = meter.feed(metrics(110, 0, 0), "{\"slots\": []}", 6.0);
    NIBBLER_VERIFY(object.has_value());
    NIBBLER_COMPARE(object->writeTokS, 10.0);
    NIBBLER_COMPARE(object->running, 0);
}

// reset() forgets the polls; no time between two polls gives no speed.
NIBBLER_TEST_CASE(resetAndTimeStandingStill)
{
    SpeedMeter meter;
    const std::string idle = slots(idleSlot(0), idleSlot(1));
    NIBBLER_VERIFY(!meter.feed(metrics(0, 0, 0), idle, 0.0));
    meter.reset();
    NIBBLER_VERIFY(!meter.feed(metrics(500, 0, 0), idle, 1.0));
    NIBBLER_VERIFY(!meter.feed(metrics(600, 0, 0), idle, 1.0));
    const auto sample = meter.feed(metrics(700, 0, 0), idle, 2.0);
    NIBBLER_VERIFY(sample.has_value());
    NIBBLER_COMPARE(sample->writeTokS, 100.0);
}
