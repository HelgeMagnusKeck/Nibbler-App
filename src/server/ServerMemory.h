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
#ifdef _WIN32
    // Windows' commit limit: its memory and its pagefile as large as it is
    // now (GlobalMemoryStatusEx's ullTotalPageFile). 0 where unknown.
    double commitLimitBytes = 0;
#else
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
    // Plain RAM, not pinned, the start takes besides the two sums: the
    // n-gram table's page cache with --ngram-ssd (hostNgramCache, servers
    // after 0.4.8). 0 without the option or where the server does not
    // name it. Bytes.
    double hostNgramCacheBytes = 0;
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
    // Of the pinned tables: the routed experts read from pinned RAM rather
    // than the GPU share (the Mistral server's pinnedExperts, with
    // --experts-host-gib; the Cascade server's on x64). Below zero where
    // not named.
    double pinnedExpertsBytes = -1;
    // How many of the model's routed experts the GPU holds, of how many
    // (the Cascade server's); the others lie in pinnedExperts and the
    // processor computes them. 0 of 0 where not named.
    int expertsGpu = 0;
    int expertsTotal = 0;
    // Not in deviceBytes, and below zero where not named (servers up to
    // 0.4.6): the CUDA graphs the start builds after its block, and the
    // headroom the driver keeps of the share beyond Windows' counters. The
    // server's ok and advice count both against the free share.
    double deviceGraphsBytes = -1;
    double deviceHeadroomBytes = -1;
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
    // The attention caches as one pool for all requests (the Mistral
    // server's kvPool, with --kv-pool): kvTokens is then the pool's, which
    // the requests share, one of them up to contextTokens.
    bool kvPool = false;
    // One memory for the GPU and the system (the DGX Spark under Linux):
    // the share is then the whole memory, and the GPU's part and the
    // pinned part come out of it together. Only Linux servers say it.
    bool unified = false;
    // A Nibbler server listening on the plan's --port (servers from 0.4.6
    // say it): its process (0 for none), and whether its memory was
    // counted as free -- the plan then is that of the PC with it stopped,
    // as the start that replaces it meets it (Windows); Linux finds it
    // but cannot count it, and the figures still hold its memory. What it
    // gave back, where counted: of the share, of the memory the GPU maps
    // and of its other RAM. Bytes.
    int runningPid = 0;
    bool runningCounted = false;
    double runningDeviceBytes = 0;
    double runningPinnedBytes = 0;
    double runningRamBytes = 0;
};

namespace ServerMemory {

// The server's needs at the defaults of 0.4.2 (measured on the laptop,
// 2026-12-18): its tables 20.26 GiB, a snapshot 74.4 MiB (32 by default:
// what an automatic pool takes at the least before it is short of room --
// it takes more, grownSnapshots(), only where the room is there), its read
// buffers 160 MiB and the token history (4 bytes a token of every
// request's context); on the GPU its weights 21.69 GiB, its buffers about
// 2.7 GiB (1.9 GiB for one request at a time, as the server's plan of the
// settings for 64 GB has it), the smallest cache 1 GiB and the vision
// tower 1.6 GiB. With tablesGpu the tables are on the GPU; with ngramSsd
// their n-gram table (19.07 GiB) stays on the SSD, and with ngramBits 5 or
// 4 it takes 13.11 or 10.73 GiB.
ServerNeed need(const ServerSettings& settings = {}, int snapshots = 32);

// The resume points an automatic snapshot pool takes once the cache is
// larger than 4 GiB, where the pinned room has space for them and 4 GiB
// more (the server steps down by 16 to 32 where not): in servers after
// 0.4.6 (`perSlot`) 8 per request, at least 64, half as many again with
// snapStride, at most 128 -- for any such cache, set or sized; before, 64,
// and only for a cache the server sized itself.
int grownSnapshots(int slots, bool snapStride, bool perSlot);
// Whether the installed server sizes its snapshot pool by the newer rule:
// --prompt-slice-ms came with it (server 0.4.7).
bool snapshotsPerSlot(const ServerOptions& options);

// The largest GPU share the NVIDIA app sets on a PC with this much memory
// installed (GB): three quarters of it, in whole GB -- 48 of 64, 96 of
// 128. 0 where the memory is not known.
int shareMostGb(double installedGb);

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
// the GPU's mappable part the pinned memory and 1 GiB more -- and never
// more than the NVIDIA app gives (shareMostGb()). Where the 8 GB step
// passes that, the least is the most it gives, if the GPU side fits it
// with 1 GiB for the display (64 GB: 48).
ShareRange shareRange(const MemoryFacts& facts, const ServerNeed& need);

// What to do about a share outside the range, as the NVIDIA app names the
// setting, with the slider's caveat (its value and the share Windows
// applies can differ); "" when the share lies inside.
std::string shareAdvice(const MemoryFacts& facts, const ShareRange& range);

// The check of this PC's memory for Windows, as the setup lists it
// ("windowsMemory"): Warning where the model would not load until the
// share is changed -- lowered, or on a PC with 64 GB raised to what the
// tables in the share take -- or programs are closed, or where the PC has
// too little memory for both sides (which the check of the memory
// installed fails already), Unknown without the figures. It never fails
// itself: what it asks for is a setting. `settings`: what the server is
// to start with (the defaults; on a PC with 64 GB sixtyFourGbSettings()).
//
// On Linux the check is "Memory free now" ("memoryFree"), as the server's
// install.sh makes it: the model on the GPU and the server's pinned
// tables both come out of the one memory, so what is available now has to
// hold both (need(), about 50 GB at the defaults, 47 GB with the settings
// for 64 GB); less warns, with what to do. Not judged while a server runs
// (MemoryFacts::serverPid): it holds that memory itself, and checks again
// at its start.
PcCheckItem check(const MemoryFacts& facts, const ServerSettings& settings = {});
// The same check with the installed server's own figures: its dry run's
// needs and share range (`plan`, made for the settings it is to start
// with; its largest share held to what the NVIDIA app gives) and what it
// saw of this PC (plan.facts). A plan that says the start would fail warns
// with the server's sentence.
PcCheckItem check(const MemoryPlan& plan);

// The server's start for a PC with 64 GB (its docs/memory.md, "64 GB
// machines", measured on one with a 48 GB share): the lookup tables in the
// GPU's share, 81,920 tokens of context, one request at a time, the 8-bit
// cache of 1 GiB, prompt chunks of 4,096 tokens, 8 resume points, and
// pictures with a picture cache of 32 MiB (pictures off is the leaner
// choice); the rest of `base` as it is. Experimental.
ServerSettings sixtyFourGbSettings(ServerSettings base = {});

// What the setup does with those settings on a PC with 64 GB.
struct SixtyFourGbChoice {
    // What to save: the saved settings with those of the recipe the
    // installed server takes. The saved settings themselves where they are
    // the user's own.
    ServerSettings settings;
    // The memory settings were changed by hand: they are kept.
    bool own = false;
    // The recipe's options the installed server does not take
    // ("--tables-gpu", "--snapshots"): their settings are left as they are.
    std::vector<std::string> missing;
};
// The settings count as the user's own where a setting that changes what a
// start takes differs from both the defaults and the recipe: the network,
// the API key, the folders and the speed options are no matter of memory.
// Part of the recipe, applied for an older server, is not the user's: a
// newer server gets the rest of it. Pictures off is the recipe's leaner
// choice and stays off; the App's earlier recipe (64K tokens, no pictures)
// is the recipe's, and gets the new one.
SixtyFourGbChoice sixtyFourGb(const ServerSettings& saved, const ServerOptions& options);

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
// server takes it and does not count the running server as stopped).
// `settings.port` is passed as --port, always: give it the port of the
// server that runs, if one does -- servers from 0.4.6 count the server on
// that port as stopped (MemoryPlan::runningCounted).
std::optional<MemoryPlan> runPlan(const ServerLayout& layout, const ServerSettings& settings,
                                  const ServerOptions& options, std::string* error = nullptr,
                                  std::function<bool()> cancelled = {},
                                  const std::vector<std::string>& extra = {});
// The dry run of any server that answers --plan in the same JSON (the
// Mistral 5 Nano server's too): `exe` with its start's `arguments` and
// --plan after them. Blocking: for a worker thread.
std::optional<MemoryPlan> runPlanWith(const std::string& exe, std::vector<std::string> arguments,
                                      std::string* error = nullptr, std::function<bool()> cancelled = {});

} // namespace ServerMemory
} // namespace nibbler
