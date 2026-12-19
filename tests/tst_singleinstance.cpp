// One instance per user: the first guard is the primary, a later one under
// the same name is not and asks the primary to come forward; a name of its
// own is free; a primary gone frees the name.
#define NIBBLER_TEST_SUITE "TestSingleInstance"
#include "NibblerTest.h"

#include "core/MainThread.h"
#include "core/utils/SingleInstanceGuard.h"

#include <chrono>
#include <functional>
#include <memory>
#include <random>
#include <string>
#include <thread>

using namespace nibbler;

namespace {

// A name no other run uses at the same time.
std::string uniqueName()
{
    static std::mt19937_64 generator { std::random_device {}() };
    return "nibbler-test-instance-" + std::to_string(generator());
}

bool waitFor(const std::function<bool()>& done, int ms)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (true) {
        MainThread::drain();
        if (done())
            return true;
        if (std::chrono::steady_clock::now() >= deadline)
            return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
}

} // namespace

NIBBLER_INIT_TEST_CASE()
{
    MainThread::adopt();
}

NIBBLER_TEST_CASE(theSecondAsksTheFirstToComeForward)
{
    const std::string name = uniqueName();
    SingleInstanceGuard first(name);
    int asked = 0;
    ScopedConnection connection(first.activationRequested.connect([&asked] { ++asked; }));
    NIBBLER_VERIFY(first.tryAcquire());

    {
        SingleInstanceGuard second(name);
        NIBBLER_VERIFY(!second.tryAcquire());
    }
    NIBBLER_VERIFY(waitFor([&asked] { return asked == 1; }, 5000));

    // Again: each later launch asks once.
    {
        SingleInstanceGuard third(name);
        NIBBLER_VERIFY(!third.tryAcquire());
    }
    NIBBLER_VERIFY(waitFor([&asked] { return asked == 2; }, 5000));
}

NIBBLER_TEST_CASE(anotherNameIsFree)
{
    SingleInstanceGuard first(uniqueName());
    SingleInstanceGuard second(uniqueName());
    NIBBLER_VERIFY(first.tryAcquire());
    NIBBLER_VERIFY(second.tryAcquire());
}

// The primary gone, the next one is the primary.
NIBBLER_TEST_CASE(theNameIsFreeAgainAfterThePrimary)
{
    const std::string name = uniqueName();
    {
        SingleInstanceGuard first(name);
        NIBBLER_VERIFY(first.tryAcquire());
    }
    SingleInstanceGuard next(name);
    NIBBLER_VERIFY(next.tryAcquire());
}
