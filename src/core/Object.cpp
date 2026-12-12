#include "Object.h"

#include "MainThread.h"

namespace nibbler {

Object::~Object()
{
    // Before anything else: work already queued for the main thread
    // checks this and drops itself.
    *m_alive = false;

    destroyed.emit();
    disconnectAll();
}

void Object::disconnectAll()
{
    for (Connection& connection : m_connections)
        connection.disconnect();
    m_connections.clear();
}

void Object::postSelf(std::function<void()> work) const
{
    MainThread::post([alive = m_alive, work = std::move(work)] {
        if (*alive)
            work();
    });
}

} // namespace nibbler
