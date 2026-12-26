#include "ServerMemory.h"

#include "ConsoleProgram.h"
#include "core/utils/StringUtils.h"

#include <algorithm>
#include <cmath>

#include <nlohmann/json.hpp>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <dxgi.h>
#include <wrl/client.h>
#else
#include "ProcessTableLinux.h"
#include "core/utils/Paths.h"

#include <cstdlib>
#endif

namespace nibbler::ServerMemory {

namespace {

using Json = nlohmann::json;

// GB here is 2^30 bytes, as in the PC check and the server's own words.
constexpr double kGiB = 1024.0 * 1024.0 * 1024.0;
constexpr double kMiB = 1024.0 * 1024.0;

// The server 0.4.2's needs (ServerMemory::need()).
constexpr double kTablesBytes = 20.26 * kGiB;
// Of them the n-gram table, which --ngram-ssd leaves on the SSD, and the
// bytes of one of its rows as in the files and with --ngram-bits 5 and 4.
constexpr double kNgramTableBytes = 19.07 * kGiB;
constexpr double kNgramRowBytes = 128, kNgramRowBytes5 = 88, kNgramRowBytes4 = 72;
constexpr double kSnapshotBytes = 74.4 * kMiB;
constexpr double kBuffersBytes = 160 * kMiB;
constexpr double kWeightsBytes = 21.69 * kGiB;
constexpr double kEngineBytes = 2.7 * kGiB;
// One request at a time: the server's plan of the settings for 64 GB (its
// docs/memory.md: an engine of 2.90 GiB with its 1 GiB cache).
constexpr double kEngineOneRequestBytes = 1.9 * kGiB;
constexpr double kLeastCacheBytes = 1.0 * kGiB;
// The vision tower without its cache: weights and workspace.
constexpr double kVisionBytes = 1.1 * kGiB;
constexpr double kVisionCacheMiB = 512;

// What the display and the driver keep of the share.
constexpr double kShareOverheadBytes = 2.5 * kGiB;
// What the display alone keeps of a share at the least: the server's rule
// for a need past the NVIDIA app's cap (its memplan.cpp; a 48 GB share on
// a 64 GB laptop had 0.6 GiB in use at start).
constexpr double kShareDisplayBytes = 1.0 * kGiB;
// The room left for Windows beside the pinned memory, and in the GPU's
// mappable part beside it.
constexpr double kWindowsMarginBytes = 2.0 * kGiB;
// What Windows and its programs hold counts at most this much: the share
// is a setting for every day, and more held now is the free check's
// matter (close programs), not the share's.
constexpr double kHeldCapBytes = 16.0 * kGiB;
constexpr double kSegmentMarginBytes = 1.0 * kGiB;
// A mappable part this much above the pinned memory is no limit worth
// naming.
constexpr double kSegmentNamedBytes = 8.0 * kGiB;
// Free memory the start needs beyond the pinned memory itself.
constexpr double kFreeMarginBytes = 1.0 * kGiB;
// DXGI reports the share a few megabytes below the value set.
constexpr double kShareSlackGb = 0.5;
// From this share on, a 0.4.2 server's own cache grows past 4 GiB (and
// takes 64 snapshots, the rule of the servers without --plan); a cache of
// a set size then leaves this much of the share for the rest, at most 16
// GiB as its own rule.
constexpr double kLegacyGrowsGb = 44;
constexpr double kLegacyRestGb = 38;
// The NVIDIA app gives the GPU at most three quarters of the memory
// installed, in whole GB: 48 of 64 (asked for 50, it sets 48 again; a
// 64 GB laptop, 2026-12-20), 96 of 128.
constexpr int kShareMostPercent = 75;
// An automatic snapshot pool (the server's src/engine/memplan.h): 32; 64
// once the cache is larger than 4 GiB; in servers after 0.4.6 8 per
// request then, at least 64, half as many again with snapStride, at most
// 128.
constexpr int kSnapAutoLarge = 64;
constexpr int kSnapAutoPerSlot = 8;
constexpr int kSnapAutoMax = 128;

#ifdef _WIN32
constexpr UINT kNvidiaVendor = 0x10de;
#endif

std::string gb(double bytes)
{
    return format("%.1f GB", bytes / kGiB);
}

double numberOf(const Json& object, const char* key)
{
    if (!object.is_object())
        return 0;
    const auto it = object.find(key);
    return it != object.end() && it->is_number() ? it->get<double>() : 0.0;
}

std::string stringOf(const Json& object, const char* key)
{
    if (!object.is_object())
        return {};
    const auto it = object.find(key);
    return it != object.end() && it->is_string() ? it->get<std::string>() : std::string();
}

bool boolOf(const Json& object, const char* key)
{
    if (!object.is_object())
        return false;
    const auto it = object.find(key);
    return it != object.end() && it->is_boolean() && it->get<bool>();
}

// The server writes its reasons to follow "the engine did not start: ":
// as a sentence of its own, they begin with a capital and end with a full
// stop.
std::string sentence(std::string text)
{
    text = trimmed(text);
    if (text.empty())
        return text;
    if (text[0] >= 'a' && text[0] <= 'z')
        text[0] = static_cast<char>(text[0] - 'a' + 'A');
    if (text.back() != '.' && text.back() != '!' && text.back() != '?')
        text += '.';
    return text;
}

const Json& member(const Json& object, const char* key)
{
    static const Json none;
    if (!object.is_object())
        return none;
    const auto it = object.find(key);
    return it != object.end() ? *it : none;
}

// What the settings leave in memory of the n-gram table.
double ngramTableBytes(const ServerSettings& settings)
{
    if (settings.ngramSsd)
        return 0.0;
    const double row = settings.ngramBits == 5 ? kNgramRowBytes5
                     : settings.ngramBits == 4 ? kNgramRowBytes4
                                               : kNgramRowBytes;
    return kNgramTableBytes * row / kNgramRowBytes;
}

} // namespace

ServerNeed need(const ServerSettings& settings, int snapshots)
{
    ServerNeed out;
    const double history = 4.0 * std::max(1, settings.slots) * static_cast<double>(std::max(0, settings.ctx));
    // Resume points set in the settings are what the server takes.
    const int resumePoints = std::max(0, settings.snapshots.value_or(snapshots));
    const double tables = kTablesBytes - kNgramTableBytes + ngramTableBytes(settings);
    const double pinnedTables = settings.tablesGpu ? 0.0 : tables;
    out.pinnedBytes = pinnedTables + resumePoints * kSnapshotBytes + kBuffersBytes + history;
    const double cache = settings.kvGib > 0 ? settings.kvGib * kGiB : kLeastCacheBytes;
    const double vision = settings.images
        ? kVisionBytes + settings.imageCacheMib.value_or(static_cast<int>(kVisionCacheMiB)) * kMiB
        : 0.0;
    const double engine = settings.slots <= 1 ? kEngineOneRequestBytes : kEngineBytes;
    out.deviceBytes = kWeightsBytes + (tables - pinnedTables) + engine + cache + vision;
    return out;
}

int grownSnapshots(int slots, bool snapStride, bool perSlot)
{
    if (!perSlot)
        return kSnapAutoLarge;
    int want = std::max(kSnapAutoLarge, slots * kSnapAutoPerSlot);
    if (snapStride)
        want += want / 2;
    return std::min(want, kSnapAutoMax);
}

bool snapshotsPerSlot(const ServerOptions& options)
{
    return options.supports("--prompt-slice-ms");
}

int shareMostGb(double installedGb)
{
    // The modules in whole GB, as the NVIDIA app counts them: 64 GB
    // reported a few MB short is still 64.
    const long long installed = std::llround(installedGb);
    return installed > 0 ? static_cast<int>(installed * kShareMostPercent / 100) : 0;
}

ServerSettings sixtyFourGbSettings(ServerSettings base)
{
    // Measured on a 64 GB laptop with a 48 GB share (issue #4, 2026-12-20:
    // 47.6 of 48 GB in use, 140-200 tok/s) and on the 128 GB one with the
    // share's free memory held to 47.41 GiB: a block of 44.35 GiB, 0.14 for
    // the CUDA graphs and 1 GiB of headroom leave 0.8 GiB with pictures,
    // 1.9 without. The tables in the share turn the wide rounds and the
    // index copy off where they are at the newer servers' default.
    base.setTablesGpu(true);
    base.ctx = 81920;
    base.slots = 1;
    base.kv8 = true;
    base.kvGib = 1;
    base.images = true;
    base.imageCacheMib = 32;
    base.promptChunk = 4096;
    base.snapshots = 8;
    return base;
}

namespace {

// The recipe as the App had it before (0.3.4): 64K tokens, no pictures,
// the server's prompt chunk and picture cache. Settings saved from it are
// the recipe's, not the user's.
bool earlierSixtyFourGb(const ServerSettings& s)
{
    return s.tablesGpu && s.ctx == 65536 && s.slots == 1 && s.kv8 && s.kvGib == 1 && !s.images
        && s.snapshots == std::optional<int>(8) && s.promptChunk == 0 && !s.imageCacheMib;
}

} // namespace

SixtyFourGbChoice sixtyFourGb(const ServerSettings& saved, const ServerOptions& options)
{
    // The defaults of the server the settings were read for, the wide
    // rounds' as the tables saved have them.
    const ServerSettings defaults = ServerSettings::defaultsFor(saved.newDefaults, saved.tablesGpu);
    const ServerSettings recipe = sixtyFourGbSettings(ServerSettings::defaultsFor(saved.newDefaults));
    SixtyFourGbChoice choice;
    choice.settings = saved;

    // The user's own where a setting that changes what a start takes is
    // neither the default nor the recipe's. The network, the key, the
    // folders and the speed options are no matter of memory here. Pictures
    // off is the recipe's leaner choice (the server's docs/memory.md), kept
    // as it is, and settings of the earlier recipe are the recipe's too.
    const auto byHand = [](const auto& field, const auto& recipeValue, const auto& defaultValue) {
        return !(field == recipeValue) && !(field == defaultValue);
    };
    const bool earlier = earlierSixtyFourGb(saved);
    choice.own = !earlier
        && (byHand(saved.tablesGpu, recipe.tablesGpu, false)
            || byHand(saved.ctx, recipe.ctx, defaults.ctx) || byHand(saved.slots, recipe.slots, defaults.slots)
            || byHand(saved.kv8, recipe.kv8, defaults.kv8) || byHand(saved.kvGib, recipe.kvGib, defaults.kvGib)
            || byHand(saved.snapshots, recipe.snapshots, defaults.snapshots)
            || byHand(saved.imageCacheMib, recipe.imageCacheMib, defaults.imageCacheMib)
            || byHand(saved.promptChunk, recipe.promptChunk, defaults.promptChunk)
            || saved.copyWide != defaults.copyWide || saved.hostCacheGib != defaults.hostCacheGib);
    if (choice.own)
        return choice;

    // Each setting of the recipe by the option that passes it: where the
    // server does not take the option, the setting would not reach it.
    ServerSettings& out = choice.settings;
    const auto take = [&](const char* flag, auto& field, const auto& value) {
        if (options.supports(flag))
            field = value;
        else
            choice.missing.push_back(flag);
    };
    if (options.supports("--tables-gpu"))
        out.setTablesGpu(recipe.tablesGpu);
    else
        choice.missing.push_back("--tables-gpu");
    take("--ctx", out.ctx, recipe.ctx);
    take("--slots", out.slots, recipe.slots);
    take("--kv8", out.kv8, recipe.kv8);
    take("--kv-gib", out.kvGib, recipe.kvGib);
    take("--snapshots", out.snapshots, recipe.snapshots);
    // These only where the recipe has its own: at the server's own there is
    // nothing to pass, and an older server misses nothing.
    const auto takeOwn = [&](const char* flag, auto& field, const auto& value, const auto& defaultValue) {
        if (value == defaultValue)
            field = value;
        else
            take(flag, field, value);
    };
    // Pictures as saved: on as the recipe has them, or off, its leaner
    // choice.
    if (!saved.images)
        out.images = false;
    else
        takeOwn("--no-vision", out.images, recipe.images, defaults.images);
    takeOwn("--prompt-chunk", out.promptChunk, recipe.promptChunk, defaults.promptChunk);
    takeOwn("--image-cache-mib", out.imageCacheMib, recipe.imageCacheMib, defaults.imageCacheMib);
    return choice;
}

#ifdef _WIN32
MemoryFacts read()
{
    MemoryFacts facts;
    ULONGLONG kilobytes = 0;
    if (GetPhysicallyInstalledSystemMemory(&kilobytes) && kilobytes > 0)
        facts.installedBytes = static_cast<double>(kilobytes) * 1024.0;
    MEMORYSTATUSEX status = {};
    status.dwLength = sizeof(status);
    if (GlobalMemoryStatusEx(&status)) {
        facts.windowsBytes = static_cast<double>(status.ullTotalPhys);
        facts.windowsFreeBytes = static_cast<double>(status.ullAvailPhys);
        facts.commitLimitBytes = static_cast<double>(status.ullTotalPageFile);
    }
    // The NVIDIA adapter with the largest share, as the PC check reads it.
    Microsoft::WRL::ComPtr<IDXGIFactory1> factory;
    if (SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) {
        for (UINT i = 0;; ++i) {
            Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
            if (FAILED(factory->EnumAdapters1(i, &adapter)))
                break;
            DXGI_ADAPTER_DESC1 desc = {};
            if (SUCCEEDED(adapter->GetDesc1(&desc)) && desc.VendorId == kNvidiaVendor
                && static_cast<double>(desc.DedicatedVideoMemory) > facts.gpuShareBytes) {
                facts.gpuShareBytes = static_cast<double>(desc.DedicatedVideoMemory);
                facts.sharedGpuBytes = static_cast<double>(desc.SharedSystemMemory);
            }
        }
    }
    return facts;
}
#else
MemoryFacts fromMeminfo(std::string_view meminfo)
{
    MemoryFacts facts;
    for (const std::string& line : split(meminfo, '\n')) {
        // "MemTotal:       130766584 kB"
        const size_t colon = line.find(':');
        if (colon == std::string::npos)
            continue;
        const std::string key = line.substr(0, colon);
        if (key != "MemTotal" && key != "MemAvailable")
            continue;
        const std::string rest = trimmed(std::string_view(line).substr(colon + 1));
        char* end = nullptr;
        const double value = std::strtod(rest.c_str(), &end);
        if (end == rest.c_str() || value < 0)
            continue;
        const std::string unit = trimmed(std::string_view(end));
        const double bytes = unit == "kB" ? value * 1024.0 : value;
        if (key == "MemTotal") {
            facts.installedBytes = bytes;
            facts.windowsBytes = bytes;
        } else {
            facts.windowsFreeBytes = bytes;
        }
    }
    return facts;
}

MemoryFacts read()
{
    std::string meminfo;
    MemoryFacts facts = Paths::readFile("/proc/meminfo", &meminfo) ? fromMeminfo(meminfo) : MemoryFacts();
    const std::vector<int> servers = ProcessTable::named("nibbler");
    facts.serverPid = servers.empty() ? 0 : servers.front();
    return facts;
}
#endif

MemoryFacts fromPc(const PcFacts& pc)
{
    MemoryFacts facts;
    facts.installedBytes = pc.installedMemoryBytes;
    facts.gpuShareBytes = pc.gpuShareBytes;
    facts.windowsBytes = pc.windowsMemoryBytes;
    facts.windowsFreeBytes = pc.windowsFreeBytes;
    facts.sharedGpuBytes = pc.sharedGpuMemoryBytes;
#ifdef _WIN32
    facts.commitLimitBytes = pc.commitLimitBytes;
#else
    facts.serverPid = pc.serverPid;
#endif
    return facts;
}

ShareRange shareRange(const MemoryFacts& facts, const ServerNeed& need)
{
    ShareRange range;
    const double installed =
        facts.installedBytes > 0 ? facts.installedBytes : facts.windowsBytes + facts.gpuShareBytes;
    range.installedGb = installed / kGiB;
    range.minGb = std::max(32, static_cast<int>(std::ceil((need.deviceBytes + kShareOverheadBytes) / kGiB / 8.0)) * 8);
    // Windows keeps what it and its programs hold now -- a smaller share
    // does not change that -- and the pinned memory.
    const double held = facts.windowsFreeBytes > 0 && facts.windowsBytes > facts.windowsFreeBytes
        ? std::min(kHeldCapBytes, facts.windowsBytes - facts.windowsFreeBytes)
        : 0.0;
    double windowsNeed = held + need.pinnedBytes + kWindowsMarginBytes;
    // The GPU's mappable part is a fixed fraction of Windows' memory (half
    // by default; three quarters on some machines): the pinned memory has
    // to fit it.
    if (facts.sharedGpuBytes > 0 && facts.windowsBytes > 0) {
        const double fraction = facts.sharedGpuBytes / facts.windowsBytes;
        windowsNeed = std::max(windowsNeed, (need.pinnedBytes + kSegmentMarginBytes) / fraction);
    }
    range.maxGb = static_cast<int>(std::floor((installed - windowsNeed) / kGiB));
    // No more than the NVIDIA app gives. Past it the 8 GB step would ask
    // for a share it cannot set: the most it gives, where the GPU side fits
    // that with what the display keeps (the server's own rule).
    if (const int most = shareMostGb(range.installedGb); most > 0) {
        range.maxGb = std::min(range.maxGb, most);
        if (range.minGb > most && need.deviceBytes + kShareDisplayBytes <= most * kGiB)
            range.minGb = most;
    }
    range.windowsGb = range.installedGb - range.maxGb;
    return range;
}

std::string shareAdvice(const MemoryFacts& facts, const ShareRange& range)
{
    const double share = facts.gpuShareBytes / kGiB;
    if (range.maxGb < range.minGb)
        return format("This PC has too little memory for the model: it needs a GPU share of at least %d GB "
                      "and about %.0f GB for Windows, of %.0f GB.",
                      range.minGb, range.windowsGb, range.installedGb);
    if (share <= range.maxGb + kShareSlackGb && share + kShareSlackGb >= range.minGb)
        return {};
    if (share > range.maxGb) {
        const int percent = range.installedGb > 0
            ? static_cast<int>(std::floor(100.0 * range.maxGb / range.installedGb))
            : 0;
        // Short: it is a row of the setup's PC check, whose window does
        // not scroll. The slider and the share Windows applies can differ,
        // hence the look at Task Manager.
        return format("Lower the GPU's memory share to at most %d GB (about %d %% of %.0f GB where the slider "
                      "shows a percentage): NVIDIA app > System > Advanced > GPU memory, then restart the "
                      "computer and check that Task Manager > Performance > GPU shows at most %d GB of "
                      "dedicated memory.",
                      range.maxGb, percent, range.installedGb, range.maxGb);
    }
    return format("Give the GPU a larger memory share: NVIDIA app > System > Advanced > GPU memory, at least "
                  "%d GB (at most %d GB, so Windows keeps the memory the model needs), then restart the "
                  "computer.",
                  range.minGb, range.maxGb);
}

namespace {

// What the setup's row says the figures came from, where it was the
// installed server's dry run.
constexpr const char* kByThePlan = " (the server's plan)";

#ifdef _WIN32
PcCheckItem windowsCheck(const MemoryFacts& facts, const ServerNeed& needs, const ShareRange& range, bool tablesGpu,
                         const char* source)
{
    PcCheckItem item;
    item.id = "windowsMemory";
    item.name = "Memory for Windows";
    if (facts.windowsBytes <= 0) {
        item.status = PcCheckItem::Status::Unknown;
        item.value = "could not be read";
        return item;
    }
    item.value = format("%s for Windows, %s free; the model keeps about %s there", gb(facts.windowsBytes).c_str(),
                        gb(facts.windowsFreeBytes).c_str(), gb(needs.pinnedBytes).c_str());
    if (tablesGpu)
        item.value += ", its lookup tables in the GPU share";
    // Where the GPU's mappable part is what limits, it is named.
    else if (facts.sharedGpuBytes > 0 && facts.sharedGpuBytes < facts.windowsFreeBytes
             && facts.sharedGpuBytes < needs.pinnedBytes + kSegmentNamedBytes)
        item.value += format(", in the %s the GPU can map", gb(facts.sharedGpuBytes).c_str());
    item.value += source;

    const std::string advice = shareAdvice(facts, range);
    const double share = facts.gpuShareBytes / kGiB;
    if (range.maxGb < range.minGb) {
        item.status = PcCheckItem::Status::Warning;
        item.fix = advice;
    } else if (facts.gpuShareBytes > 0
               && (share > range.maxGb + kShareSlackGb || share + kShareSlackGb < range.minGb)) {
        // The setting decides, not the moment: the model would not load.
        // Too small a share only happens where the tables are in it (a PC
        // with 64 GB, whose share the NVIDIA app holds to 48 GB): below 32
        // GB the share's own check fails.
        item.status = PcCheckItem::Status::Warning;
        item.fix = "The model will not load with this share. " + advice;
    } else if (facts.windowsFreeBytes > 0 && facts.windowsFreeBytes < needs.pinnedBytes + kFreeMarginBytes) {
        item.status = PcCheckItem::Status::Warning;
        item.fix = format("Close programs before the model is loaded: it needs about %s of free memory, and "
                          "%s is free now.",
                          gb(needs.pinnedBytes + kFreeMarginBytes).c_str(), gb(facts.windowsFreeBytes).c_str());
    } else {
        item.status = PcCheckItem::Status::Ok;
    }
    return item;
}
#else
PcCheckItem linuxCheck(const MemoryFacts& facts, double start, const char* source)
{
    PcCheckItem item;
    item.id = "memoryFree";
    item.name = "Memory free now";
    if (facts.serverPid > 0) {
        item.status = PcCheckItem::Status::Ok;
        item.value = format("not checked while Nibbler runs (process %d): it holds part of that memory, "
                            "and checks it at every start",
                            facts.serverPid);
        return item;
    }
    if (facts.windowsBytes <= 0 || facts.windowsFreeBytes <= 0) {
        item.status = PcCheckItem::Status::Unknown;
        item.value = "could not be read";
        return item;
    }
    item.value = format("%s available of %s; a start takes about %s%s", gb(facts.windowsFreeBytes).c_str(),
                        gb(facts.windowsBytes).c_str(), gb(start).c_str(), source);
    if (facts.windowsBytes < start + kWindowsMarginBytes) {
        item.status = PcCheckItem::Status::Warning;
        item.fix = format("This machine has too little memory for the model: a start takes about %s, and it "
                          "has %s.",
                          gb(start).c_str(), gb(facts.windowsBytes).c_str());
    } else if (facts.windowsFreeBytes < start + kFreeMarginBytes) {
        item.status = PcCheckItem::Status::Warning;
        item.fix = format("Before the model is loaded, stop programs that hold memory, other model servers "
                          "above all: it needs about %s, and %s is available now.",
                          gb(start + kFreeMarginBytes).c_str(), gb(facts.windowsFreeBytes).c_str());
    } else {
        item.status = PcCheckItem::Status::Ok;
    }
    return item;
}
#endif

} // namespace

PcCheckItem check(const MemoryFacts& facts, const ServerSettings& settings)
{
    // The model on the GPU and the pinned tables.
    const ServerNeed needs = need(settings);
#ifdef _WIN32
    return windowsCheck(facts, needs, shareRange(facts, needs), settings.tablesGpu, "");
#else
    return linuxCheck(facts, needs.deviceBytes + needs.pinnedBytes, "");
#endif
}

PcCheckItem check(const MemoryPlan& plan)
{
    ServerNeed needs;
    needs.deviceBytes = plan.deviceBytes;
    needs.pinnedBytes = plan.pinnedBytes;
#ifdef _WIN32
    // The server's own range where it gave one; its rule otherwise.
    ShareRange range = shareRange(plan.facts, needs);
    if (plan.minShareGb > 0 && plan.maxShareGb > 0) {
        range.minGb = plan.minShareGb;
        // No more than the NVIDIA app gives, whatever the server says.
        const int most = shareMostGb(range.installedGb);
        range.maxGb = most > 0 ? std::min(plan.maxShareGb, most) : plan.maxShareGb;
        range.windowsGb = range.installedGb - range.maxGb;
    }
    PcCheckItem item = windowsCheck(plan.facts, needs, range, plan.deviceTablesBytes > 0, kByThePlan);
#else
    PcCheckItem item = linuxCheck(plan.facts, needs.deviceBytes + needs.pinnedBytes, kByThePlan);
#endif
    // A start it says would fail: its sentence says what to change.
    if (!plan.ok && item.status != PcCheckItem::Status::Unknown) {
        item.status = PcCheckItem::Status::Warning;
        item.fix = plan.error;
    }
    return item;
}

double legacyCacheGib(const MemoryFacts& facts, const ServerSettings& settings, const ServerOptions& options)
{
    // A server with the dry run plans its memory itself, and a cache set by
    // hand keeps 32 snapshots already. Only servers without it come here,
    // 0.4.2 and before, so their rule holds: 64 snapshots with a grown
    // cache, whatever the requests at once.
    if (options.supports("--plan") || settings.kvGib > 0)
        return 0;
    if (facts.sharedGpuBytes <= 0 || facts.gpuShareBytes / kGiB < kLegacyGrowsGb)
        return 0;
    // 64 snapshots that the GPU can map: nothing to keep from it.
    if (need(settings, 64).pinnedBytes + kSegmentMarginBytes <= facts.sharedGpuBytes)
        return 0;
    return std::clamp(std::floor(facts.gpuShareBytes / kGiB - kLegacyRestGb), 4.0, 16.0);
}

std::optional<MemoryPlan> parsePlan(std::string_view json, std::string* error)
{
    // The answer is one line of JSON; anything before it is no part of it.
    const size_t start = json.find('{');
    const Json root = start == std::string_view::npos ? Json() : Json::parse(json.substr(start), nullptr, false);
    if (root.is_discarded() || !root.is_object() || !root.contains("ok") || !root["ok"].is_boolean()) {
        if (error)
            *error = "the server's plan is no JSON object with \"ok\"";
        return std::nullopt;
    }
    MemoryPlan plan;
    plan.ok = root["ok"].get<bool>();
    plan.error = sentence(stringOf(root, "error"));
    const Json& system = member(root, "system");
    plan.facts.gpuShareBytes = numberOf(system, "gpuShare");
    plan.facts.sharedGpuBytes = numberOf(system, "sharedGpuMemory");
    plan.facts.windowsBytes = numberOf(system, "ramTotal");
    plan.facts.windowsFreeBytes = numberOf(system, "ramFree");
    plan.facts.installedBytes = numberOf(system, "ramInstalled");
    plan.gpuShareUsedBytes = numberOf(system, "gpuShareUsed");
    plan.sharedGpuUsedBytes = numberOf(system, "sharedGpuMemoryUsed");
    plan.unified = boolOf(system, "unified");
    const Json& running = member(system, "runningServer");
    if (running.is_object()) {
        plan.runningPid = static_cast<int>(numberOf(running, "pid"));
        plan.runningCounted = boolOf(running, "counted");
        plan.runningDeviceBytes = numberOf(running, "device");
        plan.runningPinnedBytes = numberOf(running, "pinned");
        plan.runningRamBytes = numberOf(running, "ram");
    }
    const Json& needs = member(root, "need");
    plan.deviceBytes = numberOf(needs, "device");
    plan.pinnedBytes = numberOf(needs, "pinned");
    plan.hostNgramCacheBytes = numberOf(needs, "hostNgramCache");
    // The parts, where the server names them: all of the GPU's three, or
    // none is taken (a part missing would leave a sum that does not add up).
    plan.hasParts = needs.is_object() && needs.contains("deviceWeights") && needs.contains("deviceEngine")
        && needs.contains("deviceVision") && needs.contains("pinnedTables");
    if (plan.hasParts) {
        plan.deviceWeightsBytes = numberOf(needs, "deviceWeights");
        plan.deviceEngineBytes = numberOf(needs, "deviceEngine");
        plan.deviceVisionBytes = numberOf(needs, "deviceVision");
        plan.pinnedTablesBytes = numberOf(needs, "pinnedTables");
        plan.pinnedSnapshotsBytes = numberOf(needs, "pinnedSnapshots");
        plan.pinnedHostTierBytes = numberOf(needs, "pinnedHostTier");
        plan.pinnedBuffersBytes = numberOf(needs, "pinnedBuffers");
        // The finer parts, each where it is named.
        const auto named = [&](const char* key) {
            return needs.contains(key) && needs[key].is_number() ? needs[key].get<double>() : -1.0;
        };
        plan.deviceTablesBytes = named("deviceTables");
        plan.engineRowsBytes = named("engineRows");
        plan.enginePromptBytes = named("enginePrompt");
        plan.engineSlotsBytes = named("engineSlots");
        plan.engineDrafterBytes = named("engineDrafter");
        plan.engineKvPoolBytes = named("engineKvPool");
        plan.engineKey16Bytes = named("engineKey16");
        plan.engineOtherBytes = named("engineOther");
        plan.pinnedExpertsBytes = named("pinnedExperts");
        // Not in `device`: the CUDA graphs and the driver's headroom the
        // share must also have free (servers after 0.4.6).
        plan.deviceGraphsBytes = named("deviceGraphs");
        plan.deviceHeadroomBytes = named("deviceHeadroom");
    }
    const Json& chosen = member(root, "plan");
    plan.kvGib = numberOf(chosen, "kvGib");
    plan.kvAuto = boolOf(chosen, "kvAuto");
    plan.kvTokens = static_cast<int64_t>(numberOf(chosen, "kvTokens"));
    plan.snapshots = static_cast<int>(numberOf(chosen, "snapshots"));
    plan.snapshotsAuto = boolOf(chosen, "snapshotsAuto");
    plan.contextTokens = static_cast<int64_t>(numberOf(chosen, "context"));
    plan.slots = static_cast<int>(numberOf(chosen, "slots"));
    plan.kvPool = boolOf(chosen, "kvPool");
    plan.expertsGpu = static_cast<int>(numberOf(chosen, "expertsGpu"));
    plan.expertsTotal = static_cast<int>(numberOf(chosen, "expertsTotal"));
    const Json& advice = member(root, "advice");
    plan.minShareGb = static_cast<int>(numberOf(advice, "minShareGb"));
    plan.maxShareGb = static_cast<int>(numberOf(advice, "maxShareGb"));
    plan.advice = stringOf(advice, "text");
    if (!plan.ok && plan.error.empty())
        plan.error = "The server would not start with these settings.";
    return plan;
}

std::optional<MemoryPlan> runPlan(const ServerLayout& layout, const ServerSettings& settings,
                                  const ServerOptions& options, std::string* error,
                                  std::function<bool()> cancelled, const std::vector<std::string>& extra)
{
    if (!options.supports("--plan")) {
        if (error)
            *error = "this server has no dry run (--plan)";
        return std::nullopt;
    }
    std::vector<std::string> arguments = ServerCommand::arguments(layout, settings, options);
    arguments.insert(arguments.end(), extra.begin(), extra.end());
    // NIBBLER_PROMPT_K8, which a start sets where the settings choose the
    // prompt path, is not set here: it changes the GPU side by a few
    // hundred MB at most, and the start plans again with it.
    return runPlanWith(layout.exe(), std::move(arguments), error, std::move(cancelled));
}

std::optional<MemoryPlan> runPlanWith(const std::string& exe, std::vector<std::string> arguments,
                                      std::string* error, std::function<bool()> cancelled)
{
    arguments.push_back("--plan");
    ConsoleProgram::Options run;
    // It reads the headers of the model's files: a second or two.
    run.timeoutMs = 60000;
    run.cancelled = std::move(cancelled);
    run.maxOutputBytes = 256 * 1024;
    const ConsoleProgram::Result result = ConsoleProgram::run(exe, arguments, run);
    if (!result.started || result.timedOut || result.cancelled) {
        if (error)
            *error = result.error.empty() ? std::string(kServerExeName) + " --plan did not run" : result.error;
        return std::nullopt;
    }
    // The answer stands whatever the exit code: 1 says the start would fail.
    std::string why;
    std::optional<MemoryPlan> plan = parsePlan(result.output, &why);
    if (!plan && error)
        *error = format("%s (exit code %lu)", why.c_str(), result.exitCode);
    return plan;
}

} // namespace nibbler::ServerMemory
