#pragma once

#include "core/Object.h"

#include <memory>

namespace nibbler {

class AppUpdater;
class FlyoutView;
class BenchmarkPage;
class HomePage;
class MainWindow;
class MistralSettingsPage;
class ModelViewPage;
class NavigationView;
class RoutesFeed;
class ServerAppSettings;
class ServerController;
class CascadeSettingsPage;
class SettingsPage;
class SetupPage;
class TrayFlyout;
class TrayIcon;
class UiInterfaceSettings;

// The application put together: the server's controller, the main
// window's pages -- the setup until it is through, then, as Windows 11's
// Settings app has its pages, a navigation pane with Home and the
// server's settings -- and the tray icon's flyout.
//
// A first start opens the window on the setup. Once the setup is through,
// the application starts in the tray: it takes on a server already
// running, and loads the model where the user asked for that
// (ServerAppSettings::startOnLaunch()). A click on the tray icon shows the
// flyout; a double click, or Open in the flyout, the window.
//
// The application's own update (AppUpdater) is asked for at the start
// where the user leaves UiInterfaceSettings::checkUpdatesOnStart() on, and
// shown on Home. The installer it runs closes this copy and starts the new
// one with kUpdatedArgument, which brings the window up on Home.
//
// Three servers: Qwen's, Mistral 5 Nano's and Nemotron Cascade-3's. The setup
// (SetupPage) is one wizard for them: its first step asks which models to
// set up, and each step after it carries a card for each (MistralSetupCards,
// CascadeSetupCards); with several there, its Done step asks for the active
// model.
// With the Mistral server the one that runs, the settings' item shows its
// own page (MistralSettingsPage), and the Model view, which only the Qwen
// server has, leaves the navigation. The Cascade server the same
// (CascadeSettingsPage), which Home also opens while another model is the
// active one.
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
    // For its end, after the event loop: stops the server the application
    // started (ServerController::shutdown()).
    void shutdown();

    ServerController* controller() const { return m_controller.get(); }
    AppUpdater* updater() const { return m_updater.get(); }
    // The main window's navigation: Home, the server's settings (Model),
    // the benchmark and the Model view.
    NavigationView* navigation() const { return m_nav; }
    ModelViewPage* modelView() const { return m_modelView; }
    // The setup, for every server.
    SetupPage* setup() const { return m_setup; }
    HomePage* home() const { return m_home; }
    // The Qwen server's settings, and the Mistral server's.
    SettingsPage* settingsPage() const { return m_settingsPage; }
    MistralSettingsPage* mistralSettings() const { return m_mistralSettings; }
    CascadeSettingsPage* cascadeSettings() const { return m_cascadeSettings; }
    // The tray icon's flyout and what it shows.
    TrayFlyout* flyout() const { return m_flyout.get(); }
    FlyoutView* flyoutView() const { return m_flyoutView; }
    // The expert routes' poller and column order, shared by the Model
    // view and the flyout's grid.
    RoutesFeed* routesFeed() const { return m_routes.get(); }

private:
    // The setup, on its first step: the models installed ticked (Qwen
    // where none is), or those given.
    void showSetup();
    void showSetup(bool qwen, bool mistral, bool cascade);
    void showHome();
    // The navigation's items for the server that runs.
    void applyKind();
    // The Cascade server's page, whichever server is the active one.
    void showCascade();
    // The flyout's gear: Home, where the setup is through; the setup
    // otherwise.
    void showHomeFromFlyout();
    // The navigation's item `index`: Home, the server's settings, the
    // benchmark, the Model view.
    void showPage(int index);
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
    MistralSettingsPage* m_mistralSettings = nullptr;
    CascadeSettingsPage* m_cascadeSettings = nullptr;
    // The settings' item shows the Cascade server's page though another
    // server is the active one: until another item is chosen.
    bool m_cascadeAsked = false;
    // The check for updates at the start is through its wait: a server made
    // the active one after it is looked up then.
    bool m_updatesAsked = false;
    NavigationView* m_nav = nullptr;
    HomePage* m_home = nullptr;
    SettingsPage* m_settingsPage = nullptr;
    BenchmarkPage* m_benchmark = nullptr;
    ModelViewPage* m_modelView = nullptr;
    std::unique_ptr<TrayFlyout> m_flyout;
    FlyoutView* m_flyoutView = nullptr;
};

} // namespace nibbler
