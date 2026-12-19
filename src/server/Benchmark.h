#pragma once

// The benchmark: coding requests as an agent sends them, run against the
// server on this PC one after the other, and the speeds they give.

#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace nibbler {

// The tests, in four groups:
//
// - Writing: new code, a whole file rewritten, an agent's edit (a change in
//   a few places, then the whole file back), tests written, and thinking
//   before coding -- each in C++, C# and JavaScript, one request at a time.
//   Judged by the request's writing speed, the server's own
//   (timings.predicted_per_second).
// - Prose: a short story, an essay, an explanation, a letter, a text
//   rewritten in the present tense and one translated into German, one
//   request at a time, judged as the writing tests are. Its own group, so
//   that the coding averages stay what they were; prose is the case a
//   drafter helps least with (free text), a rewrite or translation most.
// - Reading: prompts of about 4K, 32K and 128K tokens of source code, each
//   started with a new mark so no cache answers it. Judged by the speed the
//   prompt is read at (timings.prompt_per_second).
// - At once: the C# new code request n times at the same moment, for every
//   n up to 32; the page shows 1, 2, 4, 8, 16 and 32 up to the requests at
//   once set (and 8 at the least), and the count set itself.
//   Judged by all the tokens written over the test's time.
//
// Every request streams, with the running timings in each event, at seed 42
// and without the prompt cache; only the thinking tests think.
enum class BenchmarkGroup { Writing, Prose, Reading, AtOnce };

struct BenchmarkTest {
    BenchmarkGroup group = BenchmarkGroup::Writing;
    std::string name;
    // What it asks for, in a line.
    std::string description;
    int maxTokens = 0;
    // What a request of it writes as a rule, for how far along it is: the
    // file back for a rewrite or an edit, else as much as it may.
    int expectedTokens = 0;
    std::string prompt;
    bool think = false;
    int requests = 1;
};

const std::vector<BenchmarkTest>& benchmarkTests();

// About how many tokens `test`'s prompt takes, a little on the high side:
// the samples run about 3.8 characters a token (the 128K read is 133,135
// tokens on Nibbler), and the chat template and the run's mark a few more.
int benchmarkPromptTokens(const BenchmarkTest& test);

// Whether the page offers `test` to a server set to take `slots` requests
// at once with a context of `ctx` tokens: the tests at once of 1, 2, 4, 8,
// 16 and 32 requests up to `slots` and the server's default 8 -- more only
// has the others wait for a slot -- and the one of `slots` requests
// itself; a read only where its prompt fits the context (the server
// refuses one that leaves no room to answer). `ctx` 0: not known, every
// read is offered.
bool benchmarkShown(const BenchmarkTest& test, int slots, int ctx = 0);

// Whether a server answers an OpenAI API on 127.0.0.1:`port` (GET
// /v1/models), Nibbler or another engine: the benchmark can measure one the
// application did not start and does not know. Blocks for up to
// `timeoutMs`; call it off the main thread.
bool benchmarkServerAnswers(int port, const std::string& apiKey, int timeoutMs = 1500);

// The sample files the coding tests are about (BenchmarkSamples.cpp).
namespace BenchmarkSamples {
const char* cpp();
const char* csharp();
const char* javascript();
// The text the prose tests rewrite and translate: a paragraph of a story.
const char* proseSource();
} // namespace BenchmarkSamples

// What a test gave. Figures the server did not send are -1.
struct BenchmarkResult {
    enum class Status { Ok, Error, Stopped };
    Status status = Status::Ok;
    std::string error;
    // When it began, in the run's seconds.
    double started = 0.0;
    // The test's time, from the first request sent to the last answer.
    double seconds = 0.0;
    int64_t promptTokens = -1;
    double readPerSecond = -1.0;
    // Every request's tokens, and their writing speeds' average.
    int64_t outputTokens = -1;
    double writePerSecond = -1.0;
    // All requests together: their tokens over the test's time.
    double together = -1.0;
    // The fastest second of writing (of all the requests together), or the
    // fastest step of reading, the server's progress reports apart.
    double peak = -1.0;
    // The share of drafted tokens the model took, 0 to 1.
    double accepted = -1.0;
};

// The number a test is judged by: its writing speed, its reading speed, or
// all of its requests' together; -1 where it has none.
double benchmarkMetric(const BenchmarkTest& test, const BenchmarkResult& result);

// A figure with a thousands separator and `decimals` places: "1,234",
// "232.4".
std::string benchmarkFigure(double value, int decimals);

// A run of some of the tests against the server, one after the other, on a
// thread of its own; a test with several requests sends them on a thread
// each, at the same moment. The page reads what happened with take(), on
// a timer.
class BenchmarkRun
{
public:
    // The tests by their index in benchmarkTests().
    BenchmarkRun(int port, const std::string& apiKey, std::vector<int> tests);
    // Stops what runs and waits for it.
    ~BenchmarkRun();
    BenchmarkRun(const BenchmarkRun&) = delete;
    BenchmarkRun& operator=(const BenchmarkRun&) = delete;

    // Breaks off the request under way; the run ends after it.
    void stop();

    // A piece of the console's text, and how it is shown.
    struct Output {
        enum class Kind { Log, Answer, Thinking, Result, Error };
        Kind kind = Kind::Log;
        std::string text;
    };
    // The tokens written and read so far, all requests of the run together,
    // at a moment of it.
    struct Totals {
        double seconds = 0.0;
        int64_t written = 0;
        int64_t read = 0;
    };
    // The test under way so far, from the server's running timings in
    // every event; -1 where not known yet.
    struct Live {
        // From its first request sent.
        double seconds = 0.0;
        // All requests' tokens, and their writing speeds' average.
        int64_t outputTokens = 0;
        double writePerSecond = -1.0;
        // All requests' tokens over the test's time.
        double together = -1.0;
        // The prompt read so far (the first request's), and how fast.
        int64_t promptTokens = -1;
        double readPerSecond = -1.0;
        // The speed of the last step of reading -- the server reports its
        // progress a step at a time, about a second apart -- for a chart:
        // over a window of its own, the steps would come and go.
        double readStep = -1.0;
        // The fastest second of writing, or step of reading, so far.
        double peak = -1.0;
        // How much of the prompt is read, 0 to 1: the first request's.
        double readFraction = -1.0;
        // A server that sends nothing while it reads (another engine): no
        // reading figures until its answer begins.
        bool silentRead = false;
    };
    struct Update {
        std::vector<Output> output;
        // The tests finished since the last take(): their index in
        // benchmarkTests() and what they gave.
        std::vector<std::pair<int, BenchmarkResult>> results;
        // The test under way, -1 between tests and at the end, and when it
        // started, in the run's seconds.
        int current = -1;
        double currentStart = 0.0;
        Live live;
        Totals totals;
        // The reading tests' steps since the last take(), each as it ended
        // -- (the run's seconds, tokens a second) -- and a test's first also
        // where its read began: every one, however short the test.
        std::vector<std::pair<double, double>> readSteps;
        bool finished = false;
    };
    // What happened since the last call.
    Update take();

private:
    struct Stream;
    void work(std::vector<int> tests);
    BenchmarkResult runTest(const BenchmarkTest& test);
    void runStream(Stream& stream, const std::string& body);
    void say(Output::Kind kind, const std::string& text);
    double now() const;

    std::string m_url;
    std::string m_apiKey;
    std::chrono::steady_clock::time_point m_start;
    std::atomic<bool> m_abort { false };
    std::atomic<int64_t> m_written { 0 };
    std::atomic<int64_t> m_read { 0 };
    // A server without timings: the characters a token of its text has, for
    // the live count; learned from each request's usage (under the lock).
    double m_charsPerToken = 3.6;
    // The server is not Nibbler (under the lock).
    bool m_other = false;

    std::mutex m_mutex;
    // Guarded by m_mutex.
    std::vector<Output> m_output;
    std::vector<std::pair<int, BenchmarkResult>> m_results;
    std::vector<std::pair<double, double>> m_readSteps;
    int m_current = -1;
    double m_currentStart = 0.0;
    bool m_finished = false;
    // The streams of the test under way, while it runs; their figures
    // change under m_mutex.
    std::vector<Stream*> m_streams;

    std::thread m_worker;
};

} // namespace nibbler
