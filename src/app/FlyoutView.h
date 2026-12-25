#pragma once

#include "server/ExpertRoutes.h"
#include "ui/Widget.h"

#include <memory>
#include <string>

namespace nibbler {

class ExpertGrid;
class InfoBar;
class RoutesFeed;
class Label;
class ProgressBar;
class PushButton;
class ServerController;
class SpeedChart;
class UiInterfaceSettings;
struct ModelInstallProgress;
struct PackageProgress;

// What the tray icon's flyout shows, framed as Windows 11's Quick Settings
// flyout (QuickSettingsStyle): the two speeds as one SpeedChart of two
// lines, their figures in its top corners and the app's name and version
// small between their names -- the lines the whole width and up to the
// top, behind the texts -- the chart standing on a hairline the
// whole width -- the chart's zero, and the line over the footer -- and
// under it, on the same ground, the button that loads and unloads the
// model, a line with the model's state and, while the server answers, its
// address as a link to the dashboard, and the gear that opens Nibbler's
// window on its settings.
//
//   o Writing    Nibbler 0.1.0   o Reading
//   52.3 tok/s               1,234 tok/s
//     ___/\___/\_____/--\___/\___o
//   ------------------------------------   the hairline; the progress bar
//   [>]  Loaded   http://127.0.0.1:8085 [*]   over it, while it loads
//
// Until the setup is through an info bar says so in the speeds' place, and
// leads to it. A failure, a switch that could not start the other server,
// or files missing lie over the graph instead (SpeedChart::setPlotCover()),
// whichever it shows: an info bar of the graph's size with the title alone
// and its button -- Details, or Repair -- which leads to the window, on
// Home, where it is said in full. The flyout keeps its size; the figures
// and the footer stay.
//
//   o Writing     Nibbler 0.1.0    o Reading
//   0.0 tok/s                     0.0 tok/s
//   +-------------------------------------+
//   | (x) Something went wrong  [Details] |
//   +-------------------------------------+
//   ---------------------------------------
//   [>]  Not running                    [*]
//
// A click on the graph -- the lines' area, under the figures, with the
// pointing hand over it -- switches it to the Model view's grid of the
// experts, the heat cells alone (ExpertGrid::setCellsOnly()) in the same
// place, and back on the next. The figures and everything else stay. The
// choice is kept (UiInterfaceSettings::flyoutGraph()). The grid follows
// the page's column order -- the RoutesFeed's, shared with the page -- and
// the routes are asked for only while the flyout is up with the grid on
// show; a server without the route leaves the grid empty, unsaid.
//
// Under the title the chart names the active model -- the Qwen server's, the
// Mistral 5 Nano or the Nemotron Cascade-3 server's -- or, while the
// application switches between
// them (in Settings or on Home; ServerController::switchTo()), the one that
// is coming, the footer's progress bar showing it; a switch that could not
// start the other says why in the info bar. Only the Qwen server has
// routes: with another one the graph is the speeds'.
class FlyoutView : public Widget
{
public:
    // `feed`: the routes' poller and order the page shares; none, the
    // flyout makes its own. `ui`: where the graph's choice is kept; none,
    // it lasts as long as the view.
    FlyoutView(ServerController* controller, Widget* parent = nullptr,
               std::shared_ptr<RoutesFeed> feed = nullptr, UiInterfaceSettings* ui = nullptr);
    ~FlyoutView() override;

    // The main window asked for: the info bar's button.
    Signal<> openRequested;
    // The main window asked for on the server's settings: the gear.
    Signal<> settingsRequested;
    // The flyout's work is done: an action that leaves it -- the main
    // window opened.
    Signal<> dismissRequested;
    // What it shows has changed, and with it, perhaps, its height.
    Signal<> sizeChanged;

    // The setup is through; until then the flyout leads to it.
    void setSetupDone(bool done);

    // The footer's progress bar, along its top edge. For the tests.
    ProgressBar* progressBar() const;
    // The info bar over the graph: a failure, a switch that failed, files
    // missing. For the tests.
    InfoBar* notice() const { return m_notice; }

    // What the footer shows, and the chart of the speeds. For the tests:
    // the footer's tiles and words are painted widgets of this class's own.
    struct FooterShown {
        bool toggle = false;      // play/stop, once there is a model to load
        std::string toggleIcon;   // its glyph's SVG
        int toggleIconSize = 0;
        std::string gearIcon;
        int gearIconSize = 0;
        Size tileSize;            // both tiles: square, as large as each other
        std::string state;        // what the model is doing
        bool address = false;     // the server's address, while it answers
        std::string addressText;
        std::string model;        // under the chart's title: the active model
    };
    FooterShown footerShown() const;
    // The gear clicked, as a click inside it would. For the tests.
    void clickGear();
    SpeedChart* speedChart() const { return m_chart; }

    // What the graph shows: the speeds' lines, or the experts' grid.
    enum class Graph { Speeds, Experts };
    Graph graph() const { return m_graph; }
    void setGraph(Graph graph);
    // What a click on the graph does.
    void toggleGraph();
    // The grid in the lines' place, and its tokens.
    ExpertGrid* expertGrid() const { return m_grid; }
    const ExpertActivity& expertActivity() const { return m_activity; }
    RoutesFeed* routesFeed() const { return m_feed.get(); }
    // Whether the routes are being asked for, for the flyout: up, with the
    // grid on show.
    bool isPollingRoutes() const;

protected:
    void showEvent() override;
    void hideEvent() override;

private:
    class Footer;
    class FooterText;
    class FooterTile;

    void refresh();
    // The active model under the chart's title.
    void refreshModel();
    // Which of the setup's info bar, the chart and the notice over its
    // graph show, and the room round the info bar.
    void arrange(bool infoShown, bool chartShown, bool noticeShown);
    void showInstallProgress(const std::string& what, double fraction);
    // Asks for the routes where the grid is on show in a flyout that is
    // up, stops where not.
    void updateRoutes();

    ServerController* m_controller;
    std::shared_ptr<RoutesFeed> m_feed;
    UiInterfaceSettings* m_ui;
    Graph m_graph = Graph::Speeds;
    bool m_routesWanted = false;
    ExpertActivity m_activity;
    ExpertGrid* m_grid = nullptr;
    bool m_setupDone = false;

    Widget* m_upper;
    InfoBar* m_info;
    SpeedChart* m_chart;
    InfoBar* m_notice;

    Footer* m_footer;
    FooterTile* m_toggle;
    Layout* m_footerLine;
    FooterText* m_state;
    FooterText* m_address;
    FooterTile* m_settings;

    // A setup job's progress, while one runs: what it does, how far.
    std::string m_jobText;
    double m_jobFraction = -1;
};

} // namespace nibbler
