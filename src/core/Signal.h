#pragma once

#include <functional>
#include <memory>
#include <utility>
#include <vector>

namespace nibbler {

class Object;

// One connection between a Signal and a slot.
//
// A connection is a value: copying it copies the handle, and disconnect()
// from any copy ends the link. The Object a slot was connected with (its
// *context*) disconnects everything it holds when it is destroyed, which
// is what keeps a lambda that captured `this` from running against freed
// memory.
class Connection
{
public:
    struct Slot {
        bool alive = true;
    };

    Connection() = default;
    explicit Connection(std::shared_ptr<Slot> slot) : m_slot(std::move(slot)) {}

    void disconnect()
    {
        if (m_slot)
            m_slot->alive = false;
        m_slot.reset();
    }

private:
    std::shared_ptr<Slot> m_slot;
};

// Ends its connection when it goes out of scope. For the few places that
// connect without a context object and want the link to last exactly as
// long as a local.
class ScopedConnection
{
public:
    ScopedConnection() = default;
    ScopedConnection(Connection connection) : m_connection(std::move(connection)) {}
    ScopedConnection(ScopedConnection&& other) noexcept
        : m_connection(std::exchange(other.m_connection, Connection()))
    {
    }
    ScopedConnection& operator=(ScopedConnection&& other) noexcept
    {
        if (this != &other) {
            m_connection.disconnect();
            m_connection = std::exchange(other.m_connection, Connection());
        }
        return *this;
    }
    ScopedConnection(const ScopedConnection&) = delete;
    ScopedConnection& operator=(const ScopedConnection&) = delete;
    ~ScopedConnection() { m_connection.disconnect(); }

    void disconnect() { m_connection.disconnect(); }

private:
    Connection m_connection;
};

// A signal with an argument list.
//
//     Signal<> themeChanged;
//     Signal<bool> toggled;
//
//     toggled.connect(this, [this](bool on) { ... });   // dies with `this`
//     toggled.emit(true);
//
// Emission runs the slots in connection order, on the thread that emits.
// Every signal in this application is emitted on the main thread: work
// that finishes elsewhere posts its result through MainThread::post()
// first.
//
// Slots may connect and disconnect during emission; the list is copied
// before it is walked, and a slot disconnected part-way through is
// skipped.
template <typename... Args>
class Signal
{
public:
    using Function = std::function<void(Args...)>;

    Signal() = default;
    Signal(const Signal&) = delete;
    Signal& operator=(const Signal&) = delete;

    ~Signal() { disconnectAll(); }

    // Connects `function` for as long as the returned Connection lives,
    // or until disconnect() is called on it.
    Connection connect(Function function)
    {
        auto entry = std::make_shared<Entry>();
        entry->function = std::move(function);
        m_entries.push_back(entry);
        return Connection(entry);
    }

    // Connects `function`, and ends the connection when `context` is
    // destroyed. Defined in Object.h, which the context type completes.
    template <typename Callable>
    Connection connect(Object* context, Callable&& callable);

    void disconnectAll()
    {
        for (auto& entry : m_entries)
            entry->alive = false;
        m_entries.clear();
    }

    void emit(Args... args)
    {
        // Sweep first, so a signal that is emitted often does not keep
        // dead entries around; then walk a copy so a slot may connect or
        // disconnect without invalidating the iteration.
        sweep();
        const std::vector<std::shared_ptr<Entry>> entries = m_entries;
        for (const auto& entry : entries) {
            if (entry->alive && entry->function)
                entry->function(args...);
        }
    }

private:
    struct Entry : Connection::Slot {
        Function function;
    };

    void sweep()
    {
        for (auto it = m_entries.begin(); it != m_entries.end();) {
            if (!(*it)->alive)
                it = m_entries.erase(it);
            else
                ++it;
        }
    }

    std::vector<std::shared_ptr<Entry>> m_entries;
};

} // namespace nibbler
