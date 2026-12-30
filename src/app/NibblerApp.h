#pragma once

#include "core/Object.h"

#include <memory>

namespace nibbler {

class AppUpdater;
class FlyoutView;
class BenchmarkPage;
class HomePage;
class MainWindow;
class ModelOptionsPage;
class ModelViewPage;
class ModelsPage;
class NavigationView;
class RoutesFeed;
class ServerAppSettings;
class ServerController;
class ServerPage;
class SetupPage;
class TrayFlyout;
class TrayIcon;
class UiInterfaceSettings;

// The application put together: the server's controller, the main
// window's pages -- the setup until it is through, then, as Windows 11's
// Settings app has its pages, a navigation pane with Home, the models, the
// server's settings, the benchmark and the Live view -- and the tray icon's
// flyout.
//
// A first start opens the window on the setup. Once the setup is through,
// the application starts in the tray: it takes on a server already
// running, and starts it where the user asked for that
// (ServerAppSettings::startOnLaunch()). A click on the tray icon shows the
// flyout; a double click, or Open in the flyout, the window.
//
// The application's own update (AppUpdater) is asked for at the start
// where the user leaves UiInterfaceSettings::checkUpdatesOnStart() on, and
// shown on Home. The installer it runs closes this copy and starts the new
// one with kUpdatedArgument, which brings the window up on Home.
// A model's options (ModelOptionsPage) open from its card on the Models
// page and go back there. The Live view is on show while a model that
// reports its routes is loaded.
class NibblerApp : public Object
{
public:
    // `ui` may be null: no check for updates at the start, no setting for
    // it on Home.
    NibblerApp(MainWindow* window, TrayIcon* tray, ServerAppSettings* settings,
               UiInterfaceSettings* ui = nullptr);
    ~NibblerApp() override;

    // Brings the application up, as above. Once, after the event loop's
    // pieces exist and before it runs.
    void start();
    // For its end, after the event loop; the server goes on running
    // (ServerController::shutdown()).
    void shutdown();

    ServerController* controller() const { return m_controller.get(); }
    AppUpdater* updater() const { return m_updater.get(); }
    NavigationView* navigation() const { return m_nav; }
    SetupPage* setup() const { return m_setup; }
    HomePage* home() const { return m_home; }
    ModelsPage* modelsPage() const { return m_models; }
    ModelOptionsPage* optionsPage() const { return m_options; }
    ServerPage* serverPage() const { return m_server; }
    BenchmarkPage* benchmark() const { return m_benchmark; }
    ModelViewPage* modelView() const { return m_modelView; }
    // The tray icon's flyout and what it shows.
    TrayFlyout* flyout() const { return m_flyout.get(); }
    FlyoutView* flyoutView() const { return m_flyoutView; }
    // The expert routes' poller and column order, shared by the Model
    // view and the flyout's grid.
    RoutesFeed* routesFeed() const { return m_routes.get(); }

private:
    void showSetup();
    void showHome();
    // Shows or hides the Live view's item as the loaded model says.
    void followModel();
    // The flyout's gear: Home, where the setup is through; the setup
    // otherwise.
    void showHomeFromFlyout();
    // The navigation's item `index`; `options`: a model's options in the
    // Models page's place.
    void showPage(int index, bool options = false);
    void toggleFlyout();
    // The tray icon's marks: the orange dot of an update of the app or the
    // server out, where the user leaves the check at start on; the red
    // square of a server that failed, which takes its place.
    void refreshAttention();

    MainWindow* m_window;
    TrayIcon* m_tray;
    ServerAppSettings* m_settings;
    UiInterfaceSettings* m_ui;
    std::unique_ptr<ServerController> m_controller;
    std::unique_ptr<AppUpdater> m_updater;
    // Shared: the Model view lives in the main window, which outlives
    // this object.
    std::shared_ptr<RoutesFeed> m_routes;
    SetupPage* m_setup = nullptr;
    NavigationView* m_nav = nullptr;
    HomePage* m_home = nullptr;
    ModelsPage* m_models = nullptr;
    ModelOptionsPage* m_options = nullptr;
    ServerPage* m_server = nullptr;
    BenchmarkPage* m_benchmark = nullptr;
    ModelViewPage* m_modelView = nullptr;
    std::unique_ptr<TrayFlyout> m_flyout;
    FlyoutView* m_flyoutView = nullptr;
};

} // namespace nibbler
