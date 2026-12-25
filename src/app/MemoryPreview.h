#pragma once

// What the server's settings cost in memory, from its own dry run
// (`nibbler --plan`): the settings page's bars (MemoryView), and the plans
// run for them in the background as the form changes (MemoryPreview).

#include "core/BackgroundTask.h"
#include "core/Object.h"
#include "core/Signal.h"
#include "core/Timer.h"
#include "server/ServerCommand.h"
#include "server/ServerMemory.h"

#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace nibbler {

// ---------------------------------------------------------------------
// The bars
// ---------------------------------------------------------------------

// The colours a bar's parts are drawn in, in the order a bar lists them;
// the page's MemoryBar maps them onto the theme.
enum class MemoryColour { First, Second, Third, Fourth };

// A part of a bar: what it is for, in words for people, and its bytes.
struct MemorySegment {
    std::string name;
    double bytes = 0;
    MemoryColour colour = MemoryColour::First;
};

// One bar: the memory it fills ("GPU memory", its capacity), what other
// programs hold of it, and the server's parts.
struct MemoryBarModel {
    std::string title;
    double capacityBytes = 0;
    // Held by other programs as the server looked; 0 with the model loaded
    // (the running server is among them then).
    double othersBytes = 0;
    std::vector<MemorySegment> parts;

    double needBytes() const;
    // What is left of the capacity beside the others and the parts; below
    // zero where they do not fit.
    double freeBytes() const;
};

// A plan as the settings page shows it.
struct MemoryPicture {
    bool fits = false;
    // "Fits this PC's memory", or that it does not.
    std::string verdict;
    // Why not (the server's own sentence), or what is left free.
    std::string detail;
    // Made while the model was loaded: the share is partly the running
    // server's, so the needs are judged against the whole of it, and a
    // cache the server sizes is estimated (MemoryView::asIfUnloaded()).
    bool loaded = false;
    std::vector<MemoryBarModel> bars;
    // The sums, the cache and the resume points; on the GPU with the CUDA
    // graphs and the driver's headroom where the plan names them.
    double deviceBytes = 0;
    double pinnedBytes = 0;
    double kvGib = 0;
    int64_t kvTokens = 0;
    bool kvAuto = false;
    int snapshots = 0;
    double snapshotsBytes = 0;
    // Plain RAM the server takes besides, not pinned: the n-gram table's
    // page cache with --ngram-ssd (MemoryPlan::hostNgramCacheBytes). Not
    // in the pinned bar, which is the part of the RAM the GPU can map; in
    // the one bar of unified memory, which it comes out of too.
    double plainBytes = 0;
    bool unified = false;
};

namespace MemoryView {

// 2^30 bytes, the GB the application and the server speak of.
inline constexpr double kGiB = 1024.0 * 1024.0 * 1024.0;

// "21.7 GB": one decimal.
std::string gb(double bytes);

// How the server sizes an automatic snapshot pool, for the estimate below:
// by the rule of servers after 0.4.6 (ServerMemory::snapshotsPerSlot()),
// with the settings' snapStride, which the plan does not say.
struct SnapshotRule {
    bool perSlot = false;
    bool snapStride = false;
};

// A plan made while the model is loaded, as it would be with the model not
// loaded: the server sized an automatic cache from the share that was free
// -- little, with the model in it -- so it is sized again by the server's
// rule from the whole share (less the display's part), and the resume
// points it would take with that cache (`rule`,
// ServerMemory::grownSnapshots(), with the plan's requests at once); the
// sums follow. A cache of a set size stays as it is, its resume points
// estimated all the same. A plan without the parts comes back as it is.
MemoryPlan asIfUnloaded(const MemoryPlan& plan, const SnapshotRule& rule = {});

// The bars, the verdict and the figures of a plan; `loaded`: made with the
// model loaded (judged against the whole share and the whole mappable
// part, the cache estimated) -- unless the server counted the running one
// as stopped (plan.runningCounted): its plan is that of the model not
// loaded, taken as it is, and the picture's `loaded` is false.
MemoryPicture picture(const MemoryPlan& plan, bool loaded = false, const SnapshotRule& rule = {});

// What a change does to the GPU's memory and the RAM, from `from` to
// `to`: the pinned memory and the plain RAM of the n-gram page cache
// together, as both come out of the RAM.
struct Delta {
    double deviceBytes = 0;
    double pinnedBytes = 0;
};
Delta difference(const MemoryPicture& from, const MemoryPicture& to);
// "−1.6 GB GPU, +2.3 GB RAM"; under 0.05 GB is no change. Empty where
// nothing changes.
std::string deltaText(const Delta& delta);

// The parts of a plan a setting governs, for the line under the setting:
// the context (the conversation cache and the requests' own memory), the
// requests at once (MoreRequests: what those beyond the first take, caches
// included, where each has one of its own as the Cascade server's have),
// the conversation cache, the resume points, the lookup
// tables (on the GPU and pinned), the n-gram page cache, the pictures (the
// vision tower and its cache; with PicturesPinned also the pinned buffers,
// where the Mistral 5 Nano server keeps the vision weights), the 16-bit
// index copy, the drafter, the evicted conversations kept in RAM and the
// workspace a prompt is read in.
enum class MemoryCost {
    Context,
    Slots,
    MoreRequests,
    ConversationCache,
    Snapshots,
    Tables,
    NgramCache,
    Pictures,
    PicturesPinned,
    Key16,
    Drafter,
    HostTier,
    // The routed experts read from pinned RAM (the Mistral server's
    // --experts-host-gib).
    PinnedExperts,
    // The workspace a prompt is read in.
    Prompt,
};
// What that part of `plan` takes, as the line under the setting says it:
// "Takes 8.9 GB of GPU memory", "Takes 3.1 GB of RAM", both joined by
// "and"; on unified memory "Takes 4.0 GB of memory". Empty where the plan
// does not name the part (no parts, or a finer part it leaves out) or
// where it takes under 0.05 GB.
std::string costText(const MemoryPlan& plan, MemoryCost part);

} // namespace MemoryView

// ---------------------------------------------------------------------
// The plans, in the background
// ---------------------------------------------------------------------

// Runs the server's dry run for the saved settings and the form's, one
// plan at a time on a thread of its own, a moment after the form changes:
// while a slider is dragged the plans follow it, about one each time the
// last ends (a plan takes about half a second), and the last one asked is
// always run. A plan that runs is let finish: what it says is shown while
// the newer one runs, closer than what was there. Plans already had are
// kept for a minute, so going back and forth asks nothing again.
class MemoryPreview : public Object
{
public:
    // Runs one plan: blocking, on the worker thread; `extra`: arguments
    // after the settings' own (Request::extra); `cancelled` turns true
    // once it is to stop. The real one is ServerMemory::runPlan().
    using Runner = std::function<std::optional<MemoryPlan>(const ServerSettings& settings,
                                                           const std::vector<std::string>& extra, std::string* error,
                                                           const std::function<bool()>& cancelled)>;

    struct Request {
        ServerSettings saved;
        ServerSettings form;
        // What the installed server takes: part of what a plan is had for.
        ServerOptions options;
        // Made while the model is loaded: plans of then and of now differ.
        bool loaded = false;
        // The arguments to pass after a plan's settings, for each: part of
        // what the plan is had for. None where empty.
        std::function<std::vector<std::string>(const ServerSettings&)> extra;
        Runner run;
    };

    // A plan to ask for, of any server: what makes it the same plan as
    // another (its command line, as far as it costs memory), and how to
    // run it (blocking, on the worker thread).
    struct Ask {
        std::string key;
        std::function<std::optional<MemoryPlan>(std::string* error, const std::function<bool()>& cancelled)> run;
    };
    // The saved settings' plan and the form's, and what else they are had
    // for (the server's options, the model loaded or not): plans kept of
    // another scope are dropped.
    struct Asks {
        Ask saved;
        Ask form;
        std::string scope;
    };

    MemoryPreview();
    ~MemoryPreview() override;

    // The wait from a change to the plans asked for: changes in it are
    // taken together. It is not started again by each change, so a slider
    // dragged on and on is followed as it moves.
    void setDelayMs(int ms) { m_delayMs = ms; }
    // Asks for the plans of `request`, after the delay.
    void request(Request request);
    // The same for plans of any server (the Mistral 5 Nano server's).
    void request(Asks asks);
    // Drops every plan, kept or shown, and stops the work.
    void clear();

    // A request waiting or plans running.
    bool busy() const { return m_timer.isActive() || m_running; }
    // The last request's plans, as far as they have come: the saved
    // settings' and the form's stay what they were until newer ones are
    // there.
    const std::optional<MemoryPlan>& savedPlan() const { return m_savedPlan; }
    const std::optional<MemoryPlan>& formPlan() const { return m_formPlan; }
    // Whether the form's plan shown is the last request's.
    bool formCurrent() const { return m_formCurrent; }
    // Why the last plan could not be had; empty where it could.
    const std::string& error() const { return m_error; }
    // The plans run so far (not those taken from the kept ones): for the
    // tests.
    int runs() const { return m_runs; }

    // A plan came, or the work ended.
    Signal<> changed;

private:
    enum class Slot { Saved, Form };
    struct Item {
        Slot slot;
        std::string key;
        std::function<std::optional<MemoryPlan>(std::string* error, const std::function<bool()>& cancelled)> run;
    };
    struct Job {
        uint64_t generation = 0;
        std::vector<Item> items;
    };
    struct Kept {
        MemoryPlan plan;
        std::chrono::steady_clock::time_point when;
    };

    void fire();
    void start(Job job);
    void take(uint64_t generation, const Item& item, std::optional<MemoryPlan> plan, const std::string& error);
    void finished();
    static std::string keyOf(const ServerSettings& settings, const std::vector<std::string>& extra);
    const MemoryPlan* kept(const std::string& key);

    Timer m_timer;
    int m_delayMs = 120;
    std::optional<Asks> m_pending;
    std::optional<Job> m_queued;
    BackgroundTask m_task;
    bool m_running = false;
    uint64_t m_generation = 0;
    std::string m_scope;
    std::string m_formKey;
    std::map<std::string, Kept> m_kept;

    std::optional<MemoryPlan> m_savedPlan;
    std::optional<MemoryPlan> m_formPlan;
    bool m_formCurrent = false;
    std::string m_error;
    int m_runs = 0;
};

} // namespace nibbler
