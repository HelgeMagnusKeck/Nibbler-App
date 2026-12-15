#pragma once

#include "core/Object.h"
#include "core/Signal.h"
#include "core/Variant.h"

#include <string>

namespace nibbler {

// What the user interface keeps between runs that is not a colour: the
// main window's place, size and state, whether the application looks for
// a newer version of itself when it starts, and which graph the tray
// flyout shows.
//
// A setter that changes a value emits settingChanged with the key it is
// stored under, and SettingsManager writes it to the database; the
// geometry is clamped first. Loading goes through the same setters.
class UiInterfaceSettings : public Object
{
public:
    // The window states windowState() holds. The numbers are what the
    // database stores, so they stay as they are.
    static constexpr int WindowStateNormal = 0;
    static constexpr int WindowStateMaximized = 4;
    static constexpr int WindowStateFullScreen = 5;

    // The main window's size with nothing kept, and the size it falls back
    // to when what is kept is out of reach (WindowGeometry::resolve()).
    static constexpr int DefaultWindowWidth = 1280;
    static constexpr int DefaultWindowHeight = 800;
    // A coordinate further out than this is no screen's: a corrupt value,
    // clamped rather than handed to the window system.
    static constexpr int MaxWindowCoordinate = 100000;

    // The window's normal (not maximised, not full screen) geometry, in
    // screen coordinates. -1 for x and y: no position kept yet.
    int windowX() const { return m_windowX; }
    void setWindowX(int value);
    int windowY() const { return m_windowY; }
    void setWindowY(int value);
    int windowWidth() const { return m_windowWidth; }
    void setWindowWidth(int value);
    int windowHeight() const { return m_windowHeight; }
    void setWindowHeight(int value);

    // WindowStateNormal, WindowStateMaximized or WindowStateFullScreen.
    int windowState() const { return m_windowState; }
    void setWindowState(int value);

    // Whether the notification that the application lives in the
    // notification area has been shown: once, on the first start, as
    // Windows keeps a new tray icon out of sight under the arrow beside the
    // clock.
    bool trayNoticeShown() const { return m_trayNoticeShown; }
    void setTrayNoticeShown(bool value);

    // Whether the application asks GitHub for a newer release of itself
    // when it starts (Home's App section; on by default). The check is
    // quiet: its answer is shown on Home, and nothing is downloaded
    // without a click.
    bool checkUpdatesOnStart() const { return m_checkUpdatesOnStart; }
    void setCheckUpdatesOnStart(bool value);

    // What the tray flyout's graph shows: the speeds' lines, or the Model
    // view's grid of the experts (a click on the graph switches). The
    // numbers are what the database stores.
    static constexpr int FlyoutGraphSpeeds = 0;
    static constexpr int FlyoutGraphExperts = 1;
    int flyoutGraph() const { return m_flyoutGraph; }
    void setFlyoutGraph(int value);

    // Any change: the key it is stored under and the new value.
    Signal<std::string, Variant> settingChanged;

private:
    int m_windowX = -1;
    int m_windowY = -1;
    int m_windowWidth = DefaultWindowWidth;
    int m_windowHeight = DefaultWindowHeight;
    int m_windowState = WindowStateNormal;
    bool m_trayNoticeShown = false;
    bool m_checkUpdatesOnStart = true;
    int m_flyoutGraph = FlyoutGraphSpeeds;
};

} // namespace nibbler
