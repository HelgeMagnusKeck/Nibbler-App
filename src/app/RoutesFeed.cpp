// One poller of the server's expert routes and the column order learned
// from them, shared by the Model view and the tray flyout (RoutesFeed.h).

#include "RoutesFeed.h"

#include "ServerController.h"
#include "core/utils/Paths.h"

#include <algorithm>
#include <cctype>

namespace nibbler {

RoutesFeed::RoutesFeed(ServerController* controller)
    : m_controller(controller)
    , m_epoch(std::chrono::steady_clock::now())
{
    m_monitor.received.connect(this, [this](const RoutesReply& reply) {
        const double seconds = clockSeconds();
        learn(reply, seconds);
        received.emit(reply, seconds);
    });
    if (m_controller) {
        m_controller->statusChanged.connect(this, [this] { updateEndpoint(); });
        m_controller->statsUpdated.connect(this, [this] { updateEndpoint(); });
    }
}

RoutesFeed::~RoutesFeed()
{
    m_monitor.stop();
    saveOrder();
}

double RoutesFeed::clockSeconds() const
{
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - m_epoch).count();
}

void RoutesFeed::setEndpoint(const ServerEndpoint& endpoint)
{
    m_endpointSet = true;
    m_monitor.setEndpoint(endpoint);
}

void RoutesFeed::updateEndpoint()
{
    if (!m_controller || m_endpointSet)
        return;
    const ServerModel* model = m_controller->loadedModel("routes");
    m_monitor.setEndpoint(m_controller->endpoint(), model ? model->id : std::string());
}

bool RoutesFeed::wants(const void* client) const
{
    return std::find(m_clients.begin(), m_clients.end(), client) != m_clients.end();
}

void RoutesFeed::setWanted(const void* client, bool wanted)
{
    const auto at = std::find(m_clients.begin(), m_clients.end(), client);
    if (wanted == (at != m_clients.end()))
        return;
    if (wanted)
        m_clients.push_back(client);
    else
        m_clients.erase(at);

    const bool polling = !m_clients.empty();
    if (polling == m_monitor.isRunning())
        return;
    if (polling) {
        updateEndpoint();
        m_monitor.start();
    } else {
        m_monitor.stop();
    }
}

void RoutesFeed::learn(const RoutesReply& reply, double seconds)
{
    if (!reply.ok())
        return;
    if (reply.model != m_model && !m_fileSet) {
        saveOrder();
        m_model = reply.model;
        std::string name = m_model;
        for (char& c : name)
            if (!std::isalnum(static_cast<unsigned char>(c)) && c != '-' && c != '.' && c != '_')
                c = '_';
        useOrderFile(Paths::appData() + "/expert-order-" + name + ".bin");
    }
    const int topK = reply.topK > 0 ? reply.topK : m_order.topK();
    if (topK <= 0)
        return;
    // Another model: what was learned does not fit it.
    if (m_order.layers() != reply.layers || m_order.experts() != reply.experts)
        m_orderDirty = true;
    m_order.setShape(reply.layers, reply.experts, topK);
    if (m_unread) {
        m_unread = false;
        if (!m_order.load(m_orderFile))
            m_order.reset();
        m_orderDirty = false;
    }
    const size_t perToken = static_cast<size_t>(m_order.layers()) * static_cast<size_t>(m_order.topK());
    for (const RouteToken& token : reply.tokens) {
        // Every slot's tokens teach the order, whichever a client shows.
        if (token.experts.size() == perToken) {
            m_order.observe(token.experts.data());
            m_orderDirty = true;
        }
    }
    // A layout's costly part a little at a time, a pair of layers an
    // answer, so the layout itself takes a millisecond.
    if (m_order.tokensSinceLayout() > 0)
        m_order.prepare(1);
    if (m_order.tokensSinceLayout() > 0 && seconds - m_lastLayout >= kRelayoutSeconds) {
        m_order.relayout();
        m_lastLayout = seconds;
    }
    if (m_orderDirty && seconds - m_lastSave >= kSaveSeconds) {
        saveOrder();
        m_lastSave = seconds;
    }
}

void RoutesFeed::setOrderFile(const std::string& path)
{
    m_fileSet = true;
    useOrderFile(path);
}

void RoutesFeed::useOrderFile(const std::string& path)
{
    m_orderFile = path;
    m_unread = true;
    m_order.reset();
    m_orderDirty = false;
}

bool RoutesFeed::saveOrder()
{
    if (!m_orderDirty || m_orderFile.empty())
        return true;
    if (!m_order.save(m_orderFile))
        return false;
    m_orderDirty = false;
    return true;
}

void RoutesFeed::resetOrder()
{
    m_order.reset();
    // Nothing is learned from a file that has not been read either.
    if (m_unread)
        Paths::writeFileAtomically(m_orderFile, {});
    m_orderDirty = !m_unread;
    saveOrder();
}

} // namespace nibbler
