#define NIBBLER_TEST_SUITE "TestServerMemory"
#include "NibblerTest.h"
#include "TempDir.h"

#include "core/utils/Paths.h"
#include "core/utils/StringUtils.h"
#include "core/utils/WideString.h"
#include "server/ConsoleProgram.h"
#include "server/ServerCommand.h"
#include "server/ServerMemory.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <optional>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <cstdlib>
#endif

using namespace nibbler;
using nibbler::test::TempDir;
using Status = PcCheckItem::Status;

// What the server needs of this PC's memory, and whether it has it, on
// made-up PCs: the laptop with a 64 GB share, and a 128 GB laptop of the
// same class whose server did not start with a 96 GB share (17.5 of 30.5
// GB free for Windows) and with an 80 GB share (46.5 GB for Windows) as it
// chose 64 snapshots; and the server's dry run (--plan), read from its
// answer and from the stand-in server. On Linux (the DGX Spark: one
// memory, no share) the check of what is free now, from /proc/meminfo's
// text.

namespace {

constexpr double kGiB = 1024.0 * 1024.0 * 1024.0;

bool contains(const std::string& text, const std::string& part)
{
    return text.find(part) != std::string::npos;
}

#ifdef _WIN32
void setVariable(const char* name, const char* value)
{
    SetEnvironmentVariableW(toWide(name).c_str(), value ? toWide(value).c_str() : nullptr);
}
#else
void setVariable(const char* name, const char* value)
{
    if (value)
        setenv(name, value, 1);
    else
        unsetenv(name);
}

// /proc/meminfo of a DGX Spark (128 GB, 119.7 GiB for Linux), with 100 GiB
// available, trimmed to the lines around the two that count.
const char* const kSparkMeminfo =
    "MemTotal:       125515776 kB\n"
    "MemFree:        101234560 kB\n"
    "MemAvailable:   104857600 kB\n"
    "Buffers:          123456 kB\n"
    "Cached:          3456789 kB\n"
    "SwapTotal:             0 kB\n"
    "HugePages_Total:       0\n"
    "Hugepagesize:       2048 kB\n";

// The same machine with another model server holding 80 GiB.
const char* const kBusyMeminfo =
    "MemTotal:       125515776 kB\n"
    "MemFree:         18874368 kB\n"
    "MemAvailable:    20971520 kB\n";
#endif

// The laptop this is made for, 2026-12-18: 64 GB share, Windows 62.5 GB,
// 50 free, the GPU maps 46.5 GB of it (three quarters).
MemoryFacts laptop64()
{
    MemoryFacts m;
    m.installedBytes = 128 * kGiB;
    m.gpuShareBytes = 64 * kGiB;
    m.windowsBytes = 62.48 * kGiB;
    m.windowsFreeBytes = 50 * kGiB;
    m.sharedGpuBytes = 46.48 * kGiB;
    return m;
}

// The reporting laptop with a 96 GB share. The GPU's mappable part was not
// reported: half of Windows' memory, Windows' default, which also fits
// what was seen at 80 GB.
MemoryFacts share96()
{
    MemoryFacts m;
    m.installedBytes = 128 * kGiB;
    m.gpuShareBytes = 95.99 * kGiB;
    m.windowsBytes = 30.5 * kGiB;
    m.windowsFreeBytes = 17.5 * kGiB;
    m.sharedGpuBytes = 30.5 / 2 * kGiB;
    return m;
}

// The same laptop with the share lowered: the slider at 62.5 %, the share
// Windows applied 79.99 GB.
MemoryFacts share80()
{
    MemoryFacts m;
    m.installedBytes = 128 * kGiB;
    m.gpuShareBytes = 79.99 * kGiB;
    m.windowsBytes = 46.5 * kGiB;
    m.windowsFreeBytes = 38 * kGiB;
    m.sharedGpuBytes = 46.5 / 2 * kGiB;
    return m;
}

ServerOptions server042()
{
    return ServerOptions::parseHelp("  --port N\n  --kv-gib G\n  --ctx N\n  --slots N\n  --no-prompt-k4x2\n");
}

ServerOptions serverWithPlan()
{
    return ServerOptions::parseHelp("  --port N\n  --kv-gib G\n  --ctx N\n  --slots N\n  --plan\n");
}

// The real server's answer on the laptop (2026-12-18, its defaults).
const char* kPlanOk =
    R"({"format":1,"ok":true,"error":"","system":{"gpuShare":68704796672,"gpuShareUsed":1437921280,)"
    R"("sharedGpuMemory":49905668096,"sharedGpuMemoryUsed":90771456,"ramTotal":67085537280,"ramFree":53556969472,)"
    R"("ramInstalled":137438953472},"need":{"device":45043726950.4,"deviceWeights":23289275392.0,)"
    R"("deviceEngine":20036464640.0,"deviceVision":1717986918.4,"pinned":26930774016.0,"pinnedTables":21751857152.0,)"
    R"("pinnedSnapshots":4994367488.0,"pinnedHostTier":0.0,"pinnedBuffers":184549376.0,"freeShare":65548888473.6,)"
    R"("pinnedRoom":49814896640.0},"plan":{"kvGib":16.0,"kvAuto":true,"kvTokens":789504,"snapshots":64,)"
    R"("snapshotsAuto":true,"context":524288,"slots":8,"why":"KV pool 16.00 GiB auto"},)"
    R"("advice":{"minShareGb":32,"maxShareGb":88,"installedGib":128.0,"text":""}})";

// A refusal, as the server writes it for the 96 GB share.
const char* kPlanNo =
    R"({"format":1,"ok":false,"error":"not enough memory that the GPU can map for the model: it keeps 22.9 GiB )"
    R"(in pinned Windows memory. Give the GPU a smaller memory share: at most 80 GB","system":{"gpuShare":103068)"
    R"(5196,"sharedGpuMemory":16374562816,"ramTotal":32749125632,"ramFree":18790481920,"ramInstalled":137438953472},)"
    R"("need":{"device":45043726950.4,"pinned":24159191040},"plan":{"kvGib":16.0,"kvAuto":true,"kvTokens":789504,)"
    R"("snapshots":8},"advice":{"minShareGb":32,"maxShareGb":80,"installedGib":128.0,"text":"Give the GPU a )"
    R"(smaller memory share: at most 80 GB"}})";

} // namespace

// What the server keeps: its tables, the snapshots and its buffers in
// pinned memory; on the GPU its weights, buffers, the least cache and the
// vision tower.
NIBBLER_TEST_CASE(theServersNeeds)
{
    const ServerNeed defaults = ServerMemory::need();
    NIBBLER_VERIFY(defaults.pinnedBytes > 22.6 * kGiB && defaults.pinnedBytes < 23.0 * kGiB);
    NIBBLER_VERIFY(defaults.deviceBytes > 26.5 * kGiB && defaults.deviceBytes < 28.0 * kGiB);
    NIBBLER_VERIFY(ServerMemory::need({}, 64).pinnedBytes > 24.9 * kGiB);
    ServerSettings textOnly;
    textOnly.images = false;
    NIBBLER_VERIFY(ServerMemory::need(textOnly).deviceBytes < defaults.deviceBytes - 1.5 * kGiB);
    ServerSettings fixed;
    fixed.kvGib = 8;
    NIBBLER_VERIFY(ServerMemory::need(fixed).deviceBytes > defaults.deviceBytes + 6.9 * kGiB);
    // The n-gram table on the SSD: 19.07 GiB less of the tables, pinned or
    // in the share.
    ServerSettings ssd;
    ssd.ngramSsd = true;
    const ServerNeed onSsd = ServerMemory::need(ssd);
    NIBBLER_VERIFY(std::fabs(defaults.pinnedBytes - onSsd.pinnedBytes - 19.07 * kGiB) < 0.01 * kGiB);
    NIBBLER_COMPARE(onSsd.deviceBytes, defaults.deviceBytes);
    ServerSettings tables;
    tables.tablesGpu = true;
    ServerSettings tablesSsd = tables;
    tablesSsd.ngramSsd = true;
    NIBBLER_VERIFY(std::fabs(ServerMemory::need(tables).deviceBytes - ServerMemory::need(tablesSsd).deviceBytes
                             - 19.07 * kGiB)
                   < 0.01 * kGiB);
    NIBBLER_COMPARE(ServerMemory::need(tablesSsd).pinnedBytes, ServerMemory::need(tables).pinnedBytes);
    // The table in 5 or 4 bits: 5.96 or 8.34 GiB less, pinned or in the
    // share; on the SSD the bits change nothing.
    for (const auto& [bits, less] : { std::pair { 5, 5.96 }, std::pair { 4, 8.34 } }) {
        NIBBLER_DATA_ROW(std::to_string(bits));
        ServerSettings fewer;
        fewer.ngramBits = bits;
        const ServerNeed inFewer = ServerMemory::need(fewer);
        NIBBLER_VERIFY(std::fabs(defaults.pinnedBytes - inFewer.pinnedBytes - less * kGiB) < 0.01 * kGiB);
        NIBBLER_COMPARE(inFewer.deviceBytes, defaults.deviceBytes);
        fewer.tablesGpu = true;
        NIBBLER_VERIFY(std::fabs(ServerMemory::need(tables).deviceBytes - ServerMemory::need(fewer).deviceBytes
                                 - less * kGiB)
                       < 0.01 * kGiB);
        fewer.ngramSsd = true;
        NIBBLER_COMPARE(ServerMemory::need(fewer).deviceBytes, ServerMemory::need(tablesSsd).deviceBytes);
    }
}

// The share range: 32 GB the least; the most where Windows keeps what its
// programs hold, the pinned memory, and the GPU's mappable part fits it.
NIBBLER_TEST_CASE(theShareRange)
{
    const ShareRange laptop = ServerMemory::shareRange(laptop64(), ServerMemory::need());
    std::cout << "   laptop: " << laptop.minGb << " to " << laptop.maxGb << " GB\n";
    NIBBLER_COMPARE(laptop.minGb, 32);
    NIBBLER_VERIFY(laptop.maxGb >= 88 && laptop.maxGb <= 92);
    NIBBLER_COMPARE(ServerMemory::shareAdvice(laptop64(), laptop), std::string());

    // At 96 GB the GPU's mappable part is what limits: at most 80 GB, the
    // share that ran.
    const ShareRange big = ServerMemory::shareRange(share96(), ServerMemory::need());
    NIBBLER_COMPARE(big.maxGb, 80);
    const std::string advice = ServerMemory::shareAdvice(share96(), big);
    std::cout << "   96 GB: " << advice << '\n';
    NIBBLER_VERIFY(contains(advice, "at most 80 GB"));
    NIBBLER_VERIFY(contains(advice, "about 62 % of 128 GB"));
    NIBBLER_VERIFY(contains(advice, "NVIDIA app > System > Advanced > GPU memory"));
    NIBBLER_VERIFY(contains(advice, "restart the computer"));
    NIBBLER_VERIFY(contains(advice, "Task Manager > Performance > GPU"));

    // 79.99 GB lies inside it.
    const ShareRange lowered = ServerMemory::shareRange(share80(), ServerMemory::need());
    NIBBLER_COMPARE(ServerMemory::shareAdvice(share80(), lowered), std::string());

    // Too small a share: at least 32.
    MemoryFacts small = laptop64();
    small.gpuShareBytes = 24 * kGiB;
    const std::string larger = ServerMemory::shareAdvice(small, ServerMemory::shareRange(small, ServerMemory::need()));
    NIBBLER_VERIFY(contains(larger, "larger memory share") && contains(larger, "at least 32 GB"));

    // A 64 GB PC has room for neither side.
    MemoryFacts tiny;
    tiny.installedBytes = 64 * kGiB;
    tiny.gpuShareBytes = 32 * kGiB;
    tiny.windowsBytes = 31 * kGiB;
    tiny.windowsFreeBytes = 25 * kGiB;
    tiny.sharedGpuBytes = 15.5 * kGiB;
    const ShareRange none = ServerMemory::shareRange(tiny, ServerMemory::need());
    NIBBLER_VERIFY(none.maxGb < none.minGb);
    NIBBLER_VERIFY(contains(ServerMemory::shareAdvice(tiny, none), "too little memory"));
}

// The NVIDIA app gives the GPU at most three quarters of the memory
// installed, in whole GB (asked for 50 of 64, it sets 48): the range never
// goes past it, however little Windows would need.
NIBBLER_TEST_CASE(theShareNeverPassesWhatTheNvidiaAppGives)
{
    NIBBLER_COMPARE(ServerMemory::shareMostGb(64), 48);
    NIBBLER_COMPARE(ServerMemory::shareMostGb(128), 96);
    // A few MB short of 64 is still 64 to it.
    NIBBLER_COMPARE(ServerMemory::shareMostGb(63.98), 48);
    NIBBLER_COMPARE(ServerMemory::shareMostGb(0), 0);

    // The settings for 64 GB, the tables in the share: Windows keeps
    // little, and would leave far more than the app gives.
    const ServerNeed needs = ServerMemory::need(ServerMemory::sixtyFourGbSettings());
    for (const double installedGb : { 64.0, 128.0 }) {
        NIBBLER_DATA_ROW(std::to_string(static_cast<int>(installedGb)) + " GB");
        MemoryFacts pc;
        pc.installedBytes = installedGb * kGiB;
        pc.gpuShareBytes = 32 * kGiB;
        pc.windowsBytes = (installedGb - 33) * kGiB;
        pc.windowsFreeBytes = pc.windowsBytes - 4 * kGiB;
        pc.sharedGpuBytes = pc.windowsBytes * 0.75;
        const ShareRange range = ServerMemory::shareRange(pc, needs);
        std::cout << "   " << installedGb << " GB: " << range.minGb << " to " << range.maxGb << " GB\n";
        const int most = installedGb == 64 ? 48 : 96;
        NIBBLER_COMPARE(range.maxGb, most);
        NIBBLER_COMPARE(range.windowsGb, installedGb - most);
        // A share above it is told to come down to it, no further.
        pc.gpuShareBytes = (most + 4) * kGiB;
        const std::string advice = ServerMemory::shareAdvice(pc, range);
        NIBBLER_VERIFY(contains(advice, "at most " + std::to_string(most) + " GB"));
        NIBBLER_VERIFY(contains(advice, "about 75 %"));
        // And one too small is never told to go past it.
        pc.gpuShareBytes = 24 * kGiB;
        const std::string larger = ServerMemory::shareAdvice(pc, range);
        NIBBLER_VERIFY(contains(larger, "(at most " + std::to_string(most) + " GB"));
    }

    // Without the modules' size: what Windows has and the share, as the
    // range's own figure.
    MemoryFacts unknown = laptop64();
    unknown.installedBytes = 0;
    const ShareRange guessed = ServerMemory::shareRange(unknown, ServerMemory::need());
    NIBBLER_VERIFY(guessed.maxGb <= ServerMemory::shareMostGb(guessed.installedGb));
}

// The resume points an automatic pool takes once the cache is larger than
// 4 GiB: 64 in the servers up to 0.4.6; after, 8 per request, at least 64,
// half as many again with snapStride, at most 128. The newer rule came
// with --prompt-slice-ms.
NIBBLER_TEST_CASE(theAutomaticResumePointsFollowTheServersRule)
{
    struct Case {
        int slots;
        bool snapStride;
        bool perSlot;
        int expected;
    };
    const Case cases[] = {
        { 1, false, true, 64 },    { 4, false, true, 64 },   { 8, false, true, 64 },
        { 8, true, true, 96 },     { 12, false, true, 96 },  { 12, true, true, 128 },
        { 16, false, true, 128 },  { 32, false, true, 128 }, { 1, true, true, 96 },
        { 0, false, true, 64 },    { 8, true, false, 64 },   { 32, true, false, 64 },
    };
    for (const Case& c : cases) {
        NIBBLER_DATA_ROW(format("%d slots%s%s", c.slots, c.snapStride ? ", snapStride" : "",
                                c.perSlot ? "" : ", up to 0.4.6"));
        NIBBLER_COMPARE(ServerMemory::grownSnapshots(c.slots, c.snapStride, c.perSlot), c.expected);
    }
    NIBBLER_VERIFY(ServerMemory::snapshotsPerSlot(ServerOptions::parseHelp("  --port N\n  --prompt-slice-ms N\n")));
    NIBBLER_VERIFY(!ServerMemory::snapshotsPerSlot(serverWithPlan()));
    NIBBLER_VERIFY(!ServerMemory::snapshotsPerSlot(ServerOptions()));
}

namespace {

// A PC with 64 GB as one user reported it: a 32 GB share, Windows 30.7 GiB
// of which the GPU maps half; and with the 48 GB share the settings for
// 64 GB need (the server's docs/memory.md).
MemoryFacts pc64(double shareGb)
{
    MemoryFacts m;
    m.installedBytes = 64 * kGiB;
    m.gpuShareBytes = shareGb * kGiB;
    m.windowsBytes = (shareGb < 40 ? 30.7 : 14.7) * kGiB;
    m.windowsFreeBytes = (shareGb < 40 ? 24.0 : 8.0) * kGiB;
    m.sharedGpuBytes = m.windowsBytes / 2;
    return m;
}

// Every option the settings for 64 GB use, as the newest server lists them.
ServerOptions newestServer()
{
    return ServerOptions::parseHelp("  --port N\n  --kv-gib G\n  --ctx N\n  --slots N\n  --kv8\n  --no-vision\n"
                                    "  --plan\n  --snapshots N\n  --tables-gpu\n  --prompt-chunk N\n"
                                    "  --image-cache-mib N\n");
}

} // namespace

// The settings for 64 GB, as measured on such a PC (issue #4): the tables
// in the share, 80K tokens, one request, the 8-bit cache of 1 GiB, prompt
// chunks of 4,096 tokens, 8 resume points, pictures with a 32 MiB cache.
// Estimated 46.0 GiB on the GPU (the server's plan: a block of 44.35 GiB
// and 1.1 for the pictures) and 0.74 GiB pinned; past the 8 GB step's 56
// the least share is the 48 the NVIDIA app gives a PC with 64, which also
// holds the most: Windows would leave about 53.
NIBBLER_TEST_CASE(theSettingsFor64GbNeedA48GbShare)
{
    const ServerSettings recipe = ServerMemory::sixtyFourGbSettings();
    NIBBLER_VERIFY(recipe.tablesGpu && recipe.kv8 && recipe.images);
    NIBBLER_COMPARE(recipe.ctx, 81920);
    NIBBLER_COMPARE(recipe.slots, 1);
    NIBBLER_COMPARE(recipe.kvGib, 1.0);
    NIBBLER_VERIFY(recipe.snapshots == std::optional<int>(8));
    NIBBLER_COMPARE(recipe.promptChunk, 4096);
    NIBBLER_VERIFY(recipe.imageCacheMib == std::optional<int>(32));
    // Nothing else of the defaults changes.
    ServerSettings rest = recipe;
    const ServerSettings defaults;
    rest.tablesGpu = defaults.tablesGpu;
    rest.ctx = defaults.ctx;
    rest.slots = defaults.slots;
    rest.kv8 = defaults.kv8;
    rest.kvGib = defaults.kvGib;
    rest.snapshots = defaults.snapshots;
    rest.promptChunk = defaults.promptChunk;
    rest.imageCacheMib = defaults.imageCacheMib;
    NIBBLER_VERIFY(rest == defaults);
    const ServerNeed needs = ServerMemory::need(recipe);
    std::cout << "   needs: " << needs.deviceBytes / kGiB << " GiB on the GPU, " << needs.pinnedBytes / kGiB
              << " GiB pinned\n";
    NIBBLER_VERIFY(needs.deviceBytes > 45.9 * kGiB && needs.deviceBytes < 46.1 * kGiB);
    NIBBLER_VERIFY(needs.pinnedBytes > 0.7 * kGiB && needs.pinnedBytes < 0.8 * kGiB);
    // Pictures off, the leaner choice: 1.1 GiB less.
    ServerSettings lean = recipe;
    lean.images = false;
    NIBBLER_VERIFY(std::abs(needs.deviceBytes - ServerMemory::need(lean).deviceBytes - 1.13 * kGiB) < 0.01 * kGiB);
    // The tables move, nothing else: the same sum as pinned.
    ServerSettings pinned = recipe;
    pinned.tablesGpu = false;
    const ServerNeed before = ServerMemory::need(pinned);
    NIBBLER_VERIFY(std::abs(before.deviceBytes + before.pinnedBytes - needs.deviceBytes - needs.pinnedBytes) < 1e6);

    const ShareRange reported = ServerMemory::shareRange(pc64(32), needs);
    std::cout << "   64 GB PC: " << reported.minGb << " to " << reported.maxGb << " GB\n";
    NIBBLER_COMPARE(reported.minGb, 48);
    NIBBLER_COMPARE(reported.maxGb, 48);
    // Not held to the cap where the GPU side does not fit it with the
    // display's 1 GiB: 47.1 GiB on the GPU asks for the 56 of the 8 GB
    // step, which the PC cannot give.
    ServerNeed tooMuch = needs;
    tooMuch.deviceBytes = 47.1 * kGiB;
    const ShareRange over = ServerMemory::shareRange(pc64(32), tooMuch);
    NIBBLER_COMPARE(over.minGb, 56);
    NIBBLER_COMPARE(over.maxGb, 48);
    NIBBLER_VERIFY(contains(ServerMemory::shareAdvice(pc64(32), over), "too little memory"));
    // A PC with 128 GB is held to nothing: its 96 is far above.
    MemoryFacts large = pc64(32);
    large.installedBytes = 128 * kGiB;
    NIBBLER_COMPARE(ServerMemory::shareRange(large, tooMuch).minGb, 56);
    const std::string larger = ServerMemory::shareAdvice(pc64(32), reported);
    NIBBLER_VERIFY(contains(larger, "larger memory share") && contains(larger, "at least 48 GB"));
    NIBBLER_COMPARE(ServerMemory::shareAdvice(pc64(48), ServerMemory::shareRange(pc64(48), needs)), std::string());
}

// What the setup saves on a PC with 64 GB: the recipe over the defaults,
// the settings of no matter to memory kept; nothing over settings of the
// user's own; for an older server what it takes, the rest named, and with
// a newer one the rest.
NIBBLER_TEST_CASE(theSetupsChoiceOfTheSettingsFor64Gb)
{
    const ServerSettings recipe = ServerMemory::sixtyFourGbSettings();
    ServerMemory::SixtyFourGbChoice choice = ServerMemory::sixtyFourGb({}, newestServer());
    NIBBLER_VERIFY(!choice.own);
    NIBBLER_VERIFY(choice.missing.empty());
    NIBBLER_VERIFY(choice.settings == recipe);

    // The port, the key, the model's folder and a speed option: no matter.
    ServerSettings network;
    network.port = 9000;
    network.apiKey = "key";
    network.modelDir = "D:\\Models\\Qwen";
    network.snapStride = true;
    choice = ServerMemory::sixtyFourGb(network, newestServer());
    NIBBLER_VERIFY(!choice.own);
    NIBBLER_VERIFY(choice.settings == ServerMemory::sixtyFourGbSettings(network));
    NIBBLER_COMPARE(choice.settings.port, 9000);
    NIBBLER_COMPARE(choice.settings.modelDir, std::string("D:\\Models\\Qwen"));

    // A context of the user's own, or another setting that takes memory:
    // kept as it is.
    ServerSettings context;
    context.ctx = 131072;
    choice = ServerMemory::sixtyFourGb(context, newestServer());
    NIBBLER_VERIFY(choice.own);
    NIBBLER_VERIFY(choice.settings == context);
    ServerSettings wide;
    wide.copyWide = true;
    NIBBLER_VERIFY(ServerMemory::sixtyFourGb(wide, newestServer()).own);
    ServerSettings host;
    host.hostCacheGib = 8;
    NIBBLER_VERIFY(ServerMemory::sixtyFourGb(host, newestServer()).own);
    // A prompt chunk or a picture cache of the user's own (the recipe has
    // 4,096 and 32 MiB): kept too.
    ServerSettings chunk;
    chunk.promptChunk = 1024;
    NIBBLER_VERIFY(ServerMemory::sixtyFourGb(chunk, newestServer()).own);
    ServerSettings pictures;
    pictures.imageCacheMib = 256;
    NIBBLER_VERIFY(ServerMemory::sixtyFourGb(pictures, newestServer()).own);
    // The prompt slices take no memory: no matter.
    ServerSettings slices;
    slices.promptSliceMs = 600;
    choice = ServerMemory::sixtyFourGb(slices, newestServer());
    NIBBLER_VERIFY(!choice.own);
    NIBBLER_COMPARE(choice.settings.promptSliceMs, 600);

    // Pictures off, the recipe's leaner choice: the rest of it, pictures
    // still off.
    ServerSettings textOnly;
    textOnly.images = false;
    choice = ServerMemory::sixtyFourGb(textOnly, newestServer());
    NIBBLER_VERIFY(!choice.own);
    NIBBLER_VERIFY(!choice.settings.images);
    ServerSettings leanRecipe = recipe;
    leanRecipe.images = false;
    NIBBLER_VERIFY(choice.settings == leanRecipe);
    // The App's earlier recipe (64K tokens, no pictures, the server's
    // chunk and picture cache) is the recipe's, not the user's: the new
    // one, pictures left off.
    ServerSettings earlier;
    earlier.tablesGpu = true;
    earlier.ctx = 65536;
    earlier.slots = 1;
    earlier.kv8 = true;
    earlier.kvGib = 1;
    earlier.images = false;
    earlier.snapshots = 8;
    choice = ServerMemory::sixtyFourGb(earlier, newestServer());
    NIBBLER_VERIFY(!choice.own);
    NIBBLER_VERIFY(choice.missing.empty());
    NIBBLER_VERIFY(choice.settings == leanRecipe);
    // But 64K tokens with anything else of the user's own is theirs.
    earlier.snapshots = 16;
    NIBBLER_VERIFY(ServerMemory::sixtyFourGb(earlier, newestServer()).own);

    // 0.4.2 takes neither --tables-gpu nor --snapshots (nor --kv8,
    // --prompt-chunk or --image-cache-mib in this list): what it takes is
    // applied, the rest named.
    choice = ServerMemory::sixtyFourGb({}, server042());
    NIBBLER_VERIFY(!choice.own);
    NIBBLER_COMPARE(choice.missing, (std::vector<std::string>{ "--tables-gpu", "--kv8", "--snapshots",
                                                               "--prompt-chunk", "--image-cache-mib" }));
    NIBBLER_VERIFY(choice.settings.images);
    NIBBLER_COMPARE(choice.settings.ctx, 81920);
    NIBBLER_COMPARE(choice.settings.slots, 1);
    NIBBLER_COMPARE(choice.settings.kvGib, 1.0);
    NIBBLER_VERIFY(!choice.settings.tablesGpu);
    NIBBLER_VERIFY(!choice.settings.snapshots.has_value());
    // That part is the setup's, not the user's: a newer server gets the rest.
    const ServerMemory::SixtyFourGbChoice later = ServerMemory::sixtyFourGb(choice.settings, newestServer());
    NIBBLER_VERIFY(!later.own);
    NIBBLER_VERIFY(later.missing.empty());
    NIBBLER_VERIFY(later.settings == recipe);
    // And the recipe in place changes nothing.
    NIBBLER_VERIFY(ServerMemory::sixtyFourGb(recipe, newestServer()).settings == recipe);
}

// The setup's row judged with the server's own figures: its needs, its
// share range and what it saw; a start it refuses warns with its sentence.
NIBBLER_TEST_CASE(theCheckFromTheServersPlan)
{
    const auto planFor = [](double shareGib, double ramGib, double freeGib, bool ok, const std::string& error) {
        const std::string json = format(
            "{\"format\":1,\"ok\":%s,\"error\":\"%s\",\"system\":{\"gpuShare\":%.0f,\"sharedGpuMemory\":%.0f,"
            "\"ramTotal\":%.0f,\"ramFree\":%.0f,\"ramInstalled\":%.0f},"
            "\"need\":{\"device\":%.0f,\"deviceWeights\":%.0f,\"deviceTables\":%.0f,\"deviceEngine\":%.0f,"
            "\"deviceVision\":0,\"pinned\":%.0f,\"pinnedTables\":0,\"pinnedSnapshots\":%.0f,\"pinnedHostTier\":0,"
            "\"pinnedBuffers\":%.0f},\"plan\":{\"kvGib\":1,\"kvAuto\":false,\"kvTokens\":91904,\"snapshots\":8,"
            "\"context\":65536,\"slots\":1},\"advice\":{\"minShareGb\":48,\"maxShareGb\":53,\"text\":\"\"}}",
            ok ? "true" : "false", error.c_str(), shareGib * kGiB, ramGib / 2 * kGiB, ramGib * kGiB, freeGib * kGiB,
            64 * kGiB, 44.85 * kGiB, 41.95 * kGiB, 20.26 * kGiB, 2.90 * kGiB, 0.74 * kGiB, 0.58 * kGiB, 0.16 * kGiB);
        std::string why;
        const std::optional<MemoryPlan> plan = ServerMemory::parsePlan(json, &why);
        if (!plan)
            std::cout << "   not read: " << why << '\n';
        return plan.value_or(MemoryPlan());
    };
#ifdef _WIN32
    // A 48 GB share: inside the server's range.
    PcCheckItem item = ServerMemory::check(planFor(48, 14.7, 8, true, ""));
    std::cout << "   48 GB: " << item.value << '\n';
    NIBBLER_COMPARE(item.id, std::string("windowsMemory"));
    NIBBLER_COMPARE(static_cast<int>(item.status), static_cast<int>(Status::Ok));
    NIBBLER_VERIFY(contains(item.value, "14.7 GB for Windows, 8.0 GB free"));
    NIBBLER_VERIFY(contains(item.value, "its lookup tables in the GPU share (the server's plan)"));
    // 32 GB: below the server's 48, with its range -- its 53 held to the
    // 48 GB the NVIDIA app gives a PC with 64.
    item = ServerMemory::check(planFor(32, 30.7, 24, true, ""));
    std::cout << "   32 GB: " << item.fix << '\n';
    NIBBLER_COMPARE(static_cast<int>(item.status), static_cast<int>(Status::Warning));
    NIBBLER_VERIFY(contains(item.fix, "at least 48 GB (at most 48 GB"));
    NIBBLER_VERIFY(!contains(item.fix, "53"));
    // 52 GB (not one the NVIDIA app sets, but what DXGI might say): above
    // the 48.
    item = ServerMemory::check(planFor(52, 10, 6, true, ""));
    NIBBLER_COMPARE(static_cast<int>(item.status), static_cast<int>(Status::Warning));
    NIBBLER_VERIFY(contains(item.fix, "at most 48 GB"));
#else
    // One pool: the start's sum against what is available.
    PcCheckItem item = ServerMemory::check(planFor(0, 60, 50, true, ""));
    std::cout << "   60 GB: " << item.value << '\n';
    NIBBLER_COMPARE(item.id, std::string("memoryFree"));
    NIBBLER_COMPARE(static_cast<int>(item.status), static_cast<int>(Status::Ok));
    NIBBLER_VERIFY(contains(item.value, "a start takes about 45.6 GB (the server's plan)"));
    item = ServerMemory::check(planFor(0, 60, 40, true, ""));
    NIBBLER_COMPARE(static_cast<int>(item.status), static_cast<int>(Status::Warning));
    NIBBLER_VERIFY(contains(item.fix, "40.0 GB is available now"));
#endif
    // A start it refuses: its own sentence, whatever the rest says.
    item = ServerMemory::check(planFor(48, 60, 50, false, "not enough free memory for the model"));
    NIBBLER_COMPARE(static_cast<int>(item.status), static_cast<int>(Status::Warning));
    NIBBLER_COMPARE(item.fix, std::string("Not enough free memory for the model."));
}

#ifdef _WIN32
// The setup's check: a warning with the NVIDIA app's setting where the
// share is too large, one to close programs where too little is free.
NIBBLER_TEST_CASE(theCheckOfWindowsMemory)
{
    PcCheckItem item = ServerMemory::check(laptop64());
    NIBBLER_COMPARE(item.id, std::string("windowsMemory"));
    NIBBLER_COMPARE(item.name, std::string("Memory for Windows"));
    NIBBLER_COMPARE(static_cast<int>(item.status), static_cast<int>(Status::Ok));
    NIBBLER_VERIFY(contains(item.value, "62.5 GB for Windows, 50.0 GB free"));
    NIBBLER_COMPARE(item.fix, std::string());

    item = ServerMemory::check(share96());
    std::cout << "   96 GB: " << item.value << " -- " << item.fix << '\n';
    NIBBLER_COMPARE(static_cast<int>(item.status), static_cast<int>(Status::Warning));
    NIBBLER_VERIFY(contains(item.value, "30.5 GB for Windows, 17.5 GB free"));
    NIBBLER_VERIFY(contains(item.value, "the GPU can map"));
    NIBBLER_VERIFY(contains(item.fix, "will not load with this share"));
    NIBBLER_VERIFY(contains(item.fix, "at most 80 GB"));

    item = ServerMemory::check(share80());
    NIBBLER_COMPARE(static_cast<int>(item.status), static_cast<int>(Status::Ok));

    MemoryFacts busy = laptop64();
    busy.windowsFreeBytes = 20 * kGiB;
    item = ServerMemory::check(busy);
    NIBBLER_COMPARE(static_cast<int>(item.status), static_cast<int>(Status::Warning));
    NIBBLER_VERIFY(contains(item.fix, "Close programs"));
    NIBBLER_VERIFY(contains(item.fix, "20.0 GB is free now"));

    MemoryFacts unread = laptop64();
    unread.windowsBytes = 0;
    NIBBLER_COMPARE(static_cast<int>(ServerMemory::check(unread).status), static_cast<int>(Status::Unknown));

    MemoryFacts tiny;
    tiny.installedBytes = 64 * kGiB;
    tiny.gpuShareBytes = 32 * kGiB;
    tiny.windowsBytes = 31 * kGiB;
    tiny.windowsFreeBytes = 25 * kGiB;
    tiny.sharedGpuBytes = 15.5 * kGiB;
    // The memory installed fails for it; this one only warns.
    item = ServerMemory::check(tiny);
    NIBBLER_COMPARE(static_cast<int>(item.status), static_cast<int>(Status::Warning));
    NIBBLER_VERIFY(contains(item.fix, "too little memory"));
}
#else
// /proc/meminfo read: MemTotal and MemAvailable in bytes, whatever the
// order, the spacing or the other lines; a value without its unit is bytes.
NIBBLER_TEST_CASE(meminfoIsRead)
{
    MemoryFacts facts = ServerMemory::fromMeminfo(kSparkMeminfo);
    NIBBLER_COMPARE(facts.installedBytes, 125515776.0 * 1024);
    NIBBLER_COMPARE(facts.windowsBytes, 125515776.0 * 1024);
    NIBBLER_COMPARE(facts.windowsFreeBytes, 100 * kGiB);
    // One memory: no share, nothing the GPU maps apart.
    NIBBLER_COMPARE(facts.gpuShareBytes, 0.0);
    NIBBLER_COMPARE(facts.sharedGpuBytes, 0.0);
    NIBBLER_COMPARE(facts.serverPid, 0);

    facts = ServerMemory::fromMeminfo("MemAvailable:\t2048 kB\nnoise\n:\nMemTotal: 4096\n");
    NIBBLER_COMPARE(facts.windowsFreeBytes, 2048.0 * 1024);
    NIBBLER_COMPARE(facts.windowsBytes, 4096.0);

    // Nothing readable: nothing known.
    facts = ServerMemory::fromMeminfo("MemTotal: lots\nMemAvailable:\n");
    NIBBLER_COMPARE(facts.windowsBytes, 0.0);
    NIBBLER_COMPARE(facts.windowsFreeBytes, 0.0);
    NIBBLER_COMPARE(ServerMemory::fromMeminfo("").windowsBytes, 0.0);
}

// The setup's check on Linux: what is available now holds the model on
// the GPU and the server's pinned tables, or it warns with what to do.
NIBBLER_TEST_CASE(theCheckOfFreeMemory)
{
    PcCheckItem item = ServerMemory::check(ServerMemory::fromMeminfo(kSparkMeminfo));
    std::cout << "   spark: " << item.value << '\n';
    NIBBLER_COMPARE(item.id, std::string("memoryFree"));
    NIBBLER_COMPARE(item.name, std::string("Memory free now"));
    NIBBLER_COMPARE(static_cast<int>(item.status), static_cast<int>(Status::Ok));
    NIBBLER_VERIFY(contains(item.value, "100.0 GB available of 119.7 GB"));
    NIBBLER_VERIFY(contains(item.value, "a start takes about"));
    NIBBLER_COMPARE(item.fix, std::string());
    // Nothing of the share, the NVIDIA app or Windows on Linux.
    NIBBLER_VERIFY(!contains(item.value + item.fix, "Windows"));
    NIBBLER_VERIFY(!contains(item.value + item.fix, "NVIDIA app"));

    item = ServerMemory::check(ServerMemory::fromMeminfo(kBusyMeminfo));
    std::cout << "   busy: " << item.fix << '\n';
    NIBBLER_COMPARE(static_cast<int>(item.status), static_cast<int>(Status::Warning));
    NIBBLER_VERIFY(contains(item.fix, "other model servers"));
    NIBBLER_VERIFY(contains(item.fix, "20.0 GB is available now"));

    // A larger cache set by hand needs more.
    ServerSettings big;
    big.kvGib = 64;
    item = ServerMemory::check(ServerMemory::fromMeminfo(kSparkMeminfo), big);
    NIBBLER_COMPARE(static_cast<int>(item.status), static_cast<int>(Status::Warning));

    // A machine too small for the model at all.
    MemoryFacts small;
    small.installedBytes = small.windowsBytes = 32 * kGiB;
    small.windowsFreeBytes = 30 * kGiB;
    item = ServerMemory::check(small);
    NIBBLER_COMPARE(static_cast<int>(item.status), static_cast<int>(Status::Warning));
    NIBBLER_VERIFY(contains(item.fix, "too little memory"));

    // While a server runs it holds that memory itself: not judged.
    MemoryFacts running = ServerMemory::fromMeminfo(kBusyMeminfo);
    running.serverPid = 4242;
    item = ServerMemory::check(running);
    NIBBLER_COMPARE(static_cast<int>(item.status), static_cast<int>(Status::Ok));
    NIBBLER_VERIFY(contains(item.value, "process 4242"));

    // Unread: unknown.
    NIBBLER_COMPARE(static_cast<int>(ServerMemory::check(MemoryFacts()).status), static_cast<int>(Status::Unknown));
    MemoryFacts noFree = ServerMemory::fromMeminfo("MemTotal: 125515776 kB\n");
    NIBBLER_COMPARE(static_cast<int>(ServerMemory::check(noFree).status), static_cast<int>(Status::Unknown));
}

// The PC check's facts carry the running server to the check.
NIBBLER_TEST_CASE(thePcChecksFactsCarryTheServer)
{
    PcFacts pc;
    pc.installedMemoryBytes = pc.windowsMemoryBytes = 119.7 * kGiB;
    pc.windowsFreeBytes = 100 * kGiB;
    pc.serverPid = 77;
    const MemoryFacts facts = ServerMemory::fromPc(pc);
    NIBBLER_COMPARE(facts.windowsFreeBytes, 100 * kGiB);
    NIBBLER_COMPARE(facts.serverPid, 77);
}
#endif

// A 0.4.2 server with the cache left to it gets a cache of a set size
// where its 64 snapshots would not fit what the GPU can map: on the
// reporting laptop at 80 GB, not on this one.
NIBBLER_TEST_CASE(aCacheOfASetSizeForOlderServers)
{
    const ServerSettings automatic;
    NIBBLER_COMPARE(ServerMemory::legacyCacheGib(share80(), automatic, server042()), 16.0);
    // Options not read yet: no --plan known, so the same.
    NIBBLER_COMPARE(ServerMemory::legacyCacheGib(share80(), automatic, ServerOptions()), 16.0);
    // Room for 64: nothing.
    NIBBLER_COMPARE(ServerMemory::legacyCacheGib(laptop64(), automatic, server042()), 0.0);
    // A server that plans itself, a cache set by hand, an unknown mappable
    // part: nothing.
    NIBBLER_COMPARE(ServerMemory::legacyCacheGib(share80(), automatic, serverWithPlan()), 0.0);
    ServerSettings fixed;
    fixed.kvGib = 12;
    NIBBLER_COMPARE(ServerMemory::legacyCacheGib(share80(), fixed, server042()), 0.0);
    MemoryFacts unknown = share80();
    unknown.sharedGpuBytes = 0;
    NIBBLER_COMPARE(ServerMemory::legacyCacheGib(unknown, automatic, server042()), 0.0);
    // A share where its cache does not grow: it keeps 32 by itself.
    MemoryFacts smallShare = share80();
    smallShare.gpuShareBytes = 40 * kGiB;
    NIBBLER_COMPARE(ServerMemory::legacyCacheGib(smallShare, automatic, server042()), 0.0);
    // Between: less of the share for the cache.
    MemoryFacts middle = share80();
    middle.gpuShareBytes = 48 * kGiB;
    NIBBLER_COMPARE(ServerMemory::legacyCacheGib(middle, automatic, server042()), 10.0);
}

// The dry run's answer, read.
NIBBLER_TEST_CASE(thePlanIsRead)
{
    std::string error;
    std::optional<MemoryPlan> plan = ServerMemory::parsePlan(kPlanOk, &error);
    NIBBLER_VERIFY(plan.has_value());
    NIBBLER_VERIFY(plan->ok);
    NIBBLER_COMPARE(plan->error, std::string());
    NIBBLER_COMPARE(plan->kvTokens, int64_t(789504));
    NIBBLER_COMPARE(plan->snapshots, 64);
    NIBBLER_VERIFY(plan->kvAuto);
    NIBBLER_COMPARE(plan->kvGib, 16.0);
    NIBBLER_COMPARE(plan->deviceBytes, 45043726950.4);
    NIBBLER_COMPARE(plan->facts.gpuShareBytes, 68704796672.0);
    NIBBLER_COMPARE(plan->facts.sharedGpuBytes, 49905668096.0);
    NIBBLER_COMPARE(plan->minShareGb, 32);
    NIBBLER_COMPARE(plan->maxShareGb, 88);
    // A server up to 0.4.6 names no graphs and no headroom.
    NIBBLER_COMPARE(plan->deviceGraphsBytes, -1.0);
    NIBBLER_COMPARE(plan->deviceHeadroomBytes, -1.0);

    // Newer servers do, beside the device figure (bytes).
    std::string newer = kPlanOk;
    const std::string at = "\"deviceVision\":1717986918.4,";
    newer.replace(newer.find(at), at.size(), at + "\"deviceGraphs\":150323855.36,\"deviceHeadroom\":1073741824,");
    plan = ServerMemory::parsePlan(newer, &error);
    NIBBLER_VERIFY(plan.has_value());
    NIBBLER_COMPARE(plan->deviceGraphsBytes, 150323855.36);
    NIBBLER_COMPARE(plan->deviceHeadroomBytes, 1073741824.0);
    NIBBLER_COMPARE(plan->deviceBytes, 45043726950.4);
    // No n-gram page cache named, none taken.
    NIBBLER_COMPARE(plan->hostNgramCacheBytes, 0.0);

    // With --ngram-ssd the server names its page cache: plain RAM, not in
    // the pinned sum.
    std::string ssd = kPlanOk;
    const std::string pinnedAt = "\"pinned\":";
    ssd.replace(ssd.find(pinnedAt), pinnedAt.size(), "\"hostNgramCache\":1073741824," + pinnedAt);
    plan = ServerMemory::parsePlan(ssd, &error);
    NIBBLER_VERIFY(plan.has_value());
    NIBBLER_COMPARE(plan->hostNgramCacheBytes, 1073741824.0);
    NIBBLER_COMPARE(plan->pinnedBytes, ServerMemory::parsePlan(kPlanOk)->pinnedBytes);

    // The Mistral server's of 2026-12-24 names the experts it reads from
    // RAM (of the tables) and whether its requests share one cache; the
    // Qwen server names neither.
    NIBBLER_COMPARE(ServerMemory::parsePlan(kPlanOk)->pinnedExpertsBytes, -1.0);
    NIBBLER_VERIFY(!ServerMemory::parsePlan(kPlanOk)->kvPool);
    std::string nano = kPlanOk;
    const std::string tablesAt = "\"pinnedTables\":21751857152.0,";
    nano.replace(nano.find(tablesAt), tablesAt.size(), tablesAt + "\"pinnedExperts\":4294967296,");
    const std::string slotsAt = "\"slots\":8,";
    nano.replace(nano.find(slotsAt), slotsAt.size(), slotsAt + "\"kvPool\":true,");
    plan = ServerMemory::parsePlan(nano, &error);
    NIBBLER_VERIFY(plan.has_value());
    NIBBLER_COMPARE(plan->pinnedExpertsBytes, 4294967296.0);
    NIBBLER_VERIFY(plan->kvPool);
    NIBBLER_COMPARE(plan->kvTokens, int64_t(789504));

    plan = ServerMemory::parsePlan(kPlanNo, &error);
    NIBBLER_VERIFY(plan.has_value());
    NIBBLER_VERIFY(!plan->ok);
    NIBBLER_VERIFY(plan->error.rfind("Not enough memory that the GPU can map", 0) == 0);
    NIBBLER_VERIFY(plan->error.back() == '.');
    NIBBLER_VERIFY(contains(plan->advice, "at most 80 GB"));

    // A line before it is no part of it; no object, or none with "ok", is
    // no answer.
    NIBBLER_VERIFY(ServerMemory::parsePlan(std::string("note\n") + kPlanOk).has_value());
    NIBBLER_VERIFY(!ServerMemory::parsePlan("", &error).has_value());
    NIBBLER_VERIFY(!error.empty());
    NIBBLER_VERIFY(!ServerMemory::parsePlan("{\"format\":1}").has_value());
    NIBBLER_VERIFY(!ServerMemory::parsePlan("{\"ok\":tru").has_value());
    // A refusal without words still says something.
    plan = ServerMemory::parsePlan("{\"ok\":false}");
    NIBBLER_VERIFY(plan && !plan->ok && !plan->error.empty());
}

// The dry run of the stand-in server: run without a window, its answer
// read whatever its exit code; a server without --plan is not asked.
NIBBLER_TEST_CASE(thePlanIsAskedOfTheServer)
{
    TempDir dir("nibbler-memory");
    NIBBLER_VERIFY(dir.isValid());
    const ServerLayout layout(dir.path());
    std::filesystem::create_directories(Paths::toFsPath(layout.binDir()));
    std::error_code copied;
    std::filesystem::copy_file(Paths::toFsPath(FAKE_NIBBLER_EXE), Paths::toFsPath(layout.exe()), copied);
    NIBBLER_VERIFY(!copied);

    std::string why;
    const ServerOptions options = ServerOptions::probe(layout.exe(), &why);
    NIBBLER_VERIFY(options.supports("--plan"));
    ServerSettings settings;
    settings.slots = 2;
    std::string error;
    std::optional<MemoryPlan> plan = ServerMemory::runPlan(layout, settings, options, &error);
    NIBBLER_VERIFY(plan.has_value());
    NIBBLER_COMPARE(error, std::string());
    NIBBLER_VERIFY(plan->ok);
    // The settings went with it: 1 GiB of cache per slot in the stand-in.
    NIBBLER_COMPARE(plan->kvGib, 2.0);

    setVariable("FAKE_NIBBLER_PLAN", kPlanNo);
    plan = ServerMemory::runPlan(layout, settings, options, &error);
    setVariable("FAKE_NIBBLER_PLAN", nullptr);
    NIBBLER_VERIFY(plan.has_value());
    NIBBLER_VERIFY(!plan->ok);
    NIBBLER_VERIFY(contains(plan->error, "Not enough memory that the GPU can map"));

    setVariable("FAKE_NIBBLER_PLAN", "the plan went wrong");
    plan = ServerMemory::runPlan(layout, settings, options, &error);
    setVariable("FAKE_NIBBLER_PLAN", nullptr);
    NIBBLER_VERIFY(!plan.has_value());
    NIBBLER_VERIFY(contains(error, "exit code 1"));

    // The n-gram table on the SSD: passed, the stand-in's tables 19.07 GiB
    // smaller and its page cache named, 1 GiB unless set.
    const MemoryPlan inMemory = *ServerMemory::runPlan(layout, settings, options, &error);
    NIBBLER_COMPARE(inMemory.hostNgramCacheBytes, 0.0);
    ServerSettings ssd = settings;
    ssd.ngramSsd = true;
    plan = ServerMemory::runPlan(layout, ssd, options, &error);
    NIBBLER_VERIFY(plan.has_value() && plan->ok);
    NIBBLER_COMPARE(plan->hostNgramCacheBytes, 1024.0 * 1048576.0);
    NIBBLER_VERIFY(std::fabs(inMemory.pinnedTablesBytes - plan->pinnedTablesBytes - 19.07 * kGiB) < 0.01 * kGiB);
    ssd.ngramCacheMib = 512;
    plan = ServerMemory::runPlan(layout, ssd, options, &error);
    NIBBLER_VERIFY(plan.has_value());
    NIBBLER_COMPARE(plan->hostNgramCacheBytes, 512.0 * 1048576.0);
    // A server 0.4.8 does not take it: not passed, the tables in memory.
    setVariable("FAKE_NIBBLER_HELP", "0.4.8");
    const ServerOptions v048 = ServerOptions::probe(layout.exe(), &why);
    plan = ServerMemory::runPlan(layout, ssd, v048, &error);
    setVariable("FAKE_NIBBLER_HELP", nullptr);
    NIBBLER_VERIFY(v048.known && !v048.supports("--ngram-ssd"));
    NIBBLER_VERIFY(plan.has_value() && plan->ok);
    NIBBLER_COMPARE(plan->hostNgramCacheBytes, 0.0);
    NIBBLER_COMPARE(plan->pinnedTablesBytes, inMemory.pinnedTablesBytes);

    // The table in fewer bits: passed to a server that takes it, its tables
    // smaller, pinned or on the GPU; an older one's stay as they are.
    ServerSettings fewer = settings;
    fewer.ngramBits = 5;
    plan = ServerMemory::runPlan(layout, fewer, options, &error);
    NIBBLER_VERIFY(!options.supports("--ngram-bits"));
    NIBBLER_VERIFY(plan.has_value() && plan->ok);
    NIBBLER_COMPARE(plan->pinnedTablesBytes, inMemory.pinnedTablesBytes);
    setVariable("FAKE_NIBBLER_HELP", "ngrambits");
    const ServerOptions withBits = ServerOptions::probe(layout.exe(), &why);
    const std::optional<MemoryPlan> five = ServerMemory::runPlan(layout, fewer, withBits, &error);
    fewer.ngramBits = 4;
    const std::optional<MemoryPlan> four = ServerMemory::runPlan(layout, fewer, withBits, &error);
    fewer.tablesGpu = true;
    const std::optional<MemoryPlan> onGpu = ServerMemory::runPlan(layout, fewer, withBits, &error);
    fewer.ngramSsd = true;
    const std::optional<MemoryPlan> onSsd = ServerMemory::runPlan(layout, fewer, withBits, &error);
    setVariable("FAKE_NIBBLER_HELP", nullptr);
    NIBBLER_VERIFY(five && five->ok && four && four->ok && onGpu && onGpu->ok && onSsd && onSsd->ok);
    NIBBLER_VERIFY(std::fabs(inMemory.pinnedTablesBytes - five->pinnedTablesBytes - 5.96 * kGiB) < 0.01 * kGiB);
    NIBBLER_VERIFY(std::fabs(inMemory.pinnedTablesBytes - four->pinnedTablesBytes - 8.34 * kGiB) < 0.01 * kGiB);
    NIBBLER_COMPARE(onGpu->pinnedTablesBytes, 0.0);
    NIBBLER_VERIFY(std::fabs(onGpu->deviceTablesBytes - 11.66 * kGiB) < 0.01 * kGiB);
    NIBBLER_VERIFY(std::fabs(onSsd->deviceTablesBytes - 0.93 * kGiB) < 0.01 * kGiB);

    // 0.4.2 has no dry run: not asked.
    setVariable("FAKE_NIBBLER_HELP", "0.4.2");
    const ServerOptions older = ServerOptions::probe(layout.exe(), &why);
    setVariable("FAKE_NIBBLER_HELP", nullptr);
    NIBBLER_VERIFY(older.known && !older.supports("--plan"));
    NIBBLER_VERIFY(!ServerMemory::runPlan(layout, settings, older, &error).has_value());
    NIBBLER_VERIFY(contains(error, "--plan"));
}

// The plan is asked with the settings' port, always: a server from 0.4.6
// counts the one running on that port as stopped and says so
// (system.runningServer), or on Linux names it uncounted; one on another
// port is another program, not named.
NIBBLER_TEST_CASE(thePlanIsAskedWithTheRunningServersPort)
{
    TempDir dir("nibbler-memory");
    NIBBLER_VERIFY(dir.isValid());
    const ServerLayout layout(dir.path());
    std::filesystem::create_directories(Paths::toFsPath(layout.binDir()));
    std::error_code copied;
    std::filesystem::copy_file(Paths::toFsPath(FAKE_NIBBLER_EXE), Paths::toFsPath(layout.exe()), copied);
    NIBBLER_VERIFY(!copied);
    std::string why;
    const ServerOptions options = ServerOptions::probe(layout.exe(), &why);
    NIBBLER_VERIFY(options.supports("--plan"));

    ServerSettings settings;
    settings.port = 8095;
    std::string error;
    setVariable("FAKE_NIBBLER_RUNNING", "8095");
    std::optional<MemoryPlan> plan = ServerMemory::runPlan(layout, settings, options, &error);
    NIBBLER_VERIFY(plan.has_value());
    NIBBLER_COMPARE(plan->runningPid, 4242);
    NIBBLER_VERIFY(plan->runningCounted);
    NIBBLER_COMPARE(plan->runningDeviceBytes, 46300000000.0);
    NIBBLER_COMPARE(plan->runningPinnedBytes, 27000000000.0);
    NIBBLER_COMPARE(plan->runningRamBytes, 1200000000.0);

    // Another port: another program.
    settings.port = 8096;
    plan = ServerMemory::runPlan(layout, settings, options, &error);
    NIBBLER_VERIFY(plan.has_value());
    NIBBLER_COMPARE(plan->runningPid, 0);
    NIBBLER_VERIFY(!plan->runningCounted);

    // Found, not counted (Linux).
    setVariable("FAKE_NIBBLER_RUNNING", "8095:uncounted");
    settings.port = 8095;
    plan = ServerMemory::runPlan(layout, settings, options, &error);
    setVariable("FAKE_NIBBLER_RUNNING", nullptr);
    NIBBLER_VERIFY(plan.has_value());
    NIBBLER_COMPARE(plan->runningPid, 4242);
    NIBBLER_VERIFY(!plan->runningCounted);
    NIBBLER_COMPARE(plan->runningDeviceBytes, 0.0);
}

// The dry run plans the start that would follow: with the model folder of
// the settings, so the files it sizes are the ones that would be loaded.
NIBBLER_TEST_CASE(thePlanIsAskedWithTheModelFolder)
{
    TempDir dir("nibbler-memory");
    NIBBLER_VERIFY(dir.isValid());
    const ServerLayout layout(dir.path() + "/Nibbler");
    std::filesystem::create_directories(Paths::toFsPath(layout.binDir()));
    std::error_code copied;
    std::filesystem::copy_file(Paths::toFsPath(FAKE_NIBBLER_EXE), Paths::toFsPath(layout.exe()), copied);
    NIBBLER_VERIFY(!copied);
    const std::string folder = dir.path() + "/my models/checkpoint";
    std::filesystem::create_directories(Paths::toFsPath(folder));

    std::string why;
    const ServerOptions options = ServerOptions::probe(layout.exe(), &why);
    NIBBLER_VERIFY(options.supports("--plan"));
    NIBBLER_VERIFY(options.supports("--model-dir"));
    ServerSettings settings;
    settings.modelDir = Paths::toNative(folder);
    std::string error;
    const std::optional<MemoryPlan> plan = ServerMemory::runPlan(layout, settings, options, &error);
    NIBBLER_VERIFY(plan.has_value());
    NIBBLER_VERIFY(plan->ok);

    // What it was asked with: the start's own arguments and --plan, which
    // the stand-in repeats on its error output.
    std::vector<std::string> arguments = ServerCommand::arguments(layout, settings, options);
    arguments.push_back("--plan");
    ConsoleProgram::Options run;
    run.captureErrors = true;
    const ConsoleProgram::Result result = ConsoleProgram::run(layout.exe(), arguments, run);
    NIBBLER_VERIFY(result.ok());
    NIBBLER_VERIFY(contains(result.output, " --model-dir [" + Paths::toNative(folder) + "]"));
    NIBBLER_VERIFY(contains(result.output, " --plan"));
}

// This PC, read for real: printed, as it depends on the machine.
NIBBLER_TEST_CASE(readsThisPc)
{
    const MemoryFacts facts = ServerMemory::read();
#ifndef _WIN32
    // Linux reads the system's memory alone, and whether a server runs.
    NIBBLER_COMPARE(facts.gpuShareBytes, 0.0);
    NIBBLER_COMPARE(facts.installedBytes, facts.windowsBytes);
    std::cout << "   a nibbler running: " << (facts.serverPid > 0 ? std::to_string(facts.serverPid) : "none") << '\n';
#endif
    NIBBLER_VERIFY(facts.windowsBytes > 0);
    NIBBLER_VERIFY(facts.windowsFreeBytes > 0);
    NIBBLER_VERIFY(facts.installedBytes >= facts.windowsBytes);
    std::cout << "   this PC: " << facts.installedBytes / kGiB << " GB installed, GPU share "
              << facts.gpuShareBytes / kGiB << " GB, Windows " << facts.windowsBytes / kGiB << " GB ("
              << facts.windowsFreeBytes / kGiB << " free), the GPU maps " << facts.sharedGpuBytes / kGiB
              << " GB\n";
    const PcCheckItem item = ServerMemory::check(facts);
    std::cout << "   " << item.name << ": " << item.value << (item.fix.empty() ? "" : " -- " + item.fix) << '\n';
}

// For a server with the newer defaults: settings at those defaults are
// not the user's own, and the recipe puts the tables in the share, which
// takes the wide rounds and the index copy off with them (their default
// there, and their 0.6 GB and 5 % a 64 GB PC lacks); the 8-bit cache stays
// on. The wide rounds turned off by hand on such a server are the user's
// own, as on an older one turned on.
NIBBLER_TEST_CASE(theSettingsFor64GbOfAServerWithTheNewerDefaults)
{
    ServerOptions options = newestServer();
    options.flags.push_back("--no-kv8");
    std::sort(options.flags.begin(), options.flags.end());
    NIBBLER_VERIFY(options.newDefaults());

    const ServerSettings saved = ServerSettings::defaultsFor(true);
    const ServerMemory::SixtyFourGbChoice choice = ServerMemory::sixtyFourGb(saved, options);
    NIBBLER_VERIFY(!choice.own);
    NIBBLER_VERIFY(choice.missing.empty());
    const ServerSettings& out = choice.settings;
    NIBBLER_VERIFY(out.newDefaults);
    NIBBLER_VERIFY(out.tablesGpu && out.kv8);
    NIBBLER_VERIFY(!out.copyWide && !out.qsaKey16);
    NIBBLER_VERIFY(out.snapStride);
    NIBBLER_COMPARE(out.ctx, 81920);

    ServerSettings narrow = saved;
    narrow.copyWide = false;
    NIBBLER_VERIFY(ServerMemory::sixtyFourGb(narrow, options).own);

    // An older server's settings as before: the tables in, nothing else
    // taken along.
    const ServerMemory::SixtyFourGbChoice older = ServerMemory::sixtyFourGb(ServerSettings(), newestServer());
    NIBBLER_VERIFY(!older.own);
    NIBBLER_VERIFY(older.settings.tablesGpu && older.settings.kv8 && !older.settings.copyWide);
}
