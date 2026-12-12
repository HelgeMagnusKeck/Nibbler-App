#pragma once

#include "Signal.h"

#include <functional>
#include <memory>
#include <type_traits>
#include <vector>

namespace nibbler {

// Base class for the widgets, the settings and the services: a connection
// context.
//
// connect(context, slot) records the connection here, and the destructor
// ends every one of them, so a slot that captured `this` can never run
// after `this` is gone.
class Object
{
public:
    Object() = default;
    virtual ~Object();

    Object(const Object&) = delete;
    Object& operator=(const Object&) = delete;

    // Records `connection` so it is ended when this object is destroyed.
    void track(Connection connection) { m_connections.push_back(std::move(connection)); }

    // Hands `work` to the main thread, to run only if this object is
    // still alive when the queue is drained.
    //
    // A worker thread cannot simply post something that captures `this`:
    // joining the worker does not recall what it has already queued, and
    // the object can be destroyed between the post and the drain. The
    // flag is written here in the destructor and read on the main thread,
    // so the check and the invalidation never race.
    void postSelf(std::function<void()> work) const;

    // Whether this object still exists, for anything that has to outlive
    // a pointer to it. False from the moment destruction begins.
    std::shared_ptr<const bool> lifetime() const { return m_alive; }

    // Raised from the destructor, once the derived part is gone, for
    // whatever holds on to this object to let go of it.
    Signal<> destroyed;

    // Ends every connection made with this object as the context.
    void disconnectAll();

private:
    // Created with the object, cleared by its destructor.
    std::shared_ptr<bool> m_alive = std::make_shared<bool>(true);

    std::vector<Connection> m_connections;
};

// ---------------------------------------------------------------------
// Signal::connect with a context, now that Object is complete.
// ---------------------------------------------------------------------

template <typename... Args>
template <typename Callable>
Connection Signal<Args...>::connect(Object* context, Callable&& callable)
{
    Connection connection;
    if constexpr (std::is_invocable_v<Callable, Args...>) {
        connection = connect(Function(std::forward<Callable>(callable)));
    } else {
        // A slot that ignores the arguments: the common case for a change
        // signal whose handler only reads the new state.
        static_assert(std::is_invocable_v<Callable>,
                      "slot must accept the signal's arguments or none");
        connection = connect([fn = std::forward<Callable>(callable)](Args...) { fn(); });
    }
    if (context)
        context->track(connection);
    return connection;
}

} // namespace nibbler
