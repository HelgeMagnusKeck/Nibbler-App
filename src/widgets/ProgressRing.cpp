#include "ProgressRing.h"

#include "theme/PlatformStyle.h"
#include "theme/ThemeManager.h"

#include <algorithm>
#include <cmath>

namespace nibbler {

namespace {

constexpr float kTurn = 6.28318530717959f;

// One cycle of the ring: its head runs three quarters of a turn ahead of
// its tail in the first half, and the tail catches it up in the second,
// both eased in and out; the whole turns a further half turn as it goes,
// so the arc never seems to stand still. Each cycle starts where the last
// one's tail ended.
constexpr double kCycleMs = 2000.0;
constexpr float kReach = 0.75f;
constexpr float kSpin = 0.5f;
// The arc never shrinks to nothing: a few degrees of it are always shown.
constexpr float kLeast = 0.03f;

} // namespace

ProgressRing::ProgressRing(Widget* parent)
    : ProgressRing(controlStyle().progressRingLarge, parent)
{
}

ProgressRing::ProgressRing(int size, Widget* parent)
    : ThemedWidget(parent)
    , m_size(size)
    , m_ticker(this, [this] { return m_active; })
{
    setSizePolicy(SizePolicy::Fixed, SizePolicy::Fixed);
}

void ProgressRing::setRingSize(int size)
{
    if (m_size == size)
        return;
    m_size = size;
    updateGeometry();
    update();
}

void ProgressRing::setActive(bool active)
{
    if (m_active == active)
        return;
    m_active = active;
    m_ticker.refresh();
    update();
}

Size ProgressRing::sizeHint() const
{
    return Size(m_size, m_size);
}

Size ProgressRing::minimumSizeHint() const
{
    return sizeHint();
}

void ProgressRing::showEvent()
{
    m_ticker.refresh();
    ThemedWidget::showEvent();
}

void ProgressRing::hideEvent()
{
    m_ticker.refresh();
    ThemedWidget::hideEvent();
}

void ProgressRing::paintEvent(Painter& painter)
{
    m_ticker.refresh();
    if (!m_active)
        return;

    const float size = static_cast<float>(std::min({ m_size, width(), height() }));
    const float stroke = std::max(1.5f, size / 8.0f);
    const float radius = (size - stroke) / 2.0f;
    const PointF centre(width() / 2.0f, height() / 2.0f);

    const double elapsed = m_ticker.elapsedMs();
    const double cycles = std::floor(elapsed / kCycleMs);
    const float phase = static_cast<float>((elapsed - cycles * kCycleMs) / kCycleMs);
    const float head = easeCubicBezier(0.4f, 0.0f, 0.6f, 1.0f, std::min(1.0f, phase * 2.0f));
    const float tail = easeCubicBezier(0.4f, 0.0f, 0.6f, 1.0f, std::max(0.0f, phase * 2.0f - 1.0f));
    // In turns from the top: what the cycles so far have advanced and the
    // steady spin, kept below a turn, as only the place on the circle
    // matters.
    const float base =
        static_cast<float>(std::fmod(cycles * kReach + kSpin * elapsed / kCycleMs, 1.0));
    const float start = (base + tail * kReach) * kTurn - kTurn / 4.0f;
    const float end = (base + head * kReach + kLeast) * kTurn - kTurn / 4.0f;

    const Color accent = theme().accentFill;
    painter.drawArc(centre, radius, start, end, accent, stroke);
    // Round ends, as WinUI's ring has.
    for (const float angle : { start, end })
        painter.fillCircle(PointF(centre.x + radius * std::cos(angle),
                                  centre.y + radius * std::sin(angle)),
                           stroke / 2.0f, accent);
}

} // namespace nibbler
