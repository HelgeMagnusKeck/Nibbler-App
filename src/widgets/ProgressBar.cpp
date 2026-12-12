#include "ProgressBar.h"

#include "BoxPainter.h"
#include "theme/PlatformStyle.h"
#include "theme/ThemeManager.h"

#include <algorithm>
#include <cmath>

namespace nibbler {

namespace {

// WinUI's indeterminate animation: one cycle every two seconds, in which a
// segment four tenths of the bar wide sweeps from just off its left edge
// to off its right in the first one and a half, and a second, six tenths
// wide, sets off at three quarters of a second from further out and
// sweeps further, so the two seem to chase each other through the middle.
// Both ease in and out (KeySpline 0.4, 0, 0.6, 1).
constexpr double kCycleMs = 2000.0;

struct Sweep {
    double beginMs;
    double endMs;
    double from;    // the segment's left edge, in widths of the bar
    double to;
    double length;  // its width, in widths of the bar
};

constexpr Sweep kSweeps[] = {
    { 0.0, 1500.0, -0.4, 1.0, 0.4 },
    { 750.0, 2000.0, -1.5, 1.66, 0.6 },
};

} // namespace

ProgressBar::ProgressBar(Widget* parent)
    : ThemedWidget(parent)
    , m_ticker(this, [this] { return wantsAnimation(); })
{
    setSizePolicy(SizePolicy::Expanding, SizePolicy::Fixed);
}

void ProgressBar::setValue(double value)
{
    const double clamped = std::isnan(value) ? 0.0 : std::clamp(value, 0.0, 1.0);
    if (m_value == clamped)
        return;
    m_value = clamped;
    update();
}

void ProgressBar::setIndeterminate(bool indeterminate)
{
    if (m_indeterminate == indeterminate)
        return;
    m_indeterminate = indeterminate;
    m_ticker.refresh();
    update();
}

void ProgressBar::setState(State state)
{
    if (m_state == state)
        return;
    m_state = state;
    m_ticker.refresh();
    update();
}

bool ProgressBar::wantsAnimation() const
{
    return m_indeterminate && m_state == State::Running;
}

Size ProgressBar::sizeHint() const
{
    return Size(100, controlStyle().progressIndicatorHeight);
}

Size ProgressBar::minimumSizeHint() const
{
    return Size(0, controlStyle().progressIndicatorHeight);
}

void ProgressBar::showEvent()
{
    m_ticker.refresh();
    ThemedWidget::showEvent();
}

void ProgressBar::hideEvent()
{
    m_ticker.refresh();
    ThemedWidget::hideEvent();
}

void ProgressBar::paintEvent(Painter& painter)
{
    m_ticker.refresh();

    const Theme& t = theme();
    const ControlStyle style = controlStyle();
    const Color indicator = m_state == State::Paused ? t.cautionColor
                          : m_state == State::Error  ? t.criticalColor
                                                     : t.accentFill;
    const float w = static_cast<float>(width());
    const float barHeight = static_cast<float>(style.progressIndicatorHeight);
    const float barTop = std::floor((height() - barHeight) / 2.0f);
    const BoxRadii ends = BoxRadii::uniform(barHeight / 2.0f);
    const auto bar = [&](float left, float right) {
        left = std::max(left, 0.0f);
        right = std::min(right, w);
        if (right > left)
            BoxPainter::paint(painter, RectF(left, barTop, right - left, barHeight), indicator, ends);
    };

    if (m_indeterminate && m_state != State::Running) {
        bar(0.0f, w);
        return;
    }

    // The track, through the middle of the indicator.
    const float trackHeight = static_cast<float>(style.progressTrackHeight);
    painter.fillRect(RectF(0.0f, barTop + std::floor((barHeight - trackHeight) / 2.0f), w,
                           trackHeight),
                     t.controlStrongStroke);

    if (!m_indeterminate) {
        bar(0.0f, static_cast<float>(w * m_value));
        return;
    }

    const double at = std::fmod(m_ticker.elapsedMs(), kCycleMs);
    for (const Sweep& sweep : kSweeps) {
        if (at < sweep.beginMs || at > sweep.endMs)
            continue;
        const float progress =
            static_cast<float>((at - sweep.beginMs) / (sweep.endMs - sweep.beginMs));
        const double eased = easeCubicBezier(0.4f, 0.0f, 0.6f, 1.0f, progress);
        const double left = (sweep.from + (sweep.to - sweep.from) * eased) * w;
        bar(static_cast<float>(left), static_cast<float>(left + sweep.length * w));
    }
}

} // namespace nibbler
