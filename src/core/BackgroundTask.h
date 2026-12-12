#pragma once

#include <atomic>
#include <functional>
#include <memory>
#include <thread>

namespace nibbler {

// One piece of blocking work -- a request to GitHub, a look through a
// folder -- on a thread of its own, which its owner can ask to stop and
// always waits for: the thread never outlives the object that started it.
//
// The work hands its result to the main thread itself, through its
// owner's Object::postSelf(), so what it posts is dropped once the owner
// is gone.
class BackgroundTask
{
public:
    // The work: `cancelled` turns true once it is to stop.
    using Work = std::function<void(const std::atomic<bool>& cancelled)>;

    BackgroundTask() = default;
    // Asks the work to stop and waits for it.
    ~BackgroundTask() { stop(); }
    BackgroundTask(const BackgroundTask&) = delete;
    BackgroundTask& operator=(const BackgroundTask&) = delete;

    // Runs `work` on a new thread; a task still running is asked to stop,
    // and waited for, first.
    void start(Work work)
    {
        stop();
        m_cancelled = std::make_shared<std::atomic<bool>>(false);
        m_running = std::make_shared<std::atomic<bool>>(true);
        m_thread = std::thread([work = std::move(work), cancelled = m_cancelled,
                                running = m_running] {
            work(*cancelled);
            running->store(false);
        });
    }

    // Asks the work to stop, without waiting.
    void cancel()
    {
        if (m_cancelled)
            m_cancelled->store(true);
    }

    // Asks the work to stop and waits for it.
    void stop()
    {
        cancel();
        if (m_thread.joinable())
            m_thread.join();
    }

    // Whether the work has not returned yet.
    bool isRunning() const { return m_running && m_running->load(); }

private:
    std::thread m_thread;
    std::shared_ptr<std::atomic<bool>> m_cancelled;
    std::shared_ptr<std::atomic<bool>> m_running;
};

} // namespace nibbler
