#pragma once

// The benchmark: coding requests as an agent sends them, run against the
// server on this PC one after the other, and the speeds they give.

#include "ServerApi.h"

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace nibbler {

// The tests, in seven groups:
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
// - Numbered: the C++ sample as agents' read tools show a file -- its lines
//   numbered as cat -n numbers them ("     1<tab>"), behind an arrow
//   ("     1→"), a colon ("1: ") or a bar ("   1 | "), and as it is --
//   asked back whole with one name changed, and with only two functions
//   changed; the answer has no numbers, so the server has to copy the file
//   past them. Judged as the writing tests are.
// - Reading: prompts of about 4K, 32K and 128K tokens of source code, each
//   started with a new mark so no cache answers it. Judged by the speed the
//   prompt is read at (timings.prompt_per_second).
// - First token: the time from a request sent to its first token, in ms, in
//   the cases agents meet: a short prompt and a long one read cold, the next
//   turn of a conversation the server has kept (the cache on for both
//   turns), and four prompts of different lengths at the same moment (the
//   median of their first tokens). Judged by that time, the lower the
//   better.
// - Agent turns: a coding agent's session, request by request, as agents
//   talk to a server: about 12,000 tokens of instructions, project notes,
//   three open files and tool definitions, the user's task about the C++ sample, then the
//   tools' results one after the other -- the file with line numbers, an
//   edit made, a build that fails, a fix and the tests passing -- each
//   request the one before with the agent's next tool call and its result
//   added, the cache on. The session's tool calls are scripted, not the
//   model's own, so every run sends the same requests. Each step judged
//   by its time to the first token; the card adds the session's time.
// - At once: the C# new code request n times at the same moment, for every
//   n up to 32, and beside each count n different coding requests
//   (BenchmarkSamples::atOnceTasks(), request i task i): one prompt shares
//   its experts and drafts among the requests and flatters the batch. The
//   page shows 1, 2, 4, 8, 16 and 32 up to the requests at once set (and 8
//   at the least), and the count set itself, of both.
//   Judged by all the tokens written over the test's time.
//
// Every request streams, with the running timings in each event, at seed 42
// and without the prompt cache (but the next turn's and the agent's); only
// the thinking
// tests think. The requests of a test sent at the same moment have seeds
// of their own, 42, 43, 44, ... in the order sent: with one seed they
// would all write the same text in step, through the same experts, and
// the second would come nearly free.
enum class BenchmarkGroup { Writing, Prose, Reading, AtOnce, Numbered, FirstToken, Agent };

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
    // First token: the prompts sent at the same moment where there are
    // several (`requests` of them, each of its own length), else `prompt`;
    // and for the next turn of a conversation, what the user asks after the
    // answer to `prompt`. At once with different requests: request i's
    // prompt, `requests` of them, and `prompt` empty.
    std::vector<std::string> prompts;
    std::string nextTurn;
    // Agent turns: the session's step, from 0; its request is put together
    // when it is sent (benchmarkAgentBody()), and `prompt` stays empty.
    int agentStep = -1;
};

// The context lengths there is a read for, and the most requests at once.
inline constexpr std::array<int, 10> kBenchmarkContexts { 4096,   8192,   16384,  32768,  65536,
                                                          131072, 196608, 262144, 524288, 1048576 };
inline constexpr int kBenchmarkMostAtOnce = 32;

const std::vector<BenchmarkTest>& benchmarkTests();

// About how many tokens `test`'s prompt takes, a little on the high side:
// the samples run about 3.8 characters a token (the 128K read is 133,135
// tokens on Nibbler), and the chat template and the run's mark a few more.
// Of several prompts, the longest; of an agent step, its whole request.
int benchmarkPromptTokens(const BenchmarkTest& test);

// The request of step `step` of the agent session (counted from 0), its
// system prompt started with `session`: a mark of the run, the same for
// all its steps, so that each goes on from the one before in the server's
// cache and none from an earlier run. Seed 42, the cache on, no thinking,
// the tools as the agent offers them.
std::string benchmarkAgentBody(int step, const std::string& session);

// Whether the page offers `test` to a server set to take `slots` requests
// at once with a context of `ctx` tokens: the tests at once of 1, 2, 4, 8,
// 16 and 32 requests up to `slots` and the server's default 8 -- more only
// has the others wait for a slot -- and the one of `slots` requests
// itself; a read only where its prompt fits the context (the server
// refuses one that leaves no room to answer), and so a first token test
// and an agent step.
// `ctx` 0: not known, every read is offered.
bool benchmarkShown(const BenchmarkTest& test, int slots, int ctx = 0);

// The context part of that: whether `test`'s prompt leaves the server room
// to answer in a context of `ctx` tokens (a read, a first token test, an
// agent step; the others are short). `ctx` 0: not known, it fits. A run
// skips a test that does not fit the context the server reports.
bool benchmarkFits(const BenchmarkTest& test, int ctx);

// Whether a server answers an OpenAI API there (GET /v1/models), Nibbler or
// another one: the benchmark can measure one the application did not start
// and does not know. Blocks for up to `timeoutMs`; call it off the main
// thread.
bool benchmarkServerAnswers(const ServerEndpoint& server, int timeoutMs = 1500);

// The sample files the coding tests are about (BenchmarkSamples.cpp).
namespace BenchmarkSamples {
const char* cpp();
const char* csharp();
const char* javascript();
// The text the prose tests rewrite and translate: a paragraph of a story.
const char* proseSource();
// The tests at once with different requests: 32 coding tasks, one a line.
const char* atOnceTasks();
// The agent session's texts (BenchmarkAgent.cpp): its system prompt's
// parts, the tools it offers as JSON, the user's task, and what its tools
// answer.
const char* agentInstructions();
const char* agentConventions();
const char* agentPractice();
const char* agentDetails();
const char* agentProject();
const char* agentSearchNote();
const char* agentTestFile();
const char* agentTools();
const char* agentTask();
const char* agentEditDone();
const char* agentBuildFailed();
const char* agentTestsPassed();
} // namespace BenchmarkSamples

// What a test gave. Figures the server did not send are -1.
struct BenchmarkResult {
    // Skipped: not sent, its prompt does not fit the context the server
    // reports (benchmarkFits()); no figures, in no average.
    enum class Status { Ok, Error, Stopped, Skipped };
    Status status = Status::Ok;
    // Why it failed, or why it was skipped.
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
    // fastest step of reading, the server's progress reports apart. A test
    // that wrote for less than a second has none.
    double peak = -1.0;
    // The share of drafted tokens the model took, 0 to 1.
    double accepted = -1.0;
    // First token: the time from the request sent to its first token, in
    // ms -- of several requests at once their median -- and each request's,
    // in the order sent (the next turn: the first turn's, then the next's).
    // An agent step's own.
    double firstTokenMs = -1.0;
    std::vector<double> firstTokens;
    // The prompt's tokens the server's cache gave the request measured.
    int64_t cachedTokens = -1;
};

// The number a test is judged by: its writing speed, its reading speed,
// all of its requests' together, or its time to the first token; -1 where
// it has none.
double benchmarkMetric(const BenchmarkTest& test, const BenchmarkResult& result);

// What a test counts with for its group's peak: its own, and never less than
// its speed, which is all a test of less than a second has. -1 for those
// judged by a time.
double benchmarkPeak(const BenchmarkTest& test, const BenchmarkResult& result);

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
    // The tests by their index in benchmarkTests(), of `model`; "" for a
    // server that is asked for none by name.
    BenchmarkRun(const ServerEndpoint& server, std::string model, std::vector<int> tests);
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
    // A first token test: its requests, one turn after the other.
    BenchmarkResult runFirstToken(const BenchmarkTest& test);
    // `bodies` sent at the same moment, a stream each, the first one's
    // answer to the console; back once they have all ended.
    std::vector<std::unique_ptr<Stream>> runStreams(const std::vector<std::string>& bodies);
    void runStream(Stream& stream, const std::string& body);
    void say(Output::Kind kind, const std::string& text);
    double now() const;

    std::string m_url;
    std::string m_apiKey;
    std::string m_model;
    // The agent session's mark: one for the run.
    std::string m_session;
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
