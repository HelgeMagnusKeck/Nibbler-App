#pragma once

#include <functional>

namespace nibbler {

// The main thread's work queue.
//
// A thread of its own, such as the single-instance guard's listener, hands
// its results here; the application drains the queue at the start of
// every frame, so every slot in the application runs on the main thread
// and nothing is touched from two threads at once.
//
// post() may be called from any thread. It wakes the main loop if that is
// blocked waiting for input, so a result is not left in the queue until
// the next mouse move.
namespace MainThread {

// Records the calling thread as the main one. Called once, from main().
void adopt();

bool isMainThread();

// Queues `work` to run on the main thread.
void post(std::function<void()> work);

// Runs everything queued so far. Work queued while draining runs on the
// next call, which keeps one frame from looping forever on work that
// re-queues itself.
void drain();

// Installs what post() calls to wake the loop -- glfwPostEmptyEvent() in
// the application, nothing in the tests.
void setWakeHandler(std::function<void()> wake);

} // namespace MainThread
} // namespace nibbler
