#define NIBBLER_TEST_SUITE "TestMemoryPreview"
#include "NibblerTest.h"

#include "app/MemoryPreview.h"
#include "core/Machine.h"
#include "core/MainThread.h"
#include "core/Timer.h"

#include <atomic>
#include <chrono>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

// What the settings cost in memory, from the server's dry run: the plan's
// parts as bars (Windows' two, unified memory's one), the verdict, the plan
// of a running server read as if the model were not loaded, the difference
// a change makes, and the plans run in the background -- taken together,
// one at a time, following a slider as it is dragged, the latest always
// run -- with a runner of the test's own, no server.

using namespace nibbler;

namespace {

constexpr double kGiB = 1024.0 * 1024.0 * 1024.0;

// The real server's answer on the laptop (0.4.4, 64 GiB share, 8 slots).
const char* kPlanOk =
    R"({"format":1,"ok":true,"error":"","system":{"gpuShare":68704796672,"gpuShareUsed":1596739584,)"
    R"("sharedGpuMemory":49905668096,"sharedGpuMemoryUsed":73871360,"ramTotal":67085537280,"ramFree":47533182976,)"
    R"("ramInstalled":137438953472},"need":{"device":45043726950.4,"deviceWeights":23289275392.0,)"
    R"("deviceEngine":20036464640.0,"deviceVision":1717986918.4,"pinned":26930774016.0,"pinnedTables":21751857152.0,)"
    R"("pinnedSnapshots":4994367488.0,"pinnedHostTier":0.0,"pinnedBuffers":184549376.0,"freeShare":65390070169.6,)"
    R"("pinnedRoom":47533182976.0},"plan":{"kvGib":16.0,"kvAuto":true,"kvTokens":789504,"snapshots":64,)"
    R"("snapshotsAuto":true,"context":524288,"slots":8,"why":"..."},"advice":{"minShareGb":32,"maxShareGb":84,)"
    R"("installedGib":128.0,"text":""}})";

// A refusal: the pinned memory does not fit what the GPU can map.
const char* kPlanNo =
    R"({"format":1,"ok":false,"error":"not enough memory that the GPU can map for the model: it keeps 22.7 GiB in )"
    R"(pinned Windows memory, but the GPU can map only 15.4 GiB of the 30.7 GiB that Windows has (shared GPU )"
    R"x(memory)","system":{"gpuShare":103079215104,"gpuShareUsed":1596739584,"sharedGpuMemory":16535624704,)x"
    R"("sharedGpuMemoryUsed":73871360,"ramTotal":32963873177,"ramFree":20000000000,"ramInstalled":137438953472},)"
    R"("need":{"device":45043726950.4,"deviceWeights":23289275392.0,"deviceEngine":20036464640.0,)"
    R"("deviceVision":1717986918.4,"pinned":24374591488.0,"pinnedTables":21751857152.0,)"
    R"("pinnedSnapshots":2497183744.0,"pinnedHostTier":0.0,"pinnedBuffers":125550592.0},)"
    R"("plan":{"kvGib":16.0,"kvAuto":true,"kvTokens":789504,"snapshots":32,"snapshotsAuto":true},)"
    R"("advice":{"minShareGb":32,"maxShareGb":80,"text":"Give the GPU a smaller memory share"}})";

// Linux on the DGX Spark: one memory, the share the whole of it.
const char* kPlanUnified =
    R"({"format":1,"ok":true,"error":"","system":{"gpuShare":127535284224,"gpuShareUsed":8589934592,)"
    R"("sharedGpuMemory":0,"sharedGpuMemoryUsed":0,"ramTotal":127535284224,"ramFree":118945349632,)"
    R"("ramInstalled":127535284224,"unified":true},"need":{"device":45043726950.4,"deviceWeights":23289275392.0,)"
    R"("deviceEngine":20036464640.0,"deviceVision":1717986918.4,"pinned":26930774016.0,)"
    R"("pinnedTables":21751857152.0,"pinnedSnapshots":4994367488.0,"pinnedHostTier":0.0,)"
    R"("pinnedBuffers":184549376.0},"plan":{"kvGib":16.0,"kvAuto":true,"kvTokens":789504,"snapshots":64,)"
    R"("snapshotsAuto":true,"context":524288,"slots":8},"advice":{"text":""}})";

MemoryPlan parsed(const char* json)
{
    std::optional<MemoryPlan> plan = ServerMemory::parsePlan(json);
    return plan ? *plan : MemoryPlan();
}

bool contains(const std::string& text, const std::string& part)
{
    return text.find(part) != std::string::npos;
}

bool near(double a, double b, double within = 1e3)
{
    return a > b - within && a < b + within;
}

// The main thread's queue and timers turned until `done`.
bool waitFor(const std::function<bool()>& done, int timeoutMs = 5000)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (std::chrono::steady_clock::now() < deadline) {
        MainThread::drain();
        Timer::tick();
        if (done())
            return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    MainThread::drain();
    return done();
}

// The plan of a running server: the same parts, but the share mostly
// taken, so the cache it would size itself is the least.
MemoryPlan loadedPlan()
{
    MemoryPlan plan = parsed(kPlanOk);
    const double rest = plan.deviceEngineBytes - 16.0 * kGiB;
    plan.ok = false;
    plan.error = "Not enough GPU memory.";
    plan.kvGib = 1.0;
    plan.kvTokens = 49344;
    plan.deviceEngineBytes = rest + 1.0 * kGiB;
    plan.deviceBytes = plan.deviceWeightsBytes + plan.deviceEngineBytes + plan.deviceVisionBytes;
    plan.snapshots = 32;
    plan.pinnedSnapshotsBytes = 32 * (4994367488.0 / 64);
    plan.pinnedBytes = plan.pinnedTablesBytes + plan.pinnedSnapshotsBytes + plan.pinnedBuffersBytes;
    plan.gpuShareUsedBytes = 46.0 * kGiB;
    return plan;
}

// A runner of the test's own: answers with `answer(settings)` after
// `delayMs`, counts what it is asked, and stops when cancelled.
struct FakeRunner {
    std::function<MemoryPlan(const ServerSettings&)> answer;
    int delayMs = 20;
    std::shared_ptr<std::atomic<int>> calls = std::make_shared<std::atomic<int>>(0);
    std::shared_ptr<std::atomic<int>> cancelledRuns = std::make_shared<std::atomic<int>>(0);
    std::shared_ptr<std::mutex> lock = std::make_shared<std::mutex>();
    std::shared_ptr<std::vector<int>> contexts = std::make_shared<std::vector<int>>();

    MemoryPreview::Runner runner() const
    {
        return [*this](const ServerSettings& settings, const std::vector<std::string>&, std::string*,
                       const std::function<bool()>& cancelled) -> std::optional<MemoryPlan> {
            ++*calls;
            {
                std::lock_guard<std::mutex> guard(*lock);
                contexts->push_back(settings.ctx);
            }
            const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(delayMs);
            while (std::chrono::steady_clock::now() < until) {
                if (cancelled()) {
                    ++*cancelledRuns;
                    return std::nullopt;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            return answer(settings);
        };
    }
};

// A plan that follows the settings: 0.4 GiB more GPU memory a million
// tokens of context, pictures 1.6 GiB, the host tier in pinned memory.
MemoryPlan planFor(const ServerSettings& settings)
{
    MemoryPlan plan = parsed(kPlanOk);
    plan.deviceVisionBytes = settings.images ? 1.6 * kGiB : 0.0;
    plan.deviceEngineBytes = 18.0 * kGiB + settings.ctx / 1048576.0 * 0.4 * kGiB + (settings.copyWide ? 0.5 * kGiB : 0);
    plan.deviceBytes = plan.deviceWeightsBytes + plan.deviceEngineBytes + plan.deviceVisionBytes;
    plan.pinnedHostTierBytes = settings.hostCacheGib * kGiB;
    plan.pinnedBytes = plan.pinnedTablesBytes + plan.pinnedSnapshotsBytes + plan.pinnedBuffersBytes
        + plan.pinnedHostTierBytes;
    plan.kvTokens = settings.kv8 ? 2 * 789504 : 789504;
    plan.contextTokens = settings.ctx;
    return plan;
}

const MemorySegment* part(const MemoryBarModel& bar, const std::string& name)
{
    for (const MemorySegment& segment : bar.parts)
        if (segment.name == name)
            return &segment;
    return nullptr;
}

} // namespace

NIBBLER_INIT_TEST_CASE()
{
    MainThread::adopt();
}

// The plan's parts are read; a plan without them says so.
NIBBLER_TEST_CASE(thePartsAreRead)
{
    const MemoryPlan plan = parsed(kPlanOk);
    NIBBLER_VERIFY(plan.hasParts);
    NIBBLER_COMPARE(plan.deviceWeightsBytes, 23289275392.0);
    NIBBLER_COMPARE(plan.deviceEngineBytes, 20036464640.0);
    NIBBLER_COMPARE(plan.deviceVisionBytes, 1717986918.4);
    NIBBLER_COMPARE(plan.pinnedTablesBytes, 21751857152.0);
    NIBBLER_COMPARE(plan.pinnedSnapshotsBytes, 4994367488.0);
    NIBBLER_COMPARE(plan.pinnedHostTierBytes, 0.0);
    NIBBLER_COMPARE(plan.pinnedBuffersBytes, 184549376.0);
    NIBBLER_COMPARE(plan.gpuShareUsedBytes, 1596739584.0);
    NIBBLER_COMPARE(plan.sharedGpuUsedBytes, 73871360.0);
    NIBBLER_VERIFY(plan.snapshotsAuto);
    NIBBLER_COMPARE(plan.contextTokens, int64_t(524288));
    NIBBLER_COMPARE(plan.slots, 8);
    NIBBLER_VERIFY(!plan.unified);
    NIBBLER_VERIFY(parsed(kPlanUnified).unified);

    const MemoryPlan bare = parsed(R"({"ok":true,"need":{"device":1.0,"pinned":2.0}})");
    NIBBLER_VERIFY(!bare.hasParts);
    NIBBLER_COMPARE(bare.deviceWeightsBytes, 0.0);
}

// Windows: the GPU's bar out of the share, the pinned bar out of what the
// GPU can map; the verdict and the free rest.
NIBBLER_TEST_CASE(aPlanThatFitsIsTwoBars)
{
    const MemoryPicture picture = MemoryView::picture(parsed(kPlanOk));
    NIBBLER_VERIFY(picture.fits);
    NIBBLER_COMPARE(picture.verdict, std::string("Fits this PC's memory"));
    NIBBLER_VERIFY(contains(picture.detail, "Left free after loading"));
    NIBBLER_COMPARE(picture.bars.size(), size_t(2));

    const MemoryBarModel& gpu = picture.bars[0];
    NIBBLER_COMPARE(gpu.title, std::string("GPU memory"));
    NIBBLER_COMPARE(gpu.capacityBytes, 68704796672.0);
    NIBBLER_COMPARE(gpu.othersBytes, 1596739584.0);
    NIBBLER_COMPARE(part(gpu, "Model")->bytes, 23289275392.0);
    NIBBLER_COMPARE(part(gpu, "Conversation cache")->bytes, 16.0 * kGiB);
    NIBBLER_VERIFY(near(part(gpu, "Working memory")->bytes, 20036464640.0 - 16.0 * kGiB));
    NIBBLER_COMPARE(part(gpu, "Pictures")->bytes, 1717986918.4);
    NIBBLER_VERIFY(near(gpu.needBytes(), 45043726950.4));
    NIBBLER_VERIFY(near(gpu.freeBytes(), 68704796672.0 - 1596739584.0 - 45043726950.4));

    const MemoryBarModel& ram = picture.bars[1];
    NIBBLER_COMPARE(ram.capacityBytes, 49905668096.0);
    NIBBLER_COMPARE(ram.othersBytes, 73871360.0);
    NIBBLER_COMPARE(part(ram, "Model tables")->bytes, 21751857152.0);
    NIBBLER_COMPARE(part(ram, "Resume points")->bytes, 4994367488.0);
    NIBBLER_VERIFY(part(ram, "Evicted conversations") == nullptr);
    NIBBLER_COMPARE(part(ram, "Buffers")->bytes, 184549376.0);
    NIBBLER_VERIFY(near(ram.needBytes(), 26930774016.0));
    NIBBLER_COMPARE(picture.snapshots, 64);
    NIBBLER_COMPARE(picture.kvTokens, int64_t(789504));

    // A plan without the parts: one part a bar, the sums.
    const MemoryPicture bare = MemoryView::picture(parsed(
        R"({"ok":true,"system":{"gpuShare":68719476736,"sharedGpuMemory":49905668096},)"
        R"("need":{"device":32212254720,"pinned":24159191040}})"));
    NIBBLER_COMPARE(bare.bars.size(), size_t(2));
    NIBBLER_COMPARE(bare.bars[0].parts.size(), size_t(1));
    NIBBLER_COMPARE(bare.bars[0].needBytes(), 32212254720.0);
}

// The Nemotron Cascade-3 server's answer in the same form, as it gave it on
// the laptop at its defaults: every part of it lands in a bar, and each
// setting's cost is found.
NIBBLER_TEST_CASE(theCascadeServersPlanIsReadAsTheOthers)
{
    const MemoryPlan plan = parsed(
        R"({"format":1,"ok":true,"error":"","system":{"gpuShare":68704796672,"gpuShareUsed":871587840,)"
        R"("sharedGpuMemory":49905668096,"sharedGpuMemoryUsed":14794752,"ramTotal":67085537280,"ramFree":49083527168,)"
        R"("ramInstalled":137438953472,"unified":false},"need":{"device":19438399744,"deviceWeights":17580839424,)"
        R"("deviceExperts":16524836864,"deviceStaging":0,"deviceTables":0,"deviceEngine":1857560320,"deviceVision":0,)"
        R"("deviceHeadroom":629145600,"engineKvPool":830472192,"engineSlots":49930240,"enginePrompt":659262720,)"
        R"("engineDrafter":0,"engineOther":317895168,"pinned":1012737632,"pinnedTables":704643072,"pinnedExperts":0,)"
        R"("pinnedSnapshots":299581440,"pinnedHostTier":0,"pinnedBuffers":8513120,"pinnedStaging":198180864,)"
        R"("hostNgramCache":0,"freeShare":48394809088},"plan":{"context":262144,"contextAsked":262144,"slots":1,)"
        R"("snapshots":6,"snapshotsAuto":true,"snapshotBytes":49930240,"kvTokens":262144,"kvGib":0.7734375,)"
        R"("kvPool":false,"kvAuto":false,"kv8":true,"promptChunk":16384,"bytesPerToken":3168,"hostCacheTokens":0,)"
        R"("expertsGpu":2944,"expertsTotal":2944,"why":""},"advice":{"minShareGb":32,"maxShareGb":96,)"
        R"("installedGib":128.0,"text":""}})");
    NIBBLER_VERIFY(plan.ok && plan.hasParts);
    NIBBLER_COMPARE(plan.contextTokens, int64_t(262144));
    const MemoryPicture picture = MemoryView::picture(plan);
    NIBBLER_VERIFY(picture.fits);
    NIBBLER_COMPARE(picture.bars.size(), size_t(2));
    const MemoryBarModel& gpu = picture.bars[0];
    NIBBLER_COMPARE(part(gpu, "Model")->bytes, 17580839424.0);
    NIBBLER_COMPARE(part(gpu, "Conversation cache")->bytes, 830472192.0);
    NIBBLER_VERIFY(part(gpu, "Pictures") == nullptr);
    // The headroom beside the sum the server gives.
    NIBBLER_VERIFY(near(gpu.needBytes(), 19438399744.0 + 629145600.0));
    const MemoryBarModel& ram = picture.bars[1];
    NIBBLER_COMPARE(part(ram, "Resume points")->bytes, 299581440.0);
    NIBBLER_VERIFY(near(ram.needBytes(), 1012737632.0));
    using MemoryView::MemoryCost;
    NIBBLER_COMPARE(MemoryView::costText(plan, MemoryCost::Context), std::string("Takes 0.8 GB of GPU memory"));
    NIBBLER_COMPARE(MemoryView::costText(plan, MemoryCost::Prompt), std::string("Takes 0.6 GB of GPU memory"));
    NIBBLER_COMPARE(MemoryView::costText(plan, MemoryCost::Snapshots), std::string("Takes 0.3 GB of RAM"));
    NIBBLER_COMPARE(MemoryView::costText(plan, MemoryCost::HostTier), std::string());
    NIBBLER_COMPARE(MemoryView::costText(plan, MemoryCost::Drafter), std::string());
}

// Its answer on the x64 laptop, whose GPU has no room for the whole model:
// the experts the processor computes are a part of the PC's memory of their
// own, not of the tables they are counted with.
NIBBLER_TEST_CASE(theProcessorsPartOfTheModelIsShown)
{
    const std::string laptop =
        R"({"format":1,"ok":true,"error":"","system":{"gpuShare":8369733632,"gpuShareUsed":314572800,)"
        R"("sharedGpuMemory":34158452736,"sharedGpuMemoryUsed":209715200,"ramTotal":68316905472,"ramFree":51539607552,)"
        R"("ramInstalled":68719476736,"unified":false},"need":{"device":7516192768,"deviceWeights":6442450944,)"
        R"("deviceExperts":5368709120,"deviceStaging":0,"deviceTables":0,"deviceEngine":1073741824,"deviceVision":0,)"
        R"("deviceHeadroom":209715200,"engineKvPool":207618048,"engineSlots":49930240,"enginePrompt":500000000,)"
        R"("engineDrafter":0,"engineOther":316193536,"pinned":13421772800,"pinnedTables":12884901888,)"
        R"("pinnedExperts":12180258816,"pinnedSnapshots":299581440,"pinnedHostTier":0,"pinnedBuffers":237289472,)"
        R"("pinnedStaging":0,"hostNgramCache":0,"freeShare":300000000},"plan":{"context":65536,"contextAsked":65536,)"
        R"("slots":1,"snapshots":6,"snapshotsAuto":true,"kvTokens":65536,"kvGib":0.193,"kvPool":false,)"
        R"("kvAuto":false,"kv8":true,"promptChunk":16384,"expertsGpu":956,"expertsTotal":2944,"why":""},)"
        R"("advice":{"minShareGb":0,"maxShareGb":0,"installedGib":64.0,"text":""}})";
    const MemoryPlan plan = parsed(laptop.c_str());
    NIBBLER_VERIFY(plan.ok && plan.hasParts);
    NIBBLER_COMPARE(plan.expertsGpu, 956);
    NIBBLER_COMPARE(plan.expertsTotal, 2944);
    const MemoryPicture picture = MemoryView::picture(plan);
    NIBBLER_VERIFY(picture.fits);
    const MemoryBarModel& ram = picture.bars[1];
    NIBBLER_COMPARE(part(ram, "Model, on the processor")->bytes, 12180258816.0);
    NIBBLER_COMPARE(part(ram, "Model tables")->bytes, 12884901888.0 - 12180258816.0);
    NIBBLER_VERIFY(near(ram.needBytes(), 13421772800.0));

    // Where the GPU holds them all, and of a server that names no experts
    // (the Mistral one, with some of them in pinned memory), one part.
    MemoryPlan whole = plan;
    whole.expertsGpu = whole.expertsTotal;
    NIBBLER_VERIFY(part(MemoryView::picture(whole).bars[1], "Model, on the processor") == nullptr);
    whole.expertsGpu = whole.expertsTotal = 0;
    const MemoryPicture unnamed = MemoryView::picture(whole);
    NIBBLER_VERIFY(part(unnamed.bars[1], "Model, on the processor") == nullptr);
    NIBBLER_COMPARE(part(unnamed.bars[1], "Model tables")->bytes, 12884901888.0);
}

// Newer servers name the CUDA graphs and the driver's headroom beside the
// device figure: shown as parts of the GPU's bar, in its sums and in the
// verdict with the model loaded (the display's 1 GiB beside them rather
// than the 2.5 GiB that stood for all three).
NIBBLER_TEST_CASE(theGraphsAndTheHeadroomArePartsOfTheGpusBar)
{
    std::string json = kPlanOk;
    const std::string at = "\"deviceVision\":1717986918.4,";
    json.replace(json.find(at), at.size(), at + "\"deviceGraphs\":150323855.36,\"deviceHeadroom\":1073741824,");
    const MemoryPlan plan = parsed(json.c_str());
    NIBBLER_COMPARE(plan.deviceGraphsBytes, 150323855.36);
    NIBBLER_COMPARE(plan.deviceHeadroomBytes, kGiB);
    const MemoryPicture picture = MemoryView::picture(plan);
    const MemoryBarModel& gpu = picture.bars[0];
    NIBBLER_COMPARE(part(gpu, "CUDA graphs")->bytes, 150323855.36);
    NIBBLER_COMPARE(part(gpu, "Driver headroom")->bytes, kGiB);
    NIBBLER_VERIFY(near(gpu.needBytes(), 45043726950.4 + 150323855.36 + kGiB));
    NIBBLER_VERIFY(near(picture.deviceBytes, 45043726950.4 + 150323855.36 + kGiB));
    // Older servers: no such parts, the sums as before.
    const MemoryPicture older = MemoryView::picture(parsed(kPlanOk));
    NIBBLER_VERIFY(part(older.bars[0], "CUDA graphs") == nullptr);
    NIBBLER_VERIFY(part(older.bars[0], "Driver headroom") == nullptr);
    NIBBLER_VERIFY(near(older.deviceBytes, 45043726950.4));

    // With the model loaded, a cache of a set size: 2.3 GiB of the share
    // above the device figure hold the graphs, the headroom and the
    // display's 1 GiB, not the 2.5 GiB of a plan that names none of them.
    MemoryPlan loaded = plan;
    loaded.kvAuto = false;
    loaded.snapshotsAuto = false;
    loaded.facts.gpuShareBytes = loaded.deviceBytes + 2.3 * kGiB;
    const MemoryPicture fits = MemoryView::picture(loaded, true);
    NIBBLER_VERIFY(fits.fits);
    NIBBLER_COMPARE(fits.verdict, std::string("With the model loaded"));
    NIBBLER_VERIFY(contains(fits.detail, "need 43.1 GB of the GPU's"));
    loaded.facts.gpuShareBytes = loaded.deviceBytes + 2.1 * kGiB;
    NIBBLER_VERIFY(!MemoryView::picture(loaded, true).fits);
    MemoryPlan unnamed = loaded;
    unnamed.deviceGraphsBytes = -1;
    unnamed.deviceHeadroomBytes = -1;
    unnamed.facts.gpuShareBytes = unnamed.deviceBytes + 2.3 * kGiB;
    NIBBLER_VERIFY(!MemoryView::picture(unnamed, true).fits);
    unnamed.facts.gpuShareBytes = unnamed.deviceBytes + 2.6 * kGiB;
    NIBBLER_VERIFY(MemoryView::picture(unnamed, true).fits);
}

// A refusal: the server's own sentence, and a bar past its capacity.
NIBBLER_TEST_CASE(aPlanThatDoesNotFitSaysWhy)
{
    const MemoryPicture picture = MemoryView::picture(parsed(kPlanNo));
    NIBBLER_VERIFY(!picture.fits);
    NIBBLER_COMPARE(picture.verdict, std::string("Does not fit this PC's memory"));
    NIBBLER_VERIFY(picture.detail.rfind("Not enough memory that the GPU can map", 0) == 0);
    NIBBLER_VERIFY(picture.bars[1].freeBytes() < 0);
}

// Unified memory: one bar, the GPU's parts and the pinned ones in it.
NIBBLER_TEST_CASE(unifiedMemoryIsOneBar)
{
    const MemoryPicture picture = MemoryView::picture(parsed(kPlanUnified));
    NIBBLER_VERIFY(picture.unified);
    NIBBLER_COMPARE(picture.bars.size(), size_t(1));
    const MemoryBarModel& bar = picture.bars[0];
    NIBBLER_COMPARE(bar.capacityBytes, 127535284224.0);
    NIBBLER_COMPARE(bar.othersBytes, 8589934592.0);
    NIBBLER_VERIFY(part(bar, "Model") && part(bar, "Model tables") && part(bar, "Resume points"));
    NIBBLER_VERIFY(near(bar.needBytes(), 45043726950.4 + 26930774016.0));
    NIBBLER_VERIFY(contains(picture.detail, "Left free after loading"));
}

// With the model loaded: the cache the server sizes as it would be with
// nothing loaded, the needs against the whole share.
NIBBLER_TEST_CASE(aPlanWithTheModelLoadedIsReadAsIfUnloaded)
{
    const MemoryPlan loaded = loadedPlan();
    const MemoryPlan unloaded = MemoryView::asIfUnloaded(loaded);
    NIBBLER_COMPARE(unloaded.kvGib, 16.0);
    NIBBLER_COMPARE(unloaded.kvTokens, int64_t(789504));
    NIBBLER_VERIFY(near(unloaded.deviceBytes, 45043726950.4, 0.01 * kGiB));
    // 64 resume points again: the cache grew, the GPU can map them.
    NIBBLER_COMPARE(unloaded.snapshots, 64);
    NIBBLER_VERIFY(near(unloaded.pinnedBytes, 26930774016.0, 0.01 * kGiB));

    const MemoryPicture picture = MemoryView::picture(loaded, true);
    NIBBLER_VERIFY(picture.loaded);
    // The server said no (its own model holds the share); judged against
    // the whole share it fits.
    NIBBLER_VERIFY(picture.fits);
    NIBBLER_COMPARE(picture.verdict, std::string("With the model loaded"));
    NIBBLER_VERIFY(contains(picture.detail, "the cache the server sizes estimated"));
    NIBBLER_COMPARE(picture.bars[0].othersBytes, 0.0);
    NIBBLER_COMPARE(picture.kvGib, 16.0);

    // A cache of a set size is the server's figure, as it is.
    MemoryPlan fixed = loaded;
    fixed.kvAuto = false;
    NIBBLER_COMPARE(MemoryView::asIfUnloaded(fixed).kvGib, 1.0);

    // A small share: the cache shrinks as the server would shrink it.
    MemoryPlan small = loaded;
    small.facts.gpuShareBytes = 32.0 * kGiB;
    const MemoryPlan smallUnloaded = MemoryView::asIfUnloaded(small);
    NIBBLER_VERIFY(smallUnloaded.kvGib < 4.0 && smallUnloaded.kvGib >= 1.0);
    // And the needs too big for it do not fit.
    small.facts.gpuShareBytes = 24.0 * kGiB;
    NIBBLER_VERIFY(!MemoryView::picture(small, true).fits);
}

// The resume points the newer servers take with a grown cache: 8 a slot,
// 64 at least, half again with snapshots along long reads, 128 at most,
// stepping down by 16 where the pinned room is short; the older servers'
// 64 or 32 where the rule is not theirs.
NIBBLER_TEST_CASE(theResumePointsFollowTheServersRule)
{
    const MemoryView::SnapshotRule newer{ true, false };
    const MemoryView::SnapshotRule newerStride{ true, true };
    MemoryPlan plan = loadedPlan();
    NIBBLER_COMPARE(plan.slots, 8);
    // 8 slots: 64, as before; with the stride 96.
    NIBBLER_COMPARE(MemoryView::asIfUnloaded(plan).snapshots, 64);
    NIBBLER_COMPARE(MemoryView::asIfUnloaded(plan, newer).snapshots, 64);
    NIBBLER_COMPARE(MemoryView::asIfUnloaded(plan, newerStride).snapshots, 96);
    // The older servers know nothing of the stride's share.
    NIBBLER_COMPARE(MemoryView::asIfUnloaded(plan, { false, true }).snapshots, 64);
    const double each = plan.pinnedSnapshotsBytes / plan.snapshots;
    const MemoryPlan grown = MemoryView::asIfUnloaded(plan, newerStride);
    NIBBLER_VERIFY(near(grown.pinnedSnapshotsBytes, 96 * each));
    NIBBLER_VERIFY(near(grown.pinnedBytes, plan.pinnedBytes - plan.pinnedSnapshotsBytes + 96 * each));
    // 16 slots: 128; 32 slots: 128 still.
    plan.slots = 16;
    NIBBLER_COMPARE(MemoryView::asIfUnloaded(plan, newer).snapshots, 128);
    NIBBLER_COMPARE(MemoryView::asIfUnloaded(plan).snapshots, 64);
    plan.slots = 32;
    NIBBLER_COMPARE(MemoryView::asIfUnloaded(plan, newerStride).snapshots, 128);
    // The picture says the same.
    NIBBLER_COMPARE(MemoryView::picture(plan, true, newer).snapshots, 128);

    // Little pinned room: room for 80 beside the 4 GiB the server keeps
    // free, not for 96. The newer rule steps down to 80; the older takes
    // its 64.
    plan.slots = 16;
    const double rest = plan.pinnedBytes - plan.pinnedSnapshotsBytes;
    plan.facts.sharedGpuBytes = rest + 4.0 * kGiB + 85 * each + 1.0 * kGiB;
    NIBBLER_COMPARE(MemoryView::asIfUnloaded(plan, newer).snapshots, 80);
    NIBBLER_COMPARE(MemoryView::asIfUnloaded(plan).snapshots, 64);
    // Not even room for 48: the 32 of a cache that did not grow.
    plan.facts.sharedGpuBytes = rest + 4.0 * kGiB + 40 * each + 1.0 * kGiB;
    NIBBLER_COMPARE(MemoryView::asIfUnloaded(plan, newer).snapshots, 32);
    NIBBLER_COMPARE(MemoryView::asIfUnloaded(plan).snapshots, 32);

    // A cache set by hand: the newer servers grow the pool for it too,
    // the older ones only for their own.
    MemoryPlan fixed = loadedPlan();
    fixed.kvAuto = false;
    fixed.kvGib = 8.0;
    NIBBLER_COMPARE(MemoryView::asIfUnloaded(fixed, newer).snapshots, 64);
    NIBBLER_COMPARE(MemoryView::asIfUnloaded(fixed).snapshots, 32);
    // One of 4 GiB or less grows nothing.
    fixed.kvGib = 4.0;
    NIBBLER_COMPARE(MemoryView::asIfUnloaded(fixed, newerStride).snapshots, 32);
}

// A server from 0.4.6 that counted the running one as stopped planned as
// with the model not loaded: its plan is taken as it is, nothing
// estimated, and the picture is not one of the model loaded.
NIBBLER_TEST_CASE(aPlanThatCountedTheRunningServerIsTakenAsItIs)
{
    MemoryPlan counted = loadedPlan();
    counted.runningPid = 4242;
    counted.runningCounted = true;
    const MemoryPicture picture = MemoryView::picture(counted, true);
    NIBBLER_VERIFY(!picture.loaded);
    NIBBLER_COMPARE(picture.kvGib, counted.kvGib);
    NIBBLER_COMPARE(picture.verdict, MemoryView::picture(counted, false).verdict);
    // Found but not counted (Linux): still estimated.
    MemoryPlan found = loadedPlan();
    found.runningPid = 4242;
    NIBBLER_VERIFY(MemoryView::picture(found, true).loaded);
    NIBBLER_COMPARE(MemoryView::picture(found, true).kvGib, 16.0);
}

// The difference a change makes, in words.
NIBBLER_TEST_CASE(theDifferenceIsSaidInGb)
{
    MemoryPicture from;
    from.deviceBytes = 40.0 * kGiB;
    from.pinnedBytes = 25.0 * kGiB;
    MemoryPicture to = from;
    to.deviceBytes -= 1.6 * kGiB;
    to.pinnedBytes += 2.3 * kGiB;
    const MemoryView::Delta delta = MemoryView::difference(from, to);
    NIBBLER_VERIFY(near(delta.deviceBytes, -1.6 * kGiB));
    NIBBLER_COMPARE(MemoryView::deltaText(delta), std::string("\xe2\x88\x92" "1.6 GB GPU, +2.3 GB RAM"));
    // Under 0.05 GB is no change.
    to = from;
    to.deviceBytes += 0.01 * kGiB;
    NIBBLER_COMPARE(MemoryView::deltaText(MemoryView::difference(from, to)), std::string());
    to.pinnedBytes += 8.0 * kGiB;
    NIBBLER_COMPARE(MemoryView::deltaText(MemoryView::difference(from, to)), std::string("+8.0 GB RAM"));
    NIBBLER_COMPARE(MemoryView::gb(1717986918.4), std::string("1.6 GB"));
}

// The n-gram table on the SSD (--ngram-ssd): its 19.07 GiB leave the
// pinned tables, and its page cache (hostNgramCache) is plain RAM -- no
// part of the pinned bar, which is what the GPU can map, but said beside
// it, and counted in the RAM a change makes; on unified memory a part of
// the one bar.
NIBBLER_TEST_CASE(theNgramPageCacheIsPlainRam)
{
    const double ngramTable = 19.07 * kGiB;
    const auto onSsd = [&](const char* source) {
        std::string json = source;
        const std::string tables = "\"pinnedTables\":21751857152.0,";
        json.replace(json.find(tables), tables.size(),
                     "\"pinnedTables\":" + std::to_string(21751857152.0 - ngramTable) + ",");
        const std::string pinned = "\"pinned\":26930774016.0,";
        json.replace(json.find(pinned), pinned.size(),
                     "\"pinned\":" + std::to_string(26930774016.0 - ngramTable) + ",");
        const std::string buffers = "\"pinnedBuffers\":184549376.0";
        json.replace(json.find(buffers), buffers.size(), buffers + ",\"hostNgramCache\":1073741824");
        return parsed(json.c_str());
    };

    const MemoryPlan plan = onSsd(kPlanOk);
    NIBBLER_COMPARE(plan.hostNgramCacheBytes, kGiB);
    const MemoryPicture picture = MemoryView::picture(plan);
    NIBBLER_VERIFY(picture.fits);
    NIBBLER_COMPARE(picture.plainBytes, kGiB);
    const MemoryBarModel& ram = picture.bars[1];
    NIBBLER_VERIFY(part(ram, "N-gram page cache") == nullptr);
    NIBBLER_VERIFY(near(part(ram, "Model tables")->bytes, 21751857152.0 - ngramTable, 1.0));
    NIBBLER_VERIFY(near(ram.needBytes(), 26930774016.0 - ngramTable, 1.0));
    NIBBLER_VERIFY(contains(picture.detail, "Left free after loading"));
    NIBBLER_VERIFY(contains(picture.detail, "The n-gram table's page cache takes 1.0 GB of "));
    NIBBLER_VERIFY(contains(picture.detail, " besides, not pinned."));

    // The table in memory: no page cache, nothing said of it.
    const MemoryPicture before = MemoryView::picture(parsed(kPlanOk));
    NIBBLER_COMPARE(before.plainBytes, 0.0);
    NIBBLER_VERIFY(!contains(before.detail, "page cache"));
    // The change: about 18 GB less RAM, the GPU's memory as it was.
    const MemoryView::Delta delta = MemoryView::difference(before, picture);
    NIBBLER_VERIFY(near(delta.pinnedBytes, -ngramTable + kGiB, 1.0));
    NIBBLER_COMPARE(MemoryView::deltaText(delta), std::string("\xe2\x88\x92" "18.1 GB RAM"));

    // Unified memory: the cache is a part of the one bar.
    const MemoryPicture unified = MemoryView::picture(onSsd(kPlanUnified));
    NIBBLER_COMPARE(unified.bars.size(), size_t(1));
    NIBBLER_COMPARE(part(unified.bars[0], "N-gram page cache")->bytes, kGiB);
    NIBBLER_VERIFY(near(unified.bars[0].needBytes(), 45043726950.4 + 26930774016.0 - ngramTable + kGiB, 1.0));
    NIBBLER_VERIFY(!contains(unified.detail, "page cache"));
}

// Changes within the wait are taken together: three requests in a row
// are one round of plans, of the last.
NIBBLER_TEST_CASE(requestsAreTakenTogether)
{
    FakeRunner fake;
    fake.answer = planFor;
    MemoryPreview preview;
    preview.setDelayMs(60);
    for (const int ctx : { 4096, 8192, 16384 }) {
        MemoryPreview::Request request;
        request.saved.ctx = 196608;
        request.form.ctx = ctx;
        request.run = fake.runner();
        preview.request(request);
        MainThread::drain();
        Timer::tick();
    }
    NIBBLER_VERIFY(preview.busy());
    NIBBLER_VERIFY(waitFor([&] { return !preview.busy(); }));
    // The form's plan and the saved one's: two runs, the last form's.
    NIBBLER_COMPARE(fake.calls->load(), 2);
    NIBBLER_COMPARE(fake.contexts->front(), 16384);
    NIBBLER_VERIFY(preview.formPlan() && preview.formPlan()->contextTokens == 16384);
    NIBBLER_VERIFY(preview.savedPlan() && preview.savedPlan()->contextTokens == 196608);
    NIBBLER_VERIFY(preview.formCurrent());
    NIBBLER_COMPARE(preview.runs(), 2);
}

// The n-gram table on the SSD and its page cache's size are part of what
// a plan is had for: a form that differs from the saved settings in them
// alone is a plan of its own.
NIBBLER_TEST_CASE(theNgramTableOnTheSsdIsAPlanOfItsOwn)
{
    FakeRunner fake;
    fake.answer = [](const ServerSettings& settings) {
        MemoryPlan plan = parsed(kPlanOk);
        plan.hostNgramCacheBytes = settings.ngramSsd ? settings.ngramCacheMib.value_or(1024) * 1048576.0 : 0.0;
        return plan;
    };
    for (const std::optional<int> mib : { std::optional<int>(), std::optional<int>(2048) }) {
        NIBBLER_DATA_ROW(mib ? std::to_string(*mib) : std::string("default"));
        fake.calls->store(0);
        MemoryPreview preview;
        preview.setDelayMs(10);
        MemoryPreview::Request request;
        request.options = ServerOptions::parseHelp("  --plan\n  --ngram-ssd\n  --ngram-cache-mib N\n");
        request.form.ngramSsd = true;
        request.form.ngramCacheMib = mib;
        request.run = fake.runner();
        preview.request(request);
        NIBBLER_VERIFY(waitFor([&] { return !preview.busy(); }));
        NIBBLER_COMPARE(fake.calls->load(), 2);
        NIBBLER_VERIFY(preview.formPlan() && preview.savedPlan());
        NIBBLER_COMPARE(preview.formPlan()->hostNgramCacheBytes, mib.value_or(1024) * 1048576.0);
        NIBBLER_COMPARE(preview.savedPlan()->hostNgramCacheBytes, 0.0);
    }
}

// The bits the n-gram table is kept in are part of what a plan is had for.
NIBBLER_TEST_CASE(theNgramTablesBitsAreAPlanOfTheirOwn)
{
    FakeRunner fake;
    fake.answer = [](const ServerSettings& settings) {
        MemoryPlan plan = parsed(kPlanOk);
        plan.pinnedTablesBytes = settings.ngramBits;
        return plan;
    };
    for (const int bits : { 5, 4 }) {
        NIBBLER_DATA_ROW(std::to_string(bits));
        fake.calls->store(0);
        MemoryPreview preview;
        preview.setDelayMs(10);
        MemoryPreview::Request request;
        request.options = ServerOptions::parseHelp("  --plan\n  --ngram-ssd\n  --ngram-bits N\n");
        request.form.ngramBits = bits;
        request.run = fake.runner();
        preview.request(request);
        NIBBLER_VERIFY(waitFor([&] { return !preview.busy(); }));
        NIBBLER_COMPARE(fake.calls->load(), 2);
        NIBBLER_VERIFY(preview.formPlan() && preview.savedPlan());
        NIBBLER_COMPARE(preview.formPlan()->pinnedTablesBytes, static_cast<double>(bits));
        NIBBLER_COMPARE(preview.savedPlan()->pinnedTablesBytes, 8.0);
    }
}

// The kept conversations' folder (read back through a host tier), its
// size and the cache on demand are part of what a plan is had for: a form
// that differs from the saved settings in one of them alone is a plan of
// its own.
NIBBLER_TEST_CASE(theKeptConversationsAndTheCacheOnDemandArePlansOfTheirOwn)
{
    FakeRunner fake;
    fake.answer = [](const ServerSettings& settings) {
        MemoryPlan plan = parsed(kPlanOk);
        plan.pinnedHostTierBytes = settings.kvDiskDir.empty() ? 0.0 : 2.0 * kGiB;
        return plan;
    };
    const ServerOptions options = ServerOptions::parseHelp(
        "  --plan\n  --kv-disk-dir DIR\n  --kv-disk-gib G\n  --kv-on-demand\n");
    struct Case {
        const char* name;
        std::function<void(ServerSettings&)> both;
        std::function<void(ServerSettings&)> form;
    };
    const auto nothing = [](ServerSettings&) {};
    const auto kept = [](ServerSettings& s) { s.kvDiskDir = "C:/Data/Nibbler/kv-disk"; };
    const Case cases[] = {
        { "the folder", nothing, kept },
        { "its size", kept, [](ServerSettings& s) { s.kvDiskGib = 16; } },
        { "the cache on demand", nothing, [](ServerSettings& s) { s.kvOnDemand = true; } },
    };
    for (const Case& c : cases) {
        NIBBLER_DATA_ROW(c.name);
        fake.calls->store(0);
        MemoryPreview preview;
        preview.setDelayMs(10);
        MemoryPreview::Request request;
        request.options = options;
        c.both(request.saved);
        c.both(request.form);
        c.form(request.form);
        request.run = fake.runner();
        preview.request(request);
        NIBBLER_VERIFY(waitFor([&] { return !preview.busy(); }));
        NIBBLER_COMPARE(fake.calls->load(), 2);
        NIBBLER_VERIFY(preview.formPlan() && preview.savedPlan());
        NIBBLER_COMPARE(preview.formPlan()->pinnedHostTierBytes,
                        request.form.kvDiskDir.empty() ? 0.0 : 2.0 * kGiB);
    }
}

// Ultra mode and its 16-bit linear-attention state change the memory of
// the slots and the resume points: a form that differs from the saved
// settings in Ultra mode, or in the state under it, is a plan of its own.
// The state off without Ultra mode is passed as nothing, and an
// acceptance takes no memory: a form that differs in one of them alone has
// the saved settings' plan, run once.
NIBBLER_TEST_CASE(ultraModeAndTheStateArePlansOfTheirOwn)
{
    FakeRunner fake;
    fake.answer = planFor;
    const ServerOptions options = ServerOptions::parseHelp(
        "  --plan\n  --ultra\n  --ultra-accept K,A\n  --gdn16\n  (default off; --no-gdn16)\n");
    NIBBLER_VERIFY(options.supports("--no-gdn16") && options.supports("--ultra-accept"));
    struct Case {
        const char* name;
        // Both the saved settings and the form get `both`, the form `form`.
        std::function<void(ServerSettings&)> both;
        std::function<void(ServerSettings&)> form;
        int runs;
    };
    const auto nothing = [](ServerSettings&) {};
    const auto ultraOn = [](ServerSettings& s) { s.ultra = true; };
    const Case cases[] = {
        { "ultra", nothing, ultraOn, 2 },
        { "the state off under Ultra mode", ultraOn,
          [](ServerSettings& s) { s.setUltraPart(UltraPart::State16, false); }, 2 },
        { "the state off without Ultra mode", nothing,
          [](ServerSettings& s) { s.setUltraPart(UltraPart::State16, false); }, 1 },
        { "an acceptance off under Ultra mode", ultraOn,
          [](ServerSettings& s) { s.setUltraPart(UltraPart::GreedyAcceptance, false); }, 1 },
    };
    for (const Case& c : cases) {
        NIBBLER_DATA_ROW(c.name);
        fake.calls->store(0);
        MemoryPreview preview;
        preview.setDelayMs(10);
        MemoryPreview::Request request;
        request.options = options;
        c.both(request.saved);
        c.both(request.form);
        c.form(request.form);
        request.run = fake.runner();
        preview.request(request);
        NIBBLER_VERIFY(waitFor([&] { return !preview.busy(); }));
        NIBBLER_COMPARE(fake.calls->load(), c.runs);
        NIBBLER_VERIFY(preview.formPlan() && preview.savedPlan());
        NIBBLER_VERIFY(preview.formCurrent());
    }
}

// A newer request waits for the plan that runs (one at a time) and
// replaces one that waited; the older form's plan is shown meanwhile, not
// as the newer one's.
NIBBLER_TEST_CASE(aNewerRequestWaitsForTheOneRunning)
{
    FakeRunner fake;
    fake.answer = planFor;
    fake.delayMs = 150;
    MemoryPreview preview;
    preview.setDelayMs(0);
    MemoryPreview::Request first;
    first.form.ctx = 4096;
    first.saved.ctx = 196608;
    first.run = fake.runner();
    preview.request(first);
    // Running its first plan.
    NIBBLER_VERIFY(waitFor([&] { return fake.calls->load() == 1; }));
    MemoryPreview::Request second = first;
    second.form.ctx = 16384;
    preview.request(second);
    MemoryPreview::Request third = first;
    third.form.ctx = 32768;
    preview.request(third);
    // The first form's plan comes, shown while the newest is to come.
    NIBBLER_VERIFY(waitFor([&] { return preview.formPlan().has_value(); }));
    NIBBLER_COMPARE(preview.formPlan()->contextTokens, int64_t(4096));
    NIBBLER_VERIFY(!preview.formCurrent());
    NIBBLER_VERIFY(waitFor([&] { return !preview.busy(); }, 8000));
    NIBBLER_COMPARE(fake.cancelledRuns->load(), 0);
    NIBBLER_VERIFY(preview.formPlan() && preview.formPlan()->contextTokens == 32768);
    NIBBLER_VERIFY(preview.formCurrent());
    // The first's two, then the newest form's (its saved plan was kept);
    // the second, replaced while it waited, never ran.
    NIBBLER_COMPARE(fake.calls->load(), 3);
    NIBBLER_VERIFY(*fake.contexts == std::vector<int>({ 4096, 196608, 32768 }));

    // Asked again: kept, nothing run.
    preview.request(third);
    NIBBLER_VERIFY(waitFor([&] { return !preview.busy(); }));
    NIBBLER_COMPARE(fake.calls->load(), 3);
    NIBBLER_VERIFY(preview.formCurrent());

    // A plan that could not be had says why; clear() drops everything.
    MemoryPreview::Request failing = third;
    failing.form.ctx = 65536;
    failing.run = [](const ServerSettings&, const std::vector<std::string>&, std::string* error,
                     const std::function<bool()>&) {
        *error = "the server did not answer";
        return std::optional<MemoryPlan>();
    };
    preview.request(failing);
    NIBBLER_VERIFY(waitFor([&] { return !preview.busy(); }));
    NIBBLER_COMPARE(preview.error(), std::string("the server did not answer"));
    NIBBLER_VERIFY(!preview.formCurrent());
    preview.clear();
    NIBBLER_VERIFY(!preview.formPlan() && !preview.savedPlan());
}

// A slider dragged on and on: a change every 15 ms, never a pause. The
// plans follow it while it moves -- a wait begun anew by each change
// would ask nothing until it stops -- and the last value is the last plan.
NIBBLER_TEST_CASE(aDragIsFollowedAsItMoves)
{
    FakeRunner fake;
    fake.answer = planFor;
    fake.delayMs = 80;
    MemoryPreview preview;
    preview.setDelayMs(120);
    MemoryPreview::Request request;
    request.saved.ctx = 196608;
    request.run = fake.runner();
    int ctx = 4096;
    int shownWhileMoving = 0;
    int64_t lastShown = 0;
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(900);
    while (std::chrono::steady_clock::now() < until) {
        ctx += 4096;
        request.form.ctx = ctx;
        preview.request(request);
        const auto next = std::chrono::steady_clock::now() + std::chrono::milliseconds(15);
        while (std::chrono::steady_clock::now() < next) {
            MainThread::drain();
            Timer::tick();
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        if (preview.formPlan() && preview.formPlan()->contextTokens != lastShown) {
            lastShown = preview.formPlan()->contextTokens;
            ++shownWhileMoving;
        }
    }
    const int ranWhileMoving = fake.calls->load();
    NIBBLER_VERIFY(waitFor([&] { return !preview.busy(); }));
    // Plans of several values came while it moved; one at a time, so
    // never one for each change (60 changes).
    NIBBLER_VERIFY(ranWhileMoving >= 4);
    NIBBLER_VERIFY(shownWhileMoving >= 3);
    NIBBLER_VERIFY(fake.calls->load() < 20);
    NIBBLER_VERIFY(preview.formPlan() && preview.formPlan()->contextTokens == ctx);
    NIBBLER_VERIFY(preview.formCurrent());
    NIBBLER_COMPARE(fake.cancelledRuns->load(), 0);
}

// The preview's owner can go while a plan runs: the thread is waited for,
// its plan cancelled, nothing posted after.
NIBBLER_TEST_CASE(thePreviewCanGoWhileAPlanRuns)
{
    FakeRunner fake;
    fake.answer = planFor;
    fake.delayMs = 2000;
    const auto began = std::chrono::steady_clock::now();
    {
        MemoryPreview preview;
        preview.setDelayMs(0);
        MemoryPreview::Request request;
        request.run = fake.runner();
        preview.request(request);
        NIBBLER_VERIFY(waitFor([&] { return fake.calls->load() == 1; }));
    }
    MainThread::drain();
    NIBBLER_VERIFY(std::chrono::steady_clock::now() - began < std::chrono::milliseconds(1500));
    NIBBLER_COMPARE(fake.cancelledRuns->load(), 1);
}



// Newer servers name finer parts: read where named, below zero where not;
// the bars show the tables on the GPU and the cache's own figure.
NIBBLER_TEST_CASE(finerPartsAreUsedWhereNamed)
{
    NIBBLER_VERIFY(parsed(kPlanOk).engineSlotsBytes < 0);
    NIBBLER_VERIFY(parsed(kPlanOk).deviceTablesBytes < 0);
    const MemoryPlan plan = parsed(
        R"({"ok":true,"system":{"gpuShare":68719476736,"sharedGpuMemory":49905668096},)"
        R"("need":{"device":66571993088,"deviceWeights":45041132544,"deviceEngine":20036464640,)"
        R"("deviceVision":1717986918.4,"deviceTables":21751857152,"engineRows":100000000,)"
        R"("enginePrompt":1073741824,"engineSlots":644245094.4,"engineDrafter":200000000,)"
        R"("engineKvPool":17179869184,"engineKey16":858993459.2,"engineOther":1,)"
        R"("pinned":5000000000,"pinnedTables":0,"pinnedSnapshots":4994367488,"pinnedHostTier":0,)"
        R"("pinnedBuffers":5632512},"plan":{"kvGib":16,"kvAuto":true,"kvTokens":789504,"snapshots":64}})");
    NIBBLER_COMPARE(plan.deviceTablesBytes, 21751857152.0);
    NIBBLER_COMPARE(plan.engineSlotsBytes, 644245094.4);
    NIBBLER_COMPARE(plan.engineKvPoolBytes, 17179869184.0);
    NIBBLER_COMPARE(plan.engineOtherBytes, 1.0);

    const MemoryPicture picture = MemoryView::picture(plan);
    const MemoryBarModel& gpu = picture.bars[0];
    NIBBLER_VERIFY(part(gpu, "Model tables") && part(gpu, "Model tables")->bytes == 21751857152.0);
    // deviceWeights holds the tables, as the server counts them: the model's
    // part is the rest, so nothing is counted twice.
    NIBBLER_COMPARE(part(gpu, "Model")->bytes, 23289275392.0);
    NIBBLER_COMPARE(part(gpu, "Conversation cache")->bytes, 17179869184.0);

    // The lines under the settings: each its part, where named.
    using MemoryView::MemoryCost;
    NIBBLER_COMPARE(MemoryView::costText(plan, MemoryCost::Context), std::string("Takes 16.6 GB of GPU memory"));
    NIBBLER_COMPARE(MemoryView::costText(plan, MemoryCost::Slots), std::string("Takes 0.6 GB of GPU memory"));
    NIBBLER_COMPARE(MemoryView::costText(plan, MemoryCost::ConversationCache),
                    std::string("Takes 16.0 GB of GPU memory"));
    NIBBLER_COMPARE(MemoryView::costText(plan, MemoryCost::Key16), std::string("Takes 0.8 GB of GPU memory"));
    NIBBLER_COMPARE(MemoryView::costText(plan, MemoryCost::Drafter), std::string("Takes 0.2 GB of GPU memory"));
    NIBBLER_COMPARE(MemoryView::costText(plan, MemoryCost::Tables), std::string("Takes 20.3 GB of GPU memory"));
    NIBBLER_COMPARE(MemoryView::costText(plan, MemoryCost::Snapshots), std::string("Takes 4.7 GB of RAM"));
    NIBBLER_COMPARE(MemoryView::costText(plan, MemoryCost::Pictures), std::string("Takes 1.6 GB of GPU memory"));
    // Under 0.05 GB, or nothing: no line.
    NIBBLER_COMPARE(MemoryView::costText(plan, MemoryCost::HostTier), std::string());
    NIBBLER_COMPARE(MemoryView::costText(plan, MemoryCost::PicturesPinned),
                    std::string("Takes 1.6 GB of GPU memory"));
    // A part not named, and a plan without parts: no line either.
    NIBBLER_COMPARE(MemoryView::costText(parsed(kPlanOk), MemoryCost::Slots), std::string());
    MemoryPlan bare = plan;
    bare.hasParts = false;
    NIBBLER_COMPARE(MemoryView::costText(bare, MemoryCost::Pictures), std::string());
    // What the requests beyond the first take, each with a cache of its
    // own: three quarters of the caches and states of four, nothing of one.
    MemoryPlan several = plan;
    several.slots = 4;
    several.engineKvPoolBytes = 4.0 * MemoryView::kGiB;
    several.engineSlotsBytes = 0.4 * MemoryView::kGiB;
    NIBBLER_COMPARE(MemoryView::costText(several, MemoryCost::MoreRequests), std::string("Takes 3.3 GB of GPU memory"));
    several.slots = 1;
    NIBBLER_COMPARE(MemoryView::costText(several, MemoryCost::MoreRequests), std::string());
    // Both memories, and one memory.
    MemoryPlan pinned = plan;
    pinned.pinnedBuffersBytes = 0.5 * MemoryView::kGiB;
    NIBBLER_COMPARE(MemoryView::costText(pinned, MemoryCost::PicturesPinned),
                    std::string("Takes 1.6 GB of GPU memory and 0.5 GB of RAM"));
    pinned.unified = true;
    NIBBLER_COMPARE(MemoryView::costText(pinned, MemoryCost::PicturesPinned), std::string("Takes 2.1 GB of memory"));
}

// With the model loaded, the cache's size of a plan made with nothing
// loaded passed: it stands, the verdict is the needs against the whole
// memory, not the dry run's.
NIBBLER_TEST_CASE(aPassedCacheStandsWithTheModelLoaded)
{
    MemoryPlan plan = parsed(kPlanOk);
    // The dry run beside a running server: "not enough", 8 resume points.
    plan.ok = false;
    plan.error = "Not enough GPU memory: only 17.5 GiB of the 64.0 GiB share are free.";
    plan.kvGib = 12.0;
    plan.kvAuto = true;
    plan.kvFromUnloaded = true;
    const MemoryPlan unloaded = MemoryView::asIfUnloaded(plan);
    NIBBLER_COMPARE(unloaded.kvGib, 12.0);
    const MemoryPicture picture = MemoryView::picture(plan, true);
    NIBBLER_COMPARE(picture.verdict, std::string("With the model loaded"));
    // A share of the one memory; on x64 the GPU's own.
    NIBBLER_VERIFY(contains(picture.detail, Machine::kX64 ? "of the GPU's 64.0 GB and " : "of the GPU's 64.0 GB share"));
    NIBBLER_VERIFY(contains(picture.detail, "not with what is free now"));
    NIBBLER_VERIFY(!contains(picture.detail, "17.5"));
    NIBBLER_VERIFY(!contains(picture.detail, "estimated"));
}
