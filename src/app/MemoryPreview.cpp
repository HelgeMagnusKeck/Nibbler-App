// What the server's settings cost in memory, from its dry run: the bars
// and the plans run for them in the background.
#include "MemoryPreview.h"

#include "core/Machine.h"
#include "core/utils/StringUtils.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdlib>

namespace nibbler {

namespace {

using MemoryView::kGiB;

// Under this a difference is no difference: the figures have one decimal.
constexpr double kNoChangeBytes = 0.05 * kGiB;

// The server's rule for a cache it sizes itself (src/engine/memplan.h):
// 4 GiB at least, 16 at most, what the share leaves above the engine's
// block and a 6 GiB reserve; 1 GiB where even 4 do not fit.
constexpr double kKvAutoMinGiB = 4.0;
constexpr double kKvAutoMaxGiB = 16.0;
constexpr double kKvAutoReserveGiB = 6.0;
constexpr double kKvAutoFloorGiB = 1.0;
constexpr double kKvAutoHeadroomGiB = 1.0;
// Its resume points where it sizes them: more than 32 where the cache is
// larger than 4 GiB and the pinned room has 4 GiB to spare beside them
// (ServerMemory::grownSnapshots(): 64; in servers after 0.4.6 8 per
// request, at least 64, half as many again with snapStride, at most 128,
// stepping down by 16 to 32 where the room is short), else 32 (fewer,
// halved, where those do not fit, down to 8).
constexpr int kSnapAuto = 32;
constexpr int kSnapStep = 16;
constexpr int kSnapAutoMin = 8;
constexpr double kPinnedGrowRoomGiB = 4.0;
// What the display and the driver keep of the share, and the margins the
// server keeps beside the pinned memory (src/engine/memplan.cpp).
constexpr double kShareOverheadBytes = 2.5 * kGiB;
// Of that, the display's part, where the plan names the CUDA graphs and
// the driver's headroom itself (servers after 0.4.6).
constexpr double kShareDisplayBytes = 1.0 * kGiB;
constexpr double kSegmentMarginBytes = 1.0 * kGiB;
constexpr double kUnifiedMarginBytes = 2.0 * kGiB;

// The pinned memory's name: Windows' on Windows; on Linux the system's.
#ifdef _WIN32
constexpr const char* kPinnedMemory = "Windows memory";
constexpr const char* kPinnedShort = "RAM";
constexpr const char* kPlainMemory = "Windows memory";
#else
constexpr const char* kPinnedMemory = "pinned system memory";
constexpr const char* kPinnedShort = "RAM";
constexpr const char* kPlainMemory = "system memory";
#endif
// After the size of the GPU's memory: a share of the one memory, or on x64
// the GPU's own.
constexpr const char* kShareWord = Machine::kX64 ? "" : " share";

std::string signedGb(double bytes)
{
    // The minus sign, not the hyphen: U+2212.
    return format("%s%.1f GB", bytes < 0 ? "\xe2\x88\x92" : "+", std::fabs(bytes) / kGiB);
}

bool changes(double bytes)
{
    return std::fabs(bytes) >= kNoChangeBytes;
}

} // namespace

// ---------------------------------------------------------------------
// The bars
// ---------------------------------------------------------------------

double MemoryBarModel::needBytes() const
{
    double sum = 0;
    for (const MemorySegment& part : parts)
        sum += part.bytes;
    return sum;
}

double MemoryBarModel::freeBytes() const
{
    return capacityBytes - othersBytes - needBytes();
}

namespace MemoryView {

std::string gb(double bytes)
{
    return format("%.1f GB", bytes / kGiB);
}

namespace {

// The cache an automatic plan would have had with nothing loaded, by the
// server's rule, and the sums that follow from it.
MemoryPlan resizedCache(const MemoryPlan& plan)
{
    MemoryPlan out = plan;
    const double kvBytes = plan.kvGib * kGiB;
    // The engine's block without the cache: its buffers.
    const double engineRest = std::max(0.0, plan.deviceEngineBytes - kvBytes);
    const double fixed = plan.deviceWeightsBytes + engineRest + plan.deviceVisionBytes;
    // What is free of the share with nothing loaded: the share less the
    // display's part; on unified memory less the pinned memory too, which
    // comes out of the same memory first.
    double free = plan.facts.gpuShareBytes - kShareOverheadBytes;
    if (plan.unified)
        free -= plan.pinnedBytes;
    const double blockMin = fixed + kKvAutoMinGiB * kGiB;
    const double spare = free - blockMin - kKvAutoReserveGiB * kGiB;
    // The CUDA graphs come after the block, where the server names them.
    const double shortBy = blockMin + std::max(0.0, plan.deviceGraphsBytes) + kKvAutoHeadroomGiB * kGiB - free;
    double kv = kKvAutoMinGiB;
    if (spare > 0)
        kv = std::min(kKvAutoMaxGiB, kKvAutoMinGiB + spare / kGiB);
    else if (shortBy > 0)
        kv = std::max(kKvAutoFloorGiB, kKvAutoMinGiB - shortBy / kGiB);
    if (plan.kvGib > 0)
        out.kvTokens = static_cast<int64_t>(std::llround(static_cast<double>(plan.kvTokens) * kv / plan.kvGib));
    out.kvGib = kv;
    out.deviceEngineBytes = engineRest + kv * kGiB;
    if (out.engineKvPoolBytes >= 0)
        out.engineKvPoolBytes = kv * kGiB;
    out.deviceBytes = plan.deviceBytes + (kv - plan.kvGib) * kGiB;
    return out;
}

} // namespace

MemoryPlan asIfUnloaded(const MemoryPlan& plan, const SnapshotRule& rule)
{
    MemoryPlan out = plan;
    if (!plan.hasParts || plan.facts.gpuShareBytes <= 0)
        return out;
    // A cache passed as the one of a plan made with nothing loaded stands;
    // one the server sized from the little that was free is sized again.
    if (plan.kvAuto && !plan.kvFromUnloaded)
        out = resizedCache(plan);
    const double kv = out.kvGib;

    // The resume points the server would take with that cache, where it
    // chooses them: by the room the GPU can map (or the memory, without
    // that figure), as with nothing loaded.
    if (plan.snapshotsAuto && plan.snapshots > 0) {
        const double each = plan.pinnedSnapshotsBytes / plan.snapshots;
        const double rest = plan.pinnedBytes - plan.pinnedSnapshotsBytes;
        double room = plan.facts.sharedGpuBytes > 0 ? plan.facts.sharedGpuBytes - kSegmentMarginBytes
                                                    : plan.facts.windowsBytes - kUnifiedMarginBytes;
        if (plan.unified)
            room -= out.deviceBytes;
        int n = kSnapAuto;
        // A cache set by hand grows the pool too in the newer servers.
        if (kv > kKvAutoMinGiB && (plan.kvAuto || rule.perSlot)) {
            const auto fits = [&](int count) { return rest + count * each + kPinnedGrowRoomGiB * kGiB <= room; };
            int g = ServerMemory::grownSnapshots(std::max(1, plan.slots), rule.snapStride, rule.perSlot);
            // The older servers take their 64 or none of them.
            while (rule.perSlot && g > kSnapAuto && !fits(g))
                g = std::max(kSnapAuto, g - kSnapStep);
            if (g > kSnapAuto && fits(g))
                n = g;
        }
        while (n > kSnapAutoMin && rest + n * each > room)
            n /= 2;
        out.snapshots = n;
        out.pinnedSnapshotsBytes = n * each;
        out.pinnedBytes = rest + n * each;
    }
    return out;
}

MemoryPicture picture(const MemoryPlan& source, bool loaded, const SnapshotRule& rule)
{
    // A server that counted the running one as stopped planned as if the
    // model were not loaded: nothing to estimate.
    loaded = loaded && !source.runningCounted;
    const MemoryPlan plan = loaded ? asIfUnloaded(source, rule) : source;
    MemoryPicture out;
    out.loaded = loaded;
    out.unified = plan.unified;
    // The CUDA graphs and the driver's headroom, where named: not in the
    // plan's device figure, but the share must have them free too.
    const double graphs = std::max(0.0, plan.deviceGraphsBytes);
    const double headroom = std::max(0.0, plan.deviceHeadroomBytes);
    const bool namesGraphs = plan.deviceGraphsBytes >= 0 && plan.deviceHeadroomBytes >= 0;
    out.deviceBytes = plan.deviceBytes + graphs + headroom;
    out.pinnedBytes = plan.pinnedBytes;
    out.kvGib = plan.kvGib;
    out.kvTokens = plan.kvTokens;
    out.kvAuto = plan.kvAuto;
    out.snapshots = plan.snapshots;
    out.snapshotsBytes = plan.pinnedSnapshotsBytes;
    out.plainBytes = std::max(0.0, plan.hostNgramCacheBytes);

    std::vector<MemorySegment> device;
    std::vector<MemorySegment> pinned;
    if (plan.hasParts) {
        // The cache as the server names it, where it does; else its size.
        const double kv = plan.engineKvPoolBytes >= 0 ? plan.engineKvPoolBytes : plan.kvGib * kGiB;
        // The tables on the GPU are a part of the weights' figure, which
        // the server names apart: shown as a part of their own, not twice.
        const double tables = std::max(0.0, plan.deviceTablesBytes);
        device = {
            { "Model", std::max(0.0, plan.deviceWeightsBytes - tables), MemoryColour::First },
            { "Conversation cache", std::min(kv, plan.deviceEngineBytes), MemoryColour::Second },
            { "Working memory", std::max(0.0, plan.deviceEngineBytes - kv), MemoryColour::Third },
        };
        // The lookup tables, where they are kept on the GPU (--tables-gpu).
        if (plan.deviceTablesBytes > 0)
            device.insert(device.begin() + 1, { "Model tables", plan.deviceTablesBytes, MemoryColour::First });
        if (plan.deviceVisionBytes > 0)
            // As both servers' Model pages name the section (the Mistral
            // server takes no videos).
            device.push_back({ "Pictures", plan.deviceVisionBytes, MemoryColour::Fourth });
        if (graphs > 0)
            device.push_back({ "CUDA graphs", graphs, MemoryColour::Third });
        if (headroom > 0)
            device.push_back({ "Driver headroom", headroom, MemoryColour::Third });
        // The experts the GPU has no room for, which the processor computes:
        // a part of the tables' figure, shown as one of its own.
        const double onProcessor =
            plan.expertsGpu < plan.expertsTotal ? std::max(0.0, plan.pinnedExpertsBytes) : 0.0;
        if (onProcessor > 0)
            pinned.push_back({ "Model, on the processor", onProcessor, MemoryColour::First });
        pinned.push_back(
            { "Model tables", std::max(0.0, plan.pinnedTablesBytes - onProcessor), MemoryColour::First });
        if (plan.pinnedSnapshotsBytes > 0)
            pinned.push_back({ "Resume points", plan.pinnedSnapshotsBytes, MemoryColour::Second });
        if (plan.pinnedHostTierBytes > 0)
            pinned.push_back({ "Evicted conversations", plan.pinnedHostTierBytes, MemoryColour::Fourth });
        pinned.push_back({ "Buffers", plan.pinnedBuffersBytes, MemoryColour::Third });
    } else {
        device = { { "Model and conversation cache", plan.deviceBytes, MemoryColour::First } };
        pinned = { { "Model tables and more", plan.pinnedBytes, MemoryColour::Second } };
    }

    const MemoryFacts& facts = plan.facts;
    if (plan.unified) {
        // One memory: one bar, the GPU's parts and the pinned ones in it.
        MemoryBarModel bar;
        bar.title = "Memory (GPU and system together)";
        bar.capacityBytes = facts.gpuShareBytes > 0 ? facts.gpuShareBytes : facts.windowsBytes;
        bar.othersBytes = loaded ? 0.0 : plan.gpuShareUsedBytes;
        bar.parts = device;
        // The pinned parts after the GPU's, in colours of their own where
        // they can be told apart: the tables as the model, the rest as
        // they come.
        for (MemorySegment part : pinned) {
            if (part.name == "Model tables")
                part.colour = MemoryColour::First;
            bar.parts.push_back(part);
        }
        // The n-gram page cache: plain memory, but of the same memory.
        if (out.plainBytes > 0)
            bar.parts.push_back({ "N-gram page cache", out.plainBytes, MemoryColour::Fourth });
        out.bars.push_back(bar);
    } else {
        MemoryBarModel gpu;
        gpu.title = "GPU memory";
        gpu.capacityBytes = facts.gpuShareBytes;
        gpu.othersBytes = loaded ? 0.0 : plan.gpuShareUsedBytes;
        gpu.parts = device;
        out.bars.push_back(gpu);
        MemoryBarModel ram;
#ifdef _WIN32
        ram.title = "Windows memory, pinned";
#else
        ram.title = "System memory, pinned";
#endif
        if (facts.sharedGpuBytes > 0) {
            ram.capacityBytes = facts.sharedGpuBytes;
            ram.othersBytes = loaded ? 0.0 : plan.sharedGpuUsedBytes;
        } else {
            ram.capacityBytes = facts.windowsBytes;
            ram.othersBytes = loaded || facts.windowsFreeBytes <= 0
                ? 0.0
                : std::max(0.0, facts.windowsBytes - facts.windowsFreeBytes);
        }
        ram.parts = pinned;
        out.bars.push_back(ram);
    }

    if (!loaded) {
        out.fits = plan.ok;
    } else {
        // The share is partly the running server's: the needs against the
        // whole of it, less what the display and the margins take.
        if (plan.unified) {
            out.fits = out.deviceBytes + plan.pinnedBytes + out.plainBytes + kUnifiedMarginBytes
                <= out.bars[0].capacityBytes;
        } else {
            // The display's part beside the graphs and headroom where the
            // plan names them; the old overhead for all three where not.
            const double overhead = namesGraphs ? kShareDisplayBytes : kShareOverheadBytes;
            out.fits = out.deviceBytes + overhead <= facts.gpuShareBytes
                && (facts.sharedGpuBytes <= 0 || plan.pinnedBytes + kSegmentMarginBytes <= facts.sharedGpuBytes);
        }
    }

    if (loaded && out.fits) {
        // The running server counts as another program to the dry run: its
        // own verdict and advice are not shown, only the needs against the
        // whole of the memory there is.
        out.verdict = "With the model loaded";
        out.detail = plan.unified
            ? format("These settings need %s of this machine's %s",
                     gb(out.deviceBytes + plan.pinnedBytes + out.plainBytes).c_str(),
                     gb(out.bars[0].capacityBytes).c_str())
            : format("These settings need %s of the GPU's %s%s and %s of the %s %s the GPU can map",
                     gb(out.deviceBytes).c_str(), gb(facts.gpuShareBytes).c_str(), kShareWord,
                     gb(plan.pinnedBytes).c_str(), gb(out.bars[1].capacityBytes).c_str(), kPinnedMemory);
        out.detail += ", compared with the whole of it, not with what is free now (the running model holds part of "
                      "it)";
        out.detail += plan.kvAuto && !plan.kvFromUnloaded ? ", the cache the server sizes estimated." : ".";
        out.detail += " The server checks again when it loads the model.";
    } else if (out.fits) {
        out.verdict = "Fits this PC's memory";
        if (plan.unified) {
            out.detail = format("Left free after loading: %s.", gb(std::max(0.0, out.bars[0].freeBytes())).c_str());
        } else {
            out.detail = format("Left free after loading: %s of GPU memory and %s of the %s the GPU can map.",
                                gb(std::max(0.0, out.bars[0].freeBytes())).c_str(),
                                gb(std::max(0.0, out.bars[1].freeBytes())).c_str(), kPinnedMemory);
        }
    } else {
        out.verdict = "Does not fit this PC's memory";
        if (!loaded) {
            out.detail = plan.error;
        } else if (plan.unified) {
            out.detail = format("It needs %s of this machine's %s (estimated with the model loaded).",
                                gb(out.deviceBytes + plan.pinnedBytes + out.plainBytes).c_str(),
                                gb(out.bars[0].capacityBytes).c_str());
        } else {
            out.detail = format("It needs %s of the GPU's %s%s and %s of the %s %s the GPU can map "
                                "(estimated with the model loaded).",
                                gb(out.deviceBytes).c_str(), gb(facts.gpuShareBytes).c_str(), kShareWord,
                                gb(plan.pinnedBytes).c_str(), gb(facts.sharedGpuBytes).c_str(), kPinnedMemory);
        }
    }
    // The n-gram page cache is no part of the pinned bar (the RAM the GPU
    // can map): said beside it. On unified memory it is in the bar.
    if (!plan.unified && out.plainBytes > 0)
        out.detail += std::string(out.detail.empty() ? "" : " ")
                    + format("The n-gram table's page cache takes %s of %s besides, not pinned.",
                             gb(out.plainBytes).c_str(), kPlainMemory);
    return out;
}

Delta difference(const MemoryPicture& from, const MemoryPicture& to)
{
    Delta delta;
    delta.deviceBytes = to.deviceBytes - from.deviceBytes;
    delta.pinnedBytes = (to.pinnedBytes + to.plainBytes) - (from.pinnedBytes + from.plainBytes);
    return delta;
}

std::string deltaText(const Delta& delta)
{
    std::string out;
    if (changes(delta.deviceBytes))
        out = signedGb(delta.deviceBytes) + " GPU";
    if (changes(delta.pinnedBytes))
        out += (out.empty() ? "" : ", ") + signedGb(delta.pinnedBytes) + " " + kPinnedShort;
    return out;
}

std::string costText(const MemoryPlan& plan, MemoryCost part)
{
    if (!plan.hasParts)
        return {};
    // The cache as the server names it, where it does; else its size.
    const double kv = plan.engineKvPoolBytes >= 0 ? plan.engineKvPoolBytes : plan.kvGib * kGiB;
    double device = 0;
    double ram = 0;
    switch (part) {
    case MemoryCost::Context:
        device = kv + std::max(0.0, plan.engineSlotsBytes);
        break;
    case MemoryCost::Slots:
        device = plan.engineSlotsBytes;
        break;
    case MemoryCost::MoreRequests:
        if (plan.slots > 1)
            device = (kv + std::max(0.0, plan.engineSlotsBytes)) * (plan.slots - 1) / plan.slots;
        break;
    case MemoryCost::ConversationCache:
        device = kv;
        break;
    case MemoryCost::Snapshots:
        ram = plan.pinnedSnapshotsBytes;
        break;
    case MemoryCost::Tables:
        device = std::max(0.0, plan.deviceTablesBytes);
        ram = plan.pinnedTablesBytes;
        break;
    case MemoryCost::NgramCache:
        ram = plan.hostNgramCacheBytes;
        break;
    case MemoryCost::Pictures:
        device = plan.deviceVisionBytes;
        break;
    case MemoryCost::PicturesPinned:
        device = plan.deviceVisionBytes;
        ram = plan.pinnedBuffersBytes;
        break;
    case MemoryCost::Key16:
        device = plan.engineKey16Bytes;
        break;
    case MemoryCost::Drafter:
        device = plan.engineDrafterBytes;
        break;
    case MemoryCost::HostTier:
        ram = plan.pinnedHostTierBytes;
        break;
    case MemoryCost::PinnedExperts:
        ram = plan.pinnedExpertsBytes;
        break;
    case MemoryCost::Prompt:
        device = plan.enginePromptBytes;
        break;
    }
    // Below zero: not named.
    device = changes(device) && device > 0 ? device : 0.0;
    ram = changes(ram) && ram > 0 ? ram : 0.0;
    if (device <= 0 && ram <= 0)
        return {};
    if (plan.unified)
        return "Takes " + gb(device + ram) + " of memory";
    if (device > 0 && ram > 0)
        return "Takes " + gb(device) + " of GPU memory and " + gb(ram) + " of " + kPinnedShort;
    return device > 0 ? "Takes " + gb(device) + " of GPU memory" : "Takes " + gb(ram) + " of " + kPinnedShort;
}

} // namespace MemoryView

// ---------------------------------------------------------------------
// The plans, in the background
// ---------------------------------------------------------------------

namespace {

// Kept plans are asked again after this: the free memory moves.
constexpr auto kKeepFor = std::chrono::seconds(60);

// Every option an application may pass, for the plans' keys. Ultra mode,
// whose 16-bit linear-attention state changes the slots' and the resume
// points' memory, and that state turned off under it are part of what a
// plan is had for; its acceptances take no memory, and are not. The kept
// conversations' folder (the host tier they come back through) and the
// cache on demand change the plan too.
const ServerOptions& everyOption()
{
    static const ServerOptions options = [] {
        ServerOptions all;
        all.known = true;
        for (const char* flag :
             { "--alias", "--allowed-host", "--answer-room", "--api-key", "--copy-wide", "--ctx", "--host",
               "--host-cache-gib", "--image-cache-mib", "--image-max-pixels", "--kv-disk-dir", "--kv-disk-gib",
               "--kv-gib", "--kv-on-demand", "--kv8", "--model-dir",
               "--models", "--ngram-bits", "--ngram-cache-mib", "--ngram-ssd", "--no-gdn16", "--no-image-fetch",
               "--no-vision",
               "--no-w4", "--port", "--prompt-chunk", "--prompt-k8-min", "--qsa-key16", "--slots", "--snap-stride",
               "--snapshots", "--tables-gpu", "--thinking-loop", "--trusted-origin", "--ultra", "--w4-file" })
            all.flags.push_back(flag);
        std::sort(all.flags.begin(), all.flags.end());
        return all;
    }();
    return options;
}

} // namespace

MemoryPreview::MemoryPreview()
{
    m_timer.setSingleShot(true);
    m_timer.timeout.connect(this, [this] { fire(); });
}

MemoryPreview::~MemoryPreview()
{
    // The work's posts are dropped once this is gone (postSelf); the
    // thread is waited for here, its plan in progress cancelled.
    m_task.stop();
}

void MemoryPreview::request(Request request)
{
    // Each plan by the command line it is run with: the settings' own
    // arguments and those after them.
    const auto ask = [&request](const ServerSettings& settings) {
        Ask out;
        const std::vector<std::string> extra = request.extra ? request.extra(settings) : std::vector<std::string>();
        out.key = keyOf(settings, extra);
        if (request.run)
            out.run = [run = request.run, settings, extra](std::string* error,
                                                            const std::function<bool()>& cancelled) {
                return run(settings, extra, error, cancelled);
            };
        return out;
    };
    Asks asks;
    asks.form = ask(request.form);
    asks.saved = ask(request.saved);
    asks.scope = (request.loaded ? "loaded\n" : "\n") + request.options.toText();
    this->request(std::move(asks));
}

void MemoryPreview::request(Asks asks)
{
    m_pending = std::move(asks);
    // Not started again while it runs: a drag goes on firing changes, and
    // a wait begun anew by each would ask nothing until it stops.
    if (!m_timer.isActive())
        m_timer.start(m_delayMs);
}

void MemoryPreview::clear()
{
    m_timer.stop();
    m_pending.reset();
    m_queued.reset();
    ++m_generation;
    m_task.cancel();
    m_kept.clear();
    m_savedPlan.reset();
    m_formPlan.reset();
    m_formCurrent = false;
    m_error.clear();
    changed.emit();
}

std::string MemoryPreview::keyOf(const ServerSettings& settings, const std::vector<std::string>& extra)
{
    // The command line the plan is run with (the server's options and
    // whether the model was loaded are the scope's): a plan of the same is
    // the same plan. The network's settings are no part of what it costs.
    ServerSettings memory = settings;
    // Nor are the prompt slices: they take no memory.
    memory.promptSliceMs = 0;
    memory.port = 0;
    memory.listen.clear();
    memory.apiKey.clear();
    memory.allowedHosts.clear();
    memory.trustedOrigins.clear();
    std::string key = ServerCommand::commandLine(ServerLayout(), memory, everyOption(), true);
    for (const std::string& argument : extra)
        key += "\n" + argument;
    return key;
}

const MemoryPlan* MemoryPreview::kept(const std::string& key)
{
    const auto it = m_kept.find(key);
    if (it == m_kept.end())
        return nullptr;
    if (std::chrono::steady_clock::now() - it->second.when > kKeepFor) {
        m_kept.erase(it);
        return nullptr;
    }
    return &it->second.plan;
}

void MemoryPreview::fire()
{
    if (!m_pending)
        return;
    Asks asks = std::move(*m_pending);
    m_pending.reset();
    // Plans of another server, or of another state of it, are no use.
    if (asks.scope != m_scope)
        m_kept.clear();
    m_scope = asks.scope;

    Job job;
    job.generation = ++m_generation;
    m_error.clear();

    // What is kept is shown at once; the rest is asked for, the form's
    // first (it is what the page shows), each key once. The scope is part
    // of the key: a plan of the old one that comes late is kept apart.
    const auto want = [&](Slot slot, Ask& ask) {
        const std::string key = m_scope + "\n" + ask.key;
        if (slot == Slot::Form)
            m_formKey = key;
        if (const MemoryPlan* plan = kept(key)) {
            if (slot == Slot::Saved) {
                m_savedPlan = *plan;
            } else {
                m_formPlan = *plan;
                m_formCurrent = true;
            }
            return;
        }
        if (slot == Slot::Form)
            m_formCurrent = false;
        job.items.push_back({ slot, key, std::move(ask.run) });
    };
    want(Slot::Form, asks.form);
    want(Slot::Saved, asks.saved);
    changed.emit();
    if (job.items.empty()) {
        // Nothing left to ask: a job waiting is of older settings.
        m_queued.reset();
        return;
    }
    if (m_running) {
        // One at a time: the one running finishes -- stopped, a drag would
        // see no plan until it ends -- and the latest waits for it,
        // replacing one that waited.
        m_queued = std::move(job);
        return;
    }
    start(std::move(job));
}

void MemoryPreview::start(Job job)
{
    m_running = true;
    m_task.start([this, job = std::move(job)](const std::atomic<bool>& cancelled) {
        // Each key is run once; an item of a key already run takes its
        // plan.
        std::map<std::string, std::pair<std::optional<MemoryPlan>, std::string>> done;
        for (const Item& item : job.items) {
            if (cancelled.load())
                break;
            auto it = done.find(item.key);
            if (it == done.end()) {
                std::string error;
                std::optional<MemoryPlan> plan;
                if (item.run)
                    plan = item.run(&error, [&cancelled] { return cancelled.load(); });
                else
                    error = "no way to ask the server";
                if (cancelled.load())
                    break;
                it = done.emplace(item.key, std::make_pair(std::move(plan), std::move(error))).first;
                postSelf([this] { ++m_runs; });
            }
            postSelf([this, generation = job.generation, item, plan = it->second.first, error = it->second.second] {
                take(generation, item, plan, error);
            });
        }
        postSelf([this] { finished(); });
    });
}

void MemoryPreview::take(uint64_t generation, const Item& item, std::optional<MemoryPlan> plan,
                         const std::string& error)
{
    // A plan is a plan of its settings whichever request asked: kept.
    if (plan)
        m_kept[item.key] = Kept { *plan, std::chrono::steady_clock::now() };
    if (generation != m_generation) {
        // An older request's form, while the newer one's plan is still to
        // come: shown meanwhile, nearer the form than what was there.
        if (plan && item.slot == Slot::Form && !m_formCurrent) {
            m_formPlan = std::move(plan);
            changed.emit();
        }
        return;
    }
    if (!plan) {
        m_error = error;
        changed.emit();
        return;
    }
    if (item.slot == Slot::Saved) {
        m_savedPlan = std::move(plan);
    } else {
        m_formPlan = std::move(plan);
        m_formCurrent = true;
    }
    changed.emit();
}

void MemoryPreview::finished()
{
    m_running = false;
    if (m_queued) {
        Job job = std::move(*m_queued);
        m_queued.reset();
        // Asked again what was kept meanwhile.
        std::vector<Item> left;
        for (Item& item : job.items) {
            if (const MemoryPlan* plan = kept(item.key)) {
                take(job.generation, item, *plan, {});
                continue;
            }
            left.push_back(std::move(item));
        }
        job.items = std::move(left);
        if (!job.items.empty()) {
            start(std::move(job));
            return;
        }
    }
    changed.emit();
}

} // namespace nibbler
