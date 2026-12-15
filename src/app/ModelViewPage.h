#pragma once

// The main window's Model view, the last item of its navigation: which of
// the model's routed experts each token goes through, live, as the server
// reports it on /api/routes.

#include "RoutesFeed.h"
#include "core/Timer.h"
#include "server/ExpertOrder.h"
#include "server/ExpertRoutes.h"
#include "ui/Widget.h"

#include <memory>
#include <string>
#include <vector>

namespace nibbler {

class ExpertGrid;
class InfoBar;
class Label;
class PushButton;
class ServerController;
class TokenLine;

// The title and a line on what it shows, a notice where the server cannot
// say (not running, or a version without the route), then a card with the
// heat grid of the experts (ExpertGrid) with the tokens' paths over it, the
// slots' selector, the paths' toggle and the speed above it, and the last
// tokens as a running line under it, each one's path shown when pointed
// at and kept when clicked:
//
//   Model view
//   Which of the model's routed experts each token goes through ...
//   +------------------------------------------------------------------+
//   | [All] [Slot 0]     [Sorted][By number] [Reset order] [Paths] 231 |
//   | Layer 0 |::..:  .: \.: .:. :: .:  ..  :.: ..|  ===               |
//   |      8  |...      /                        ..|  ====             |
//   |  ...                                                             |
//   |         Experts (sorted by routing)               Spread         |
//   |       ... the last tokens written, the newest in the accent ->   |
//   +------------------------------------------------------------------+
//
// The columns follow the order learned from the routes (ExpertOrder),
// per layer, laid out again every kRelayoutSeconds while tokens come;
// "By number" shows the experts in the router's numbering, "Reset order"
// forgets what was learned. The order and its counts are kept in the
// application's data folder (orderFile()), written at most every
// kSaveSeconds while it learns, and when the page is left or closed.
//
// It asks the server only while it is on show in a window that is up --
// not minimised, not put away in the tray -- about twenty times a second
// (RoutesMonitor), and stops as soon as it is left. A server without the
// route is asked every five seconds and the page says to update it.
//
// The asking and the order are a RoutesFeed's, which the application
// shares between this page and the tray flyout's grid: one poller where
// both want the routes, one order, one writer of its file.
class ModelViewPage : public Widget
{
public:
    // `controller` gives the server's port and API key; null for the
    // tests, which set them with setEndpoint(). `feed` is the routes'
    // poller and order the page shares; none, the page makes its own.
    explicit ModelViewPage(ServerController* controller, Widget* parent = nullptr,
                           std::shared_ptr<RoutesFeed> feed = nullptr);
    ~ModelViewPage() override;

    static constexpr const char* kTitle = "Model view";
    static constexpr const char* kUnsupportedText =
        "This server version does not report expert routes yet \xE2\x80\x93 update the server";

    // Where the routes are asked for, in place of the controller's
    // server.
    void setEndpoint(int port, const std::string& apiKey);
    // Whether the routes are being asked for now, for this page.
    bool isPolling() const { return m_wanted && m_feed->isPolling(); }
    // Takes an answer of the routes, `seconds` into a steady clock: the
    // order learns from it (RoutesFeed::learn()), then the page shows it.
    void apply(const RoutesReply& reply, double seconds);
    RoutesFeed* feed() const { return m_feed.get(); }

    // How often the order is laid out again while tokens come, and how
    // often at most it is written while it learns.
    static constexpr double kRelayoutSeconds = RoutesFeed::kRelayoutSeconds;
    static constexpr double kSaveSeconds = RoutesFeed::kSaveSeconds;
    // The order's file (RoutesFeed::setOrderFile()).
    void setOrderFile(const std::string& path);
    const std::string& orderFile() const { return m_feed->orderFile(); }
    // Writes the order where it has learned since it was last written.
    // Whether the file is up to date after.
    bool saveOrder() { return m_feed->saveOrder(); }

    const ExpertOrder& order() const { return m_feed->order(); }
    ExpertOrder& order() { return m_feed->order(); }
    // The order's toggle and its reset.
    PushButton* sortedButton() const { return m_sortedButton; }
    PushButton* numberButton() const { return m_numberButton; }
    PushButton* resetOrderButton() const { return m_resetButton; }

    const ExpertActivity& activity() const { return m_activity; }
    ExpertActivity& activity() { return m_activity; }
    const TokenRate& rate() const { return m_rate; }
    // The notice, shown where the server cannot report its routes.
    const InfoBar* notice() const { return m_notice; }
    // The slots' selector's buttons on show: "All", then "Slot N" for
    // each slot seen lately; none while only one request has been seen.
    std::vector<PushButton*> slotButtons() const;
    // The speed as the page shows it ("231 tok/s").
    std::string rateText() const;
    // The toggle of the tokens' paths over the grid, and the drawings.
    PushButton* pathsButton() const { return m_pathsButton; }
    ExpertGrid* grid() const { return m_grid; }
    TokenLine* tokenLine() const { return m_line; }
    // The line under the title on what the page shows.
    static const char* descriptionText();

protected:
    void showEvent() override;
    void hideEvent() override;

private:
    // Polls where the page is on show in a window that is up, stops
    // where not.
    void updatePolling();
    // An answer, after the order has learned from it.
    void showReply(const RoutesReply& reply, double seconds);
    // The selector's buttons for the slots seen lately.
    void updateSlots();
    void selectSlot(int slot);
    void showNotice(const std::string& title, const std::string& message);
    void setShowPaths(bool show);
    void setSorted(bool sorted);
    void resetOrder();

    std::shared_ptr<RoutesFeed> m_feed;
    // Whether the page wants the routes: on show in a window that is up.
    bool m_wanted = false;
    ExpertActivity m_activity;
    TokenRate m_rate;

    InfoBar* m_notice;
    Widget* m_slotRow;
    std::vector<PushButton*> m_slotButtons;
    // The slot each button stands for, ExpertActivity::kAllSlots first.
    std::vector<int> m_slotIds;
    Label* m_rateLabel;
    PushButton* m_pathsButton;
    PushButton* m_sortedButton;
    PushButton* m_numberButton;
    PushButton* m_resetButton;
    ExpertGrid* m_grid;
    TokenLine* m_line;

    // Whether the window is minimised or put away is asked twice a second
    // while the page is on show: Windows does not tell the pages.
    Timer m_watch;
};

} // namespace nibbler
