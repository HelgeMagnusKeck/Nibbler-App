#include "MainThread.h"

#include <deque>
#include <mutex>
#include <thread>

namespace nibbler::MainThread {

namespace {

std::mutex g_mutex;
std::deque<std::function<void()>> g_queue;
std::function<void()> g_wake;
std::thread::id g_mainThread;
bool g_adopted = false;

} // namespace

void adopt()
{
    g_mainThread = std::this_thread::get_id();
    g_adopted = true;
}

bool isMainThread()
{
    return !g_adopted || std::this_thread::get_id() == g_mainThread;
}

void post(std::function<void()> work)
{
    std::function<void()> wake;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_queue.push_back(std::move(work));
        wake = g_wake;
    }
    if (wake)
        wake();
}

void drain()
{
    std::deque<std::function<void()>> pending;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        pending.swap(g_queue);
    }
    for (auto& work : pending)
        work();
}

void setWakeHandler(std::function<void()> wake)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    g_wake = std::move(wake);
}

} // namespace nibbler::MainThread
