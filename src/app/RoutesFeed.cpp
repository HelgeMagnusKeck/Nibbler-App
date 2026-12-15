// One poller of the server's expert routes and the column order learned
// from them, shared by the Model view and the tray flyout (RoutesFeed.h).

#include "RoutesFeed.h"

#include "ServerController.h"
#include "core/utils/Paths.h"

#include <algorithm>

namespace nibbler {

RoutesFeed::RoutesFeed(ServerController* controller)
    : m_controller(controller)
    , m_epoch(std::chrono::steady_clock::now())
{
    m_order.setShape(kDefaultLayers, kDefaultExperts, kDefaultTopK);
    m_orderFile = Paths::appData() + "/expert-order.bin";
    // A missing or unfit file: the order starts from nothing.
    m_order.load(m_orderFile);

    m_monitor.received.connect(this, [this](const RoutesReply& reply) {
        const double seconds = clockSeconds();
        learn(reply, seconds);
        received.emit(reply, seconds);
    });
    if (m_controller)
        m_controller->statusChanged.connect(this, [this](const ServerStatus&) { updateEndpoint(); });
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

void RoutesFeed::setEndpoint(int port, const std::string& apiKey)
{
    m_endpointSet = true;
    m_monitor.setEndpoint(port, apiKey);
}

void RoutesFeed::updateEndpoint()
{
    if (m_controller && !m_endpointSet)
        m_monitor.setEndpoint(m_controller->servingPort(), m_controller->servingApiKey());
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
    const int topK = reply.topK > 0 ? reply.topK : (m_order.topK() > 0 ? m_order.topK() : kDefaultTopK);
    // Another model: what was learned does not fit it.
    if (m_order.layers() != reply.layers || m_order.experts() != reply.experts)
        m_orderDirty = true;
    m_order.setShape(reply.layers, reply.experts, topK);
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
    m_orderFile = path;
    // The order is the file's: none there, none learned.
    if (!m_order.load(path))
        m_order.reset();
    m_orderDirty = false;
}

bool RoutesFeed::saveOrder()
{
    if (!m_orderDirty)
        return true;
    if (!m_order.save(m_orderFile))
        return false;
    m_orderDirty = false;
    return true;
}

void RoutesFeed::resetOrder()
{
    m_order.reset();
    m_orderDirty = true;
    saveOrder();
}

} // namespace nibbler
