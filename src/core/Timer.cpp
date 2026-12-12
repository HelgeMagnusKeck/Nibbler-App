#include "Timer.h"

#include <algorithm>
#include <memory>
#include <vector>

namespace nibbler {

namespace {

// Every live timer, so tick() can find the ones that are due.
std::vector<Timer*>& registry()
{
    static std::vector<Timer*> timers;
    return timers;
}

// The timers of the calls made through Timer::singleShot().
std::vector<std::unique_ptr<Timer>>& oneShots()
{
    static std::vector<std::unique_ptr<Timer>> shots;
    return shots;
}

} // namespace

Timer::Timer()
{
    registry().push_back(this);
}

Timer::~Timer()
{
    auto& timers = registry();
    timers.erase(std::remove(timers.begin(), timers.end(), this), timers.end());
}

void Timer::start()
{
    m_active = true;
    m_deadline = Clock::now() + std::chrono::milliseconds(std::max(0, m_intervalMs));
}

void Timer::start(int ms)
{
    m_intervalMs = ms;
    start();
}

void Timer::stop()
{
    m_active = false;
}

void Timer::singleShot(int ms, Object* context, std::function<void()> work)
{
    auto shot = std::make_unique<Timer>();
    shot->setSingleShot(true);
    // Connected with the context, so a context destroyed before the
    // deadline takes the call with it. The timer fires either way, and is
    // let go of on the tick it fires.
    shot->timeout.connect(context, std::move(work));
    shot->start(ms);
    oneShots().push_back(std::move(shot));
}

void Timer::tick()
{
    const Clock::time_point now = Clock::now();

    // A copy: a timeout slot may create or destroy timers.
    const std::vector<Timer*> timers = registry();
    for (Timer* timer : timers) {
        // The registry may have lost this timer during an earlier slot.
        if (std::find(registry().begin(), registry().end(), timer) == registry().end())
            continue;
        if (!timer->m_active || now < timer->m_deadline)
            continue;
        if (timer->m_singleShot)
            timer->m_active = false;
        else
            timer->m_deadline = now + std::chrono::milliseconds(std::max(1, timer->m_intervalMs));
        timer->timeout.emit();
    }

    // Reap the one-shots that have fired.
    auto& shots = oneShots();
    shots.erase(std::remove_if(shots.begin(), shots.end(),
                               [](const std::unique_ptr<Timer>& shot) {
                                   return !shot->isActive();
                               }),
                shots.end());
}

int Timer::nextDeadlineMs()
{
    const Clock::time_point now = Clock::now();
    int soonest = -1;
    for (const Timer* timer : registry()) {
        if (!timer->m_active)
            continue;
        // Rounded up, not down: a wait cut short of the deadline woke the
        // loop before the timer was due, for a frame that ran nothing --
        // and another, polled, once it was.
        const auto remaining =
            std::chrono::ceil<std::chrono::milliseconds>(timer->m_deadline - now).count();
        const int ms = static_cast<int>(std::max<long long>(0, remaining));
        if (soonest < 0 || ms < soonest)
            soonest = ms;
    }
    return soonest;
}

} // namespace nibbler
