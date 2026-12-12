#include "Sparkline.h"

#include "theme/ThemeManager.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace nibbler {

namespace {

constexpr float kLineWidth = 1.5f;
// The fill under the line: this opaque at the line's highest point, fading
// to this at the bottom.
constexpr int kFillTopAlpha = 0x40;
constexpr int kFillBottomAlpha = 0x08;

} // namespace

double sparklineScale(const std::vector<std::optional<double>>& samples, double floor)
{
    double top = std::isfinite(floor) ? floor : 0.0;
    for (const std::optional<double>& sample : samples) {
        if (sample && std::isfinite(*sample))
            top = std::max(top, *sample);
    }
    return std::max(top, std::numeric_limits<double>::min());
}

std::vector<std::vector<PointF>> sparklineRuns(const std::vector<std::optional<double>>& samples,
                                               double floor, const RectF& area, int capacity)
{
    std::vector<std::vector<PointF>> runs;
    const int count = static_cast<int>(samples.size());
    if (count == 0)
        return runs;
    const int slots = std::max(capacity, count);
    const int first = slots - count;
    const double scale = sparklineScale(samples, floor);
    const double step = slots > 1 ? area.width / static_cast<double>(slots - 1) : 0.0;

    std::vector<PointF> run;
    for (int i = 0; i < count; ++i) {
        const std::optional<double>& sample = samples[i];
        if (!sample || !std::isfinite(*sample)) {
            if (!run.empty())
                runs.push_back(std::move(run));
            run.clear();
            continue;
        }
        // A lone sample in a single slot stands at the right, where a
        // growing series starts.
        const double x = slots > 1 ? area.x + (first + i) * step : area.right();
        const double share = std::clamp(*sample / scale, 0.0, 1.0);
        const double y = area.bottom() - share * area.height;
        run.emplace_back(static_cast<float>(x), static_cast<float>(y));
    }
    if (!run.empty())
        runs.push_back(std::move(run));
    return runs;
}

Sparkline::Sparkline(Widget* parent)
    : ThemedWidget(parent)
{
    setSizePolicy(SizePolicy::Expanding, SizePolicy::Preferred);
}

void Sparkline::setSamples(std::vector<std::optional<double>> samples)
{
    m_samples = std::move(samples);
    update();
}

void Sparkline::setFloor(double floor)
{
    if (m_floor == floor)
        return;
    m_floor = floor;
    update();
}

void Sparkline::setCapacity(int capacity)
{
    if (m_capacity == capacity)
        return;
    m_capacity = std::max(0, capacity);
    update();
}

Size Sparkline::sizeHint() const
{
    return Size(100, 24);
}

Size Sparkline::minimumSizeHint() const
{
    return Size(16, 8);
}

void Sparkline::paintEvent(Painter& painter)
{
    // Inset by half the line, so a sample at the top of the scale or at
    // nought is drawn whole rather than cut by the edge.
    const float half = kLineWidth / 2.0f;
    const RectF area(half, half, width() - kLineWidth, height() - kLineWidth);
    const Color accent = theme().accentFill;
    const float baseline = static_cast<float>(height());
    for (const std::vector<PointF>& run : sparklineRuns(m_samples, m_floor, area, m_capacity)) {
        if (run.size() == 1) {
            painter.fillCircle(run.front(), kLineWidth, accent);
            continue;
        }
        painter.fillAreaBelow(run, baseline, accent.withAlpha(kFillTopAlpha),
                              accent.withAlpha(kFillBottomAlpha));
        painter.drawPolyline(run, accent, kLineWidth);
    }
}

} // namespace nibbler
