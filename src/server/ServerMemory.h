#pragma once

#include "PcCheck.h"
#include "ServerCommand.h"
#include "ServerLayout.h"

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace nibbler {

// This PC's memory as the server's start meets it. The N1X has one memory
// for both: the GPU's share is set aside for it in the NVIDIA app, and
// Windows has what is left. The server keeps its tables in pinned Windows
// memory that the GPU reads directly, and that memory has to fit twice:
// in what Windows has free, and in the part of Windows' memory the GPU can
// map ("shared GPU memory", a fixed fraction of Windows' memory). A larger
// share leaves Windows less of both -- on a 128 GB laptop with a 96 GB
// share the server's tables no longer fit.
struct MemoryFacts {
    // The memory modules (GetPhysicallyInstalledSystemMemory).
    double installedBytes = 0;
    // The GPU's share: DXGI's dedicated video memory of the NVIDIA adapter.
    double gpuShareBytes = 0;
    // What Windows has (GlobalMemoryStatusEx), and of it free now.
    double windowsBytes = 0;
    double windowsFreeBytes = 0;
    // DXGI's shared system memory of the NVIDIA adapter: how much of
    // Windows' memory the GPU can map. 0 where unknown.
    double sharedGpuBytes = 0;
#ifndef _WIN32
    // Linux (the DGX Spark): one memory for the system and the GPU, with
    // no share set aside, so the share and the mappable part stay 0; the
    // "Windows" fields hold the system's memory (/proc/meminfo's MemTotal)
    // and what of it is available now (MemAvailable). A running server,
    // which holds much of that memory itself, by its process id; 0 for
    // none.
    int serverPid = 0;
#endif
};

// What the server keeps: pinned Windows memory, and the GPU's memory at
// the least it starts with (its weights, its buffers, the smallest
// conversation cache and the vision tower).
struct ServerNeed {
    double pinnedBytes = 0;
    double deviceBytes = 0;
};

// The GPU shares, in GB as the NVIDIA app sets them, that leave the server
// what it needs on both sides.
struct ShareRange {
    int minGb = 0;
    int maxGb = 0;
    // The modules, and what Windows has at the largest share: both GB.
    double installedGb = 0;
    double windowsGb = 0;
};

// What the installed server's dry run (`nibbler.exe --plan`, servers after
// 0.4.2) says a start with the settings would take on this PC as it is now.
struct MemoryPlan {
    bool ok = false;
    // Why it would not start, for people: the server's own sentence, with
    // what to change, begun with a capital. Empty when ok.
    std::string error;
    // The GPU memory it would take (weights, buffers, cache, vision
    // tower) and the pinned Windows memory, in bytes.
    double deviceBytes = 0;
    double pinnedBytes = 0;
    // The conversation cache it would make: GiB, tokens, sized by itself
    // or as set; and its snapshots of conversations.
    double kvGib = 0;
    bool kvAuto = false;
    int64_t kvTokens = 0;
    int snapshots = 0;
    // The share range the server works out, and its advice when the share
    // lies outside it ("" inside).
    int minShareGb = 0;
    int maxShareGb = 0;
    std::string advice;
    // What the server saw of this PC.
    MemoryFacts facts;

    // The parts of the two sums, where the server names them (0.4.4 does;
    // `hasParts` false where it does not). On the GPU: the weights, the
    // engine (its buffers and the conversation cache, kvGib of it) and the
    // vision tower with its picture cache. In pinned memory: the tables,
    // the conversation snapshots ("resume points"), the host cache tier
    // (hostCacheGib) and the read buffers. Bytes.
    bool hasParts = false;
    double deviceWeightsBytes = 0;
    double deviceEngineBytes = 0;
    double deviceVisionBytes = 0;
    double pinnedTablesBytes = 0;
    double pinnedSnapshotsBytes = 0;
    double pinnedHostTierBytes = 0;
    double pinnedBuffersBytes = 0;
    // Finer parts newer servers name (all of the old ones unchanged): the
    // lookup tables where they are kept on the GPU (--tables-gpu), and
    // the engine's block by what it is for -- the requests at once, the
    // prompt's buffers, the drafter, the conversation cache, the 16-bit
    // index copy (--qsa-key16), the token rows and the rest. Below zero
    // where the server does not name it.
    double deviceTablesBytes = -1;
    double engineRowsBytes = -1;
    double enginePromptBytes = -1;
    double engineSlotsBytes = -1;
    double engineDrafterBytes = -1;
    double engineKvPoolBytes = -1;
    double engineKey16Bytes = -1;
    double engineOtherBytes = -1;
    // Set by the application, not the server: the cache's size was passed
    // as the one an automatic cache had with the model not loaded (a plan
    // made while it is), so it stands as the server's own choice.
    bool kvFromUnloaded = false;
    // What of the share, and of the part of Windows' memory the GPU can
    // map, other programs held as the server looked -- a server running
    // with its model among them. Bytes.
    double gpuShareUsedBytes = 0;
    double sharedGpuUsedBytes = 0;
    // The snapshots' number chosen by the server rather than set.
    bool snapshotsAuto = false;
    // The context and requests at once the plan was made for (0 where the
    // server did not say).
    int64_t contextTokens = 0;
    int slots = 0;
    // One memory for the GPU and the system (the DGX Spark under Linux):
    // the share is then the whole memory, and the GPU's part and the
    // pinned part come out of it together. Only Linux servers say it.
    bool unified = false;
};

namespace ServerMemory {

// The server's needs at the defaults of 0.4.2 (measured on the laptop,
// 2026-12-18): its tables 20.26 GiB, a snapshot 74.4 MiB (32 by default),
// its read buffers 160 MiB and the token history (4 bytes a token of
// every request's context); on the GPU its weights 21.69 GiB, its buffers
// about 2.7 GiB, the smallest cache 1 GiB and the vision tower 1.6 GiB.
ServerNeed need(const ServerSettings& settings = {}, int snapshots = 32);

// Reads the facts: DXGI, GlobalMemoryStatusEx. Quick, nothing started.
// On Linux /proc/meminfo, and whether a nibbler runs.
MemoryFacts read();
#ifndef _WIN32
// The memory /proc/meminfo's text (`meminfo`) gives: MemTotal and
// MemAvailable, in bytes. Text in, so it is tested without the system's.
MemoryFacts fromMeminfo(std::string_view meminfo);
#endif
// The facts a PC check gathered.
MemoryFacts fromPc(const PcFacts& facts);

// The share range, by the rule the server's own advice uses: at least the
// GPU side and the display's 2.5 GiB, rounded up to 8 GB steps and never
// below 32; at most what leaves Windows the memory its programs hold now
// (16 GiB of it at most), the server's pinned memory and 2 GiB more, and
// the GPU's mappable part the pinned memory and 1 GiB more.
ShareRange shareRange(const MemoryFacts& facts, const ServerNeed& need);

// What to do about a share outside the range, as the NVIDIA app names the
// setting, with the slider's caveat (its value and the share Windows
// applies can differ); "" when the share lies inside.
std::string shareAdvice(const MemoryFacts& facts, const ShareRange& range);

// The check of this PC's memory for Windows, as the setup lists it
// ("windowsMemory"): Warning where the model would not load until the
// share is lowered or programs are closed, or where the PC has too little
// memory for both sides (which the check of the memory installed fails
// already), Unknown without the figures. It never fails itself: what it
// asks for is a setting.
//
// On Linux the check is "Memory free now" ("memoryFree"), as the server's
// install.sh makes it: the model on the GPU and the server's pinned
// tables both come out of the one memory, so what is available now has to
// hold both (need(), about 50 GB at the defaults); less warns, with what
// to do. Not judged while a server runs (MemoryFacts::serverPid): it
// holds that memory itself, and checks again at its start.
PcCheckItem check(const MemoryFacts& facts, const ServerSettings& settings = {});

// For a server that does not plan its memory itself (no --plan: 0.4.2 and
// before), with the cache left to it: on a large share it grows its cache
// and then takes 64 snapshots where the free RAM has room, without asking
// whether the GPU can map them, and fails at the start where it cannot.
// A cache of a set size keeps it at 32. Returns the size to pass, in GiB,
// where that is so; 0 to pass nothing.
double legacyCacheGib(const MemoryFacts& facts, const ServerSettings& settings,
                      const ServerOptions& options);

// The dry run's answer, one JSON object. Nothing, `error` saying why,
// where it is not one.
std::optional<MemoryPlan> parsePlan(std::string_view json, std::string* error = nullptr);

// Runs the installed server's dry run with the settings, without a
// window, and reads its answer: the server reads only its files' headers
// and opens nothing on the GPU, so it runs beside anything. Nothing,
// `error` saying why, where it does not take --plan, does not start or
// does not answer. Blocking: for a worker thread.
// `extra`: arguments after the settings' own (a plan made while the model
// is loaded passes the resume points' number so, --snapshots N, where the
// server takes it).
std::optional<MemoryPlan> runPlan(const ServerLayout& layout, const ServerSettings& settings,
                                  const ServerOptions& options, std::string* error = nullptr,
                                  std::function<bool()> cancelled = {},
                                  const std::vector<std::string>& extra = {});

} // namespace ServerMemory
} // namespace nibbler
