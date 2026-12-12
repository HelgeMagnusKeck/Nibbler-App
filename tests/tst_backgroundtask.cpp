#define NIBBLER_TEST_SUITE "TestBackgroundTask"
#include "NibblerTest.h"

#include "core/BackgroundTask.h"
#include "core/MainThread.h"
#include "core/Object.h"

#include <chrono>
#include <thread>

using namespace nibbler;

// Blocking work on a thread of its own: its result reaches the main
// thread only while its owner lives, and the thread never outlives the
// task.

NIBBLER_INIT_TEST_CASE()
{
    MainThread::adopt();
}

NIBBLER_TEST_CASE(theResultReachesTheMainThread)
{
    Object owner;
    int result = 0;
    {
        BackgroundTask task;
        task.start([&owner, &result](const std::atomic<bool>&) {
            owner.postSelf([&result] { result = 42; });
        });
        task.stop();
        NIBBLER_VERIFY(!task.isRunning());
    }
    // Posted, not run on the worker.
    NIBBLER_COMPARE(result, 0);
    MainThread::drain();
    NIBBLER_COMPARE(result, 42);
}

NIBBLER_TEST_CASE(stoppingAsksTheWorkToStopAndWaits)
{
    BackgroundTask task;
    std::atomic<bool> sawCancel { false };
    task.start([&sawCancel](const std::atomic<bool>& cancelled) {
        while (!cancelled.load())
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        sawCancel = true;
    });
    NIBBLER_VERIFY(task.isRunning());
    task.stop();
    NIBBLER_VERIFY(sawCancel.load());
    NIBBLER_VERIFY(!task.isRunning());
}

NIBBLER_TEST_CASE(nothingIsHeardFromAnOwnerThatIsGone)
{
    int result = 0;
    {
        Object owner;
        BackgroundTask task;
        task.start([&owner, &result](const std::atomic<bool>&) {
            owner.postSelf([&result] { result = 1; });
        });
        task.stop();
    }
    MainThread::drain();
    NIBBLER_COMPARE(result, 0);
}

NIBBLER_TEST_CASE(aSecondStartWaitsForTheFirst)
{
    BackgroundTask task;
    std::atomic<int> finished { 0 };
    task.start([&finished](const std::atomic<bool>& cancelled) {
        while (!cancelled.load())
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        ++finished;
    });
    task.start([&finished](const std::atomic<bool>&) { ++finished; });
    task.stop();
    NIBBLER_COMPARE(finished.load(), 2);
}
