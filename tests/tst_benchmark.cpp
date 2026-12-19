#define NIBBLER_TEST_SUITE "TestBenchmark"
// The benchmark's tests at once, as many as the server is set to take, a
// card that leaves some of its rows out, and another engine on the port,
// measured from its stream without Nibbler's timings.

#include "NibblerTest.h"
#include "LoopbackHttpServer.h"
#include "TempDir.h"

#include "app/BenchmarkPage.h"
#include "app/CardBuilder.h"
#include "app/ServerController.h"
#include "app/Services.h"
#include "core/MainThread.h"
#include "core/settings/SettingsManager.h"
#include "server/Benchmark.h"
#include "theme/ThemeManager.h"
#include "ui/Application.h"
#include "ui/Painter.h"
#include "widgets/CheckBox.h"
#include "widgets/Label.h"

#include <chrono>
#include <cmath>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace nibbler;
using nibbler::test::LoopbackHttpServer;
using nibbler::test::TempDir;

namespace {

std::unique_ptr<Application> application;

// The requests of the tests at once the page offers a server set to
// `slots`, in their order.
std::vector<int> offered(int slots)
{
    std::vector<int> out;
    for (const BenchmarkTest& t : benchmarkTests())
        if (t.group == BenchmarkGroup::AtOnce && benchmarkShown(t, slots))
            out.push_back(t.requests);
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
    MainThread::adopt();
    Services::instance().initialize();
    ThemeManager::instance().attachSettings(Services::instance().settings()->personalization());
    application = std::make_unique<Application>("Nibbler test", Size(1000, 800));
}

NIBBLER_CLEANUP_TEST_CASE()
{
    application.reset();
    Services::instance().shutdown();
}

NIBBLER_TEST_CASE(theTestsAtOnceGoUpTo32)
{
    // Every count, so any setting has its own.
    std::vector<int> all;
    for (const BenchmarkTest& t : benchmarkTests())
        if (t.group == BenchmarkGroup::AtOnce)
            all.push_back(t.requests);
    NIBBLER_COMPARE(all.size(), static_cast<size_t>(32));
    for (size_t i = 0; i < all.size(); ++i)
        NIBBLER_COMPARE(all[i], static_cast<int>(i) + 1);
    for (const BenchmarkTest& t : benchmarkTests())
        if (t.group == BenchmarkGroup::AtOnce && t.requests == 32)
            NIBBLER_COMPARE(t.name, std::string("32 at once"));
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
    NIBBLER_VERIFY(benchmarkServerAnswers(server.port(), ""));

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

    BenchmarkRun run(server.port(), "", { writing, reading });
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
    BenchmarkRun run(server.port(), "", { reading });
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
    NIBBLER_VERIFY(!benchmarkServerAnswers(port, "", 3000));
}

// A group's header has a check box with the group's name: clearing it
// clears every test of the group and checking it checks them all; it is
// checked while all its tests are, and the other groups keep theirs.
NIBBLER_TEST_CASE(theIntroSaysHowToMeasureAnotherServer)
{
    TempDir dir("nibbler-benchmark-hint");
    SettingsManager manager(dir.path() + "/settings.db");
    manager.server()->setInstallFolder(dir.path() + "/Nibbler");
    ServerController controller(manager.server());
    BenchmarkPage page(&controller);

    const std::string hint = benchmarkOtherServerHint(controller.servingPort());
    NIBBLER_VERIFY(hint.find("127.0.0.1, port " + std::to_string(controller.servingPort())) != std::string::npos);
    NIBBLER_VERIFY(hint.find("OpenAI-compatible") != std::string::npos);
    NIBBLER_VERIFY(hint.find("Unload the model") != std::string::npos);
    NIBBLER_VERIFY(hint.find("no restart needed") != std::string::npos);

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
    TempDir dir("nibbler-benchmark-page");
    SettingsManager manager(dir.path() + "/settings.db");
    manager.server()->setInstallFolder(dir.path() + "/Nibbler");
    ServerController controller(manager.server());
    BenchmarkPage page(&controller);

    std::vector<CheckBox*> boxes;
    checkBoxes(&page, boxes);
    CheckBox* writing = nullptr;
    CheckBox* reading = nullptr;
    CheckBox* prose = nullptr;
    std::vector<CheckBox*> writingRows, proseRows, readingRows;
    std::vector<CheckBox*>* rows = nullptr;
    for (CheckBox* box : boxes) {
        if (box->text() == "Writing code") {
            writing = box;
            rows = &writingRows;
        } else if (box->text() == "Writing prose") {
            prose = box;
            rows = &proseRows;
        } else if (box->text() == "Prefill: reading a long prompt") {
            reading = box;
            rows = &readingRows;
        } else if (box->text() == "Several requests at once") {
            rows = nullptr;
        } else if (rows) {
            rows->push_back(box);
        }
    }
    NIBBLER_VERIFY(writing && reading && prose);
    NIBBLER_VERIFY(writingRows.size() > 1 && !readingRows.empty());
    NIBBLER_COMPARE(proseRows.size(), static_cast<size_t>(6));
    NIBBLER_VERIFY(writing->isChecked());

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
    NIBBLER_COMPARE(ServerLimits::kCtxSteps.size(), all.size());
    for (size_t i = 0; i < all.size(); ++i) {
        const int step = ServerLimits::kCtxSteps[i];
        NIBBLER_VERIFY(reads(step) == V(all.begin(), all.begin() + static_cast<long>(i) + 1));
        // As many thousands: 128,000 for 128K, 1,000,000 for 1M.
        const int thousands = step / 1024 * 1000;
        NIBBLER_VERIFY(reads(thousands) == V(all.begin(), all.begin() + static_cast<long>(i) + 1));
        // Halfway to the step: the read of the step is not offered yet.
        const int before = i == 0 ? 2048 : (ServerLimits::kCtxSteps[i - 1] + step) / 2;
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

    BenchmarkRun run(server.port(), "", prose);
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
