#pragma once

#include "Object.h"

#include <chrono>
#include <functional>

namespace nibbler {

// A main-thread timer.
//
// Timers are driven from the frame loop: Timer::tick() runs once per
// frame and fires every timer whose deadline has passed. A timer with a
// short interval therefore fires at most once per frame, which is all
// the application's timers need: they delay work by hundreds of
// milliseconds, such as writing the window's geometry after a drag.
//
// Timer::nextDeadlineMs() tells the loop how long it may sleep before
// something is due, so an idle window costs nothing.
class Timer : public Object
{
public:
    Timer();
    ~Timer() override;

    void setInterval(int ms) { m_intervalMs = ms; }
    void setSingleShot(bool singleShot) { m_singleShot = singleShot; }

    void start();
    void start(int ms);
    void stop();
    bool isActive() const { return m_active; }

    Signal<> timeout;

    // Runs `work` once, `ms` from now, on the main thread. `context`
    // cancels the call when it is destroyed first; a null context makes
    // the call unconditional.
    static void singleShot(int ms, Object* context, std::function<void()> work);

    // Called by the frame loop.
    static void tick();
    // Milliseconds until the earliest deadline, rounded up -- 0 only once a
    // timer is due -- or -1 with none pending.
    static int nextDeadlineMs();

private:
    using Clock = std::chrono::steady_clock;

    int m_intervalMs = 0;
    bool m_singleShot = false;
    bool m_active = false;
    Clock::time_point m_deadline;
};

} // namespace nibbler
