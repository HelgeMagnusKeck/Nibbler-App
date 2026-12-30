#pragma once

// The server's expert routes for everything in the application that shows
// them -- the Model view and the tray flyout's grid -- from one poller,
// with the one learned column order they share.

#include "core/Object.h"
#include "core/Signal.h"
#include "server/ExpertOrder.h"
#include "server/ExpertRoutes.h"
#include "server/RoutesMonitor.h"

#include <chrono>
#include <string>
#include <vector>

namespace nibbler {

class ServerController;

// Owns the RoutesMonitor and the ExpertOrder, and the order's file. It
// polls while any of its clients wants the routes (setWanted()) and stops
// when none does; each answer first teaches the order -- every slot's
// tokens, laid out again every kRelayoutSeconds while tokens come, written
// at most every kSaveSeconds -- and then goes to the clients as
// `received`. A client that does not want the routes ignores what comes:
// the other one may still be asking.
//
// One instance, made by the application and shared by the page and the
// flyout (std::shared_ptr: the page lives in the main window, which
// outlives the application object), so the order file has one writer.
// Made by a page or a flyout of their own where none is given (the tests).
class RoutesFeed : public Object
{
public:
    // How often the order is laid out again while tokens come, and how
    // often at most it is written while it learns.
    static constexpr double kRelayoutSeconds = 2.0;
    static constexpr double kSaveSeconds = 30.0;

    // `controller` gives the server's port and API key; null for the
    // tests, which set them with setEndpoint().
    explicit RoutesFeed(ServerController* controller);
    // Stops polling and writes the order where it has learned.
    ~RoutesFeed() override;

    // Where the routes are asked for, in place of the controller's server.
    void setEndpoint(const ServerEndpoint& endpoint);
    const ServerEndpoint& endpoint() const { return m_monitor.endpoint(); }

    // Whether `client` wants the routes now. Polls while any does.
    void setWanted(const void* client, bool wanted);
    bool wants(const void* client) const;
    bool isPolling() const { return m_monitor.isRunning(); }

    // Takes an answer into the order -- what the monitor's answers go
    // through before `received` -- `seconds` into clockSeconds().
    void learn(const RoutesReply& reply, double seconds);
    // Seconds on a steady clock since the feed was made.
    double clockSeconds() const;

    // Every answer, after the order has learned from it, with its
    // clockSeconds().
    Signal<RoutesReply, double> received;

    // The order's file: expert-order-<model>.bin in the application's data
    // folder, a file for each model, taken up with the model's first
    // answer. The tests set one that stays. It is read with the first
    // answer, which has the grid's size; the order starts from nothing
    // where there is no fit file.
    void setOrderFile(const std::string& path);
    const std::string& orderFile() const { return m_orderFile; }
    // Writes the order where it has learned since it was last written.
    // Whether the file is up to date after.
    bool saveOrder();
    // Forgets what was learned, and writes that.
    void resetOrder();
    const ExpertOrder& order() const { return m_order; }
    ExpertOrder& order() { return m_order; }

private:
    void updateEndpoint();
    void useOrderFile(const std::string& path);

    ServerController* m_controller;
    RoutesMonitor m_monitor;
    bool m_endpointSet = false;
    std::vector<const void*> m_clients;

    ExpertOrder m_order;
    std::string m_orderFile;
    // The model the order is of, and whether its file is the tests'.
    std::string m_model;
    bool m_fileSet = false;
    // The file is yet to be read.
    bool m_unread = false;
    // Learned since written; when it was laid out and written last.
    bool m_orderDirty = false;
    double m_lastLayout = 0.0;
    double m_lastSave = 0.0;
    std::chrono::steady_clock::time_point m_epoch;
};

} // namespace nibbler
