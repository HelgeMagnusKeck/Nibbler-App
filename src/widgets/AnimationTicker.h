#pragma once

#include "core/Object.h"
#include "core/Timer.h"

#include <chrono>
#include <functional>

namespace nibbler {

class Widget;

// Keeps a widget's frames coming while it animates: a timer at about the
// display's pace that asks the widget for a repaint, run only while the
// widget has something to animate and is on the screen. The loop draws
// nothing unless something asks it to (Application), so a widget at rest,
// or one hidden, costs no frame at all.
//
// The widget calls refresh() whenever what `wanted` reads changes, and
// from its showEvent() and hideEvent(); and from its paintEvent(), which
// catches the one case those miss -- a widget put into a window already on
// the screen, which gets no showEvent(). A widget taken off the screen
// some other way stops the timer at its next tick.
class AnimationTicker : public Object
{
public:
    // `widget` is the widget to repaint, `wanted` whether it has anything to
    // animate. Neither is owned; the ticker is the widget's member.
    AnimationTicker(Widget* widget, std::function<bool()> wanted);

    // Starts the timer or stops it, to suit the widget now.
    void refresh();
    bool isRunning() const { return m_timer.isActive(); }

    // Milliseconds since the animation last started.
    double elapsedMs() const;

    // The pace: 16 ms, some 60 frames a second.
    static constexpr int kIntervalMs = 16;

private:
    bool shouldRun() const;

    Widget* m_widget;
    std::function<bool()> m_wanted;
    Timer m_timer;
    std::chrono::steady_clock::time_point m_start;
};

// The cubic Bezier from (0, 0) through the control points (x1, y1) and
// (x2, y2) to (1, 1), read at `progress` along x: how far an eased motion
// has got a fraction of the way through its time. WinUI writes its easings
// so (a KeySpline); (0.4, 0, 0.6, 1) eases in and out.
float easeCubicBezier(float x1, float y1, float x2, float y2, float progress);

} // namespace nibbler
