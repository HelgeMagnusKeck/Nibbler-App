#pragma once

#include "core/Signal.h"

#include <functional>
#include <memory>
#include <string>

namespace nibbler {

// The application's icon in the notification area -- the tray at the right
// of the taskbar -- where the application lives while its window is put
// away.
//
// The shell reports what is done to the icon to a window of its own, never
// shown, which Windows pumps with the rest of the main thread's messages
// (glfwWaitEvents). It is a top-level window rather than a message-only
// one, so that it hears what Windows broadcasts to top-level windows:
// TaskbarCreated, the taskbar made anew after Explorer has restarted, every
// icon on it gone and to be added again; and the end of the session.
//
// It also stands for the application where Windows asks it to close.
// taskkill (without /F) and Task Manager's End task post WM_CLOSE to the
// application's top-level window in front: this one while nothing else of
// the application is shown, else the main window or the flyout, which
// would only be put away by it. So a WM_CLOSE posted to any of the main
// thread's top-level windows is taken here, by a hook on the thread's
// messages -- the user's own close, Alt+F4 or the taskbar's Close window,
// comes as SC_CLOSE and a WM_CLOSE sent, and still puts the window away.
// Restart Manager -- what an installer closes a running copy with -- sends
// this window WM_QUERYENDSESSION and WM_ENDSESSION. Each is taken as Quit:
// the window is never destroyed by it, which would leave an icon in the
// tray that answers nothing.
//
// What the user asks of the icon is posted to the main thread
// (MainThread::post): it runs where the application's other work does,
// with the next frame, and never inside the window procedure, the menu's
// modal loop or a call to the shell.
//
// On Linux the icon is a StatusNotifierItem on the session bus, which the
// desktop's panel shows (GNOME through its AppIndicator extension, on by
// default on Ubuntu and DGX OS), with its menu as a com.canonical.dbusmenu.
// A click on it shows the flyout at the point the panel reports, the
// middle click and the menu's Open open the window, the menu's Quit ends
// the application. The bus is served on a thread of its own, and what it
// hears is posted to the main thread as on Windows. Where no panel takes
// items -- no StatusNotifierWatcher on the bus -- the icon is not
// available and the application runs as its window.
class TrayIcon
{
public:
#ifdef _WIN32
    // What an event the shell reports for the icon asks for, as
    // NOTIFYICON_VERSION_4 reports them: a single click shows or hides the
    // flyout over the icon; a double click, Enter or Space on the icon from
    // the keyboard (Win+B, then the arrow keys), and a click on its
    // notification open the window; the context menu -- a right click,
    // Shift+F10 or the menu key -- shows the icon's menu.
    enum class Action { None, Flyout, Open, Menu };
    static Action actionFor(unsigned event);

    // The message the shell sends the icon's window, the event in its
    // lParam's low word. For the tests, which send it themselves.
    static unsigned callbackMessage();

    // Whether Windows draws the taskbar light (Settings > Personalization
    // > Colors, "Choose your default Windows mode"), and the colour the
    // taskbar's glyphs take there (0xRRGGBB): white on a dark taskbar,
    // black on a light one. The icon is the application's mark in it.
    static bool taskbarIsLight();
    static unsigned glyphColorFor(bool lightTaskbar);
#endif

    // Adds the icon, the executable's own (packaging/windows/Nibbler.ico)
    // in the taskbar's glyph colour, with `appName` as its tooltip and in
    // its menu. It changes colour as the taskbar turns light or dark.
    explicit TrayIcon(const std::string& appName);
    ~TrayIcon();
    TrayIcon(const TrayIcon&) = delete;
    TrayIcon& operator=(const TrayIcon&) = delete;

    // Whether the icon is in the notification area. False where there is
    // no taskbar to put it on -- Explorer not running -- until one is made
    // and the icon added to it (availabilityChanged).
    bool available() const { return m_added; }

    // Shows a notification from the icon -- a toast on Windows 11 -- with
    // `title` over `text`, without a sound. A click on it opens the window.
    // False where the icon is not in the notification area.
    bool notify(const std::string& title, const std::string& text);
    // Marks the icon with an orange dot, Windows' colour for something
    // asking to be seen (the taskbar's flash), while an update waits.
    void setAttention(bool attention);
    bool attention() const { return m_attention; }
    // Marks it with a red square in the same corner while the server has
    // failed: what the flyout and Home say as "Something went wrong".
    void setError(bool error);
    bool error() const { return m_error; }
    // The mark the icon carries: one at a time, the error over the update.
    enum class Mark { None, Update, Error };
    Mark mark() const { return m_error ? Mark::Error : m_attention ? Mark::Update : Mark::None; }

    // Where the icon is on the screen, in the native pixels of the virtual
    // desktop -- the physical ones, whatever the caller's DPI awareness:
    // left, top, right, bottom. False where the shell does not
    // say -- the icon not added, or hidden in the overflow area's closed
    // flyout.
    bool iconRect(int rect[4]) const;

#ifdef _WIN32
    // The window the shell reports to (an HWND), and the icon handed to
    // the shell (an HICON). For the tests.
    void* nativeHandle() const { return m_window; }
    void* iconHandle() const { return m_icon; }
#endif

    // A single click on the icon. The application is allowed to take the
    // foreground with it.
    Signal<> flyoutRequested;
    // A double click, the keyboard, a click on the notification, or the
    // menu's Open.
    Signal<> openRequested;
    // The menu's Quit, or Windows asking the application to close.
    Signal<> quitRequested;
    // The icon put into the notification area, or lost from it, after the
    // start: added once a taskbar is made where there was none, or not
    // added again after Explorer restarted.
    Signal<bool> availabilityChanged;

private:
#ifdef _WIN32
    // Adds the icon, or adds it again after the taskbar was made anew;
    // `announce` emits availabilityChanged should that change whether it
    // is there.
    void add(bool announce);
    // Makes the icon at the size and in the colour the taskbar shows it in
    // now, and hands it to the shell if either changed.
    void refreshIcon();
    void showMenu(int x, int y);
    // Runs `work` from the main thread's queue, unless this icon is gone by
    // then.
    void post(std::function<void(TrayIcon&)> work);
    void postSignal(Signal<> TrayIcon::*signal);

    // The Win32 side, in TrayIcon.cpp: the window class and its procedure.
    struct Native;
    friend struct Native;

    std::wstring m_name;
    void* m_window = nullptr;
    // The hook on the thread's posted messages (an HHOOK), on the first
    // icon made on the thread.
    void* m_closeHook = nullptr;
    void* m_icon = nullptr;
    // The size m_icon was made at; 0 for Windows' generic icon. And
    // whether it was made for a light taskbar.
    int m_iconSize = 0;
    bool m_iconOnLight = false;
    bool m_attention = false;
    bool m_error = false;
    // The mark m_icon was made with.
    Mark m_iconMark = Mark::None;
    bool m_added = false;
#else
    // Hands the mark to the bus's thread and tells the panel.
    void refreshMark();
    // Runs `work` from the main thread's queue, unless this icon is gone by
    // then; and a signal so. From the bus's thread.
    void post(std::function<void(TrayIcon&)> work);
    void postSignal(Signal<> TrayIcon::*signal);

    // The bus side, in TrayIconLinux.cpp: the connection, its thread and
    // what the panel reads of the icon.
    struct Bus;
    friend struct Bus;

    std::string m_name;
    std::unique_ptr<Bus> m_bus;
    bool m_attention = false;
    bool m_error = false;
    // Set on the main thread from what the bus's thread posts.
    bool m_added = false;
    // Where the panel last said the icon was clicked, in its pixels.
    bool m_hasClick = false;
    int m_clickX = 0;
    int m_clickY = 0;
#endif
    // Dropped with the icon, so work it posted that runs afterwards does
    // nothing.
    std::shared_ptr<bool> m_alive = std::make_shared<bool>(true);
};

} // namespace nibbler
