#define NIBBLER_TEST_SUITE "TestMemoryPreview"
#include "NibblerTest.h"

#include "FakeInstallation.h"

#include "app/MemoryPreview.h"

#include <atomic>
#include <memory>

using namespace nibbler;
using nibbler::test::contains;
using nibbler::test::waitFor;

namespace {

constexpr double kGiB = MemoryView::kGiB;

// 64 GB of the GPU's, 60 of the system's.
MemoryFacts split()
{
    MemoryFacts facts;
    facts.installedBytes = 128 * kGiB;
    facts.gpuBytes = 64 * kGiB;
    facts.ramBytes = 60 * kGiB;
    facts.mappableBytes = 45 * kGiB;
    return facts;
}

MemoryFacts shared()
{
    MemoryFacts facts;
    facts.installedBytes = facts.ramBytes = 120 * kGiB;
    facts.unified = true;
    return facts;
}

ModelPlan plan(double fixed, double least, double want, double pinned)
{
    ModelPlan plan;
    plan.model = "first";
    plan.deviceFixed = fixed * kGiB;
    plan.poolMin = least * kGiB;
    plan.poolWant = want * kGiB;
    plan.poolPerToken = 100 * 1024;
    plan.pinned = pinned * kGiB;
    return plan;
}

ServerSettings asking(int context)
{
    ServerSettings settings;
    settings.models = { { .name = "first", .dir = "D:/first", .kernel = "first" } };
    settings.models.front().options["context"] = std::to_string(context);
    return settings;
}

// Stands in for the server: a plan whose fixed part is the context asked
// for, after `ms`.
struct Runs
{
    std::atomic<int> count { 0 };
    std::atomic<int> ms { 0 };

    MemoryPreview::Runner runner()
    {
        return [this](const ServerLayout&, const ServerSettings& settings, std::string* error,
                      const std::function<bool()>& cancelled) -> std::optional<ModelPlan> {
            ++count;
            const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
            while (std::chrono::steady_clock::now() < end && !cancelled())
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            const std::string context = settings.models.front().options.at("context");
            if (context == "0") {
                *error = "no context";
                return std::nullopt;
            }
            ModelPlan plan;
            plan.deviceFixed = std::stod(context);
            return plan;
        };
    }
};

} // namespace

NIBBLER_TEST_CASE(aPlanThatFitsIsTwoBars)
{
    const MemoryPicture picture = MemoryView::picture(plan(30, 2, 10, 20), split());
    NIBBLER_VERIFY(picture.fits);
    NIBBLER_COMPARE(picture.verdict, "Fits this PC");
    NIBBLER_COMPARE(picture.detail, "");
    NIBBLER_COMPARE(picture.bars.size(), 2u);
    NIBBLER_COMPARE(picture.bars[0].title, "GPU memory");
    NIBBLER_COMPARE(picture.bars[0].needBytes(), 40 * kGiB);
    NIBBLER_COMPARE(picture.bars[0].freeBytes(), 24 * kGiB);
    NIBBLER_COMPARE(picture.bars[1].needBytes(), 20 * kGiB);
    NIBBLER_COMPARE(MemoryView::needText(plan(30, 2, 10, 20), split()), "40.0 GB of GPU memory and 20.0 GB of RAM");
}

NIBBLER_TEST_CASE(sharedMemoryIsOneBar)
{
    const MemoryPicture picture = MemoryView::picture(plan(30, 2, 10, 20), shared());
    NIBBLER_VERIFY(picture.fits);
    NIBBLER_COMPARE(picture.bars.size(), 1u);
    NIBBLER_COMPARE(picture.bars[0].parts.size(), 3u);
    NIBBLER_COMPARE(picture.bars[0].needBytes(), 60 * kGiB);
    NIBBLER_COMPARE(MemoryView::needText(plan(30, 2, 10, 20), shared()), "60.0 GB of memory");
}

// The rest of the GPU's memory is theirs, and how many tokens that holds is
// said.
NIBBLER_TEST_CASE(conversationsMakeDoWithLess)
{
    const MemoryPicture picture = MemoryView::picture(plan(50, 2, 30, 0), split());
    NIBBLER_VERIFY(picture.fits);
    NIBBLER_COMPARE(picture.bars.size(), 1u);
    NIBBLER_COMPARE(picture.bars[0].freeBytes(), 0.0);
    NIBBLER_VERIFY(contains(picture.detail, "about 146,000 tokens"));
}

NIBBLER_TEST_CASE(aPlanThatDoesNotFitSaysWhy)
{
    MemoryPicture picture = MemoryView::picture(plan(63, 2, 30, 0), split());
    NIBBLER_VERIFY(!picture.fits);
    NIBBLER_COMPARE(picture.detail, "It takes at least 65.0 GB of GPU memory; this PC has 64.0 GB.");
    picture = MemoryView::picture(plan(100, 2, 30, 20), shared());
    NIBBLER_VERIFY(!picture.fits);
    NIBBLER_COMPARE(picture.detail, "It takes at least 122.0 GB of memory; this PC has 120.0 GB.");
    picture = MemoryView::picture(plan(30, 2, 10, 50), split());
    NIBBLER_VERIFY(!picture.fits);
    NIBBLER_VERIFY(contains(picture.detail, "the GPU can use 45.0 GB of it"));
    ModelPlan wrong;
    wrong.error = "D:/first has no config.json";
    picture = MemoryView::picture(wrong, split());
    NIBBLER_VERIFY(!picture.fits && picture.bars.empty());
    NIBBLER_COMPARE(picture.detail, wrong.error);
}

NIBBLER_TEST_CASE(theDifferenceIsSaidInGb)
{
    NIBBLER_COMPARE(MemoryView::deltaText(plan(30, 1, 10, 20), plan(28, 1, 10.4, 22.3), false), "-1.6 GB GPU, +2.3 GB RAM");
    NIBBLER_COMPARE(MemoryView::deltaText(plan(30, 1, 10, 20), plan(28, 1, 10.4, 22.3), true), "+0.7 GB memory");
    NIBBLER_COMPARE(MemoryView::deltaText(plan(30, 1, 10, 20), plan(30, 1, 10.01, 20), false), "");
}

// Several changes at once are one plan, that of the last; one that cannot
// be had says why and leaves the last one to be seen.
NIBBLER_TEST_CASE(theLastChangeIsPlanned)
{
    Runs runs;
    MemoryPreview preview;
    preview.setRunner(runs.runner());
    preview.setDelayMs(20);
    for (const int context : { 1, 2, 3 })
        preview.request(ServerLayout("X:/server"), asking(context));
    NIBBLER_VERIFY(preview.busy());
    NIBBLER_VERIFY(waitFor([&] { return !preview.busy(); }));
    NIBBLER_COMPARE(runs.count.load(), 1);
    NIBBLER_COMPARE(preview.plan()->deviceFixed, 3.0);

    preview.request(ServerLayout("X:/server"), asking(3));
    NIBBLER_VERIFY(!preview.busy());

    preview.request(ServerLayout("X:/server"), asking(0));
    NIBBLER_VERIFY(waitFor([&] { return !preview.busy(); }));
    NIBBLER_COMPARE(preview.error(), "no context");
    NIBBLER_COMPARE(preview.plan()->deviceFixed, 3.0);
}

// A slider dragged on and on: plans come while it moves, and the last one
// is of where it stopped.
NIBBLER_TEST_CASE(aDragIsFollowedAsItMoves)
{
    Runs runs;
    runs.ms = 10;
    MemoryPreview preview;
    preview.setRunner(runs.runner());
    preview.setDelayMs(20);
    int seen = 0;
    preview.changed.connect(&preview, [&] { ++seen; });
    for (int context = 1; context <= 40; ++context) {
        preview.request(ServerLayout("X:/server"), asking(context));
        waitFor([] { return false; }, 10);
    }
    NIBBLER_VERIFY(seen > 1);
    NIBBLER_VERIFY(waitFor([&] { return !preview.busy(); }));
    NIBBLER_COMPARE(preview.plan()->deviceFixed, 40.0);
    NIBBLER_VERIFY(runs.count.load() < 40);
}

NIBBLER_TEST_CASE(thePreviewCanGoWhileAPlanRuns)
{
    Runs runs;
    runs.ms = 5000;
    auto preview = std::make_unique<MemoryPreview>();
    preview->setRunner(runs.runner());
    preview->setDelayMs(0);
    preview->request(ServerLayout("X:/server"), asking(1));
    NIBBLER_VERIFY(waitFor([&] { return runs.count.load() == 1; }));
    const auto began = std::chrono::steady_clock::now();
    preview.reset();
    NIBBLER_VERIFY(std::chrono::steady_clock::now() - began < std::chrono::seconds(2));
    MainThread::drain();
}
