#include "AnimationTicker.h"

#include "ui/Widget.h"

#include <cmath>
#include <utility>

namespace nibbler {

AnimationTicker::AnimationTicker(Widget* widget, std::function<bool()> wanted)
    : m_widget(widget)
    , m_wanted(std::move(wanted))
    , m_start(std::chrono::steady_clock::now())
{
    m_timer.setInterval(kIntervalMs);
    m_timer.timeout.connect(this, [this] {
        if (!shouldRun()) {
            m_timer.stop();
            return;
        }
        m_widget->update();
    });
}

bool AnimationTicker::shouldRun() const
{
    return m_wanted && m_wanted() && m_widget->isVisible();
}

void AnimationTicker::refresh()
{
    const bool run = shouldRun();
    if (run == m_timer.isActive())
        return;
    if (run) {
        // From the start of the animation each time it comes back, rather
        // than wherever the clock has got to while it was away.
        m_start = std::chrono::steady_clock::now();
        m_timer.start();
        m_widget->update();
    } else {
        m_timer.stop();
    }
}

float easeCubicBezier(float x1, float y1, float x2, float y2, float progress)
{
    // The ends exactly, NaN as the start: the halving below only comes
    // close to them.
    if (!(progress > 0.0f))
        return 0.0f;
    if (progress >= 1.0f)
        return 1.0f;
    const float x = progress;
    // One coordinate of the curve at parameter t, the ends at 0 and 1.
    const auto at = [](float a, float b, float t) {
        const float u = 1.0f - t;
        return 3.0f * u * u * t * a + 3.0f * u * t * t * b + t * t * t;
    };
    // The t whose x is `x`, by halving: x grows with t for control points
    // between 0 and 1, as every easing's are, and twenty halvings leave it
    // a millionth out.
    float low = 0.0f;
    float high = 1.0f;
    float t = x;
    for (int i = 0; i < 20; ++i) {
        t = (low + high) / 2.0f;
        if (at(x1, x2, t) < x)
            low = t;
        else
            high = t;
    }
    return at(y1, y2, t);
}

double AnimationTicker::elapsedMs() const
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - m_start)
        .count();
}

} // namespace nibbler
