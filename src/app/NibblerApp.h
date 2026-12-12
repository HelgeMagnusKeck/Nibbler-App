#pragma once

#include "core/Object.h"

#include <memory>

namespace nibbler {

class FlyoutView;
class BenchmarkPage;
class HomePage;
class MainWindow;
class NavigationView;
class ServerAppSettings;
class ServerController;
class SettingsPage;
class SetupPage;
class TrayFlyout;
class TrayIcon;

// The application put together: the server's controller, the main
// window's pages -- the setup until it is through, then, as Windows 11's
// Settings app has its pages, a navigation pane with Home and the
// sections of the server's settings -- and the tray icon's flyout.
//
// A first start opens the window on the setup. Once the setup is through,
// the application starts in the tray: it takes on a server already
// running, and loads the model where the user asked for that
// (ServerAppSettings::startOnLaunch()). A click on the tray icon shows the
// flyout; a double click, or Open in the flyout, the window.
class NibblerApp : public Object
{
public:
    NibblerApp(MainWindow* window, TrayIcon* tray, ServerAppSettings* settings);
    ~NibblerApp() override;

    // Brings the application up, as above. Once, after the event loop's
    // pieces exist and before it runs.
    void start();
    // For its end, after the event loop: stops the server the application
    // started (ServerController::shutdown()).
    void shutdown();

    ServerController* controller() const { return m_controller.get(); }

private:
    void showSetup();
    void showHome();
    // The settings' first section, or the one on show, where the setup is
    // through; the setup otherwise.
    void showSettings();
    // The navigation's item `index`: Home, then the settings' sections.
    void showPage(int index);
    void toggleFlyout();

    MainWindow* m_window;
    TrayIcon* m_tray;
    ServerAppSettings* m_settings;
    std::unique_ptr<ServerController> m_controller;
    SetupPage* m_setup = nullptr;
    NavigationView* m_nav = nullptr;
    HomePage* m_home = nullptr;
    SettingsPage* m_settingsPage = nullptr;
    BenchmarkPage* m_benchmark = nullptr;
    std::unique_ptr<TrayFlyout> m_flyout;
    FlyoutView* m_flyoutView = nullptr;
};

} // namespace nibbler
