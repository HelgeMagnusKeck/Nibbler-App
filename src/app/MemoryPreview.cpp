#include "MemoryPreview.h"

#include "DisplayText.h"
#include "core/utils/StringUtils.h"

#include <algorithm>
#include <cmath>

namespace nibbler {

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

namespace {

constexpr double kNoChange = 0.05 * kGiB;

// What the conversations get of the GPU's memory: what they ask for, as far
// as it is there.
double poolOf(const ModelPlan& plan, double room)
{
    return std::clamp(room - plan.deviceFixed, std::min(plan.poolMin, plan.poolWant), plan.poolWant);
}

std::string change(double bytes, const char* what)
{
    if (std::abs(bytes) < kNoChange)
        return {};
    return format("%s%.1f GB %s", bytes < 0 ? "-" : "+", std::abs(bytes) / kGiB, what);
}

} // namespace

std::string gb(double bytes)
{
    return format("%.1f GB", bytes / kGiB);
}

MemoryPicture picture(const ModelPlan& plan, const MemoryFacts& facts)
{
    MemoryPicture out;
    if (!plan.error.empty()) {
        out.verdict = "Cannot be loaded";
        out.detail = plan.error;
        return out;
    }
    const double room = facts.unified ? facts.ramBytes - plan.pinned : facts.gpuBytes;
    const double pool = room > 0 ? poolOf(plan, room) : plan.poolWant;
    MemoryBarModel device;
    device.title = facts.unified ? "Memory" : "GPU memory";
    device.capacityBytes = facts.unified ? facts.ramBytes : facts.gpuBytes;
    device.parts = { { "Model", plan.deviceFixed, MemoryColour::First },
                     { "Conversations", pool, MemoryColour::Second } };
    if (facts.unified && plan.pinned > 0)
        device.parts.push_back({ "Tables", plan.pinned, MemoryColour::Third });
    out.bars.push_back(std::move(device));
    if (!facts.unified && plan.pinned > 0)
        out.bars.push_back({ "System memory", facts.ramBytes, 0, { { "For the GPU", plan.pinned, MemoryColour::Third } } });

    const double least = plan.deviceFixed + plan.poolMin;
    // The system's part the GPU can use is less than all of it.
    const double ram = facts.mappableBytes > 0 ? std::min(facts.mappableBytes, facts.ramBytes) : facts.ramBytes;
    if (room > 0 && least > room) {
        out.verdict = "Does not fit";
        out.detail = "It takes at least " + gb(least + (facts.unified ? plan.pinned : 0)) + " of "
                     + (facts.unified ? "memory" : "GPU memory") + "; this PC has "
                     + gb(facts.unified ? facts.ramBytes : room) + ".";
    } else if (!facts.unified && ram > 0 && plan.pinned > ram) {
        out.verdict = "Does not fit";
        out.detail = "It takes " + gb(plan.pinned) + " of the system's memory; the GPU can use " + gb(ram) + " of it.";
    } else {
        out.fits = true;
        out.verdict = "Fits this PC";
        if (plan.poolWant - pool > kNoChange && plan.poolPerToken > 0)
            out.detail = "The conversations share room for about "
                         + DisplayText::count(static_cast<int64_t>(pool / plan.poolPerToken / 1000) * 1000)
                         + " tokens. A shorter context or fewer requests at once fit it better.";
    }
    return out;
}

std::string deltaText(const ModelPlan& from, const ModelPlan& to, bool unified)
{
    const double device = to.device() - from.device();
    const double ram = to.pinned - from.pinned;
    if (unified)
        return change(device + ram, "memory");
    const std::string gpu = change(device, "GPU");
    const std::string system = change(ram, "RAM");
    return gpu.empty() || system.empty() ? gpu + system : gpu + ", " + system;
}

std::string needText(const ModelPlan& plan, const MemoryFacts& facts)
{
    const double room = facts.unified ? facts.ramBytes - plan.pinned : facts.gpuBytes;
    const double device = plan.deviceFixed + (room > 0 ? poolOf(plan, room) : plan.poolWant);
    if (facts.unified)
        return gb(device + plan.pinned) + " of memory";
    return gb(device) + " of GPU memory" + (plan.pinned > kNoChange ? " and " + gb(plan.pinned) + " of RAM" : "");
}

} // namespace MemoryView

MemoryPreview::MemoryPreview()
    : m_run([](const ServerLayout& layout, const ServerSettings& settings, std::string* error,
               const std::function<bool()>& cancelled) -> std::optional<ModelPlan> {
        const auto plans = ServerMemory::plan(layout, settings, error, cancelled);
        return plans && !plans->empty() ? std::optional<ModelPlan>(plans->front()) : std::nullopt;
    })
{
    m_timer.setSingleShot(true);
    m_timer.timeout.connect(this, [this] { this->run(); });
}

MemoryPreview::~MemoryPreview()
{
    m_task.stop();
}

void MemoryPreview::request(const ServerLayout& layout, ServerSettings settings)
{
    if (m_asked == settings && m_layout == layout)
        return;
    m_layout = layout;
    m_asked = std::move(settings);
    // Not started again while it runs: a slider dragged on and on is
    // followed as it moves.
    if (!m_timer.isActive())
        m_timer.start(m_delayMs);
}

void MemoryPreview::clear()
{
    m_timer.stop();
    m_task.cancel();
    m_asked.reset();
    m_planned.reset();
    m_plan.reset();
    m_error.clear();
}

void MemoryPreview::run()
{
    // One at a time: its end asks again.
    if (m_running || !m_asked || m_asked == m_planned)
        return;
    m_running = true;
    m_planned = m_asked;
    m_task.start([this, ask = m_run, layout = m_layout, settings = *m_asked](const std::atomic<bool>& cancelled) {
        std::string error;
        std::optional<ModelPlan> plan = ask(layout, settings, &error, [&cancelled] { return cancelled.load(); });
        const bool dropped = cancelled;
        postSelf([this, plan = std::move(plan), error = std::move(error), dropped] {
            m_running = false;
            if (!dropped) {
                if (plan)
                    m_plan = plan;
                m_error = plan ? std::string() : error;
            }
            run();
            changed.emit();
        });
    });
}

} // namespace nibbler
