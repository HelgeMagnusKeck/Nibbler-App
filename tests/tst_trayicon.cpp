#define NIBBLER_TEST_SUITE "TestTrayIcon"
// Before anything that brings in windows.h: winsock2 has to come first.
#include "TwoServers.h"

#include "NibblerTest.h"

#include "app/FlyoutView.h"
#include "app/HomePage.h"
#include "app/MainWindow.h"
#include "app/NibblerApp.h"
#include "app/Services.h"
#include "core/MainThread.h"
#include "core/settings/SettingsManager.h"
#include "platform/NativeAppIconWin.h"
#include "platform/NativeWindow.h"
#include "platform/TrayIcon.h"
#include "theme/ThemeManager.h"
#include "ui/Application.h"
#include "widgets/InfoBar.h"
#include "widgets/NavigationView.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>

using namespace nibbler;

// The application in the notification area: what the icon's events ask
// for, how they reach the main thread, the icon added again when the
// taskbar is made anew, and the main window put away and brought back
// rather than closed.

namespace {

// What the shell sends the icon's window for `event`, as version 4 has it:
// the event in the low word, the icon's number in the high one.
void sendEvent(const TrayIcon& icon, unsigned event)
{
    SendMessageW(static_cast<HWND>(icon.nativeHandle()), TrayIcon::callbackMessage(), 0,
                 MAKELPARAM(event, 1));
}

// Takes what is posted to the thread off its queue and dispatches it, as
// the application's own pump does: the thread's message hooks see it.
void pumpPosted()
{
    MSG msg;
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
}

// A top-level window of the thread's other than the icon's, as the main
// window or the flyout is, never shown: one DefWindowProc runs, which
// destroys it on a WM_CLOSE that reaches it.
HWND makeOtherWindow()
{
    static const bool registered = [] {
        WNDCLASSEXW type = {};
        type.cbSize = sizeof(type);
        type.lpfnWndProc = &DefWindowProcW;
        type.hInstance = GetModuleHandleW(nullptr);
        type.lpszClassName = L"NibblerTestOtherWindow";
        return RegisterClassExW(&type) != 0;
    }();
    if (!registered)
        return nullptr;
    return CreateWindowExW(0, L"NibblerTestOtherWindow", L"other", WS_OVERLAPPEDWINDOW, 0, 0, 100,
                           100, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
}

// The icon's pixel at (x, y): 0xRRGGBB, and its alpha.
unsigned rgbAt(const NibblerWin::IconPixels& p, int x, int y)
{
    const unsigned char* px = &p.rgba[(static_cast<size_t>(y) * p.width + x) * 4];
    return (unsigned(px[0]) << 16) | (unsigned(px[1]) << 8) | px[2];
}

int alphaAt(const NibblerWin::IconPixels& p, int x, int y)
{
    return p.rgba[(static_cast<size_t>(y) * p.width + x) * 4 + 3];
}

// The icon's size in the notification area, and its pixels now.
int iconSize(const TrayIcon& icon)
{
    return GetSystemMetricsForDpi(SM_CXSMICON, GetDpiForWindow(static_cast<HWND>(icon.nativeHandle())));
}

NibblerWin::IconPixels pixelsOf(const TrayIcon& icon)
{
    return NibblerWin::iconPixels(icon.iconHandle(), iconSize(icon));
}

// Whether the icon is the mark alone: its shape, nothing over it.
bool plainMark(const TrayIcon& icon)
{
    const int size = iconSize(icon);
    const NibblerWin::IconPixels pixels = pixelsOf(icon);
    const NibblerWin::IconPixels mark = NibblerWin::applicationIcon(size);
    if (pixels.rgba.size() != mark.rgba.size())
        return false;
    for (size_t i = 3; i < pixels.rgba.size(); i += 4)
        if (pixels.rgba[i] != mark.rgba[i])
            return false;
    return true;
}

// The middle of the error's square, and of the update's dot.
int squareMiddle(int size)
{
    const int side = std::max(3, static_cast<int>(std::lround(size * 0.38)));
    return size - side + side / 2;
}

int dotMiddle(int size)
{
    return size - static_cast<int>(size * 0.19f) - 1;
}

// One of the fake server's switches in this process's environment, which
// the server it starts inherits; empty removes it.
void setSwitch(const wchar_t* name, const wchar_t* value)
{
    SetEnvironmentVariableW(name, value && *value ? value : nullptr);
}

// Whether the notification area holds the icon now: a modification of
// nothing succeeds only on an icon that is there.
bool inNotificationArea(const TrayIcon& icon)
{
    NOTIFYICONDATAW nid = {};
    nid.cbSize = sizeof(nid);
    nid.hWnd = static_cast<HWND>(icon.nativeHandle());
    nid.uID = 1;
    return Shell_NotifyIconW(NIM_MODIFY, &nid) != FALSE;
}

} // namespace

NIBBLER_INIT_TEST_CASE()
{
    // The main window reads and writes the settings -- in the run's own
    // profile, which the harness puts in place of the user's.
    Services::instance().initialize();
    ThemeManager::instance().attachSettings(Services::instance().settings()->personalization());
}

NIBBLER_CLEANUP_TEST_CASE()
{
    Services::instance().shutdown();
}

// ---------------------------------------------------------------------
// What each event asks for
// ---------------------------------------------------------------------

NIBBLER_TEST_CASE(aDoubleClickAndTheKeyboardOpen)
{
    NIBBLER_COMPARE(TrayIcon::actionFor(WM_LBUTTONDBLCLK), TrayIcon::Action::Open);
    // Enter or Space on the icon, reached with Win+B and the arrow keys.
    NIBBLER_COMPARE(TrayIcon::actionFor(NIN_KEYSELECT), TrayIcon::Action::Open);
}

NIBBLER_TEST_CASE(aSingleClickShowsTheFlyout)
{
    NIBBLER_COMPARE(TrayIcon::actionFor(NIN_SELECT), TrayIcon::Action::Flyout);
    // The button's own messages ask for nothing: NIN_SELECT is the click.
    NIBBLER_COMPARE(TrayIcon::actionFor(WM_LBUTTONDOWN), TrayIcon::Action::None);
    NIBBLER_COMPARE(TrayIcon::actionFor(WM_LBUTTONUP), TrayIcon::Action::None);
    NIBBLER_COMPARE(TrayIcon::actionFor(WM_MOUSEMOVE), TrayIcon::Action::None);
    NIBBLER_COMPARE(TrayIcon::actionFor(NIN_POPUPOPEN), TrayIcon::Action::None);
}

NIBBLER_TEST_CASE(theContextMenuShowsTheMenu)
{
    // A right click, Shift+F10 and the menu key: version 4 reports each as
    // WM_CONTEXTMENU, and the right button's own messages ask for nothing.
    NIBBLER_COMPARE(TrayIcon::actionFor(WM_CONTEXTMENU), TrayIcon::Action::Menu);
    NIBBLER_COMPARE(TrayIcon::actionFor(WM_RBUTTONUP), TrayIcon::Action::None);
}

NIBBLER_TEST_CASE(aClickOnTheNotificationOpens)
{
    NIBBLER_COMPARE(TrayIcon::actionFor(NIN_BALLOONUSERCLICK), TrayIcon::Action::Open);
    // Shown, timed out or dismissed, it asks for nothing.
    NIBBLER_COMPARE(TrayIcon::actionFor(NIN_BALLOONSHOW), TrayIcon::Action::None);
    NIBBLER_COMPARE(TrayIcon::actionFor(NIN_BALLOONTIMEOUT), TrayIcon::Action::None);
    NIBBLER_COMPARE(TrayIcon::actionFor(NIN_BALLOONHIDE), TrayIcon::Action::None);
}

// ---------------------------------------------------------------------
// The icon's window
// ---------------------------------------------------------------------

NIBBLER_TEST_CASE(eventsReachTheMainThreadAsSignals)
{
    TrayIcon icon("Nibbler test");
    NIBBLER_VERIFY(icon.nativeHandle() != nullptr);

    int opened = 0;
    ScopedConnection connection = icon.openRequested.connect([&opened] { ++opened; });

    sendEvent(icon, WM_LBUTTONDBLCLK);
    // Posted, not run from inside the message pump.
    NIBBLER_COMPARE(opened, 0);
    MainThread::drain();
    NIBBLER_COMPARE(opened, 1);

    int flyouts = 0;
    ScopedConnection flyout = icon.flyoutRequested.connect([&flyouts] { ++flyouts; });
    sendEvent(icon, NIN_SELECT);
    sendEvent(icon, WM_LBUTTONUP);
    MainThread::drain();
    NIBBLER_COMPARE(opened, 1);
    NIBBLER_COMPARE(flyouts, 1);

    sendEvent(icon, NIN_KEYSELECT);
    MainThread::drain();
    NIBBLER_COMPARE(opened, 2);
}

NIBBLER_TEST_CASE(nothingRunsForAnIconThatIsGone)
{
    int opened = 0;
    {
        TrayIcon icon("Nibbler test");
        icon.openRequested.connect([&opened] { ++opened; });
        sendEvent(icon, WM_LBUTTONDBLCLK);
    }
    MainThread::drain();
    NIBBLER_COMPARE(opened, 0);
}

NIBBLER_TEST_CASE(addedAgainWhenTheTaskbarIsMadeAnew)
{
    TrayIcon icon("Nibbler test");
    if (!icon.available())
        NIBBLER_SKIP("no notification area to put an icon on");
    NIBBLER_VERIFY(inNotificationArea(icon));

    int changes = 0;
    ScopedConnection connection = icon.availabilityChanged.connect([&changes](bool) { ++changes; });

    // As Explorer broadcasts it once it has made the taskbar again.
    SendMessageW(static_cast<HWND>(icon.nativeHandle()), RegisterWindowMessageW(L"TaskbarCreated"),
                 0, 0);
    NIBBLER_VERIFY(icon.available());
    NIBBLER_VERIFY(inNotificationArea(icon));
    // There before and there again: nothing to announce.
    MainThread::drain();
    NIBBLER_COMPARE(changes, 0);
}

NIBBLER_TEST_CASE(theIconsPlaceOnTheScreen)
{
    TrayIcon icon("Nibbler test");
    if (!icon.available())
        NIBBLER_SKIP("no notification area to put an icon on");
    int rect[4] = {};
    // Hidden in the overflow area's closed flyout, the shell says nowhere.
    if (!icon.iconRect(rect))
        NIBBLER_SKIP("the icon is in the overflow area");
    NIBBLER_VERIFY(rect[2] > rect[0]);
    NIBBLER_VERIFY(rect[3] > rect[1]);
    // On a display of the virtual desktop, in the physical pixels the
    // application -- per-monitor aware, as GLFW makes it -- sees it in.
    // This test's process is not, so its thread is made so for the look.
    const DPI_AWARENESS_CONTEXT before =
        SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const POINT centre = {(rect[0] + rect[2]) / 2, (rect[1] + rect[3]) / 2};
    const bool onADisplay = MonitorFromPoint(centre, MONITOR_DEFAULTTONULL) != nullptr;
    SetThreadDpiAwarenessContext(before);
    NIBBLER_VERIFY(onADisplay);
}

NIBBLER_TEST_CASE(aTopLevelWindowNeverShown)
{
    // Top-level, so that the broadcasts reach it: TaskbarCreated and the
    // end of the session. A message-only window would hear neither.
    TrayIcon icon("Nibbler test");
    const HWND window = static_cast<HWND>(icon.nativeHandle());
    NIBBLER_VERIFY(window != nullptr);
    NIBBLER_VERIFY(GetAncestor(window, GA_PARENT) == GetDesktopWindow());
    NIBBLER_VERIFY(!IsWindowVisible(window));
    // A tool window: no button on the taskbar, nor in Alt+Tab.
    NIBBLER_VERIFY((GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) != 0);
}

NIBBLER_TEST_CASE(windowsAskingToCloseIsQuit)
{
    TrayIcon icon("Nibbler test");
    const HWND window = static_cast<HWND>(icon.nativeHandle());
    int quits = 0;
    ScopedConnection connection = icon.quitRequested.connect([&quits] { ++quits; });

    // taskkill without /F, and Restart Manager after its session messages.
    SendMessageW(window, WM_CLOSE, 0, 0);
    // Not destroyed, which would leave an icon that answers nothing.
    NIBBLER_VERIFY(IsWindow(window));
    NIBBLER_COMPARE(quits, 0);
    MainThread::drain();
    NIBBLER_COMPARE(quits, 1);

    // Restart Manager, as an installer closes a running copy: asked, the
    // application does not hold the session up ...
    NIBBLER_VERIFY(SendMessageW(window, WM_QUERYENDSESSION, 0, ENDSESSION_CLOSEAPP) == TRUE);
    MainThread::drain();
    NIBBLER_COMPARE(quits, 1);
    // ... and it quits when the end is confirmed, not when it is called off.
    SendMessageW(window, WM_ENDSESSION, FALSE, ENDSESSION_CLOSEAPP);
    MainThread::drain();
    NIBBLER_COMPARE(quits, 1);
    SendMessageW(window, WM_ENDSESSION, TRUE, ENDSESSION_CLOSEAPP);
    MainThread::drain();
    NIBBLER_COMPARE(quits, 2);
    // The end of the session itself, the user signing out.
    SendMessageW(window, WM_ENDSESSION, TRUE, 0);
    MainThread::drain();
    NIBBLER_COMPARE(quits, 3);
    NIBBLER_VERIFY(IsWindow(window));
}

NIBBLER_TEST_CASE(closePostedToAnotherWindowIsQuit)
{
    TrayIcon icon("Nibbler test");
    int quits = 0;
    ScopedConnection connection = icon.quitRequested.connect([&quits] { ++quits; });
    const HWND other = makeOtherWindow();
    NIBBLER_VERIFY(other != nullptr);

    // taskkill and Task Manager's End task post WM_CLOSE to the window in
    // front -- the main window or the flyout, where one is shown. It is
    // Quit, and goes no further: the window is still there.
    PostMessageW(other, WM_CLOSE, 0, 0);
    pumpPosted();
    NIBBLER_VERIFY(IsWindow(other));
    MainThread::drain();
    NIBBLER_COMPARE(quits, 1);

    // Posted to the icon's own window, it is Quit there, once.
    PostMessageW(static_cast<HWND>(icon.nativeHandle()), WM_CLOSE, 0, 0);
    pumpPosted();
    MainThread::drain();
    NIBBLER_COMPARE(quits, 2);

    // The user's own close -- Alt+F4, the taskbar's Close window -- is
    // SC_CLOSE, which DefWindowProc turns into a WM_CLOSE sent to the
    // window: the window's business, not the end of the application.
    PostMessageW(other, WM_SYSCOMMAND, SC_CLOSE, 0);
    pumpPosted();
    MainThread::drain();
    NIBBLER_COMPARE(quits, 2);
    NIBBLER_VERIFY(!IsWindow(other));
}

NIBBLER_TEST_CASE(closePostedWithoutAnIconIsTheWindows)
{
    // No icon on the thread, nothing takes it: the window's own procedure
    // has it, and DefWindowProc destroys the window.
    {
        TrayIcon gone("Nibbler test");
    }
    const HWND other = makeOtherWindow();
    NIBBLER_VERIFY(other != nullptr);
    PostMessageW(other, WM_CLOSE, 0, 0);
    pumpPosted();
    NIBBLER_VERIFY(!IsWindow(other));
}

NIBBLER_TEST_CASE(theIconIsTheApplicationsAtTheTaskbarsSize)
{
    // The executable's icon (this test has Nibbler.rc linked in), loaded at
    // the small-icon size of the scale the window stands at: the .ico's
    // own image for it, not another one scaled.
    TrayIcon icon("Nibbler test");
    const HWND window = static_cast<HWND>(icon.nativeHandle());
    const HICON handle = static_cast<HICON>(icon.iconHandle());
    NIBBLER_VERIFY(handle != nullptr);
    NIBBLER_VERIFY(handle != LoadIconW(nullptr, MAKEINTRESOURCEW(32512)));

    const int size = GetSystemMetricsForDpi(SM_CXSMICON, GetDpiForWindow(window));
    ICONINFO info = {};
    NIBBLER_VERIFY(GetIconInfo(handle, &info));
    BITMAP bitmap = {};
    GetObjectW(info.hbmColor ? info.hbmColor : info.hbmMask, sizeof(bitmap), &bitmap);
    if (info.hbmColor)
        DeleteObject(info.hbmColor);
    if (info.hbmMask)
        DeleteObject(info.hbmMask);
    NIBBLER_COMPARE(static_cast<int>(bitmap.bmWidth), size);

    // A display change at the same scale keeps the icon it has.
    SendMessageW(window, WM_DISPLAYCHANGE, 32, 0);
    NIBBLER_VERIFY(icon.iconHandle() == handle);
}

NIBBLER_TEST_CASE(theIconTakesTheTaskbarsGlyphColour)
{
    // White on a dark taskbar, black on a light one, as Windows' own icons
    // there are.
    NIBBLER_COMPARE(TrayIcon::glyphColorFor(false), 0xffffffu);
    NIBBLER_COMPARE(TrayIcon::glyphColorFor(true), 0x000000u);

    // The mark's shape in the colour of the taskbar this runs under --
    // read, never changed: the setting is the user's.
    TrayIcon icon("Nibbler test");
    const HWND window = static_cast<HWND>(icon.nativeHandle());
    const int size = GetSystemMetricsForDpi(SM_CXSMICON, GetDpiForWindow(window));
    const NibblerWin::IconPixels pixels = NibblerWin::iconPixels(icon.iconHandle(), size);
    const NibblerWin::IconPixels mark = NibblerWin::applicationIcon(size);
    NIBBLER_COMPARE(pixels.width, size);
    const unsigned expected = TrayIcon::glyphColorFor(TrayIcon::taskbarIsLight());
    int wrong = 0;
    for (size_t i = 0; i < pixels.rgba.size(); i += 4) {
        const unsigned rgb = (unsigned(pixels.rgba[i]) << 16) | (unsigned(pixels.rgba[i + 1]) << 8)
                             | pixels.rgba[i + 2];
        wrong += pixels.rgba[i + 3] != mark.rgba[i + 3];
        wrong += pixels.rgba[i + 3] > 0 && rgb != expected;
    }
    NIBBLER_COMPARE(wrong, 0);

    // Windows saying the colours changed, while the taskbar's stayed as
    // they were, keeps the icon it has.
    const void* handle = icon.iconHandle();
    SendMessageW(window, WM_SETTINGCHANGE, 0, reinterpret_cast<LPARAM>(L"ImmersiveColorSet"));
    NIBBLER_VERIFY(icon.iconHandle() == handle);
}

// The update's orange dot, the error's red square, in the same corner:
// one at a time, the error's first; none, and the icon is the mark alone.
NIBBLER_TEST_CASE(theIconCarriesOneMarkTheErrorFirst)
{
    TrayIcon icon("Nibbler test");
    const int size = iconSize(icon);
    NIBBLER_COMPARE(icon.mark(), TrayIcon::Mark::None);
    NIBBLER_VERIFY(plainMark(icon));

    icon.setAttention(true);
    NIBBLER_COMPARE(icon.mark(), TrayIcon::Mark::Update);
    NibblerWin::IconPixels pixels = pixelsOf(icon);
    NIBBLER_COMPARE(rgbAt(pixels, dotMiddle(size), dotMiddle(size)), 0xF7630Cu);
    NIBBLER_COMPARE(alphaAt(pixels, dotMiddle(size), dotMiddle(size)), 255);

    icon.setError(true);
    NIBBLER_VERIFY(icon.error());
    NIBBLER_COMPARE(icon.mark(), TrayIcon::Mark::Error);
    pixels = pixelsOf(icon);
    NIBBLER_COMPARE(rgbAt(pixels, squareMiddle(size), squareMiddle(size)), 0xE81123u);
    NIBBLER_COMPARE(alphaAt(pixels, squareMiddle(size), squareMiddle(size)), 255);
    NIBBLER_COMPARE(rgbAt(pixels, size - 1, squareMiddle(size)), 0xE81123u);

    // The update gone meanwhile: the error's mark as it was.
    const void* handle = icon.iconHandle();
    icon.setAttention(false);
    NIBBLER_COMPARE(icon.mark(), TrayIcon::Mark::Error);
    NIBBLER_VERIFY(icon.iconHandle() == handle);

    icon.setAttention(true);
    icon.setError(false);
    NIBBLER_COMPARE(icon.mark(), TrayIcon::Mark::Update);
    pixels = pixelsOf(icon);
    NIBBLER_COMPARE(rgbAt(pixels, dotMiddle(size), dotMiddle(size)), 0xF7630Cu);
    icon.setAttention(false);
    NIBBLER_COMPARE(icon.mark(), TrayIcon::Mark::None);
    NIBBLER_VERIFY(plainMark(icon));
}

// A server that fails to start: the tray icon takes the error's mark, the
// flyout says "Something went wrong" alone, and its Details brings the
// window up on Home, wherever it was left, whose info bar says it in full.
// The next start clears the mark.
NIBBLER_TEST_CASE(aServerThatFailsMarksTheIcon)
{
    MainThread::adopt();
    Application app("Nibbler test", Size(800, 600));
    nibbler::test::TwoServers two;
    NIBBLER_VERIFY(two.ready);
    two.settings.server()->setSetupDone(true);
    two.settings.server()->setStartOnLaunch(false);
    // The server this build has where there is no choice, else Qwen's.
    if (!ServerKinds::kSeveral)
        NIBBLER_VERIFY(two.setUpCascade());
    MainWindow window;
    window.setTrayMode(true);
    TrayIcon tray("Nibbler test");
    NibblerApp nibbler(&window, &tray, two.settings.server());
    ServerController* controller = nibbler.controller();
    if (ServerKinds::kSeveral)
        NIBBLER_VERIFY(two.installQwenModel(*controller));
    nibbler.start();
    NIBBLER_VERIFY(nibbler.flyoutView()->notice()->isHidden());
    NIBBLER_COMPARE(tray.mark(), TrayIcon::Mark::None);

    setSwitch(L"FAKE_NIBBLER_FAIL", L"the engine did not start: out of memory");
    controller->start();
    const bool failed =
        nibbler::test::runUntil([&] { return controller->status().state == ServerState::Failed; });
    setSwitch(L"FAKE_NIBBLER_FAIL", nullptr);
    two.track(*controller);
    NIBBLER_VERIFY(failed);
    NIBBLER_VERIFY(tray.error());
    NIBBLER_COMPARE(tray.mark(), TrayIcon::Mark::Error);
    const int size = iconSize(tray);
    NIBBLER_COMPARE(rgbAt(pixelsOf(tray), squareMiddle(size), squareMiddle(size)), 0xE81123u);
    // An update out as well: the error's mark stays.
    tray.setAttention(true);
    NIBBLER_COMPARE(tray.mark(), TrayIcon::Mark::Error);

    InfoBar* notice = nibbler.flyoutView()->notice();
    NIBBLER_VERIFY(!notice->isHidden());
    NIBBLER_COMPARE(notice->title(), std::string("Something went wrong"));
    NIBBLER_COMPARE(notice->message(), std::string());
    nibbler.navigation()->setSelectedIndex(2);
    NIBBLER_VERIFY(nibbler.home()->isHidden());
    notice->actionClicked.emit();
    NIBBLER_COMPARE(nibbler.navigation()->selectedIndex(), 0);
    NIBBLER_VERIFY(!nibbler.home()->isHidden());
    NIBBLER_VERIFY(window.isWindowVisible());
    std::vector<InfoBar*> bars;
    const std::function<void(Widget*)> collect = [&](Widget* w) {
        for (Widget* child : w->children()) {
            if (auto* bar = dynamic_cast<InfoBar*>(child))
                bars.push_back(bar);
            collect(child);
        }
    };
    collect(nibbler.home());
    const std::string error = controller->status().error;
    NIBBLER_VERIFY(error.find("out of memory") != std::string::npos);
    NIBBLER_VERIFY(std::any_of(bars.begin(), bars.end(), [&error](const InfoBar* bar) {
        return !bar->isHidden() && bar->message() == error;
    }));

    // Loaded again: the mark gone with the error.
    controller->start();
    NIBBLER_VERIFY(nibbler::test::runUntil([&] { return controller->status().state == ServerState::Running; }));
    two.track(*controller);
    NIBBLER_VERIFY(!tray.error());
    NIBBLER_VERIFY(tray.mark() != TrayIcon::Mark::Error);
    NIBBLER_VERIFY(notice->isHidden());
    controller->stop();
    NIBBLER_VERIFY(nibbler::test::runUntil([&] { return controller->status().state == ServerState::Stopped; }));
    nibbler.shutdown();
}

NIBBLER_TEST_CASE(aNotificationNeedsText)
{
    // Only refused here: a notification shown would be a real one, on the
    // screen of whoever runs the tests.
    TrayIcon icon("Nibbler test");
    NIBBLER_VERIFY(!icon.notify("Nibbler test", ""));
}

// ---------------------------------------------------------------------
// The main window in the tray
// ---------------------------------------------------------------------
//
// The window is shown cloaked and only uncloaked once frames are on it
// (Window::framePresented()); no frame is drawn here, so it never comes on
// screen.

NIBBLER_TEST_CASE(putAwayRatherThanClosed)
{
    Application app("Nibbler test", Size(800, 600));
    MainWindow window;
    window.setTrayMode(true);

    // It starts as the icon alone.
    NIBBLER_VERIFY(!window.isWindowVisible());

    window.present();
    NIBBLER_VERIFY(window.isWindowVisible());

    // Closed -- the title bar's button, Alt+F4 -- it is put away, and the
    // application runs on.
    NIBBLER_VERIFY(!window.close());
    NIBBLER_VERIFY(!window.isWindowVisible());
    NIBBLER_VERIFY(!app.isQuitting());

    window.present();
    NIBBLER_VERIFY(window.isWindowVisible());
    NIBBLER_VERIFY(!app.isQuitting());
}

NIBBLER_TEST_CASE(broughtBackAsItWasLeft)
{
    Application app("Nibbler test", Size(800, 600));
    MainWindow window;
    window.setTrayMode(true);
    window.present();

    NativeWindow::showFullScreen(&window);
    NIBBLER_VERIFY(NativeWindow::isFullScreen(&window));
    window.close();
    window.present();
    NIBBLER_VERIFY(NativeWindow::isFullScreen(&window));
    NativeWindow::showNormal(&window);
    NIBBLER_VERIFY(!NativeWindow::isFullScreen(&window));

    // Put away from its taskbar button while minimised: it comes back
    // restored, not as a button alone.
    NativeWindow::showMinimized(&window);
    NIBBLER_VERIFY(NativeWindow::isMinimized(&window));
    window.close();
    window.present();
    NIBBLER_VERIFY(window.isWindowVisible());
    NIBBLER_VERIFY(!NativeWindow::isMinimized(&window));
}

NIBBLER_TEST_CASE(quitEndsTheApplication)
{
    {
        // Put away.
        Application app("Nibbler test", Size(800, 600));
        MainWindow window;
        window.setTrayMode(true);
        window.quitApplication();
        NIBBLER_VERIFY(app.isQuitting());
    }
    {
        // On screen: closed for good.
        Application app("Nibbler test", Size(800, 600));
        MainWindow window;
        window.setTrayMode(true);
        window.present();
        window.quitApplication();
        NIBBLER_VERIFY(app.isQuitting());
        NIBBLER_VERIFY(!window.isWindowVisible());
    }
}

NIBBLER_TEST_CASE(withoutTheTrayClosingQuits)
{
    Application app("Nibbler test", Size(800, 600));
    MainWindow window;
    window.present();
    NIBBLER_VERIFY(window.close());
    NIBBLER_VERIFY(app.isQuitting());
}

NIBBLER_TEST_CASE(theWindowFollowsTheIcon)
{
    Application app("Nibbler test", Size(800, 600));
    MainWindow window;
    TrayIcon tray("Nibbler test");
    window.attachTrayIcon(&tray);
    NIBBLER_COMPARE(window.trayMode(), tray.available());

    // Added once there is a taskbar to put it on: closing puts away.
    tray.availabilityChanged.emit(true);
    NIBBLER_VERIFY(window.trayMode());
    NIBBLER_VERIFY(!window.isWindowVisible());

    // The icon's double click brings the window up.
    sendEvent(tray, WM_LBUTTONDBLCLK);
    MainThread::drain();
    NIBBLER_VERIFY(window.isWindowVisible());
    NIBBLER_VERIFY(!window.close());
    NIBBLER_VERIFY(!window.isWindowVisible());

    // Lost from the tray, the window put away comes up -- nothing of the
    // application could be reached otherwise -- and closing it quits.
    tray.availabilityChanged.emit(false);
    NIBBLER_VERIFY(!window.trayMode());
    NIBBLER_VERIFY(window.isWindowVisible());
    NIBBLER_VERIFY(!app.isQuitting());
    NIBBLER_VERIFY(window.close());
    NIBBLER_VERIFY(app.isQuitting());
}

NIBBLER_TEST_CASE(windowsClosingTheIconEndsTheApplication)
{
    // What taskkill and an installer's Restart Manager send the icon's
    // window ends the application, put away in the tray as it is.
    Application app("Nibbler test", Size(800, 600));
    MainWindow window;
    TrayIcon tray("Nibbler test");
    window.attachTrayIcon(&tray);
    window.setTrayMode(true);

    SendMessageW(static_cast<HWND>(tray.nativeHandle()), WM_CLOSE, 0, 0);
    NIBBLER_VERIFY(!app.isQuitting());
    MainThread::drain();
    NIBBLER_VERIFY(app.isQuitting());
}

NIBBLER_TEST_CASE(taskkillWithTheWindowShownEndsTheApplication)
{
    // The window on screen is in front of the icon's: taskkill posts its
    // WM_CLOSE there. The application ends rather than being put away.
    Application app("Nibbler test", Size(800, 600));
    MainWindow window;
    TrayIcon tray("Nibbler test");
    window.attachTrayIcon(&tray);
    window.setTrayMode(true);
    window.present();
    NIBBLER_VERIFY(window.isWindowVisible());

    PostMessageW(static_cast<HWND>(window.platformHandleRaw()), WM_CLOSE, 0, 0);
    pumpPosted();
    MainThread::drain();
    NIBBLER_VERIFY(app.isQuitting());
}

NIBBLER_TEST_CASE(aMinimisedWindowKeepsWhatWasSaved)
{
    // Put away while minimised, the window is saved as it stood before:
    // minimised, it reads as neither maximised nor fullscreen, and stands
    // nowhere worth keeping.
    Application app("Nibbler test", Size(800, 600));
    MainWindow window;
    window.setTrayMode(true);
    window.present();

    NativeWindow::maximizeWithAnimation(&window);
    NIBBLER_VERIFY(NativeWindow::isMaximized(&window));
    window.close();
    const UiInterfaceSettings* ui = Services::instance().settings()->uiInterface();
    NIBBLER_COMPARE(ui->windowState(), static_cast<int>(UiInterfaceSettings::WindowStateMaximized));
    const int x = ui->windowX();
    const int y = ui->windowY();

    window.present();
    NativeWindow::showMinimized(&window);
    NIBBLER_VERIFY(NativeWindow::isMinimized(&window));
    window.close();
    NIBBLER_COMPARE(ui->windowState(), static_cast<int>(UiInterfaceSettings::WindowStateMaximized));
    NIBBLER_COMPARE(ui->windowX(), x);
    NIBBLER_COMPARE(ui->windowY(), y);
}
