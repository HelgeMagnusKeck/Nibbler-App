#define NIBBLER_TEST_SUITE "TestMainWindow"
#include "NibblerTest.h"

#include "app/MainWindow.h"
#include "app/Services.h"
#include "core/settings/SettingsManager.h"
#include "core/settings/UiInterfaceSettings.h"
#include "platform/NativeWindow.h"
#include "theme/ThemeManager.h"
#include "ui/Application.h"
#include "widgets/WindowTitleBar.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

using namespace nibbler;

// The main window's size: fixed while it shows the setup, a wizard that
// needs no resizing -- no resize borders, no maximise button, no Snap --
// and the user's own again afterwards, as they left it.
//
// The window is shown cloaked and only uncloaked once frames are on it
// (Window::framePresented()); no frame is drawn here, so it never comes on
// screen.

namespace {

// Small enough for the work area of any screen the tests run on, larger
// than the window's minimum.
constexpr Size kFixed(760, 500);

UiInterfaceSettings* ui()
{
    return Services::instance().settings()->uiInterface();
}

Rect primaryWorkArea()
{
    for (const Screen& screen : Application::instance().screens())
        if (screen.primary)
            return screen.availableGeometry;
    return Application::instance().screens().front().availableGeometry;
}

// A windowed geometry on the primary screen, saved as the user's.
Rect saveUsersGeometry(int state = UiInterfaceSettings::WindowStateNormal)
{
    const Rect area = primaryWorkArea();
    const Rect geometry(area.x + 40, area.y + 30, 720, 450);
    ui()->setWindowX(geometry.x);
    ui()->setWindowY(geometry.y);
    ui()->setWindowWidth(geometry.width);
    ui()->setWindowHeight(geometry.height);
    ui()->setWindowState(state);
    return geometry;
}

HWND handleOf(const MainWindow& window)
{
    return static_cast<HWND>(window.platformHandleRaw());
}

// What the window's hit test answers half way down its left edge: the
// resize border, or the content where there is none.
LRESULT hitAtLeftEdge(const MainWindow& window)
{
    RECT frame;
    GetWindowRect(handleOf(window), &frame);
    const int x = frame.left + 1;
    const int y = (frame.top + frame.bottom) / 2;
    return SendMessageW(handleOf(window), WM_NCHITTEST, 0, MAKELPARAM(x, y));
}

bool hasStyle(const MainWindow& window, LONG bits)
{
    return (GetWindowLongW(handleOf(window), GWL_STYLE) & bits) == bits;
}

} // namespace

NIBBLER_INIT_TEST_CASE()
{
    // The window reads and writes the settings -- in the run's own
    // profile, which the harness puts in place of the user's.
    Services::instance().initialize();
    ThemeManager::instance().attachSettings(Services::instance().settings()->personalization());
}

NIBBLER_CLEANUP_TEST_CASE()
{
    Services::instance().shutdown();
}

NIBBLER_TEST_CASE(resizableByDefault)
{
    Application app("Nibbler test", Size(800, 600));
    saveUsersGeometry();
    MainWindow window;
    window.present();

    NIBBLER_VERIFY(!window.isSizeFixed());
    NIBBLER_VERIFY(NativeWindow::isResizable(&window));
    NIBBLER_VERIFY(hasStyle(window, WS_THICKFRAME | WS_MAXIMIZEBOX));
    NIBBLER_VERIFY(WindowTitleBar::forWindow(&window)->isMaximizable());
    NIBBLER_COMPARE(static_cast<int>(hitAtLeftEdge(window)), HTLEFT);
}

NIBBLER_TEST_CASE(aFixedSizeCannotBeResized)
{
    Application app("Nibbler test", Size(800, 600));
    const Rect saved = saveUsersGeometry();
    MainWindow window;
    window.setFixedWindowSize(kFixed);
    window.present();
    NIBBLER_VERIFY(window.isWindowVisible());
    NIBBLER_VERIFY(window.isSizeFixed());

    // At the fixed size, centred where the saved geometry would have put
    // the window.
    const Rect at = window.screenGeometry();
    NIBBLER_COMPARE(at.width, kFixed.width);
    NIBBLER_COMPARE(at.height, kFixed.height);
    NIBBLER_COMPARE(at.center().x, saved.center().x);
    NIBBLER_COMPARE(at.center().y, saved.center().y);

    // No sizing frame and no maximise box, which the hit test and Snap
    // follow: the edge is the content's.
    NIBBLER_VERIFY(!NativeWindow::isResizable(&window));
    NIBBLER_VERIFY(!hasStyle(window, WS_THICKFRAME));
    NIBBLER_VERIFY(!hasStyle(window, WS_MAXIMIZEBOX));
    NIBBLER_COMPARE(static_cast<int>(hitAtLeftEdge(window)), HTCLIENT);

    // No maximise button on the bar, and none to snap from.
    WindowTitleBar* bar = WindowTitleBar::forWindow(&window);
    NIBBLER_VERIFY(!bar->isMaximizable());
    NIBBLER_VERIFY(bar->maximizeButtonRect().isEmpty());

    // Nor from the keyboard or the system menu.
    SendMessageW(handleOf(window), WM_SYSCOMMAND, SC_MAXIMIZE, 0);
    NIBBLER_VERIFY(!NativeWindow::isMaximized(&window));
}

NIBBLER_TEST_CASE(releasedItIsTheUsersAgain)
{
    Application app("Nibbler test", Size(800, 600));
    const Rect saved = saveUsersGeometry();
    MainWindow window;
    window.setFixedWindowSize(kFixed);
    window.present();
    NIBBLER_COMPARE(window.screenGeometry().width, kFixed.width);

    window.clearFixedWindowSize();
    NIBBLER_VERIFY(!window.isSizeFixed());
    NIBBLER_VERIFY(NativeWindow::isResizable(&window));
    NIBBLER_VERIFY(WindowTitleBar::forWindow(&window)->isMaximizable());
    NIBBLER_COMPARE(static_cast<int>(hitAtLeftEdge(window)), HTLEFT);

    const Rect at = window.screenGeometry();
    NIBBLER_COMPARE(at.x, saved.x);
    NIBBLER_COMPARE(at.y, saved.y);
    NIBBLER_COMPARE(at.width, saved.width);
    NIBBLER_COMPARE(at.height, saved.height);
}

NIBBLER_TEST_CASE(aFixedSizeIsNotSaved)
{
    Application app("Nibbler test", Size(800, 600));
    const Rect saved = saveUsersGeometry();
    MainWindow window;
    window.setTrayMode(true);
    window.setFixedWindowSize(kFixed);
    window.present();

    // Moved, then put away: what the user gave the window holds.
    window.setScreenPos(window.screenPos() + Point(15, 10));
    NIBBLER_VERIFY(!window.close());
    NIBBLER_COMPARE(ui()->windowX(), saved.x);
    NIBBLER_COMPARE(ui()->windowY(), saved.y);
    NIBBLER_COMPARE(ui()->windowWidth(), saved.width);
    NIBBLER_COMPARE(ui()->windowHeight(), saved.height);
    NIBBLER_COMPARE(ui()->windowState(), static_cast<int>(UiInterfaceSettings::WindowStateNormal));
}

NIBBLER_TEST_CASE(aMaximisedWindowIsRestoredAndMaximisedAgain)
{
    Application app("Nibbler test", Size(800, 600));
    saveUsersGeometry();
    MainWindow window;
    window.present();
    NativeWindow::maximizeWithAnimation(&window);
    NIBBLER_VERIFY(NativeWindow::isMaximized(&window));

    // The wizard comes up over the maximised window: windowed, fixed.
    window.setFixedWindowSize(kFixed);
    NIBBLER_VERIFY(!NativeWindow::isMaximized(&window));
    NIBBLER_VERIFY(!NativeWindow::isResizable(&window));
    NIBBLER_COMPARE(window.screenGeometry().width, kFixed.width);
    NIBBLER_COMPARE(window.screenGeometry().height, kFixed.height);
    // The state the user left it in was kept.
    NIBBLER_COMPARE(ui()->windowState(), static_cast<int>(UiInterfaceSettings::WindowStateMaximized));

    window.clearFixedWindowSize();
    NIBBLER_VERIFY(NativeWindow::isResizable(&window));
    NIBBLER_VERIFY(NativeWindow::isMaximized(&window));
}

NIBBLER_TEST_CASE(fixedWhilePutAwayTakesHoldAsItComesUp)
{
    Application app("Nibbler test", Size(800, 600));
    saveUsersGeometry();
    MainWindow window;
    window.setTrayMode(true);
    window.present();
    NIBBLER_VERIFY(!window.close());

    window.setFixedWindowSize(kFixed);
    NIBBLER_VERIFY(!window.isWindowVisible());

    window.present();
    NIBBLER_VERIFY(window.isWindowVisible());
    NIBBLER_VERIFY(!NativeWindow::isResizable(&window));
    NIBBLER_COMPARE(window.screenGeometry().width, kFixed.width);
    NIBBLER_COMPARE(window.screenGeometry().height, kFixed.height);

    // Released while put away, it comes up as the user had it.
    NIBBLER_VERIFY(!window.close());
    window.clearFixedWindowSize();
    window.present();
    NIBBLER_VERIFY(NativeWindow::isResizable(&window));
    NIBBLER_COMPARE(window.screenGeometry().width, 720);
    NIBBLER_COMPARE(window.screenGeometry().height, 450);
}

NIBBLER_TEST_CASE(fixedAndReleasedBeforeItIsShown)
{
    // Fixed and released before the window ever came up: it comes up as
    // the user had it, with nothing of the fixed size left.
    Application app("Nibbler test", Size(800, 600));
    saveUsersGeometry();
    MainWindow window;
    window.setFixedWindowSize(kFixed);
    window.clearFixedWindowSize();
    window.present();
    NIBBLER_VERIFY(NativeWindow::isResizable(&window));
    NIBBLER_VERIFY(WindowTitleBar::forWindow(&window)->isMaximizable());
    NIBBLER_COMPARE(window.screenGeometry().width, 720);
    NIBBLER_COMPARE(window.screenGeometry().height, 450);
}

NIBBLER_TEST_CASE(neverLargerThanTheWorkArea)
{
    Application app("Nibbler test", Size(800, 600));
    saveUsersGeometry();
    MainWindow window;
    window.setFixedWindowSize(Size(100000, 100000));
    window.present();

    const Rect area = primaryWorkArea();
    const Rect at = window.screenGeometry();
    NIBBLER_COMPARE(at.width, area.width);
    NIBBLER_COMPARE(at.height, area.height);
    NIBBLER_COMPARE(at.x, area.x);
    NIBBLER_COMPARE(at.y, area.y);
}
