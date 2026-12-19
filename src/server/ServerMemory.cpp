#include "ServerMemory.h"

#include "ConsoleProgram.h"
#include "core/utils/StringUtils.h"

#include <algorithm>
#include <cmath>

#include <nlohmann/json.hpp>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <dxgi.h>
#include <wrl/client.h>

namespace nibbler::ServerMemory {

namespace {

using Json = nlohmann::json;

// GB here is 2^30 bytes, as in the PC check and the server's own words.
constexpr double kGiB = 1024.0 * 1024.0 * 1024.0;
constexpr double kMiB = 1024.0 * 1024.0;

// The server 0.4.2's needs (ServerMemory::need()).
constexpr double kTablesBytes = 20.26 * kGiB;
constexpr double kSnapshotBytes = 74.4 * kMiB;
constexpr double kBuffersBytes = 160 * kMiB;
constexpr double kWeightsBytes = 21.69 * kGiB;
constexpr double kEngineBytes = 2.7 * kGiB;
constexpr double kLeastCacheBytes = 1.0 * kGiB;
// The vision tower without its cache: weights and workspace.
constexpr double kVisionBytes = 1.1 * kGiB;
constexpr double kVisionCacheMiB = 512;

// What the display and the driver keep of the share.
constexpr double kShareOverheadBytes = 2.5 * kGiB;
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
// takes 64 snapshots); a cache of a set size then leaves this much of the
// share for the rest, at most 16 GiB as its own rule.
constexpr double kLegacyGrowsGb = 44;
constexpr double kLegacyRestGb = 38;

constexpr UINT kNvidiaVendor = 0x10de;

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

} // namespace

ServerNeed need(const ServerSettings& settings, int snapshots)
{
    ServerNeed out;
    const double history = 4.0 * std::max(1, settings.slots) * static_cast<double>(std::max(0, settings.ctx));
    out.pinnedBytes = kTablesBytes + std::max(0, snapshots) * kSnapshotBytes + kBuffersBytes + history;
    const double cache = settings.kvGib > 0 ? settings.kvGib * kGiB : kLeastCacheBytes;
    const double vision = settings.images
        ? kVisionBytes + settings.imageCacheMib.value_or(static_cast<int>(kVisionCacheMiB)) * kMiB
        : 0.0;
    out.deviceBytes = kWeightsBytes + kEngineBytes + cache + vision;
    return out;
}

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

MemoryFacts fromPc(const PcFacts& pc)
{
    MemoryFacts facts;
    facts.installedBytes = pc.installedMemoryBytes;
    facts.gpuShareBytes = pc.gpuShareBytes;
    facts.windowsBytes = pc.windowsMemoryBytes;
    facts.windowsFreeBytes = pc.windowsFreeBytes;
    facts.sharedGpuBytes = pc.sharedGpuMemoryBytes;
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

PcCheckItem check(const MemoryFacts& facts, const ServerSettings& settings)
{
    PcCheckItem item;
    item.id = "windowsMemory";
    item.name = "Memory for Windows";
    if (facts.windowsBytes <= 0) {
        item.status = PcCheckItem::Status::Unknown;
        item.value = "could not be read";
        return item;
    }
    const ServerNeed needs = need(settings);
    const ShareRange range = shareRange(facts, needs);
    item.value = format("%s for Windows, %s free; the model keeps about %s there", gb(facts.windowsBytes).c_str(),
                        gb(facts.windowsFreeBytes).c_str(), gb(needs.pinnedBytes).c_str());
    // Where the GPU's mappable part is what limits, it is named.
    if (facts.sharedGpuBytes > 0 && facts.sharedGpuBytes < facts.windowsFreeBytes
        && facts.sharedGpuBytes < needs.pinnedBytes + kSegmentNamedBytes)
        item.value += format(", in the %s the GPU can map", gb(facts.sharedGpuBytes).c_str());

    const std::string advice = shareAdvice(facts, range);
    const double share = facts.gpuShareBytes / kGiB;
    if (range.maxGb < range.minGb) {
        item.status = PcCheckItem::Status::Warning;
        item.fix = advice;
    } else if (facts.gpuShareBytes > 0 && share > range.maxGb + kShareSlackGb) {
        // The setting decides, not the moment: the model would not load.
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

double legacyCacheGib(const MemoryFacts& facts, const ServerSettings& settings, const ServerOptions& options)
{
    // A server with the dry run plans its memory itself, and a cache set by
    // hand keeps 32 snapshots already.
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
    const Json& needs = member(root, "need");
    plan.deviceBytes = numberOf(needs, "device");
    plan.pinnedBytes = numberOf(needs, "pinned");
    const Json& chosen = member(root, "plan");
    plan.kvGib = numberOf(chosen, "kvGib");
    plan.kvAuto = boolOf(chosen, "kvAuto");
    plan.kvTokens = static_cast<int64_t>(numberOf(chosen, "kvTokens"));
    plan.snapshots = static_cast<int>(numberOf(chosen, "snapshots"));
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
                                  std::function<bool()> cancelled)
{
    if (!options.supports("--plan")) {
        if (error)
            *error = "this server has no dry run (--plan)";
        return std::nullopt;
    }
    std::vector<std::string> arguments = ServerCommand::arguments(layout, settings, options);
    arguments.push_back("--plan");
    ConsoleProgram::Options run;
    // It reads the headers of the model's files: a second or two.
    run.timeoutMs = 60000;
    run.cancelled = std::move(cancelled);
    run.maxOutputBytes = 256 * 1024;
    // NIBBLER_PROMPT_K8, which a start sets where the settings choose the
    // prompt path, is not set here: it changes the GPU side by a few
    // hundred MB at most, and the start plans again with it.
    const ConsoleProgram::Result result = ConsoleProgram::run(layout.exe(), arguments, run);
    if (!result.started || result.timedOut || result.cancelled) {
        if (error)
            *error = result.error.empty() ? std::string("nibbler.exe --plan did not run") : result.error;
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
