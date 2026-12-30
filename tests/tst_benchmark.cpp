#define NIBBLER_TEST_SUITE "TestBenchmark"
// The benchmark's tests at once, as many as the server is set to take, the
// same request or different ones, and each request at a seed of its own,
// a card that leaves some of its rows
// out, another engine on the port, measured from its stream without
// Nibbler's timings, the file with line numbers, the time to the first
// token, the agent's session, and the tests that do not fit the context
// the server reports (skipped by a run, not offered for the application's
// own server).

#include "NibblerTest.h"

#include "PageFixture.h"

#include "app/BenchmarkPage.h"
#include "app/CardBuilder.h"
#include "server/Benchmark.h"
#include "ui/Painter.h"
#include "widgets/CheckBox.h"
#include "widgets/ComboBox.h"
#include "widgets/Label.h"
#include "widgets/PushButton.h"
#include "widgets/XyChart.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace nibbler;
using nibbler::test::LoopbackHttpServer;
using nibbler::test::ServerFixture;
using nibbler::test::waitFor;

namespace {

// Where a loopback server answers.
ServerEndpoint at(int port)
{
    return { "127.0.0.1", port, "" };
}

// The requests of the tests at once the page offers a server set to
// `slots`, in their order: those of the same request n times, or those of
// different requests.
std::vector<int> offered(int slots, bool different = false)
{
    std::vector<int> out;
    for (const BenchmarkTest& t : benchmarkTests())
        if (t.group == BenchmarkGroup::AtOnce && t.prompts.empty() != different && benchmarkShown(t, slots))
            out.push_back(t.requests);
    return out;
}

// The index of the test named `name`, -1 for none.
int testNamed(const std::string& name)
{
    for (size_t i = 0; i < benchmarkTests().size(); ++i)
        if (benchmarkTests()[i].name == name)
            return static_cast<int>(i);
    return -1;
}

// Runs `tests` against the server on `port` until the run ends (at most
// `seconds`): what it gave.
std::vector<std::pair<int, BenchmarkResult>> runAll(int port, const std::vector<int>& tests, int seconds,
                                                    std::string* log = nullptr)
{
    BenchmarkRun run(at(port), "", tests);
    std::vector<std::pair<int, BenchmarkResult>> results;
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(seconds);
    while (std::chrono::steady_clock::now() < until) {
        BenchmarkRun::Update u = run.take();
        if (log)
            for (const BenchmarkRun::Output& o : u.output)
                *log += o.text;
        for (auto& r : u.results)
            results.push_back(r);
        if (u.finished)
            break;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return results;
}

// The chat requests a server was sent, their bodies as JSON, in the order
// they came.
std::vector<nlohmann::json> chatBodies(const LoopbackHttpServer& server)
{
    std::vector<nlohmann::json> out;
    for (const LoopbackHttpServer::Request& r : server.requests())
        if (r.path == "/v1/chat/completions")
            out.push_back(nlohmann::json::parse(r.body, nullptr, false));
    return out;
}

// Every check box under `w`, in the page's order.
void checkBoxes(Widget* w, std::vector<CheckBox*>& out)
{
    if (auto* box = dynamic_cast<CheckBox*>(w))
        out.push_back(box);
    for (Widget* child : w->children())
        checkBoxes(child, out);
}

} // namespace

NIBBLER_INIT_TEST_CASE()
{
    nibbler::test::startApplication();
}

NIBBLER_CLEANUP_TEST_CASE()
{
    nibbler::test::endApplication();
}

NIBBLER_TEST_CASE(theTestsAtOnceGoUpTo32)
{
    // Every count, so any setting has its own: the same request n times,
    // and right after it n different requests.
    std::vector<const BenchmarkTest*> all;
    for (const BenchmarkTest& t : benchmarkTests())
        if (t.group == BenchmarkGroup::AtOnce)
            all.push_back(&t);
    NIBBLER_COMPARE(all.size(), static_cast<size_t>(64));
    if (all.size() != 64)
        return;
    for (int n = 1; n <= 32; ++n) {
        const BenchmarkTest& same = *all[static_cast<size_t>(2 * n - 2)];
        const BenchmarkTest& different = *all[static_cast<size_t>(2 * n - 1)];
        NIBBLER_DATA_ROW(different.name);
        NIBBLER_COMPARE(same.requests, n);
        NIBBLER_COMPARE(same.name, n == 1 ? std::string("1 at once") : std::to_string(n) + " at once");
        NIBBLER_VERIFY(same.prompts.empty());
        NIBBLER_COMPARE(different.requests, n);
        NIBBLER_COMPARE(different.name, std::to_string(n) + " at once, different requests");
        NIBBLER_COMPARE(different.prompts.size(), static_cast<size_t>(n));
        NIBBLER_VERIFY(different.prompt.empty());
        // As the same request is sent: as long, without thinking.
        NIBBLER_COMPARE(different.maxTokens, same.maxTokens);
        NIBBLER_COMPARE(different.maxTokens, 1536);
        NIBBLER_VERIFY(!different.think && !same.think);
        NIBBLER_VERIFY(!different.description.empty() && different.description != same.description);
    }
}

// The different requests: 32 coding tasks, one a line of the sample, each
// its own, a class and a few tests about as long as the C# new code
// request; the test of n sends the first n, in their order.
NIBBLER_TEST_CASE(theDifferentRequestsAre32CodingTasks)
{
    std::string text = BenchmarkSamples::atOnceTasks();
    text.erase(std::remove(text.begin(), text.end(), '\r'), text.end());
    std::vector<std::string> lines;
    for (size_t start = 0; start <= text.size();) {
        size_t end = text.find('\n', start);
        if (end == std::string::npos)
            end = text.size();
        lines.push_back(text.substr(start, end - start));
        start = end + 1;
    }
    NIBBLER_COMPARE(lines.size(), static_cast<size_t>(32));
    NIBBLER_COMPARE(std::set<std::string>(lines.begin(), lines.end()).size(), lines.size());
    for (const std::string& line : lines) {
        NIBBLER_DATA_ROW(line.substr(0, 40));
        NIBBLER_VERIFY(line.rfind("Write a", 0) == 0);
        NIBBLER_VERIFY(line.find("tests") != std::string::npos);
        NIBBLER_VERIFY(line.size() >= 120 && line.size() <= 260);
    }
    // Ten languages, none more than four times.
    for (const char* language : { "Go ", "Rust ", "TypeScript ", "Python ", "Java ", "Kotlin ", "C++20 ", "C# ",
                                  "JavaScript ", "Swift " }) {
        NIBBLER_DATA_ROW(language);
        const auto uses = std::count_if(lines.begin(), lines.end(), [language](const std::string& line) {
            return line.find(language) != std::string::npos && line.find(language) < 30;
        });
        NIBBLER_VERIFY(uses >= 2 && uses <= 4);
    }
    for (const BenchmarkTest& t : benchmarkTests())
        if (t.group == BenchmarkGroup::AtOnce && !t.prompts.empty())
            NIBBLER_VERIFY(t.prompts == std::vector<std::string>(lines.begin(), lines.begin() + t.requests));
}

NIBBLER_TEST_CASE(theyGoAsFarAsTheServerTakes)
{
    // 8 at the least, the server's default; then as far as it is set.
    NIBBLER_COMPARE(offered(1), (std::vector<int> { 1, 2, 4, 8 }));
    NIBBLER_COMPARE(offered(8), (std::vector<int> { 1, 2, 4, 8 }));
    // A count between the steps has its own test, in its place.
    NIBBLER_COMPARE(offered(6), (std::vector<int> { 1, 2, 4, 6, 8 }));
    NIBBLER_COMPARE(offered(12), (std::vector<int> { 1, 2, 4, 8, 12 }));
    NIBBLER_COMPARE(offered(24), (std::vector<int> { 1, 2, 4, 8, 16, 24 }));
    NIBBLER_COMPARE(offered(16), (std::vector<int> { 1, 2, 4, 8, 16 }));
    NIBBLER_COMPARE(offered(32), (std::vector<int> { 1, 2, 4, 8, 16, 32 }));
    // The different requests at the same counts.
    for (const int slots : { 1, 6, 8, 12, 16, 24, 32 }) {
        NIBBLER_DATA_ROW(std::to_string(slots));
        NIBBLER_COMPARE(offered(slots, true), offered(slots));
    }
}

NIBBLER_TEST_CASE(theOtherTestsAreAlwaysOffered)
{
    for (const BenchmarkTest& t : benchmarkTests())
        if (t.group != BenchmarkGroup::AtOnce)
            NIBBLER_VERIFY(benchmarkShown(t, 1));
}

NIBBLER_TEST_CASE(aCardLeavesARowOutAndRoundsTheOneBefore)
{
    Widget page;
    CardBuilder card(&page);
    ExpanderHeader* head = card.expander(Margins { 16, 10, 8, 10 });
    CardPart* a = card.add(true, Margins {}, 48);
    CardPart* b = card.add(true, Margins {}, 48);
    card.finish();
    NIBBLER_COMPARE(b->corners(), static_cast<int>(RoundBottom));

    head->setPartShown(b, false);
    NIBBLER_VERIFY(b->isHidden());
    NIBBLER_COMPARE(a->corners(), static_cast<int>(RoundBottom));
    NIBBLER_COMPARE(head->corners(), static_cast<int>(RoundTop));

    // Closed and opened again, the row left out stays out.
    head->setOpen(false);
    NIBBLER_VERIFY(a->isHidden());
    NIBBLER_COMPARE(head->corners(), static_cast<int>(RoundAll));
    head->setOpen(true);
    NIBBLER_VERIFY(!a->isHidden());
    NIBBLER_VERIFY(b->isHidden());

    head->setPartShown(b, true);
    NIBBLER_VERIFY(!b->isHidden());
    NIBBLER_COMPARE(a->corners(), 0);
    NIBBLER_COMPARE(b->corners(), static_cast<int>(RoundBottom));

    // Every row out: the header is the whole card.
    head->setPartShown(a, false);
    head->setPartShown(b, false);
    NIBBLER_COMPARE(head->corners(), static_cast<int>(RoundAll));
}

// Another engine on the port, as TensorFold answers: no /props and no
// timings, an OpenAI API whose chunks carry several tokens each (a round of
// drafts), its prompt time and drafts in the last chunk, and the usage after
// it. The benchmark finds it and takes the tokens from the usage.
NIBBLER_TEST_CASE(aServerWithoutTimingsIsMeasuredFromItsStream)
{
    std::string stream;
    const auto chunk = [&stream](const std::string& json) { stream += "data: " + json + "\n\n"; };
    chunk(R"({"choices":[{"index":0,"delta":{"role":"assistant"}}]})");
    for (int i = 0; i < 10; ++i)
        chunk(R"({"choices":[{"index":0,"delta":{"content":"one two three four"}}]})");
    chunk(R"({"choices":[{"index":0,"delta":{},"finish_reason":"stop"}],)"
          R"("tensorfold":{"prefill_seconds":0.05},"speculative":{"drafted":40,"accepted":30}})");
    chunk(R"({"choices":[],"usage":{"prompt_tokens":120,"completion_tokens":40,)"
          R"("prompt_tokens_details":{"cached_tokens":20}}})");
    stream += "data: [DONE]\n\n";

    LoopbackHttpServer server([&stream](const LoopbackHttpServer::Request& request) {
        LoopbackHttpServer::Reply reply;
        if (request.path == "/v1/models") {
            reply.contentType = "application/json";
            reply.body = R"({"object":"list","data":[{"id":"other-engine","object":"model"}]})";
        } else if (request.path == "/v1/chat/completions") {
            reply.contentType = "text/event-stream";
            reply.body = stream;
            // The chunks a few milliseconds apart, as a server writes them.
            reply.chunkSize = 80;
            reply.delayMs = 5;
        } else {
            reply.status = 404;
        }
        return reply;
    });
    NIBBLER_VERIFY(benchmarkServerAnswers(at(server.port())));

    // The first test of a group with one request: a writing one, then a
    // reading one.
    const auto first = [](BenchmarkGroup group) {
        for (size_t i = 0; i < benchmarkTests().size(); ++i)
            if (benchmarkTests()[i].group == group && benchmarkTests()[i].requests == 1)
                return static_cast<int>(i);
        return -1;
    };
    const int writing = first(BenchmarkGroup::Writing);
    const int reading = first(BenchmarkGroup::Reading);
    NIBBLER_VERIFY(writing >= 0);
    NIBBLER_VERIFY(reading >= 0);

    BenchmarkRun run(at(server.port()), "", { writing, reading });
    std::string log;
    std::vector<std::pair<int, BenchmarkResult>> results;
    std::vector<std::pair<double, double>> readSteps;
    // Every live look at a test of it: a server that tells nothing while it
    // reads, for the page to say so.
    bool silent = true;
    bool looked = false;
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(20);
    while (std::chrono::steady_clock::now() < until) {
        BenchmarkRun::Update u = run.take();
        for (const BenchmarkRun::Output& o : u.output)
            log += o.text;
        for (auto& r : u.results)
            results.push_back(r);
        readSteps.insert(readSteps.end(), u.readSteps.begin(), u.readSteps.end());
        if (u.current >= 0) {
            looked = true;
            silent = silent && u.live.silentRead;
        }
        if (u.finished)
            break;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    NIBBLER_COMPARE(results.size(), static_cast<size_t>(2));
    NIBBLER_VERIFY(log.find("not Nibbler (other-engine)") != std::string::npos);
    for (const auto& [index, r] : results) {
        NIBBLER_COMPARE(static_cast<int>(r.status), static_cast<int>(BenchmarkResult::Status::Ok));
        // The usage's tokens, not the ten chunks; the prompt without its
        // cached part, over the server's own prompt time.
        NIBBLER_COMPARE(r.outputTokens, static_cast<int64_t>(40));
        NIBBLER_VERIFY(r.writePerSecond > 0);
        NIBBLER_COMPARE(r.promptTokens, static_cast<int64_t>(100));
        NIBBLER_VERIFY(std::abs(r.readPerSecond - 2000.0) < 1.0);
        NIBBLER_VERIFY(std::abs(r.accepted - 0.75) < 1e-9);
        // The reading test: one step over the whole read for its chart, and
        // its speed as the peak, as no progress came while it read.
        if (index == reading)
            NIBBLER_VERIFY(std::abs(r.peak - 2000.0) < 1.0);
    }
    NIBBLER_VERIFY(looked && silent);
    NIBBLER_COMPARE(readSteps.size(), static_cast<size_t>(2));
    NIBBLER_VERIFY(readSteps[0].first < readSteps[1].first);
    NIBBLER_VERIFY(std::abs(readSteps[1].second - 2000.0) < 1.0);
}

// A reading test against a server that streams `stream` and answers /props
// with `build`, as another engine on the port: what the run logged, its
// result and the chart's reading steps.
struct ReadingRun {
    std::string log;
    std::vector<std::pair<int, BenchmarkResult>> results;
    std::vector<std::pair<double, double>> readSteps;
};

static ReadingRun runReading(const std::string& stream, const std::string& build)
{
    const std::string props = R"({"build_info":")" + build + R"(","total_slots":1})";
    LoopbackHttpServer server([&stream, &props](const LoopbackHttpServer::Request& request) {
        LoopbackHttpServer::Reply reply;
        if (request.path == "/props") {
            reply.contentType = "application/json";
            reply.body = props;
        } else if (request.path == "/v1/chat/completions") {
            reply.contentType = "text/event-stream";
            reply.body = stream;
            reply.chunkSize = 120;
            reply.delayMs = 5;
        } else {
            reply.status = 404;
        }
        return reply;
    });
    int reading = -1;
    for (size_t i = 0; i < benchmarkTests().size() && reading < 0; ++i)
        if (benchmarkTests()[i].group == BenchmarkGroup::Reading)
            reading = static_cast<int>(i);
    ReadingRun out;
    if (reading < 0)
        return out;
    BenchmarkRun run(at(server.port()), "", { reading });
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(20);
    while (std::chrono::steady_clock::now() < until) {
        BenchmarkRun::Update u = run.take();
        for (const BenchmarkRun::Output& o : u.output)
            out.log += o.text;
        for (auto& r : u.results)
            out.results.push_back(r);
        out.readSteps.insert(out.readSteps.end(), u.readSteps.begin(), u.readSteps.end());
        if (u.finished)
            break;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return out;
}

// A prompt_progress chunk; with `timings` it also carries the prompt read so
// far, as llama-server sends it.
static std::string progressChunk(int processed, int ms, bool timings)
{
    std::string c = R"(data: {"choices":[{"index":0,"delta":{"role":"assistant","content":null}}],)";
    if (timings)
        c += R"("timings":{"cache_n":0,"prompt_n":)" + std::to_string(processed) + R"(,"prompt_ms":)"
             + std::to_string(ms) + R"(,"predicted_n":0},)";
    c += R"("prompt_progress":{"total":100000,"cache":0,"processed":)" + std::to_string(processed)
         + R"(,"time_ms":)" + std::to_string(ms) + "}}\n\n";
    return c;
}

static const char* const kAnswer =
    "data: {\"choices\":[{\"index\":0,\"delta\":{\"content\":\"ok\"}}],"
    "\"timings\":{\"cache_n\":0,\"prompt_n\":100000,\"prompt_ms\":3000,\"prompt_per_second\":33333.3,"
    "\"predicted_n\":1,\"predicted_per_second\":50}}\n\n"
    "data: {\"choices\":[{\"index\":0,\"delta\":{},\"finish_reason\":\"length\"}]}\n\n"
    "data: [DONE]\n\n";

// Basalt on the port, as it reads a long prompt: /props without Nibbler's
// block, its progress on a heartbeat, and a closing report that says the
// whole prompt is read but keeps the last beat's time. The read's last step
// comes from the timings' prompt time, so the chart's line reaches its end.
NIBBLER_TEST_CASE(aReadsLastStepComesFromItsPromptTime)
{
    const std::string stream = progressChunk(40000, 1000, false) + progressChunk(80000, 2000, false)
                             + progressChunk(100000, 2000, false) + kAnswer;
    const ReadingRun run = runReading(stream, "basalt 0.8.0");
    NIBBLER_COMPARE(run.results.size(), static_cast<size_t>(1));
    // Named by its build, not taken for Nibbler.
    NIBBLER_VERIFY(run.log.find("A server that is not Nibbler basalt 0.8.0") != std::string::npos);
    NIBBLER_VERIFY(run.log.find("one request at a time") != std::string::npos);
    const BenchmarkResult r = run.results.front().second;
    NIBBLER_COMPARE(static_cast<int>(r.status), static_cast<int>(BenchmarkResult::Status::Ok));
    NIBBLER_COMPARE(r.promptTokens, static_cast<int64_t>(100000));
    // Two beats of 40,000 tokens a second, then the last 20,000 tokens in the
    // second up to the prompt time: the line's last step, at 20,000.
    NIBBLER_VERIFY(std::abs(r.peak - 40000.0) < 1.0);
    NIBBLER_COMPARE(run.readSteps.size(), static_cast<size_t>(4));
    NIBBLER_VERIFY(std::abs(run.readSteps.back().second - 20000.0) < 1.0);
}

// llama-server as it reads: timings with every progress report (the prompt
// so far, no token written), its last report at the prompt's end. Those
// timings do not end the read: every report is a step, up to the last.
NIBBLER_TEST_CASE(timingsWhileReadingDoNotEndTheRead)
{
    const std::string stream = progressChunk(20000, 1000, true) + progressChunk(40000, 2000, true)
                             + progressChunk(60000, 3000, true) + progressChunk(80000, 4000, true)
                             + progressChunk(100000, 6000, true) + kAnswer;
    const ReadingRun run = runReading(stream, "b13358-08c00f2be");
    NIBBLER_COMPARE(run.results.size(), static_cast<size_t>(1));
    NIBBLER_VERIFY(run.log.find("llama.cpp server b13358-08c00f2be") != std::string::npos);
    const BenchmarkResult r = run.results.front().second;
    NIBBLER_COMPARE(static_cast<int>(r.status), static_cast<int>(BenchmarkResult::Status::Ok));
    // Four steps of 20,000 tokens a second, the last 20,000 tokens in two
    // seconds: the first step's start, then one point a report, the last at
    // 10,000.
    NIBBLER_VERIFY(std::abs(r.peak - 20000.0) < 1.0);
    NIBBLER_COMPARE(run.readSteps.size(), static_cast<size_t>(6));
    NIBBLER_VERIFY(std::abs(run.readSteps.back().second - 10000.0) < 1.0);
}

NIBBLER_TEST_CASE(noServerOnThePortIsNoServer)
{
    // The port of a server that has stopped: nothing listens there now.
    int port = 0;
    {
        const LoopbackHttpServer::Handler answer = [](const LoopbackHttpServer::Request&) {
            LoopbackHttpServer::Reply reply;
            return reply;
        };
        LoopbackHttpServer gone(answer);
        port = gone.port();
    }
    NIBBLER_VERIFY(!benchmarkServerAnswers(at(port), 3000));
}

// A group's header has a check box with the group's name: clearing it
// clears every test of the group and checking it checks them all; it is
// checked while all its tests are, and the other groups keep theirs.
NIBBLER_TEST_CASE(theIntroSaysHowToMeasureAnotherServer)
{
    const ServerFixture fixture(false, false);
    ServerController& controller = *fixture.controller;
    BenchmarkPage page(&controller);

    const std::string hint = benchmarkOtherServerHint(controller.endpoint().port);
    NIBBLER_VERIFY(hint.find("on port " + std::to_string(controller.endpoint().port)) != std::string::npos);
    NIBBLER_VERIFY(hint.find("OpenAI-compatible") != std::string::npos);
    NIBBLER_VERIFY(hint.find("Stop the server") != std::string::npos);

    // On the page, under the intro.
    bool shown = false;
    std::vector<Widget*> todo{ &page };
    while (!todo.empty()) {
        Widget* w = todo.back();
        todo.pop_back();
        if (auto* label = dynamic_cast<Label*>(w); label && label->text() == hint)
            shown = true;
        for (Widget* child : w->children())
            todo.push_back(child);
    }
    NIBBLER_VERIFY(shown);
}

NIBBLER_TEST_CASE(aGroupsHeaderBoxPicksAllItsTests)
{
    const ServerFixture fixture(false, false);
    ServerController& controller = *fixture.controller;
    BenchmarkPage page(&controller);

    std::vector<CheckBox*> boxes;
    checkBoxes(&page, boxes);
    CheckBox* writing = nullptr;
    CheckBox* reading = nullptr;
    CheckBox* prose = nullptr;
    CheckBox* numbered = nullptr;
    CheckBox* firstToken = nullptr;
    CheckBox* agent = nullptr;
    std::vector<CheckBox*> writingRows, proseRows, readingRows, numberedRows, firstTokenRows, agentRows;
    std::vector<CheckBox*>* rows = nullptr;
    // The cards' titles, in the page's order.
    std::vector<std::string> titles;
    for (CheckBox* box : boxes) {
        if (box->text() == "Writing code") {
            writing = box;
            rows = &writingRows;
        } else if (box->text() == "Writing prose") {
            prose = box;
            rows = &proseRows;
        } else if (box->text() == "Files with line numbers") {
            numbered = box;
            rows = &numberedRows;
        } else if (box->text() == "Prefill: reading a long prompt") {
            reading = box;
            rows = &readingRows;
        } else if (box->text() == "Time to first token") {
            firstToken = box;
            rows = &firstTokenRows;
        } else if (box->text() == "Agent turns") {
            agent = box;
            rows = &agentRows;
        } else if (box->text() == "Several requests at once") {
            rows = nullptr;
        } else if (rows) {
            rows->push_back(box);
            continue;
        } else {
            continue;
        }
        titles.push_back(box->text());
    }
    NIBBLER_VERIFY(writing && reading && prose && numbered && firstToken && agent);
    NIBBLER_COMPARE(titles, (std::vector<std::string> { "Writing code", "Writing prose", "Files with line numbers",
                                                        "Prefill: reading a long prompt", "Time to first token",
                                                        "Agent turns", "Several requests at once" }));
    NIBBLER_VERIFY(writingRows.size() > 1 && !readingRows.empty());
    NIBBLER_COMPARE(proseRows.size(), static_cast<size_t>(6));
    NIBBLER_COMPARE(numberedRows.size(), static_cast<size_t>(10));
    NIBBLER_COMPARE(firstTokenRows.size(), static_cast<size_t>(4));
    NIBBLER_COMPARE(agentRows.size(), static_cast<size_t>(5));
    NIBBLER_VERIFY(writing->isChecked());
    NIBBLER_VERIFY(numbered->isChecked() && firstToken->isChecked() && agent->isChecked());

    writing->setChecked(false);
    for (CheckBox* row : writingRows)
        NIBBLER_VERIFY(!row->isChecked());
    NIBBLER_VERIFY(reading->isChecked());
    for (CheckBox* row : readingRows)
        NIBBLER_VERIFY(row->isChecked());
    for (CheckBox* row : proseRows)
        NIBBLER_VERIFY(row->isChecked());
    NIBBLER_VERIFY(prose->isChecked());

    // One test picked again: the group's box stays clear until all are.
    writingRows[0]->setChecked(true);
    NIBBLER_VERIFY(!writing->isChecked());
    NIBBLER_VERIFY(writingRows[0]->isChecked());
    for (CheckBox* row : writingRows)
        row->setChecked(true);
    NIBBLER_VERIFY(writing->isChecked());

    // A test cleared clears the group's box, which then checks them all.
    writingRows[1]->setChecked(false);
    NIBBLER_VERIFY(!writing->isChecked());
    writing->setChecked(true);
    for (CheckBox* row : writingRows)
        NIBBLER_VERIFY(row->isChecked());
}

// The card at once shows each count's different requests right under the
// same request n times: at the default 8 requests at once, 1, 2, 4 and 8.
NIBBLER_TEST_CASE(theCardAtOnceShowsTheDifferentRequestsBesideTheSame)
{
    const ServerFixture fixture(false, false);
    ServerController& controller = *fixture.controller;
    BenchmarkPage page(&controller);

    std::vector<CheckBox*> boxes;
    checkBoxes(&page, boxes);
    // A row is shown where it and every widget above it, up to the page, is.
    const auto shown = [&page](Widget* w) {
        for (; w && w != &page; w = w->parentWidget())
            if (w->isHidden())
                return false;
        return true;
    };
    std::vector<std::string> rows;
    bool atOnce = false;
    for (CheckBox* box : boxes) {
        if (box->text() == "Several requests at once")
            atOnce = true;
        else if (atOnce && shown(box))
            rows.push_back(box->text());
    }
    NIBBLER_COMPARE(rows, (std::vector<std::string> { "1 at once", "1 at once, different requests", "2 at once",
                                                      "2 at once, different requests", "4 at once",
                                                      "4 at once, different requests", "8 at once",
                                                      "8 at once, different requests" }));
}

// The reads are the settings page's context lengths, 4K to 1M, and those
// offered are the ones that fit the context set: a read of the step set is
// always among them, also for a context of as many thousands (128,000).
NIBBLER_TEST_CASE(theReadsShownAreThoseThatFitTheContext)
{
    const auto reads = [](int ctx) {
        std::vector<std::string> out;
        for (const BenchmarkTest& t : benchmarkTests())
            if (t.group == BenchmarkGroup::Reading && benchmarkShown(t, 8, ctx))
                out.push_back(t.name);
        return out;
    };
    using V = std::vector<std::string>;
    const V all = { "Read 4K tokens of code",   "Read 8K tokens of code",   "Read 16K tokens of code",
                    "Read 32K tokens of code",  "Read 64K tokens of code",  "Read 128K tokens of code",
                    "Read 192K tokens of code", "Read 256K tokens of code", "Read 512K tokens of code",
                    "Read 1M tokens of code" };
    NIBBLER_VERIFY(reads(0) == all);
    NIBBLER_COMPARE(kBenchmarkContexts.size(), all.size());
    for (size_t i = 0; i < all.size(); ++i) {
        const int step = kBenchmarkContexts[i];
        NIBBLER_VERIFY(reads(step) == V(all.begin(), all.begin() + static_cast<long>(i) + 1));
        // As many thousands: 128,000 for 128K, 1,000,000 for 1M.
        const int thousands = step / 1024 * 1000;
        NIBBLER_VERIFY(reads(thousands) == V(all.begin(), all.begin() + static_cast<long>(i) + 1));
        // Halfway to the step: the read of the step is not offered yet.
        const int before = i == 0 ? 2048 : (kBenchmarkContexts[i - 1] + step) / 2;
        NIBBLER_VERIFY(reads(before).size() == i);
    }
    NIBBLER_VERIFY(reads(3900).empty());
    // A prompt is about its tokens: the 128K read is about 124,000.
    for (const BenchmarkTest& t : benchmarkTests())
        if (t.name == "Read 128K tokens of code") {
            NIBBLER_VERIFY(benchmarkPromptTokens(t) > 120000 && benchmarkPromptTokens(t) < 128000 - 9);
            NIBBLER_COMPARE(t.description, std::string("About 124,000 tokens of source code read, then a "
                                                       "one-word answer: fits a context of 128K."));
        }
}

// The prose tests are the six of tools/prosebench.py: one request each, no
// thinking, the limits it has, the paragraph inside the two that work on it;
// and they are their own group, which the writing group's average leaves out.
NIBBLER_TEST_CASE(theProseTestsAreTheScriptsSix)
{
    struct Expected {
        const char* name;
        int maxTokens;
    };
    const Expected expected[] = { { "Short story", 1200 }, { "Essay", 1200 },       { "Explain", 1000 },
                                  { "Letter", 800 },       { "Rewrite prose", 1200 }, { "Translate", 1200 } };
    std::vector<const BenchmarkTest*> prose;
    for (const BenchmarkTest& t : benchmarkTests())
        if (t.group == BenchmarkGroup::Prose)
            prose.push_back(&t);
    NIBBLER_COMPARE(prose.size(), static_cast<size_t>(6));
    const std::string source = BenchmarkSamples::proseSource();
    NIBBLER_VERIFY(source.find("The harbour town woke slowly") == 0);
    NIBBLER_VERIFY(source.find('\r') == std::string::npos);
    for (size_t i = 0; i < prose.size(); ++i) {
        const BenchmarkTest& t = *prose[i];
        NIBBLER_COMPARE(t.name, std::string(expected[i].name));
        NIBBLER_COMPARE(t.maxTokens, expected[i].maxTokens);
        NIBBLER_COMPARE(t.requests, 1);
        NIBBLER_VERIFY(!t.think);
        NIBBLER_VERIFY(!t.description.empty());
        NIBBLER_VERIFY(t.expectedTokens > 0 && t.expectedTokens <= t.maxTokens);
        // Shown at any context and slot count: a prose request is short.
        NIBBLER_VERIFY(benchmarkShown(t, 1, 4096));
        const bool works = t.name == "Rewrite prose" || t.name == "Translate";
        NIBBLER_COMPARE(t.prompt.find(source) != std::string::npos, works);
    }
    // After the coding tests and before the reads, so the page lists them so.
    int lastWriting = -1, firstProse = -1, firstReading = -1;
    for (size_t i = 0; i < benchmarkTests().size(); ++i) {
        const BenchmarkGroup g = benchmarkTests()[i].group;
        if (g == BenchmarkGroup::Writing)
            lastWriting = static_cast<int>(i);
        else if (g == BenchmarkGroup::Prose && firstProse < 0)
            firstProse = static_cast<int>(i);
        else if (g == BenchmarkGroup::Reading && firstReading < 0)
            firstReading = static_cast<int>(i);
    }
    NIBBLER_VERIFY(lastWriting < firstProse && firstProse < firstReading);
}

// The prose tests against another engine (a stream with no timings): each
// is judged by its writing speed from the usage's tokens, as the writing
// tests are.
NIBBLER_TEST_CASE(theProseTestsRunAgainstAnotherServer)
{
    std::string stream;
    const auto chunk = [&stream](const std::string& json) { stream += "data: " + json + "\n\n"; };
    chunk(R"({"choices":[{"index":0,"delta":{"role":"assistant"}}]})");
    for (int i = 0; i < 5; ++i)
        chunk(R"({"choices":[{"index":0,"delta":{"content":"Once upon a time"}}]})");
    chunk(R"({"choices":[{"index":0,"delta":{},"finish_reason":"stop"}]})");
    chunk(R"({"choices":[],"usage":{"prompt_tokens":60,"completion_tokens":25}})");
    stream += "data: [DONE]\n\n";
    LoopbackHttpServer server([&stream](const LoopbackHttpServer::Request& request) {
        LoopbackHttpServer::Reply reply;
        if (request.path == "/v1/models") {
            reply.contentType = "application/json";
            reply.body = R"({"object":"list","data":[{"id":"other-engine","object":"model"}]})";
        } else if (request.path == "/v1/chat/completions") {
            reply.contentType = "text/event-stream";
            reply.body = stream;
            reply.chunkSize = 80;
            reply.delayMs = 5;
        } else {
            reply.status = 404;
        }
        return reply;
    });
    std::vector<int> prose;
    for (size_t i = 0; i < benchmarkTests().size(); ++i)
        if (benchmarkTests()[i].group == BenchmarkGroup::Prose)
            prose.push_back(static_cast<int>(i));
    NIBBLER_COMPARE(prose.size(), static_cast<size_t>(6));

    BenchmarkRun run(at(server.port()), "", prose);
    std::vector<std::pair<int, BenchmarkResult>> results;
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(40);
    while (std::chrono::steady_clock::now() < until) {
        BenchmarkRun::Update u = run.take();
        for (auto& r : u.results)
            results.push_back(r);
        if (u.finished)
            break;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    NIBBLER_COMPARE(results.size(), static_cast<size_t>(6));
    for (const auto& [index, r] : results) {
        NIBBLER_COMPARE(static_cast<int>(r.status), static_cast<int>(BenchmarkResult::Status::Ok));
        NIBBLER_COMPARE(r.outputTokens, static_cast<int64_t>(25));
        NIBBLER_VERIFY(r.writePerSecond > 0);
        NIBBLER_VERIFY(std::abs(benchmarkMetric(benchmarkTests()[static_cast<size_t>(index)], r)
                                - r.writePerSecond) < 1e-9);
    }
}

// A test sent several times at the same moment sends each request at a seed
// of its own, 42, 43, 44, ...: with one seed they would write the same text
// in step, and the second would come nearly free. The first stays at 42, so
// a test of one request sends what it always sent.
NIBBLER_TEST_CASE(eachRequestAtOnceHasASeedOfItsOwn)
{
    std::string stream;
    const auto chunk = [&stream](const std::string& json) { stream += "data: " + json + "\n\n"; };
    chunk(R"({"choices":[{"index":0,"delta":{"content":"public sealed class Cache"}}]})");
    chunk(R"({"choices":[{"index":0,"delta":{},"finish_reason":"stop"}]})");
    chunk(R"({"choices":[],"usage":{"prompt_tokens":60,"completion_tokens":5}})");
    stream += "data: [DONE]\n\n";
    LoopbackHttpServer server([&stream](const LoopbackHttpServer::Request& request) {
        LoopbackHttpServer::Reply reply;
        if (request.path == "/v1/models") {
            reply.contentType = "application/json";
            reply.body = R"({"object":"list","data":[{"id":"other-engine","object":"model"}]})";
        } else if (request.path == "/v1/chat/completions") {
            reply.contentType = "text/event-stream";
            reply.body = stream;
        } else {
            reply.status = 404;
        }
        return reply;
    });
    const int one = testNamed("1 at once");
    const int four = testNamed("4 at once");
    NIBBLER_VERIFY(one >= 0 && four >= 0);
    const auto results = runAll(server.port(), { one, four }, 20);
    NIBBLER_COMPARE(results.size(), static_cast<size_t>(2));

    const std::vector<nlohmann::json> bodies = chatBodies(server);
    NIBBLER_COMPARE(bodies.size(), static_cast<size_t>(5));
    if (bodies.size() != 5)
        return;
    for (const nlohmann::json& body : bodies) {
        NIBBLER_VERIFY(body.is_object());
        NIBBLER_VERIFY(body.value("cache_prompt", true) == false);
        // The same request each time: only the seed differs.
        NIBBLER_COMPARE(body["messages"].dump(), bodies.front()["messages"].dump());
    }
    NIBBLER_COMPARE(bodies[0]["seed"].get<int>(), 42);
    std::set<int> seeds;
    for (size_t i = 1; i < bodies.size(); ++i)
        seeds.insert(bodies[i]["seed"].get<int>());
    NIBBLER_COMPARE(seeds, (std::set<int> { 42, 43, 44, 45 }));
    // And the page says so.
    for (const BenchmarkTest& t : benchmarkTests())
        if (t.group == BenchmarkGroup::AtOnce && t.requests > 1)
            NIBBLER_VERIFY(t.description.find("its own seed") != std::string::npos);
}

// The different requests at once: request i sends the i-th task at seed
// 42 + i, as long and without thinking as the same request n times, and the
// test is judged as those are, by all their tokens over its time.
NIBBLER_TEST_CASE(theDifferentRequestsAtOnceEachSendATaskOfTheirOwn)
{
    std::string stream;
    const auto chunk = [&stream](const std::string& json) { stream += "data: " + json + "\n\n"; };
    chunk(R"({"choices":[{"index":0,"delta":{"content":"package cache"}}]})");
    chunk(R"({"choices":[{"index":0,"delta":{},"finish_reason":"stop"}]})");
    chunk(R"({"choices":[],"usage":{"prompt_tokens":60,"completion_tokens":5}})");
    stream += "data: [DONE]\n\n";
    LoopbackHttpServer server([&stream](const LoopbackHttpServer::Request& request) {
        LoopbackHttpServer::Reply reply;
        if (request.path == "/v1/models") {
            reply.contentType = "application/json";
            reply.body = R"({"object":"list","data":[{"id":"other-engine","object":"model"}]})";
        } else if (request.path == "/v1/chat/completions") {
            reply.contentType = "text/event-stream";
            reply.body = stream;
        } else {
            reply.status = 404;
        }
        return reply;
    });
    const int four = testNamed("4 at once, different requests");
    NIBBLER_VERIFY(four >= 0);
    if (four < 0)
        return;
    const BenchmarkTest& t = benchmarkTests()[static_cast<size_t>(four)];
    std::string log;
    const auto results = runAll(server.port(), { four }, 20, &log);
    NIBBLER_COMPARE(results.size(), static_cast<size_t>(1));
    if (results.size() == 1) {
        const BenchmarkResult& r = results.front().second;
        NIBBLER_COMPARE(static_cast<int>(r.status), static_cast<int>(BenchmarkResult::Status::Ok));
        NIBBLER_COMPARE(r.outputTokens, static_cast<int64_t>(20));
        NIBBLER_VERIFY(r.together > 0);
        NIBBLER_COMPARE(benchmarkMetric(t, r), r.together);
    }
    NIBBLER_VERIFY(log.find("4 at once, different requests (4 requests)") != std::string::npos);

    const std::vector<nlohmann::json> bodies = chatBodies(server);
    NIBBLER_COMPARE(bodies.size(), static_cast<size_t>(4));
    if (bodies.size() != 4)
        return;
    // Sent from a thread each: in any order, but each task at its seed.
    std::set<int> seeds;
    for (const nlohmann::json& body : bodies) {
        NIBBLER_VERIFY(body.is_object());
        const int seed = body["seed"].get<int>();
        seeds.insert(seed);
        NIBBLER_VERIFY(seed >= 42 && seed < 46);
        if (seed < 42 || seed >= 46)
            continue;
        NIBBLER_COMPARE(body["messages"].size(), static_cast<size_t>(1));
        NIBBLER_COMPARE(body["messages"][0]["content"].get<std::string>(), t.prompts[static_cast<size_t>(seed - 42)]);
        NIBBLER_COMPARE(body["max_tokens"].get<int>(), 1536);
        NIBBLER_VERIFY(body.value("cache_prompt", true) == false);
        NIBBLER_VERIFY(body["chat_template_kwargs"]["enable_thinking"] == false);
    }
    NIBBLER_COMPARE(seeds, (std::set<int> { 42, 43, 44, 45 }));
}

// The file with line numbers: the C++ sample as agents' read tools show it
// -- numbered as cat -n numbers it, behind an arrow, a colon or a bar, and
// as it is -- asked back whole with one name changed, and with two of its
// functions changed; the numbered ones ask for the code without the
// numbers. One request each, as the writing tests, between prose and the
// reads.
NIBBLER_TEST_CASE(theNumberedTestsShowTheFileAsReadToolsDo)
{
    std::vector<const BenchmarkTest*> numbered;
    for (const BenchmarkTest& t : benchmarkTests())
        if (t.group == BenchmarkGroup::Numbered)
            numbered.push_back(&t);
    const std::vector<std::string> names = { "Rewrite, cat -n numbers", "Rewrite, arrow numbers",
                                             "Rewrite, colon numbers",  "Rewrite, bar numbers",
                                             "Rewrite, no numbers",     "Edit, cat -n numbers",
                                             "Edit, arrow numbers",     "Edit, colon numbers",
                                             "Edit, bar numbers",       "Edit, no numbers" };
    NIBBLER_COMPARE(numbered.size(), names.size());
    if (numbered.size() != names.size())
        return;

    std::string file = BenchmarkSamples::cpp();
    file.erase(std::remove(file.begin(), file.end(), '\r'), file.end());
    // The names the tasks change are the sample's.
    for (const char* name : { "doc_lengths_", "avg_length", "std::vector<Hit> search(", "document_count() const" })
        NIBBLER_VERIFY(file.find(name) != std::string::npos);
    const int lines = static_cast<int>(std::count(file.begin(), file.end(), '\n')) + 1;
    const std::string last = file.substr(file.rfind('\n') + 1);
    struct Form {
        std::string first;
        std::string lastLine;
    };
    const std::string n = std::to_string(lines);
    const Form forms[] = {
        { "     1\t#pragma once\n", std::string(6 - n.size(), ' ') + n + "\t" + last + "\n" },
        { "     1\xe2\x86\x92#pragma once\n", std::string(6 - n.size(), ' ') + n + "\xe2\x86\x92" + last + "\n" },
        { "\n1: #pragma once\n", "\n" + n + ": " + last + "\n" },
        { "   1 | #pragma once\n", std::string(4 - n.size(), ' ') + n + " | " + last + "\n" },
        { "\n\n" + file + "\n\n", "\n\n" + file + "\n\n" },
    };
    for (size_t i = 0; i < numbered.size(); ++i) {
        const BenchmarkTest& t = *numbered[i];
        NIBBLER_DATA_ROW(t.name);
        NIBBLER_COMPARE(t.name, names[i]);
        NIBBLER_COMPARE(t.requests, 1);
        NIBBLER_VERIFY(!t.think);
        NIBBLER_COMPARE(t.maxTokens, 4096);
        NIBBLER_VERIFY(!t.description.empty());
        NIBBLER_VERIFY(benchmarkShown(t, 1, 4096));
        const Form& form = forms[i % 5];
        NIBBLER_VERIFY(t.prompt.find(form.first) != std::string::npos);
        NIBBLER_VERIFY(t.prompt.find(form.lastLine) != std::string::npos);
        const bool hasNumbers = i % 5 != 4;
        NIBBLER_COMPARE(t.prompt.find("without the line numbers") != std::string::npos, hasNumbers);
        NIBBLER_COMPARE(t.prompt.find("with line numbers:") != std::string::npos, hasNumbers);
        const bool rewrite = i < 5;
        NIBBLER_COMPARE(t.prompt.find("Rename `doc_lengths_` to `lengths_` everywhere") != std::string::npos, rewrite);
        NIBBLER_COMPARE(t.prompt.find("Change only the functions `search` and `document_count`") != std::string::npos,
                        !rewrite);
        // How far along it is: the file back, or about a third of it.
        NIBBLER_VERIFY(t.expectedTokens > 0 && t.expectedTokens <= t.maxTokens);
        if (!rewrite)
            NIBBLER_VERIFY(t.expectedTokens < numbered[i - 5]->expectedTokens);
    }
    // Every line numbered once: the cat -n form has as many tabs as lines.
    NIBBLER_COMPARE(static_cast<int>(std::count(numbered[0]->prompt.begin(), numbered[0]->prompt.end(), '\t')),
                    lines + static_cast<int>(std::count(file.begin(), file.end(), '\t')));
    // After prose, before the reads.
    const int lastProse = testNamed("Translate");
    const int firstNumbered = testNamed(names.front());
    const int lastNumbered = testNamed(names.back());
    const int firstRead = testNamed("Read 4K tokens of code");
    NIBBLER_VERIFY(lastProse < firstNumbered && lastNumbered < firstRead);
    // Judged by their writing speed.
    BenchmarkResult r;
    r.writePerSecond = 812.5;
    NIBBLER_COMPARE(benchmarkMetric(*numbered[0], r), 812.5);
}

// The time to first token: a short prompt and a long one read fresh, a
// conversation's next turn with the cache on for both turns (the first
// turn's answer sent back in it), and four prompts of different lengths at
// once, at seeds of their own, judged by the median of their first tokens.
// Every prompt starts with a new mark; the first token is the first text
// that comes, not the role chunk before it.
NIBBLER_TEST_CASE(theFirstTokenTestsTimeTheFirstToken)
{
    // The role at once, then 200 bytes of comment a piece at a time before
    // the first text: some tens of milliseconds.
    std::string stream = "data: {\"choices\":[{\"index\":0,\"delta\":{\"role\":\"assistant\",\"content\":null}}]}\n\n";
    stream += ": " + std::string(196, '.') + "\n\n";
    stream += R"(data: {"choices":[{"index":0,"delta":{"content":"TextIndex"}}],)"
              R"("timings":{"cache_n":16000,"prompt_n":50,"prompt_ms":10,"prompt_per_second":5000,)"
              R"("predicted_n":1,"predicted_per_second":100}})" "\n\n";
    stream += "data: {\"choices\":[{\"index\":0,\"delta\":{},\"finish_reason\":\"stop\"}]}\n\n";
    stream += "data: [DONE]\n\n";
    const size_t before = stream.find("data: {\"choices\":[{\"index\":0,\"delta\":{\"content\"");
    LoopbackHttpServer server([&stream](const LoopbackHttpServer::Request& request) {
        LoopbackHttpServer::Reply reply;
        if (request.path == "/props") {
            reply.contentType = "application/json";
            reply.body = R"({"build_info":"test","total_slots":4,"nibbler":{}})";
        } else if (request.path == "/v1/chat/completions") {
            reply.contentType = "text/event-stream";
            reply.body = stream;
            reply.chunkSize = 50;
            reply.delayMs = 15;
        } else {
            reply.status = 404;
        }
        return reply;
    });
    const std::vector<std::string> names = { "Short prompt, cold", "Next turn, cached", "Long prompt, cold",
                                             "Four prompts at once" };
    std::vector<int> tests;
    for (const std::string& name : names) {
        tests.push_back(testNamed(name));
        NIBBLER_VERIFY(tests.back() >= 0);
        NIBBLER_COMPARE(benchmarkTests()[static_cast<size_t>(tests.back())].group, BenchmarkGroup::FirstToken);
    }
    std::string log;
    const auto results = runAll(server.port(), tests, 30, &log);
    NIBBLER_COMPARE(results.size(), names.size());
    // The first text came after at least three pieces 15 ms apart.
    const double least = static_cast<double>(before / 50) * 15.0 * 0.8;
    for (const auto& [index, r] : results) {
        const BenchmarkTest& t = benchmarkTests()[static_cast<size_t>(index)];
        NIBBLER_DATA_ROW(t.name);
        NIBBLER_COMPARE(static_cast<int>(r.status), static_cast<int>(BenchmarkResult::Status::Ok));
        NIBBLER_VERIFY(r.firstTokenMs >= least);
        NIBBLER_VERIFY(r.firstTokenMs < r.seconds * 1000.0);
        NIBBLER_COMPARE(benchmarkMetric(t, r), r.firstTokenMs);
        for (const double ms : r.firstTokens)
            NIBBLER_VERIFY(ms >= least && ms < r.seconds * 1000.0);
        if (t.name == "Four prompts at once") {
            NIBBLER_COMPARE(r.firstTokens.size(), static_cast<size_t>(4));
            std::vector<double> sorted = r.firstTokens;
            std::sort(sorted.begin(), sorted.end());
            NIBBLER_VERIFY(std::abs(r.firstTokenMs - (sorted[1] + sorted[2]) / 2.0) < 1e-9);
            // Every prompt read: their tokens together.
            NIBBLER_COMPARE(r.promptTokens, static_cast<int64_t>(200));
        } else if (t.name == "Next turn, cached") {
            // The first turn's, then the next's, which is the figure.
            NIBBLER_COMPARE(r.firstTokens.size(), static_cast<size_t>(2));
            NIBBLER_COMPARE(r.firstTokenMs, r.firstTokens[1]);
            NIBBLER_COMPARE(r.cachedTokens, static_cast<int64_t>(16000));
            NIBBLER_COMPARE(r.promptTokens, static_cast<int64_t>(50));
        } else {
            NIBBLER_COMPARE(r.firstTokens.size(), static_cast<size_t>(1));
            NIBBLER_COMPARE(r.firstTokenMs, r.firstTokens[0]);
        }
    }
    NIBBLER_VERIFY(log.find("ms to the first token") != std::string::npos);
    NIBBLER_VERIFY(log.find("The next turn") != std::string::npos);

    // What was sent: the short prompt, the conversation's two turns, the
    // long prompt, then the four at once.
    const std::vector<nlohmann::json> bodies = chatBodies(server);
    NIBBLER_COMPARE(bodies.size(), static_cast<size_t>(8));
    if (bodies.size() != 8)
        return;
    const auto user = [](const nlohmann::json& body, size_t i) {
        return body["messages"][i]["content"].get<std::string>();
    };
    for (size_t i = 0; i < bodies.size(); ++i) {
        NIBBLER_DATA_ROW("request " + std::to_string(i));
        NIBBLER_VERIFY(bodies[i].is_object());
        NIBBLER_VERIFY(user(bodies[i], 0).rfind("Run ", 0) == 0);
        // The cache only for the conversation.
        NIBBLER_COMPARE(bodies[i]["cache_prompt"].get<bool>(), i == 1 || i == 2);
        NIBBLER_VERIFY(bodies[i]["stream"].get<bool>());
    }
    NIBBLER_VERIFY(user(bodies[0], 0).find("what does a mutex protect against?") != std::string::npos);
    NIBBLER_COMPARE(bodies[0]["seed"].get<int>(), 42);
    // The next turn: the first one as it was sent, its answer, the question.
    const nlohmann::json& next = bodies[2];
    NIBBLER_COMPARE(next["messages"].size(), static_cast<size_t>(3));
    NIBBLER_COMPARE(next["messages"][0].dump(), bodies[1]["messages"][0].dump());
    NIBBLER_COMPARE(next["messages"][1]["role"].get<std::string>(), std::string("assistant"));
    NIBBLER_COMPARE(next["messages"][1]["content"].get<std::string>(), std::string("TextIndex"));
    NIBBLER_COMPARE(next["messages"][2]["role"].get<std::string>(), std::string("user"));
    NIBBLER_VERIFY(user(next, 2).find("reserves stock") != std::string::npos);
    NIBBLER_VERIFY(user(bodies[1], 0).size() > 16000 * 3);
    NIBBLER_VERIFY(user(bodies[3], 0).size() > 31000 * 3);
    // The four at once: each of its own length, at seeds of their own.
    std::set<int> seeds;
    std::set<size_t> lengths;
    for (size_t i = 4; i < 8; ++i) {
        seeds.insert(bodies[i]["seed"].get<int>());
        lengths.insert(user(bodies[i], 0).size());
    }
    NIBBLER_COMPARE(seeds, (std::set<int> { 42, 43, 44, 45 }));
    NIBBLER_COMPARE(lengths.size(), static_cast<size_t>(4));
}

// A first token test is offered where its longest prompt fits the context,
// as a read is (97 % of a step): the short prompt always, the 16K ones from
// a context of 16K on, the long one from 32K; all where the context is not
// known.
NIBBLER_TEST_CASE(theFirstTokenTestsShownAreThoseThatFitTheContext)
{
    const auto shown = [](int ctx) {
        std::vector<std::string> out;
        for (const BenchmarkTest& t : benchmarkTests())
            if (t.group == BenchmarkGroup::FirstToken && benchmarkShown(t, 8, ctx))
                out.push_back(t.name);
        return out;
    };
    using V = std::vector<std::string>;
    const V all = { "Short prompt, cold", "Next turn, cached", "Long prompt, cold", "Four prompts at once" };
    NIBBLER_COMPARE(shown(0), all);
    NIBBLER_COMPARE(shown(4096), (V { "Short prompt, cold" }));
    NIBBLER_COMPARE(shown(8192), (V { "Short prompt, cold" }));
    NIBBLER_COMPARE(shown(16384), (V { "Short prompt, cold", "Next turn, cached", "Four prompts at once" }));
    NIBBLER_COMPARE(shown(32767 - 1700), (V { "Short prompt, cold", "Next turn, cached", "Four prompts at once" }));
    NIBBLER_COMPARE(shown(32768), all);
    NIBBLER_COMPARE(shown(196608), all);
    // Each has its line.
    for (const BenchmarkTest& t : benchmarkTests())
        if (t.group == BenchmarkGroup::FirstToken)
            NIBBLER_VERIFY(!t.description.empty());
}

// The agent's steps, in their order.
static std::vector<const BenchmarkTest*> agentSteps()
{
    std::vector<const BenchmarkTest*> out;
    for (const BenchmarkTest& t : benchmarkTests())
        if (t.group == BenchmarkGroup::Agent)
            out.push_back(&t);
    return out;
}

// What the agent session sends: each step the one before with a tool call
// and its answer added -- the file read, the edit, the build, the fix and
// the build again -- the same tools and system prompt every time, the
// cache on, seed 42; the scripted calls fit the file they work on.
NIBBLER_TEST_CASE(theAgentSessionGrowsStepByStep)
{
    const std::vector<const BenchmarkTest*> steps = agentSteps();
    NIBBLER_COMPARE(steps.size(), static_cast<size_t>(5));
    std::string file = BenchmarkSamples::cpp();
    file.erase(std::remove(file.begin(), file.end(), '\r'), file.end());
    const auto count = [](const std::string& text, const std::string& part) {
        size_t n = 0;
        for (size_t at = text.find(part); at != std::string::npos; at = text.find(part, at + 1))
            ++n;
        return n;
    };
    nlohmann::json before;
    for (size_t i = 0; i < steps.size(); ++i) {
        const BenchmarkTest& t = *steps[i];
        NIBBLER_DATA_ROW(t.name);
        NIBBLER_COMPARE(t.agentStep, static_cast<int>(i));
        NIBBLER_VERIFY(!t.description.empty());
        NIBBLER_VERIFY(t.prompt.empty());
        const nlohmann::json body = nlohmann::json::parse(benchmarkAgentBody(t.agentStep, "abc123"), nullptr, false);
        NIBBLER_VERIFY(body.is_object());
        NIBBLER_VERIFY(body["cache_prompt"].get<bool>());
        NIBBLER_COMPARE(body["seed"].get<int>(), 42);
        NIBBLER_VERIFY(body["stream"].get<bool>());
        NIBBLER_VERIFY(!body["chat_template_kwargs"]["enable_thinking"].get<bool>());
        NIBBLER_COMPARE(body["max_tokens"].get<int>(), t.maxTokens);
        NIBBLER_VERIFY(t.maxTokens >= 256 && t.maxTokens <= 1024);
        std::vector<std::string> tools;
        for (const nlohmann::json& tool : body["tools"])
            tools.push_back(tool["function"]["name"].get<std::string>());
        NIBBLER_COMPARE(tools, (std::vector<std::string> { "read_file", "edit_file", "write_file", "search_files",
                                                           "run_command" }));
        const nlohmann::json& messages = body["messages"];
        NIBBLER_COMPARE(messages[0]["role"].get<std::string>(), std::string("system"));
        NIBBLER_VERIFY(messages[0]["content"].get<std::string>().rfind("Session abc123.\n\n", 0) == 0);
        NIBBLER_COMPARE(messages[1]["role"].get<std::string>(), std::string("user"));
        NIBBLER_VERIFY(messages[1]["content"].get<std::string>().find("min_score") != std::string::npos);
        if (i == 0) {
            // A long system prompt, as agents send: over 10,000 tokens.
            NIBBLER_COMPARE(messages.size(), static_cast<size_t>(2));
            NIBBLER_VERIFY(messages[0]["content"].get<std::string>().size() > 40000);
            NIBBLER_VERIFY(benchmarkPromptTokens(t) > 10000);
        } else {
            // The step before as it was, then the next call and its answer.
            NIBBLER_VERIFY(messages.size() > before["messages"].size());
            for (size_t m = 0; m < before["messages"].size(); ++m)
                NIBBLER_COMPARE(messages[m].dump(), before["messages"][m].dump());
            NIBBLER_COMPARE(body["tools"].dump(), before["tools"].dump());
            NIBBLER_COMPARE(messages[messages.size() - 1]["role"].get<std::string>(), std::string("tool"));
            NIBBLER_VERIFY(benchmarkPromptTokens(t) > benchmarkPromptTokens(*steps[i - 1]));
        }
        // Every call answered by the message after it, under its id.
        for (size_t m = 2; m + 1 < messages.size(); m += 2) {
            const nlohmann::json& call = messages[m];
            const nlohmann::json& answer = messages[m + 1];
            NIBBLER_COMPARE(call["role"].get<std::string>(), std::string("assistant"));
            NIBBLER_VERIFY(call["content"].is_null());
            NIBBLER_COMPARE(call["tool_calls"].size(), static_cast<size_t>(1));
            NIBBLER_COMPARE(answer["role"].get<std::string>(), std::string("tool"));
            NIBBLER_COMPARE(answer["tool_call_id"].get<std::string>(), call["tool_calls"][0]["id"].get<std::string>());
            const nlohmann::json arguments =
                nlohmann::json::parse(call["tool_calls"][0]["function"]["arguments"].get<std::string>(), nullptr, false);
            NIBBLER_VERIFY(arguments.is_object());
        }
        before = body;
    }
    const nlohmann::json& last = before["messages"];
    NIBBLER_COMPARE(last.size(), static_cast<size_t>(12));
    if (last.size() != 12)
        return;
    std::vector<std::string> calls;
    std::set<std::string> ids;
    for (size_t m = 2; m < last.size(); m += 2) {
        calls.push_back(last[m]["tool_calls"][0]["function"]["name"].get<std::string>());
        ids.insert(last[m]["tool_calls"][0]["id"].get<std::string>());
    }
    NIBBLER_COMPARE(calls, (std::vector<std::string> { "read_file", "edit_file", "run_command", "edit_file",
                                                       "run_command" }));
    NIBBLER_COMPARE(ids.size(), static_cast<size_t>(5));
    // The file as the read tool shows it, numbered as cat -n does.
    const std::string read = last[3]["content"].get<std::string>();
    NIBBLER_VERIFY(read.rfind("     1\t#pragma once\n     2\t#include <algorithm>\n", 0) == 0);
    NIBBLER_COMPARE(count(read, "\n"), static_cast<size_t>(count(file, "\n") + 1));
    // The edit: the whole function, found once in the file, changed in its
    // signature, its start and its loop.
    const nlohmann::json edit = nlohmann::json::parse(
        last[4]["tool_calls"][0]["function"]["arguments"].get<std::string>(), nullptr, false);
    const std::string oldCode = edit["old_string"].get<std::string>();
    const std::string newCode = edit["new_string"].get<std::string>();
    NIBBLER_COMPARE(count(file, oldCode), static_cast<size_t>(1));
    NIBBLER_VERIFY(oldCode.rfind("    std::vector<Hit> search(", 0) == 0);
    NIBBLER_VERIFY(oldCode.size() > 1000 && oldCode.substr(oldCode.size() - 5) == "    }");
    NIBBLER_VERIFY(newCode.find("std::size_t limit = 10, double min_score = 0.0) const {\n"
                                "        if (limit == 0) return {};\n") != std::string::npos);
    NIBBLER_VERIFY(newCode.find("if (score >= min_score) hits.push_back({doc, score});") != std::string::npos);
    NIBBLER_COMPARE(count(newCode, "\n"), count(oldCode, "\n") + 3);
    // The build's error names the line the edited file has it on; the fix
    // adds the include it asks for.
    NIBBLER_VERIFY(last[7]["content"].get<std::string>().find("text_index.h:93:21: error") != std::string::npos);
    NIBBLER_VERIFY(file.find("        return std::log(") != std::string::npos);
    const nlohmann::json fix = nlohmann::json::parse(
        last[8]["tool_calls"][0]["function"]["arguments"].get<std::string>(), nullptr, false);
    NIBBLER_COMPARE(count(file, fix["old_string"].get<std::string>()), static_cast<size_t>(1));
    NIBBLER_VERIFY(fix["new_string"].get<std::string>().find("#include <cmath>") != std::string::npos);
    NIBBLER_VERIFY(last[11]["content"].get<std::string>().find("100% tests passed") != std::string::npos);
    // Another session: its own mark, the rest the same.
    const std::string other = benchmarkAgentBody(4, "def456");
    const std::string mine = benchmarkAgentBody(4, "abc123");
    NIBBLER_COMPARE(other.size(), mine.size());
    NIBBLER_VERIFY(other != mine);
}

// A run of the agent's steps: one session for all of them, a new one for
// the next run; each step's first token, the cache's part of its prompt,
// and its tool call in the console.
NIBBLER_TEST_CASE(theAgentStepsRunInOneSession)
{
    std::string stream = "data: {\"choices\":[{\"index\":0,\"delta\":{\"role\":\"assistant\",\"content\":null}}]}\n\n";
    stream += ": " + std::string(96, '.') + "\n\n";
    stream += R"(data: {"choices":[{"index":0,"delta":{"tool_calls":[{"index":0,"id":"c1","type":"function",)"
              R"("function":{"name":"read_file","arguments":""}}]}}],)"
              R"("timings":{"cache_n":9000,"prompt_n":500,"prompt_ms":60,"prompt_per_second":8300,)"
              R"("predicted_n":1,"predicted_per_second":100}})" "\n\n";
    stream += R"(data: {"choices":[{"index":0,"delta":{"tool_calls":[{"index":0,)"
              R"("function":{"arguments":"{\"path\": \"x.h\"}"}}]}}],)"
              R"("timings":{"cache_n":9000,"prompt_n":500,"prompt_ms":60,"prompt_per_second":8300,)"
              R"("predicted_n":12,"predicted_per_second":200,"draft_n":10,"draft_n_accepted":8}})" "\n\n";
    stream += "data: {\"choices\":[{\"index\":0,\"delta\":{},\"finish_reason\":\"tool_calls\"}]}\n\n";
    stream += "data: [DONE]\n\n";
    LoopbackHttpServer server([&stream](const LoopbackHttpServer::Request& request) {
        LoopbackHttpServer::Reply reply;
        if (request.path == "/props") {
            reply.contentType = "application/json";
            reply.body = R"({"build_info":"test","total_slots":4,"nibbler":{}})";
        } else if (request.path == "/v1/chat/completions") {
            reply.contentType = "text/event-stream";
            reply.body = stream;
            reply.chunkSize = 40;
            reply.delayMs = 10;
        } else {
            reply.status = 404;
        }
        return reply;
    });
    std::vector<int> tests;
    for (const BenchmarkTest* t : agentSteps())
        tests.push_back(testNamed(t->name));
    std::string log;
    const auto results = runAll(server.port(), tests, 30, &log);
    NIBBLER_COMPARE(results.size(), static_cast<size_t>(5));
    for (const auto& [index, r] : results) {
        const BenchmarkTest& t = benchmarkTests()[static_cast<size_t>(index)];
        NIBBLER_DATA_ROW(t.name);
        NIBBLER_COMPARE(static_cast<int>(r.status), static_cast<int>(BenchmarkResult::Status::Ok));
        // The tool call's first piece is the first token: after the
        // comment's pieces 10 ms apart.
        NIBBLER_VERIFY(r.firstTokenMs >= 20.0);
        NIBBLER_VERIFY(r.firstTokenMs < r.seconds * 1000.0);
        NIBBLER_COMPARE(benchmarkMetric(t, r), r.firstTokenMs);
        NIBBLER_COMPARE(r.cachedTokens, static_cast<int64_t>(9000));
        NIBBLER_COMPARE(r.promptTokens, static_cast<int64_t>(500));
        NIBBLER_COMPARE(r.outputTokens, static_cast<int64_t>(12));
        NIBBLER_VERIFY(std::abs(r.writePerSecond - 200.0) < 1e-9);
        NIBBLER_VERIFY(std::abs(r.accepted - 0.8) < 1e-9);
    }
    NIBBLER_VERIFY(log.find("[read_file] {\"path\": \"x.h\"}") != std::string::npos);
    NIBBLER_VERIFY(log.find("ms to the first token") != std::string::npos);
    NIBBLER_VERIFY(log.find("9,000 from the cache") != std::string::npos);

    // One mark for the run's steps, each step's messages more than the one
    // before's.
    const std::vector<nlohmann::json> bodies = chatBodies(server);
    NIBBLER_COMPARE(bodies.size(), static_cast<size_t>(5));
    if (bodies.size() != 5)
        return;
    const auto mark = [](const nlohmann::json& body) {
        const std::string system = body["messages"][0]["content"].get<std::string>();
        return system.substr(0, system.find('\n'));
    };
    std::vector<size_t> sizes;
    for (const nlohmann::json& body : bodies) {
        NIBBLER_COMPARE(mark(body), mark(bodies[0]));
        sizes.push_back(body["messages"].size());
    }
    NIBBLER_COMPARE(sizes, (std::vector<size_t> { 2, 4, 6, 8, 12 }));
    NIBBLER_VERIFY(mark(bodies[0]).rfind("Session ", 0) == 0);

    // The next run: a session of its own, read fresh.
    runAll(server.port(), { tests[0] }, 10);
    const std::vector<nlohmann::json> again = chatBodies(server);
    NIBBLER_COMPARE(again.size(), static_cast<size_t>(6));
    if (again.size() == 6)
        NIBBLER_VERIFY(mark(again[5]) != mark(bodies[0]));
}

// An agent step is offered where its whole request fits the context: none
// in 8K, all in 32K (the last step is about 14,000 tokens), and all where
// the context is not known.
NIBBLER_TEST_CASE(theAgentStepsShownAreThoseThatFitTheContext)
{
    const auto shown = [](int ctx) {
        size_t n = 0;
        for (const BenchmarkTest* t : agentSteps())
            n += benchmarkShown(*t, 8, ctx) ? 1 : 0;
        return n;
    };
    NIBBLER_COMPARE(shown(0), static_cast<size_t>(5));
    NIBBLER_COMPARE(shown(8192), static_cast<size_t>(0));
    NIBBLER_COMPARE(shown(32768), static_cast<size_t>(5));
    NIBBLER_COMPARE(shown(196608), static_cast<size_t>(5));
}

namespace {

// The texts of every label under `w`.
std::vector<std::string> labelsUnder(Widget* w)
{
    std::vector<std::string> out;
    std::vector<Widget*> todo { w };
    while (!todo.empty()) {
        Widget* next = todo.back();
        todo.pop_back();
        if (auto* label = dynamic_cast<Label*>(next))
            out.push_back(label->text());
        for (Widget* child : next->children())
            todo.push_back(child);
    }
    return out;
}

bool hasText(const std::vector<std::string>& texts, const std::string& text)
{
    return std::find(texts.begin(), texts.end(), text) != texts.end();
}

// A page's check box by its text.
CheckBox* boxNamed(Widget* page, const std::string& text)
{
    std::vector<CheckBox*> boxes;
    checkBoxes(page, boxes);
    for (CheckBox* box : boxes)
        if (box->text() == text)
            return box;
    return nullptr;
}

// The reads the page offers: the rows of the reading card on show.
std::vector<std::string> shownReads(Widget* page)
{
    std::vector<CheckBox*> boxes;
    checkBoxes(page, boxes);
    const auto shown = [page](Widget* w) {
        for (; w && w != page; w = w->parentWidget())
            if (w->isHidden())
                return false;
        return true;
    };
    std::vector<std::string> out;
    for (CheckBox* box : boxes)
        if (box->text().rfind("Read ", 0) == 0 && shown(box))
            out.push_back(box->text());
    return out;
}

// The figure before `what` ("average tok/s") in the header of the card whose
// box is `group`; empty where it shows none.
std::string headFigure(CheckBox* group, const std::string& what)
{
    for (Widget* box : group->parentWidget()->children()) {
        const std::vector<Widget*>& parts = box->children();
        if (parts.size() != 2)
            continue;
        const auto* value = dynamic_cast<Label*>(parts[0]);
        const auto* name = dynamic_cast<Label*>(parts[1]);
        if (value && name && name->text() == what)
            return value->text();
    }
    return {};
}

// A server that reports a context of 221,184 tokens a request, answers
// every chat request as kAnswer does, and /v1/models as any engine does.
LoopbackHttpServer::Handler contextServer()
{
    return [](const LoopbackHttpServer::Request& request) {
        LoopbackHttpServer::Reply reply;
        if (request.path == "/props") {
            reply.contentType = "application/json";
            reply.body = R"({"default_generation_settings":{"n_ctx":221184},"total_slots":8,)"
                         R"("build_info":"test","nibbler":{}})";
        } else if (request.path == "/v1/models") {
            reply.contentType = "application/json";
            reply.body = R"({"object":"list","data":[{"id":"test","object":"model"}]})";
        } else if (request.path == "/v1/chat/completions") {
            reply.contentType = "text/event-stream";
            reply.body = kAnswer;
        } else {
            reply.status = 404;
        }
        return reply;
    };
}

} // namespace

// A test picked that does not fit the context the server reports -- the
// 256K read where it took 221,184 tokens -- is not sent: it comes back
// skipped, not failed, with no figures and why in its error; the console
// says so, and the test that fits runs.
NIBBLER_TEST_CASE(aTestThatDoesNotFitTheServersContextIsSkipped)
{
    LoopbackHttpServer server(contextServer());
    const int small = testNamed("Read 4K tokens of code");
    const int large = testNamed("Read 256K tokens of code");
    NIBBLER_VERIFY(small >= 0 && large >= 0);
    NIBBLER_VERIFY(!benchmarkFits(benchmarkTests()[static_cast<size_t>(large)], 221184));
    NIBBLER_VERIFY(benchmarkFits(benchmarkTests()[static_cast<size_t>(large)], 262144));
    std::string log;
    const auto results = runAll(server.port(), { small, large }, 20, &log);
    NIBBLER_COMPARE(results.size(), static_cast<size_t>(2));
    if (results.size() != 2)
        return;
    NIBBLER_COMPARE(results[0].first, small);
    NIBBLER_COMPARE(static_cast<int>(results[0].second.status), static_cast<int>(BenchmarkResult::Status::Ok));
    NIBBLER_VERIFY(results[0].second.readPerSecond > 0);
    const BenchmarkResult& skipped = results[1].second;
    NIBBLER_COMPARE(results[1].first, large);
    NIBBLER_COMPARE(static_cast<int>(skipped.status), static_cast<int>(BenchmarkResult::Status::Skipped));
    NIBBLER_COMPARE(skipped.error, std::string("The server's context is 221,184 tokens"));
    NIBBLER_COMPARE(skipped.readPerSecond, -1.0);
    NIBBLER_COMPARE(skipped.promptTokens, static_cast<int64_t>(-1));
    NIBBLER_COMPARE(benchmarkMetric(benchmarkTests()[static_cast<size_t>(large)], skipped), -1.0);
    // One request: the 4K read's.
    NIBBLER_COMPARE(chatBodies(server).size(), static_cast<size_t>(1));
    NIBBLER_VERIFY(log.find("Read 256K tokens of code\nSkipped: the server's context is 221,184 tokens, too small "
                            "for its prompt.\n") != std::string::npos);
    NIBBLER_VERIFY(log.find("Failed") == std::string::npos);
}

// On the page, against a server on the port the application did not
// start (whose context the page does not know): the 256K read is offered
// and picked; the run skips it, its row says "Skipped" and why, and the
// card's average is the read that ran.
NIBBLER_TEST_CASE(aSkippedRowSaysWhyAndStaysOutOfTheAverage)
{
    LoopbackHttpServer server(contextServer());
    ServerFixture fixture;
    ServerController& controller = *fixture.controller;
    ServerSettings settings = controller.settings();
    settings.port = server.port();
    NIBBLER_VERIFY(controller.saveSettings(settings));
    BenchmarkPage page(&controller);

    CheckBox* reading = boxNamed(&page, "Prefill: reading a long prompt");
    CheckBox* small = boxNamed(&page, "Read 4K tokens of code");
    CheckBox* large = boxNamed(&page, "Read 256K tokens of code");
    NIBBLER_VERIFY(reading && small && large);
    if (!reading || !small || !large)
        return;
    // Once the probe has found the server, which is asked everything.
    std::vector<InfoBar*> bars;
    nibbler::test::collect(&page, bars);
    NIBBLER_COMPARE(bars.size(), std::size_t(1));
    NIBBLER_VERIFY(waitFor([&] { return bars.front()->title().starts_with("Another server answers"); }, 10000));
    NIBBLER_VERIFY(hasText(shownReads(&page), "Read 256K tokens of code"));
    reading->setChecked(false);
    small->setChecked(true);
    large->setChecked(true);
    PushButton* start = nullptr;
    for (Widget* child : reading->parentWidget()->children())
        if (auto* button = dynamic_cast<PushButton*>(child))
            start = button;
    NIBBLER_VERIFY(start != nullptr);
    if (!start)
        return;
    NIBBLER_VERIFY(start->isEnabled());
    start->clicked.emit();
    NIBBLER_VERIFY(waitFor([&] {
        const std::vector<std::string> texts = labelsUnder(&page);
        return std::any_of(texts.begin(), texts.end(),
                           [](const std::string& t) { return t.rfind("Done: 2 tests in ", 0) == 0; });
    }, 20000));

    // The rows: a test's part holds its texts' column, which holds its box.
    const std::vector<std::string> largeRow = labelsUnder(large->parentWidget()->parentWidget());
    NIBBLER_VERIFY(hasText(largeRow, "Skipped"));
    NIBBLER_VERIFY(hasText(largeRow, "The server's context is 221,184 tokens"));
    NIBBLER_VERIFY(!hasText(largeRow, "Failed"));
    const std::vector<std::string> smallRow = labelsUnder(small->parentWidget()->parentWidget());
    NIBBLER_VERIFY(hasText(smallRow, "33,333 tok/s"));
    NIBBLER_COMPARE(headFigure(reading, "average tok/s"), std::string("33,333"));
}

// What a test counts with for the peak: the more of its peak and its speed.
NIBBLER_TEST_CASE(aTestsPeakIsNotBelowItsSpeed)
{
    const auto named = [](const char* name) { return benchmarkTests()[static_cast<size_t>(testNamed(name))]; };
    BenchmarkResult r;
    NIBBLER_COMPARE(benchmarkPeak(named("C++ rewrite file"), r), -1.0);
    r.writePerSecond = 1376.5;
    NIBBLER_COMPARE(benchmarkPeak(named("C++ rewrite file"), r), 1376.5);
    r.peak = 935.0;
    NIBBLER_COMPARE(benchmarkPeak(named("C++ rewrite file"), r), 1376.5);
    r.peak = 1500.0;
    NIBBLER_COMPARE(benchmarkPeak(named("C++ rewrite file"), r), 1500.0);
    // Reading and several at once by their own speeds.
    r.readPerSecond = 9000.0;
    r.together = 2000.0;
    NIBBLER_COMPARE(benchmarkPeak(named("Read 4K tokens of code"), r), 9000.0);
    NIBBLER_COMPARE(benchmarkPeak(named("2 at once"), r), 2000.0);
    // Those judged by a time have no speed to be the fastest.
    r.firstTokenMs = 3000.0;
    NIBBLER_COMPARE(benchmarkPeak(named("Long prompt, cold"), r), -1.0);
}

// A test that writes for less than a second has no fastest second. Its own
// speed counts for the card's peak then, which is never below its average.
NIBBLER_TEST_CASE(aCardsPeakIsNotBelowItsAverage)
{
    // The rewrite at 1,200 tokens per second, the edit at 700.
    LoopbackHttpServer server([answer = contextServer()](const LoopbackHttpServer::Request& request) {
        LoopbackHttpServer::Reply reply = answer(request);
        if (request.path == "/v1/chat/completions") {
            const bool rewrite = request.body.find("to `lengths_` everywhere") != std::string::npos;
            const std::string speed = "\"predicted_per_second\":";
            reply.body.replace(reply.body.find(speed + "50"), speed.size() + 2, speed + (rewrite ? "1200" : "700"));
        }
        return reply;
    });
    ServerFixture fixture;
    ServerController& controller = *fixture.controller;
    ServerSettings settings = controller.settings();
    settings.port = server.port();
    NIBBLER_VERIFY(controller.saveSettings(settings));
    BenchmarkPage page(&controller);

    CheckBox* numbered = boxNamed(&page, "Files with line numbers");
    CheckBox* first = boxNamed(&page, "Rewrite, cat -n numbers");
    CheckBox* second = boxNamed(&page, "Edit, no numbers");
    NIBBLER_VERIFY(numbered && first && second);
    if (!numbered || !first || !second)
        return;
    std::vector<InfoBar*> bars;
    nibbler::test::collect(&page, bars);
    NIBBLER_COMPARE(bars.size(), std::size_t(1));
    NIBBLER_VERIFY(waitFor([&] { return bars.front()->title().starts_with("Another server answers"); }, 10000));
    numbered->setChecked(false);
    first->setChecked(true);
    second->setChecked(true);
    PushButton* start = nullptr;
    for (Widget* child : numbered->parentWidget()->children())
        if (auto* button = dynamic_cast<PushButton*>(child))
            start = button;
    NIBBLER_VERIFY(start && start->isEnabled());
    if (!start)
        return;
    start->clicked.emit();
    NIBBLER_VERIFY(waitFor([&] {
        const std::vector<std::string> texts = labelsUnder(&page);
        return std::any_of(texts.begin(), texts.end(),
                           [](const std::string& t) { return t.rfind("Done: 2 tests in ", 0) == 0; });
    }, 20000));

    NIBBLER_COMPARE(headFigure(numbered, "average tok/s"), std::string("950.0"));
    NIBBLER_COMPARE(headFigure(numbered, "peak tok/s"), std::string("1,200"));
    // Its row has no peak to show beside its speed.
    const std::vector<std::string> row = labelsUnder(first->parentWidget()->parentWidget());
    NIBBLER_VERIFY(hasText(row, "1,200.0 tok/s"));
    NIBBLER_VERIFY(std::none_of(row.begin(), row.end(), [](const std::string& t) { return t.starts_with("peak"); }));
}

// Each model has its own results: another one chosen puts them away, and
// the first chosen again brings them back, their chart with them. Start
// loads the one chosen first.
NIBBLER_TEST_CASE(eachModelKeepsItsOwnResults)
{
    ServerFixture fixture(true, true, 300);
    ServerController& controller = *fixture.controller;
    NIBBLER_VERIFY(fixture.known);
    BenchmarkPage page(&controller);
    std::vector<ComboBox*> choices;
    nibbler::test::collect(&page, choices);
    NIBBLER_COMPARE(choices.size(), std::size_t(1));
    ComboBox* choice = choices.front();
    NIBBLER_COMPARE(choice->items(), (std::vector<std::string> { "First model", "Second model" }));
    NIBBLER_COMPARE(choice->currentIndex(), 0);
    CheckBox* reading = boxNamed(&page, "Prefill: reading a long prompt");
    CheckBox* small = boxNamed(&page, "Read 4K tokens of code");
    NIBBLER_VERIFY(reading && small);
    reading->setChecked(false);
    small->setChecked(true);
    PushButton* start = nullptr;
    for (Widget* child : reading->parentWidget()->children())
        if (auto* button = dynamic_cast<PushButton*>(child))
            start = button;
    NIBBLER_VERIFY(start && start->isEnabled());

    const auto done = [&] {
        const std::vector<std::string> texts = labelsUnder(&page);
        return std::any_of(texts.begin(), texts.end(),
                           [](const std::string& t) { return t.rfind("Done: 1 test in ", 0) == 0; });
    };
    const auto row = [&] { return labelsUnder(small->parentWidget()->parentWidget()); };
    const auto points = [&] {
        std::vector<XyChart*> charts;
        nibbler::test::collect(&page, charts);
        std::size_t count = 0;
        for (const XyChart* chart : charts)
            for (const auto& series : chart->data().points)
                count += series.size();
        return count;
    };
    // Nothing runs yet: the server is started and the model loaded.
    start->clicked.emit();
    NIBBLER_COMPARE(start->text(), "Cancel");
    NIBBLER_VERIFY(waitFor(done, 20000));
    NIBBLER_VERIFY(controller.model("first") && controller.model("first")->state == ServerModel::State::Loaded);
    NIBBLER_VERIFY(hasText(row(), "33,333 tok/s"));
    const std::size_t drawn = points();

    choice->activated.emit(1);
    NIBBLER_VERIFY(!hasText(row(), "33,333 tok/s"));
    NIBBLER_VERIFY(!done());
    NIBBLER_COMPARE(points(), std::size_t(0));
    // Its context is 4096 tokens, which the 4K read fits.
    start->clicked.emit();
    NIBBLER_VERIFY(waitFor(done, 20000));
    NIBBLER_VERIFY(controller.model("second")->state == ServerModel::State::Loaded);
    choice->activated.emit(0);
    NIBBLER_VERIFY(hasText(row(), "33,333 tok/s"));
    NIBBLER_COMPARE(points(), drawn);
}

// The reads offered go by the context the model is loaded with, and before
// that by the one planned for it.
NIBBLER_TEST_CASE(theModelsContextLimitsTheReadsOffered)
{
    ServerFixture fixture;
    ServerController& controller = *fixture.controller;
    BenchmarkPage page(&controller);
    using V = std::vector<std::string>;
    const V eight = { "Read 4K tokens of code", "Read 8K tokens of code" };
    NIBBLER_VERIFY(waitFor([&] { return shownReads(&page) == eight; }));
    NIBBLER_VERIFY(fixture.start() && fixture.loaded("first"));
    // Saved for the next start: the server goes on with what it has.
    ServerSettings settings = controller.settings();
    settings.models[0].options["context"] = "16384";
    NIBBLER_VERIFY(controller.saveSettings(settings));
    NIBBLER_VERIFY(waitFor([&] { return controller.plan("first") && controller.plan("first")->context == 16384; }));
    NIBBLER_COMPARE(shownReads(&page), eight);
    NIBBLER_VERIFY(fixture.stop());
    NIBBLER_VERIFY(waitFor([&] { return shownReads(&page).size() == 3; }));
}
