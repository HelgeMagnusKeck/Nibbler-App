// The benchmark's tests, and a run of them against the server: each request
// streamed and its events read as they come, for the console, the chart and
// the figures.

#include "Benchmark.h"

#include "ServerLayout.h"
#include "core/utils/StringUtils.h"
#include "net/HttpClient.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <random>
#include <thread>
#include <utility>

namespace nibbler {

namespace {

using Json = nlohmann::json;
using Clock = std::chrono::steady_clock;

// A request waits this long for the server's next event: a 128K prompt is
// read in steps of seconds, a thinking request writes all the while.
constexpr int kTimeoutMs = 10 * 60 * 1000;
// A request's running writing speed counts from this many tokens on.
constexpr int64_t kLiveTokens = 8;
// The pause between a test's start, as the page shows it, and its first
// request. The page takes in the last test's result and the new test's
// start in its next poll or two -- a relayout and frames on the GPU the
// server works on -- and a 4K prompt is read in 0.7 s: that work falls in
// the pause, not in the read.
constexpr int kSettleMs = 300;

std::string withoutCr(const char* text)
{
    std::string s(text);
    s.erase(std::remove(s.begin(), s.end(), '\r'), s.end());
    return s;
}

// The samples with LF line breaks, as the model writes code: with CRLF
// every line break of the prompt would differ from the answer's, and the
// server's prompt lookup would find much less to copy.
const std::string& cppFile()
{
    static const std::string text = withoutCr(BenchmarkSamples::cpp());
    return text;
}

const std::string& csFile()
{
    static const std::string text = withoutCr(BenchmarkSamples::csharp());
    return text;
}

const std::string& jsFile()
{
    static const std::string text = withoutCr(BenchmarkSamples::javascript());
    return text;
}

std::string fenced(const char* language, const std::string& code)
{
    return std::string("```") + language + "\n" + code + "\n```\n\n";
}

// About `thousands` thousand tokens of source code -- the three samples
// over and over, four characters a token as measured -- then a question
// with a short answer.
// Code of about `tokens` tokens, then the question: the samples run about
// 3.84 characters a token, so 3.8 a token comes out a little short.
std::string codePrompt(int tokens)
{
    const std::string code = cppFile() + "\n" + csFile() + "\n" + jsFile();
    const size_t chars = static_cast<size_t>(tokens) * 38 / 10;
    std::string text = code;
    while (text.size() < chars)
        text = text + "\n" + text;
    return text.substr(0, chars) + "\n\nSay OK.";
}

// About how many tokens a sample file is, written back: the samples run
// about 3.8 characters a token (16,000 characters of them make a prompt of
// 4,200), and the fence lines a few more.
int fileTokens(const std::string& code)
{
    return static_cast<int>(static_cast<double>(code.size()) / 3.8) + 8;
}

// What each test asks for, in a line, by its name.
std::string describe(const std::string& name)
{
    static const std::pair<const char*, const char*> kLines[] = {
        { "C++ new code",
          "A thread-safe LRU cache with expiry as a header-only C++20 template, then GoogleTest tests: code from nothing." },
        { "C# new code",
          "The same cache as a C# 12 class, then xUnit tests." },
        { "JS new code",
          "The same cache as a Node 22 module that loads each key once, then node:test tests." },
        { "C++ rewrite file",
          "The sample header back whole with one class renamed: nearly all of it copied." },
        { "C# rewrite file",
          "The sample C# file back whole, its namespace changed and its messages in German." },
        { "JS rewrite file",
          "The sample JavaScript file back whole, a class renamed and its messages in German." },
        { "C++ code edit",
          "An agent's edit: two changes to the sample header, then the whole file back." },
        { "C# code edit",
          "An agent's edit: changes in four places of the sample C# file, then the whole file back." },
        { "JS code edit",
          "An agent's edit: three changes to the sample module, then the whole file back." },
        { "C++ write tests",
          "GoogleTest tests for the sample header: new code about code it has read." },
        { "C# write tests",
          "xUnit tests for the sample's order and discount classes." },
        { "JS write tests",
          "node:test tests for the sample inventory, with a fake clock." },
        { "Short story", "About 800 words: a lighthouse keeper finds a message in a bottle addressed to them." },
        { "Essay", "About 800 words on why cities should plant more trees." },
        { "Explain", "How a refrigerator keeps food cold, for a 14-year-old, in about 600 words." },
        { "Letter", "A polite but firm letter asking a landlord to repair the heating within a week." },
        { "Rewrite prose", "A paragraph of a story rewritten in the present tense: output follows the input." },
        { "Translate", "The same paragraph translated into German." },
        { "C++ think, then code",
          "Thinks first, then writes a lock-free ring buffer in C++20 and explains its memory ordering." },
        { "C# think, then code",
          "Thinks first, then writes the ring buffer in C# with Volatile and Interlocked." },
        { "JS think, then code",
          "Thinks first, then writes the ring buffer over a SharedArrayBuffer with Atomics." },
    };
    for (const auto& [testName, line] : kLines)
        if (name == testName)
            return line;
    // The tests at once: the new C# code request, n times.
    const int n = std::atoi(name.c_str());
    if (n == 1)
        return "The C# new code request alone: what the others are measured against.";
    if (n == 2)
        return "The same request twice at the same moment: what the server writes in all.";
    if (n == 8)
        return "Eight at the same moment: as many as the server works on at once by default.";
    return format("The same request %d times at the same moment, as an agent with helpers sends them.", n);
}

BenchmarkTest test(BenchmarkGroup group, const char* name, int maxTokens, std::string prompt,
                   bool think = false, int requests = 1)
{
    BenchmarkTest t;
    t.group = group;
    t.name = name;
    t.description = describe(name);
    t.maxTokens = maxTokens;
    t.expectedTokens = maxTokens;
    t.prompt = std::move(prompt);
    t.think = think;
    t.requests = requests;
    return t;
}

std::vector<BenchmarkTest> makeTests()
{
    using G = BenchmarkGroup;
    const std::string csNew =
        "Write a C# 12 class: a thread-safe LRU cache whose entries also expire after a TTL "
        "(TimeProvider). Include XML doc comments, then a few xUnit tests.";
    std::vector<BenchmarkTest> t;
    t.push_back(test(G::Writing, "C++ new code", 1536,
                     "Write a header-only C++20 class template: a thread-safe LRU cache whose entries "
                     "also expire after a TTL (std::chrono). Include doc comments, then a few "
                     "GoogleTest tests."));
    t.push_back(test(G::Writing, "C# new code", 1536, csNew));
    t.push_back(test(G::Writing, "JS new code", 1536,
                     "Write an ES2023 JavaScript module for Node 22: an LRU cache whose entries also "
                     "expire after a TTL, with getOrLoad(key, loader) that runs the loader only once "
                     "for concurrent calls. Include JSDoc comments, then a few node:test tests."));
    t.push_back(test(G::Writing, "C++ rewrite file", 4096,
                     fenced("cpp", cppFile())
                         + "Return the complete header, unchanged except that the class TextIndex is "
                           "renamed to Bm25Index. Output only the code."));
    t.push_back(test(G::Writing, "C# rewrite file", 4096,
                     fenced("csharp", csFile())
                         + "Return the complete file, unchanged except that the namespace is "
                           "Shop.Ordering and every exception message is in German. Output only the "
                           "code."));
    t.push_back(test(G::Writing, "JS rewrite file", 4096,
                     fenced("js", jsFile())
                         + "Return the complete file, unchanged except that the class Inventory is "
                           "renamed to StockLedger and every error message is in German. Output only "
                           "the code."));
    // An agent's edit: a change in a few places, then the whole file back,
    // most of it copied.
    t.push_back(test(G::Writing, "C++ code edit", 4096,
                     fenced("cpp", cppFile())
                         + "Change this header: add a method remove_document(std::size_t doc_id) that "
                           "takes the document out of the postings and the length total (keep the ids "
                           "of the others: a removed document keeps its slot with length 0, and "
                           "document_count() counts only the live ones), and give search() a "
                           "parameter double min_score = 0.0 after limit that drops weaker hits. Return "
                           "the complete updated header. Output only the code."));
    t.push_back(test(G::Writing, "C# code edit", 4096,
                     fenced("csharp", csFile())
                         + "Change this file: add a method RemoveLine(string sku) to Order that only "
                           "works on draft orders and throws KeyNotFoundException for an unknown SKU; "
                           "in AddLine, reject an empty SKU and a quantity above 1000 with clear "
                           "messages; give OrderService an ILogger<OrderService> "
                           "(Microsoft.Extensions.Logging, a third constructor parameter) and log the "
                           "submitted order with its total and discount in SubmitAsync. Return the "
                           "complete updated file. Output only the code."));
    t.push_back(test(G::Writing, "JS code edit", 4096,
                     fenced("js", jsFile())
                         + "Change this file: add a method extend(id, extraMs) to Inventory that moves "
                           "a reservation's expiry back (extraMs a positive integer, InventoryError "
                           "UNKNOWN_RESERVATION for an unknown or expired one, emits 'extended'); let "
                           "reserve take an optional third argument { ttlMs } that overrides the "
                           "default lifetime; and give the constructor an optional logger (default: "
                           "none) that #expireReservations uses to log every expired reservation. "
                           "Return the complete updated file. Output only the code."));
    t.push_back(test(G::Writing, "C++ write tests", 3072,
                     fenced("cpp", cppFile())
                         + "Write GoogleTest tests for TextIndex (adding documents, ranking, the limit, "
                           "empty and unknown queries, tokenizing). Output only the test file."));
    t.push_back(test(G::Writing, "C# write tests", 3072,
                     fenced("csharp", csFile())
                         + "Write xUnit tests for Order and DiscountPolicy (state transitions, "
                           "validation, discounts). Output only the test file."));
    t.push_back(test(G::Writing, "JS write tests", 3072,
                     fenced("js", jsFile())
                         + "Write node:test tests for Inventory (adding stock, reservations, expiry "
                           "with a fake clock, validation, events). Output only the test file."));
    t.push_back(test(G::Writing, "C++ think, then code", 6144,
                     "Implement a lock-free single-producer/single-consumer ring buffer in C++20 with "
                     "try_push/try_pop and correct memory ordering. Explain the memory ordering "
                     "briefly, then give the code.",
                     true));
    t.push_back(test(G::Writing, "C# think, then code", 6144,
                     "Implement a lock-free single-producer/single-consumer ring buffer in C# 12 with "
                     "TryEnqueue/TryDequeue and correct memory ordering (Volatile, Interlocked). "
                     "Explain the memory ordering briefly, then give the code.",
                     true));
    t.push_back(test(G::Writing, "JS think, then code", 6144,
                     "Implement a lock-free single-producer/single-consumer ring buffer in JavaScript "
                     "over a SharedArrayBuffer shared by the main thread and a worker, with "
                     "tryPush/tryPop and correct memory ordering (Atomics). Explain the memory "
                     "ordering briefly, then give the code.",
                     true));
    // The prose tests: the tasks, texts and limits of tools/prosebench.py in
    // the Nibbler server's repository, which the 2026-12-17 comparison with
    // other engines used. Their expected lengths (for the progress bar
    // only) are about what an answer of the asked words takes.
    const std::string source = withoutCr(BenchmarkSamples::proseSource());
    const auto prose = [&](const char* name, int maxTokens, int expected, std::string prompt) {
        BenchmarkTest x = test(G::Prose, name, maxTokens, std::move(prompt));
        x.expectedTokens = expected;
        t.push_back(std::move(x));
    };
    prose("Short story", 1200, 1050,
          "Write a short story of about 800 words about a lighthouse keeper who finds a message "
          "in a bottle that is addressed to them. Literary style, no title.");
    prose("Essay", 1200, 1050,
          "Write an essay of about 800 words on why cities should plant more trees. Use clear "
          "paragraphs and a short conclusion.");
    prose("Explain", 1000, 800,
          "Explain to a curious 14-year-old how a refrigerator keeps food cold. About 600 words, "
          "friendly tone, no bullet lists.");
    prose("Letter", 800, 550,
          "Write a polite but firm letter to a landlord asking for a broken heating system to be "
          "repaired within a week. About 400 words.");
    prose("Rewrite prose", 1200, 380,
          "Rewrite the following text in the present tense, keep everything else the same:\n\n" + source);
    prose("Translate", 1200, 480,
          "Translate the following text into German:\n\n" + source);
    // A read for each context length the settings page offers, its prompt
    // 97 % of the step in thousands so that it fits a context of the step
    // and one of as many thousands ("128K": 124,160 tokens, under 128,000
    // as under 131,072), with the answer and the chat template.
    for (const int step : ServerLimits::kCtxSteps) {
        const int k = step / 1024;
        const std::string size = k % 1024 == 0 ? std::to_string(k / 1024) + "M" : std::to_string(k) + "K";
        const int tokens = k * 970;
        BenchmarkTest r = test(G::Reading, ("Read " + size + " tokens of code").c_str(), 1, codePrompt(tokens));
        r.description = "About " + benchmarkFigure(std::round(tokens / 1000.0) * 1000.0, 0)
                        + " tokens of source code read, then a one-word answer: fits a context of " + size + ".";
        t.push_back(std::move(r));
    }
    // Every count up to the most the settings allow (kSlotsMax), so the
    // list never changes under a run; the page shows some of them
    // (benchmarkShown()).
    for (int n = 1; n <= ServerLimits::kSlotsMax; ++n)
        t.push_back(test(G::AtOnce, n == 1 ? "1 at once" : format("%d at once", n).c_str(), 1536,
                         csNew, false, n));
    // A rewrite writes its file back; an edit its file and a little more.
    const auto fileOf = [](const std::string& name) -> const std::string& {
        return name.rfind("C++", 0) == 0 ? cppFile() : name.rfind("C#", 0) == 0 ? csFile() : jsFile();
    };
    for (BenchmarkTest& x : t) {
        if (x.name.find("rewrite file") != std::string::npos)
            x.expectedTokens = fileTokens(fileOf(x.name));
        else if (x.name.find("code edit") != std::string::npos)
            x.expectedTokens = fileTokens(fileOf(x.name)) * 115 / 100;
    }
    return t;
}

// A new mark for a reading test's prompt, so no cache can answer it.
std::string freshMark()
{
    static std::mt19937_64 random { std::random_device {}() };
    static std::mutex mutex;
    std::lock_guard lock(mutex);
    return format("%012llx", static_cast<unsigned long long>(random() & 0xffffffffffffull));
}

std::string requestBody(const BenchmarkTest& t)
{
    const std::string prompt = t.group == BenchmarkGroup::Reading
        ? "Run " + freshMark() + ".\n\n" + t.prompt
        : t.prompt;
    Json body = {
        { "messages", Json::array({ { { "role", "user" }, { "content", prompt } } }) },
        { "max_tokens", t.maxTokens },
        // The same text on every run, and the prompt read every time.
        { "seed", 42 },
        { "cache_prompt", false },
        { "stream", true },
        { "timings_per_token", true },
        { "return_progress", true },
        // A server without timings (another engine on the port) still gives
        // the token counts at the end.
        { "stream_options", { { "include_usage", true } } },
    };
    if (!t.think)
        body["chat_template_kwargs"] = { { "enable_thinking", false } };
    return body.dump(-1, ' ', false, Json::error_handler_t::replace);
}

double number(const Json& object, const char* key, double fallback = -1.0)
{
    const auto it = object.find(key);
    return it != object.end() && it->is_number() ? it->get<double>() : fallback;
}

std::string text(const Json& object, const char* key)
{
    const auto it = object.find(key);
    return it != object.end() && it->is_string() ? it->get<std::string>() : std::string();
}

// The fastest second of all the streams' writing together: the most tokens
// since a moment at least a second before, over the time between.
double fastestSecond(const std::vector<std::vector<std::pair<double, double>>>& streams)
{
    std::vector<std::pair<double, double>> steps;   // (time, tokens added)
    for (const auto& points : streams) {
        double before = 0.0;
        for (const auto& [time, tokens] : points) {
            steps.emplace_back(time, tokens - before);
            before = tokens;
        }
    }
    if (steps.size() < 2)
        return -1.0;
    std::sort(steps.begin(), steps.end());
    std::vector<double> sum(steps.size());
    double total = 0.0;
    for (size_t i = 0; i < steps.size(); ++i) {
        total += steps[i].second;
        sum[i] = total;
    }
    double best = -1.0;
    size_t j = 0;
    for (size_t i = 1; i < steps.size(); ++i) {
        while (j + 1 < i && steps[i].first - steps[j + 1].first >= 1.0)
            ++j;
        const double span = steps[i].first - steps[j].first;
        if (span >= 1.0)
            best = std::max(best, (sum[i] - sum[j]) / span);
    }
    return best;
}

} // namespace

const std::vector<BenchmarkTest>& benchmarkTests()
{
    static const std::vector<BenchmarkTest> tests = makeTests();
    return tests;
}

int benchmarkPromptTokens(const BenchmarkTest& test)
{
    return static_cast<int>((test.prompt.size() * 10 + 37) / 38) + 32;
}

bool benchmarkShown(const BenchmarkTest& test, int slots, int ctx)
{
    // The server takes a prompt that leaves it room to answer: the prompt
    // and 8 more under the context.
    if (test.group == BenchmarkGroup::Reading)
        return ctx <= 0 || benchmarkPromptTokens(test) + test.maxTokens + 8 < ctx;
    if (test.group != BenchmarkGroup::AtOnce)
        return true;
    const int n = test.requests;
    const bool step = (n & (n - 1)) == 0;
    return n == slots || (step && n <= std::max(8, slots));
}

bool benchmarkServerAnswers(int port, const std::string& apiKey, int timeoutMs)
{
    Http::Options options;
    options.timeoutMs = timeoutMs;
    if (!apiKey.empty())
        options.headers.push_back({ "Authorization", "Bearer " + apiKey });
    return Http::get(format("http://127.0.0.1:%d/v1/models", port), options).ok();
}

double benchmarkMetric(const BenchmarkTest& test, const BenchmarkResult& result)
{
    switch (test.group) {
    case BenchmarkGroup::Reading: return result.readPerSecond;
    case BenchmarkGroup::AtOnce: return result.together;
    case BenchmarkGroup::Writing:
    case BenchmarkGroup::Prose: return result.writePerSecond;
    }
    return -1.0;
}

std::string benchmarkFigure(double value, int decimals)
{
    const double scale = std::pow(10.0, decimals);
    const long long whole = std::llround(std::fabs(value) * scale);
    const long long integer = whole / static_cast<long long>(scale);
    const std::string digits = std::to_string(integer);
    std::string out = value < 0 && whole != 0 ? "-" : "";
    for (size_t i = 0; i < digits.size(); ++i) {
        out += digits[i];
        const size_t left = digits.size() - 1 - i;
        if (left > 0 && left % 3 == 0)
            out += ',';
    }
    if (decimals > 0)
        out += format(".%0*lld", decimals, whole % static_cast<long long>(scale));
    return out;
}

// One request's stream, as its events come in.
struct BenchmarkRun::Stream {
    // Its answer goes to the console: the first request of a test.
    bool shown = false;
    std::string pending;
    // The last timings the server sent.
    bool timed = false;
    int64_t predicted = 0;
    double writePerSecond = -1.0;
    int64_t promptTokens = -1;
    double readPerSecond = -1.0;
    int64_t drafted = 0;
    int64_t accepted = 0;
    // The prompt read so far, the cached part included, and where the open
    // step of reading began.
    int64_t processed = -1;
    // Where the progress reports started (the cached part), and the time
    // of the last, for the reading speed so far.
    int64_t progressStart = -1;
    double progressMs = 0.0;
    // The whole prompt, the cached part included, as the reports have it.
    int64_t progressTotal = -1;
    // The last step's speed.
    double stepRate = -1.0;
    double stepTokens = 0.0;
    double stepMs = 0.0;
    // A step was taken; the last report came, the read is over.
    bool stepped = false;
    bool readOver = false;
    double readPeak = -1.0;
    // (seconds of the run, tokens so far), for the fastest second.
    std::vector<std::pair<double, double>> points;
    // What the console showed last: the thinking or the answer.
    int lastKind = -1;
    std::string error;
    bool stopped = false;
    // A server that sends no timings: when the request went out, the text
    // chunks it streamed and when the first and the last came, and its own
    // prompt time where it reports one (seconds; below zero for none).
    double sentAt = 0.0;
    int64_t chunks = 0;
    int64_t chars = 0;
    double firstAt = -1.0;
    double lastAt = -1.0;
    double serverPrefill = -1.0;
};

BenchmarkRun::BenchmarkRun(int port, const std::string& apiKey, std::vector<int> tests)
    : m_url(format("http://127.0.0.1:%d", port))
    , m_apiKey(apiKey)
    , m_start(Clock::now())
{
    m_worker = std::thread([this, tests = std::move(tests)] { work(tests); });
}

BenchmarkRun::~BenchmarkRun()
{
    stop();
    if (m_worker.joinable())
        m_worker.join();
}

void BenchmarkRun::stop()
{
    m_abort = true;
}

double BenchmarkRun::now() const
{
    return std::chrono::duration<double>(Clock::now() - m_start).count();
}

void BenchmarkRun::say(Output::Kind kind, const std::string& text)
{
    std::lock_guard lock(m_mutex);
    if (!m_output.empty() && m_output.back().kind == kind)
        m_output.back().text += text;
    else
        m_output.push_back({ kind, text });
}

BenchmarkRun::Update BenchmarkRun::take()
{
    Update u;
    // The writing points, for the fastest second outside the lock.
    std::vector<std::vector<std::pair<double, double>>> points;
    {
        std::lock_guard lock(m_mutex);
        u.output.swap(m_output);
        u.results.swap(m_results);
        u.readSteps.swap(m_readSteps);
        u.current = m_current;
        u.currentStart = m_currentStart;
        u.finished = m_finished;
        u.totals = Totals { now(), m_written.load(), m_read.load() };
        u.live.silentRead = m_other;
        if (m_current < 0 || m_streams.empty())
            return u;

        Live& live = u.live;
        live.seconds = u.totals.seconds - m_currentStart;
        double speeds = 0.0;
        int speaking = 0;
        double readPeak = -1.0;
        for (const Stream* s : m_streams) {
            live.outputTokens += s->predicted;
            // The server's running speed, once a few tokens make it more
            // than the first one's time.
            if (s->predicted >= kLiveTokens && s->writePerSecond > 0) {
                speeds += s->writePerSecond;
                ++speaking;
            }
            readPeak = std::max(readPeak, s->readPeak);
            points.push_back(s->points);
        }
        if (speaking > 0)
            live.writePerSecond = speeds / speaking;
        if (live.seconds > 0 && live.outputTokens > 0)
            live.together = static_cast<double>(live.outputTokens) / live.seconds;
        const Stream& first = *m_streams.front();
        live.readStep = first.stepRate;
        if (first.timed)
            live.readFraction = 1.0;
        else if (first.progressStart >= 0 && first.progressTotal > first.progressStart && first.processed >= 0)
            live.readFraction = static_cast<double>(first.processed - first.progressStart)
                                / static_cast<double>(first.progressTotal - first.progressStart);
        if (first.timed && first.readPerSecond > 0) {
            live.promptTokens = first.promptTokens;
            live.readPerSecond = first.readPerSecond;
        } else if (first.progressStart >= 0 && first.processed > first.progressStart && first.progressMs > 0) {
            live.promptTokens = first.processed - first.progressStart;
            live.readPerSecond = static_cast<double>(live.promptTokens) * 1000.0 / first.progressMs;
        }
        if (benchmarkTests()[static_cast<size_t>(m_current)].group == BenchmarkGroup::Reading) {
            live.peak = readPeak;
            return u;
        }
    }
    u.live.peak = fastestSecond(points);
    return u;
}

void BenchmarkRun::work(std::vector<int> tests)
{
    // What answers, for the console's first line.
    Http::Options options;
    options.timeoutMs = 5000;
    options.abort = &m_abort;
    if (!m_apiKey.empty())
        options.headers.push_back({ "Authorization", "Bearer " + m_apiKey });
    const Http::Response props = Http::get(m_url + "/props", options);
    int slots = 0;
    if (props.ok()) {
        const Json p = Json::parse(props.body, nullptr, false);
        if (p.is_object()) {
            slots = static_cast<int>(number(p, "total_slots", 0.0));
            // Basalt and llama-server answer /props too, with the timings
            // Nibbler sends; only Nibbler's has its "nibbler" block. The
            // others are named by their build_info: Basalt's "basalt 0.8.0",
            // llama-server's build number, "b13000-8b8de44c2".
            std::string build = text(p, "build_info");
            const auto own = p.find("nibbler");
            std::string who = "Nibbler server";
            if (own == p.end() || !own->is_object()) {
                const bool llama = build.size() > 1 && build[0] == 'b' && std::isdigit(static_cast<unsigned char>(build[1]));
                who = llama ? "llama.cpp server" : "A server that is not Nibbler";
            }
            say(Output::Kind::Log, who + (build.empty() ? std::string() : " " + build)
                                       + " on " + m_url
                                       + (slots == 1   ? std::string(", one request at a time")
                                          : slots > 1 ? format(", %d requests at once", slots)
                                                      : std::string())
                                       + "\n");
        }
    } else if (!m_abort) {
        // Another engine on the port: no /props, but an OpenAI API.
        const Http::Response models = Http::get(m_url + "/v1/models", options);
        if (models.ok()) {
            std::string id;
            const Json m = Json::parse(models.body, nullptr, false);
            if (m.is_object())
                if (const auto data = m.find("data"); data != m.end() && data->is_array() && !data->empty()
                                                      && (*data)[0].is_object())
                    id = text((*data)[0], "id");
            {
                std::lock_guard lock(m_mutex);
                m_other = true;
            }
            say(Output::Kind::Log, "A server that is not Nibbler" + (id.empty() ? std::string() : " (" + id + ")")
                                       + " on " + m_url
                                       + ": its tokens are counted from what it streams\n");
        } else {
            say(Output::Kind::Error, "The server does not answer on " + m_url + ": "
                                         + (props.error.empty() ? format("status %d", props.status)
                                                                : props.error)
                                         + "\n");
        }
    }
    int most = 0;
    for (const int index : tests)
        most = std::max(most, benchmarkTests()[static_cast<size_t>(index)].requests);
    if (slots > 0 && most > slots)
        say(Output::Kind::Log, format("It works on %d at once: in the tests with more, the others "
                                      "wait for one.\n", slots));

    for (const int index : tests) {
        if (m_abort)
            break;
        const BenchmarkTest& t = benchmarkTests()[static_cast<size_t>(index)];
        {
            std::lock_guard lock(m_mutex);
            m_current = index;
            m_currentStart = now();
        }
        say(Output::Kind::Log, "\n" + t.name + (t.requests > 1 ? format(" (%d requests)", t.requests) : "")
                                   + "\n");
        for (int waited = 0; waited < kSettleMs && !m_abort; waited += 20)
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        BenchmarkResult r = runTest(t);
        {
            std::lock_guard lock(m_mutex);
            r.started = m_currentStart;
        }

        std::string line;
        if (r.status == BenchmarkResult::Status::Stopped) {
            line = "Stopped.";
        } else if (r.status == BenchmarkResult::Status::Error) {
            line = "Failed: " + r.error;
        } else if (t.group == BenchmarkGroup::Reading) {
            line = benchmarkFigure(r.readPerSecond, 0) + " tok/s reading "
                   + benchmarkFigure(static_cast<double>(r.promptTokens), 0) + " tokens";
        } else if (t.group == BenchmarkGroup::AtOnce) {
            line = benchmarkFigure(r.together, 0) + " tok/s together, "
                   + benchmarkFigure(r.writePerSecond, 1) + " each";
        } else {
            line = benchmarkFigure(r.writePerSecond, 1) + " tok/s";
        }
        if (r.status == BenchmarkResult::Status::Ok) {
            if (t.group != BenchmarkGroup::Reading && r.outputTokens >= 0)
                line += ", " + benchmarkFigure(static_cast<double>(r.outputTokens), 0) + " tokens";
            if (r.peak > 0)
                line += ", peak " + benchmarkFigure(r.peak, 0);
            if (r.accepted >= 0)
                line += ", " + benchmarkFigure(100.0 * r.accepted, 0) + "% of drafts taken";
            line += ", " + benchmarkFigure(r.seconds, 1) + " s";
        }
        say(r.status == BenchmarkResult::Status::Ok ? Output::Kind::Result : Output::Kind::Error,
            "\n" + line + "\n");
        std::lock_guard lock(m_mutex);
        m_results.emplace_back(index, r);
        m_current = -1;
    }
    std::lock_guard lock(m_mutex);
    m_current = -1;
    m_finished = true;
}

BenchmarkResult BenchmarkRun::runTest(const BenchmarkTest& t)
{
    const int count = std::max(1, t.requests);
    std::vector<std::unique_ptr<Stream>> streams;
    std::vector<std::string> bodies;
    for (int i = 0; i < count; ++i) {
        streams.push_back(std::make_unique<Stream>());
        bodies.push_back(requestBody(t));
    }
    streams.front()->shown = true;

    const double began = now();
    {
        std::lock_guard lock(m_mutex);
        m_streams.clear();
        for (const auto& stream : streams)
            m_streams.push_back(stream.get());
    }
    std::vector<std::thread> threads;
    for (int i = 0; i < count; ++i)
        threads.emplace_back([this, s = streams[static_cast<size_t>(i)].get(),
                              &body = bodies[static_cast<size_t>(i)]] { runStream(*s, body); });
    for (std::thread& thread : threads)
        thread.join();
    {
        std::lock_guard lock(m_mutex);
        m_streams.clear();
    }

    BenchmarkResult r;
    r.seconds = now() - began;
    for (const auto& s : streams) {
        if (s->stopped || m_abort) {
            r.status = BenchmarkResult::Status::Stopped;
        } else if (!s->error.empty() && r.status == BenchmarkResult::Status::Ok) {
            r.status = BenchmarkResult::Status::Error;
            r.error = s->error;
        }
    }
    std::vector<const Stream*> answered;
    for (const auto& s : streams)
        if (s->timed)
            answered.push_back(s.get());
    if (!answered.empty()) {
        r.promptTokens = answered.front()->promptTokens;
        r.readPerSecond = answered.front()->readPerSecond;
        int64_t tokens = 0;
        double speeds = 0.0;
        int64_t drafted = 0;
        int64_t accepted = 0;
        for (const Stream* s : answered) {
            tokens += s->predicted;
            speeds += s->writePerSecond;
            drafted += s->drafted;
            accepted += s->accepted;
        }
        r.outputTokens = tokens;
        r.writePerSecond = speeds / static_cast<double>(answered.size());
        if (drafted > 0)
            r.accepted = static_cast<double>(accepted) / static_cast<double>(drafted);
        if (t.group == BenchmarkGroup::AtOnce && r.seconds > 0)
            r.together = static_cast<double>(tokens) / r.seconds;
    }
    if (t.group == BenchmarkGroup::Reading) {
        for (const auto& s : streams)
            r.peak = std::max(r.peak, s->readPeak);
    } else {
        std::vector<std::vector<std::pair<double, double>>> points;
        for (const auto& s : streams)
            points.push_back(s->points);
        r.peak = fastestSecond(points);
    }
    return r;
}

void BenchmarkRun::runStream(Stream& s, const std::string& body)
{
    // A server that sends no timings (another engine on the port): its
    // tokens are counted from what it streams, a text chunk at a time while
    // it writes, and set right by its usage at the end. A chunk can carry a
    // whole round of drafted tokens (2-4 on TensorFold), so chunks are no
    // count: the live figures take the characters streamed over the
    // characters a token has, as the run's last request had them.
    // Called with the lock held.
    const auto countOwn = [this, &s](const Json& event) {
        if (const auto choices = event.find("choices");
            choices != event.end() && choices->is_array() && !choices->empty()) {
            const auto delta = (*choices)[0].find("delta");
            const size_t chars = delta != (*choices)[0].end() && delta->is_object()
                ? text(*delta, "content").size() + text(*delta, "reasoning_content").size()
                : 0;
            if (chars > 0) {
                const double at = now();
                if (s.firstAt < 0)
                    s.firstAt = at;
                s.lastAt = at;
                ++s.chunks;
                s.chars += static_cast<int64_t>(chars);
                const double estimate = static_cast<double>(s.chars) / m_charsPerToken;
                const auto tokens = static_cast<int64_t>(estimate);
                if (tokens > s.predicted) {
                    m_written += tokens - s.predicted;
                    s.predicted = tokens;
                }
                s.points.emplace_back(at, estimate);
                if (at > s.firstAt && s.chunks > 1)
                    s.writePerSecond = estimate * static_cast<double>(s.chunks - 1)
                                       / static_cast<double>(s.chunks) / (at - s.firstAt);
            }
        }
        // Figures a server may add to its last chunk: its prompt time
        // (TensorFold's "tensorfold" object), and its drafts.
        if (const auto own = event.find("tensorfold"); own != event.end() && own->is_object())
            s.serverPrefill = number(*own, "prefill_seconds");
        if (const auto spec = event.find("speculative"); spec != event.end() && spec->is_object()) {
            s.drafted = static_cast<int64_t>(number(*spec, "drafted", 0.0));
            s.accepted = static_cast<int64_t>(number(*spec, "accepted", 0.0));
        }
        const auto usage = event.find("usage");
        if (usage == event.end() || !usage->is_object())
            return;
        const auto tokens = static_cast<int64_t>(number(*usage, "completion_tokens", 0.0));
        int64_t cached = 0;
        if (const auto d = usage->find("prompt_tokens_details"); d != usage->end() && d->is_object())
            cached = static_cast<int64_t>(number(*d, "cached_tokens", 0.0));
        const int64_t prompt = static_cast<int64_t>(number(*usage, "prompt_tokens", 0.0)) - cached;
        if (tokens > 0) {
            // The points were estimates: scale them to the tokens, and learn
            // the characters a token has for the next request's estimate.
            if (s.chars > 0) {
                const double estimate = static_cast<double>(s.chars) / m_charsPerToken;
                const double scale = static_cast<double>(tokens) / estimate;
                for (auto& point : s.points)
                    point.second *= scale;
                m_charsPerToken = static_cast<double>(s.chars) / static_cast<double>(tokens);
            }
            m_written += tokens - s.predicted;
            s.predicted = tokens;
            // From the first text to the last, without what the first chunk
            // brought (on average a chunk's share).
            const double span = s.lastAt - s.firstAt;
            if (span > 0 && s.chunks > 1)
                s.writePerSecond = static_cast<double>(tokens) * static_cast<double>(s.chunks - 1)
                                   / static_cast<double>(s.chunks) / span;
        }
        if (prompt > 0) {
            const double seconds = s.serverPrefill > 0 ? s.serverPrefill
                                 : s.firstAt >= 0      ? s.firstAt - s.sentAt
                                                       : -1.0;
            s.promptTokens = prompt;
            if (seconds > 0)
                s.readPerSecond = static_cast<double>(prompt) / seconds;
            m_read += prompt;
            // Nothing came while it read (TensorFold streams only keepalives
            // then, and its /health and /metrics move only afterwards): one
            // step over the whole read, at its speed, for the reading chart
            // and the peak, placed where the read was on the run's clock.
            if (s.readPerSecond > 0 && !s.stepped) {
                const bool charted = s.shown && m_current >= 0
                                  && benchmarkTests()[static_cast<size_t>(m_current)].group
                                         == BenchmarkGroup::Reading;
                const double end = s.firstAt >= 0 ? s.firstAt : now();
                if (charted) {
                    m_readSteps.emplace_back(std::max(s.sentAt, end - seconds), s.readPerSecond);
                    m_readSteps.emplace_back(end, s.readPerSecond);
                }
                s.stepRate = s.readPerSecond;
                s.readPeak = std::max(s.readPeak, s.readPerSecond);
                s.stepped = true;
                s.readOver = true;
            }
        }
        s.timed = true;
    };

    const auto handle = [this, &s, &countOwn](const std::string& line) {
        if (line.rfind("data: ", 0) != 0)
            return;
        const std::string data = line.substr(6);
        if (data == "[DONE]")
            return;
        const Json event = Json::parse(data, nullptr, false);
        if (!event.is_object())
            return;
        if (const auto error = event.find("error"); error != event.end()) {
            s.error = error->is_object() ? text(*error, "message") : std::string("the server failed");
            return;
        }
        // Its figures change under the lock: take() reads them for the live
        // figures.
        std::unique_lock lock(m_mutex);
        if (const auto t = event.find("timings"); t != event.end() && t->is_object()) {
            s.timed = true;
            const auto predicted = static_cast<int64_t>(number(*t, "predicted_n", 0.0));
            if (predicted > s.predicted) {
                m_written += predicted - s.predicted;
                s.predicted = predicted;
                s.points.emplace_back(now(), static_cast<double>(predicted));
            }
            s.writePerSecond = number(*t, "predicted_per_second");
            s.promptTokens = static_cast<int64_t>(number(*t, "prompt_n"));
            s.readPerSecond = number(*t, "prompt_per_second");
            s.drafted = static_cast<int64_t>(number(*t, "draft_n", 0.0));
            s.accepted = static_cast<int64_t>(number(*t, "draft_n_accepted", 0.0));
            // The whole prompt is read once the first token comes: what the
            // progress reports did not count yet.
            const auto cached = static_cast<int64_t>(number(*t, "cache_n", 0.0));
            if (s.promptTokens >= 0) {
                const int64_t read = cached + s.promptTokens;
                const int64_t from = s.processed < 0 ? cached : s.processed;
                if (read > from)
                    m_read += read - from;
                s.processed = std::max(s.processed, read);
                // A read whose progress reports never reached its end: the
                // rest of it, up to the server's own prompt time, is the last
                // step. Basalt reports on a heartbeat about a second apart,
                // and its closing report keeps the last beat's time. Only the
                // timings of a written token end the read: llama-server sends
                // timings with every progress report too, the prompt so far.
                const double promptMs = number(*t, "prompt_ms", 0.0);
                const double rest = static_cast<double>(read) - s.stepTokens;
                const bool answered = predicted > 0;
                if (answered && s.stepped && !s.readOver && promptMs > s.stepMs && rest > 0) {
                    if (rest >= 1000.0 || s.stepRate < 0) {
                        s.stepRate = rest * 1000.0 / (promptMs - s.stepMs);
                        s.readPeak = std::max(s.readPeak, s.stepRate);
                    }
                    const bool charted = s.shown && m_current >= 0
                                      && benchmarkTests()[static_cast<size_t>(m_current)].group
                                             == BenchmarkGroup::Reading;
                    if (charted)
                        m_readSteps.emplace_back(now(), s.stepRate);
                    s.stepTokens = static_cast<double>(read);
                    s.stepMs = promptMs;
                }
                if (answered && s.stepped)
                    s.readOver = true;
            }
        }
        if (!s.timed)
            countOwn(event);
        if (const auto p = event.find("prompt_progress"); p != event.end() && p->is_object()) {
            const auto processed = static_cast<int64_t>(number(*p, "processed", 0.0));
            const double ms = number(*p, "time_ms", 0.0);
            if (s.processed < 0) {
                s.processed = static_cast<int64_t>(number(*p, "cache", 0.0));
                s.stepTokens = static_cast<double>(s.processed);
                s.stepMs = 0.0;
            }
            if (s.progressStart < 0)
                s.progressStart = static_cast<int64_t>(number(*p, "cache", 0.0));
            s.progressTotal = static_cast<int64_t>(number(*p, "total", -1.0));
            s.progressMs = std::max(s.progressMs, ms);
            if (processed > s.processed) {
                m_read += processed - s.processed;
                s.processed = processed;
            }
            // Reading speed step by step; a report after a few tokens only
            // joins the next step. The last report, at the prompt's end,
            // closes the read: a step of its own, or the last one's speed
            // carried to the end where too few tokens were left.
            const double tokens = static_cast<double>(processed) - s.stepTokens;
            const bool last = s.progressTotal > 0 && processed >= s.progressTotal - 1;
            if (!s.readOver && ms > s.stepMs && (tokens >= 1000.0 || last)) {
                // The reading test's first request: each step on the run's
                // clock, for its chart, the first from where the read began.
                const bool charted = s.shown && m_current >= 0
                                  && benchmarkTests()[static_cast<size_t>(m_current)].group
                                         == BenchmarkGroup::Reading;
                const double at = now();
                if (tokens >= 1000.0 || (s.stepRate < 0 && tokens > 0)) {
                    s.stepRate = tokens * 1000.0 / (ms - s.stepMs);
                    s.readPeak = std::max(s.readPeak, s.stepRate);
                    if (charted && !s.stepped)
                        m_readSteps.emplace_back(at - (ms - s.stepMs) / 1000.0, s.stepRate);
                    s.stepped = true;
                    s.stepTokens = static_cast<double>(processed);
                    s.stepMs = ms;
                }
                if (charted && s.stepRate > 0)
                    m_readSteps.emplace_back(at, s.stepRate);
                s.readOver = last;
            }
        }
        lock.unlock();
        if (!s.shown)
            return;
        const auto choices = event.find("choices");
        if (choices == event.end() || !choices->is_array() || choices->empty())
            return;
        const auto delta = (*choices)[0].find("delta");
        if (delta == (*choices)[0].end() || !delta->is_object())
            return;
        const std::string thinking = text(*delta, "reasoning_content");
        const std::string answer = text(*delta, "content");
        if (!thinking.empty()) {
            say(Output::Kind::Thinking, thinking);
            s.lastKind = 0;
        }
        if (!answer.empty()) {
            // The answer under the thinking, on a line of its own.
            if (s.lastKind == 0)
                say(Output::Kind::Answer, "\n\n");
            say(Output::Kind::Answer, answer);
            s.lastKind = 1;
        }
    };

    Http::StreamOptions options;
    options.timeoutMs = kTimeoutMs;
    options.abort = &m_abort;
    if (!m_apiKey.empty())
        options.headers.push_back({ "Authorization", "Bearer " + m_apiKey });
    s.sentAt = now();
    options.onData = [&s, &handle](const char* data, size_t size) {
        s.pending.append(data, size);
        size_t start = 0;
        while (true) {
            const size_t end = s.pending.find('\n', start);
            if (end == std::string::npos)
                break;
            std::string line = s.pending.substr(start, end - start);
            start = end + 1;
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            handle(line);
        }
        s.pending.erase(0, start);
    };
    const Http::Response response = Http::postStream(m_url + "/v1/chat/completions", body, options);
    if (response.cancelled || m_abort) {
        s.stopped = true;
    } else if (!response.error.empty() && s.error.empty()) {
        s.error = response.error;
    } else if (!response.ok() && s.error.empty()) {
        const Json answer = Json::parse(response.body, nullptr, false);
        std::string message;
        if (answer.is_object())
            if (const auto e = answer.find("error"); e != answer.end() && e->is_object())
                message = text(*e, "message");
        s.error = message.empty() ? format("the server answered %d", response.status) : message;
    }
}

} // namespace nibbler
