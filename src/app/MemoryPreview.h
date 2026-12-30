#pragma once

// What a model's settings cost in memory, from the server's own dry run
// (`nibbler --plan`): the bars of the options page (MemoryView), and the
// plan asked for in the background as the form changes (MemoryPreview).

#include "core/BackgroundTask.h"
#include "core/Object.h"
#include "core/Signal.h"
#include "core/Timer.h"
#include "server/ServerMemory.h"

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace nibbler {

// The colours a bar's parts are drawn in, in the order a bar lists them;
// MemoryBar maps them onto the theme.
enum class MemoryColour { First, Second, Third, Fourth };

// A part of a bar: what it is for, in words for people, and its bytes.
struct MemorySegment {
    std::string name;
    double bytes = 0;
    MemoryColour colour = MemoryColour::First;
};

// One bar: the memory it fills ("GPU memory", its capacity), what other
// programs hold of it, and the model's parts.
struct MemoryBarModel {
    std::string title;
    double capacityBytes = 0;
    double othersBytes = 0;
    std::vector<MemorySegment> parts;

    double needBytes() const;
    // What is left of the capacity beside the others and the parts; below
    // zero where they do not fit.
    double freeBytes() const;
};

// A plan as the options page shows it.
struct MemoryPicture {
    bool fits = false;
    // "Fits this PC", or that it does not.
    std::string verdict;
    // Why not, or what the conversations get where that is less than asked;
    // else empty.
    std::string detail;
    // The GPU's memory and the system's, or the one both share.
    std::vector<MemoryBarModel> bars;
};

namespace MemoryView {

inline constexpr double kGiB = ServerMemory::kGiB;

// "21.7 GB": one decimal.
std::string gb(double bytes);

// The model on this PC with nothing else in the GPU's memory.
MemoryPicture picture(const ModelPlan& plan, const MemoryFacts& facts);

// "-1.6 GB GPU, +2.3 GB RAM": what a change from one plan to another does.
// Empty where nothing changes; under 0.05 GB is no change.
std::string deltaText(const ModelPlan& from, const ModelPlan& to, bool unified);

// "21.7 GB of GPU memory and 27.0 GB of RAM": what the model takes.
std::string needText(const ModelPlan& plan, const MemoryFacts& facts);

} // namespace MemoryView

// Asks for the plan of settings that change as someone edits them, one at a
// time on a thread of its own, a moment after a change. The last ones asked
// for are always planned; the plan before stays to be shown meanwhile.
class MemoryPreview : public Object
{
public:
    // Runs one plan of one model: blocking, on the worker thread.
    using Runner = std::function<std::optional<ModelPlan>(const ServerLayout& layout, const ServerSettings& settings,
                                                          std::string* error, const std::function<bool()>& cancelled)>;

    // Asks the installed server, unless the tests give another runner.
    MemoryPreview();
    ~MemoryPreview() override;

    void setRunner(Runner run) { m_run = std::move(run); }
    void setDelayMs(int ms) { m_delayMs = ms; }
    // The plan of the one model in `settings`; nothing where it is what
    // was asked for last.
    void request(const ServerLayout& layout, ServerSettings settings);
    void clear();

    // The plan shown is not yet that of the last request.
    bool busy() const { return m_timer.isActive() || m_running; }
    const std::optional<ModelPlan>& plan() const { return m_plan; }
    // Why the last one could not be had; empty where it could.
    const std::string& error() const { return m_error; }

    Signal<> changed;

private:
    void run();

    Runner m_run;
    Timer m_timer;
    int m_delayMs = 200;
    ServerLayout m_layout;
    std::optional<ServerSettings> m_asked;
    std::optional<ServerSettings> m_planned;
    BackgroundTask m_task;
    bool m_running = false;
    std::optional<ModelPlan> m_plan;
    std::string m_error;
};

} // namespace nibbler
