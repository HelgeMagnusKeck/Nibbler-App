#include "TrayIcon.h"

#include "core/MainThread.h"
#include "core/logging/LogCategories.h"
#include "core/logging/LogManager.h"
#include "platform/NativeAppIconWin.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
#include <windowsx.h>

#include <cwchar>
#include <utility>

namespace nibbler {

namespace {

// The icon's number among this window's icons; it has one.
constexpr UINT kIconId = 1;
constexpr UINT kOpenCommand = 1;
constexpr UINT kQuitCommand = 2;
constexpr const wchar_t* kWindowClass = L"NibblerTrayIcon";
// Windows' generic application icon, IDI_APPLICATION: by its number, as
// the macro is a narrow string in a build without UNICODE.
const LPCWSTR kGenericIcon = MAKEINTRESOURCEW(32512);

// The message Explorer broadcasts to every top-level window once it has
// made the taskbar, after a restart included. 0 should registering fail,
// which no message is then taken for.
UINT taskbarCreatedMessage()
{
    static const UINT message = RegisterWindowMessageW(L"TaskbarCreated");
    return message;
}

// The icon that takes a WM_CLOSE posted to the thread's other windows as
// Quit (TrayIcon::Native::closeHook()): the first made on the thread.
thread_local TrayIcon* t_closeTarget = nullptr;

std::wstring wide(const std::string& utf8)
{
    if (utf8.empty())
        return {};
    const int length = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()),
                                           nullptr, 0);
    std::wstring out(static_cast<size_t>(length), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), length);
    return out;
}

} // namespace

struct TrayIcon::Native {
    static LRESULT CALLBACK proc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
    {
        auto* self = reinterpret_cast<TrayIcon*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (!self)
            return DefWindowProcW(hwnd, message, wParam, lParam);

        if (message == TrayIcon::callbackMessage()) {
            switch (TrayIcon::actionFor(LOWORD(lParam))) {
            case Action::Flyout:
                // The click lets this process take the foreground; taking
                // it now keeps that for the flyout shown with the next
                // frame, as the menu does below.
                SetForegroundWindow(hwnd);
                self->postSignal(&TrayIcon::flyoutRequested);
                break;
            case Action::Open:
                self->postSignal(&TrayIcon::openRequested);
                break;
            case Action::Menu:
                // Version 4 puts where the menu belongs in wParam: the
                // pointer for a click, the icon for the keyboard.
                self->showMenu(GET_X_LPARAM(wParam), GET_Y_LPARAM(wParam));
                break;
            case Action::None:
                break;
            }
            return 0;
        }
        if (message != 0 && message == taskbarCreatedMessage()) {
            self->add(/*announce=*/true);
            return 0;
        }

        switch (message) {
        case WM_CLOSE:
            // taskkill, and Restart Manager after its session messages:
            // the application is to end. Not DefWindowProc, which would
            // destroy this window and leave the icon answering nothing.
            self->postSignal(&TrayIcon::quitRequested);
            return 0;
        case WM_QUERYENDSESSION:
            // Nothing here holds the session up.
            return TRUE;
        case WM_ENDSESSION:
            // The session ends, or an installer's Restart Manager closes
            // the application (ENDSESSION_CLOSEAPP) and waits for it to
            // exit. Everything worth keeping has been saved as it changed.
            if (wParam)
                self->postSignal(&TrayIcon::quitRequested);
            return 0;
        case WM_SETTINGCHANGE:
            // The taskbar may have turned light or dark, and its glyphs
            // with it.
            if (lParam
                && std::wcscmp(reinterpret_cast<LPCWSTR>(lParam), L"ImmersiveColorSet") == 0)
                self->refreshIcon();
            return 0;
        case WM_DPICHANGED:
        case WM_DISPLAYCHANGE:
            // The primary display's scale, which the taskbar's icons
            // follow, may be another now.
            self->refreshIcon();
            return 0;
        default:
            return DefWindowProcW(hwnd, message, wParam, lParam);
        }
    }

    // Every message posted to the thread, as it is taken from the queue.
    // A WM_CLOSE posted to another of its top-level windows -- the main
    // window, the flyout -- is taskkill or Task Manager's End task, which
    // post it to the process's window in front, ours only while none of
    // the others is shown. It is taken as Quit, here, and goes no further:
    // the window would only be put away. The user's own close, Alt+F4 or
    // the taskbar's Close window, is SC_CLOSE, which DefWindowProc turns
    // into a WM_CLOSE sent, not posted: that never passes here.
    static LRESULT CALLBACK closeHook(int code, WPARAM wParam, LPARAM lParam)
    {
        if (code == HC_ACTION && wParam == PM_REMOVE && t_closeTarget) {
            MSG* msg = reinterpret_cast<MSG*>(lParam);
            if (msg->message == WM_CLOSE && msg->hwnd
                && msg->hwnd != static_cast<HWND>(t_closeTarget->m_window)
                && GetAncestor(msg->hwnd, GA_ROOT) == msg->hwnd) {
                msg->message = WM_NULL;
                t_closeTarget->postSignal(&TrayIcon::quitRequested);
            }
        }
        return CallNextHookEx(nullptr, code, wParam, lParam);
    }

    static bool registerClass(HINSTANCE instance)
    {
        static const bool registered = [instance] {
            WNDCLASSEXW type = {};
            type.cbSize = sizeof(type);
            type.lpfnWndProc = &Native::proc;
            type.hInstance = instance;
            type.lpszClassName = kWindowClass;
            return RegisterClassExW(&type) != 0;
        }();
        return registered;
    }

    static NOTIFYICONDATAW data(const TrayIcon& icon)
    {
        NOTIFYICONDATAW nid = {};
        nid.cbSize = sizeof(nid);
        nid.hWnd = static_cast<HWND>(icon.m_window);
        nid.uID = kIconId;
        return nid;
    }
};

TrayIcon::Action TrayIcon::actionFor(unsigned event)
{
    switch (event) {
    case NIN_SELECT:
        return Action::Flyout;
    case WM_LBUTTONDBLCLK:
    case NIN_KEYSELECT:
    case NIN_BALLOONUSERCLICK:
        return Action::Open;
    case WM_CONTEXTMENU:
        return Action::Menu;
    default:
        // The button's own messages, the pointer's moves, and a
        // notification shown or gone ask for nothing.
        return Action::None;
    }
}

unsigned TrayIcon::callbackMessage()
{
    return WM_APP + 1;
}

TrayIcon::TrayIcon(const std::string& appName)
    : m_name(wide(appName))
{
    const HINSTANCE instance = GetModuleHandleW(nullptr);
    if (!Native::registerClass(instance)) {
        logWarning(lcApp) << "the tray icon's window class could not be registered";
        return;
    }
    // Top-level, so it hears what Windows broadcasts (see the header); a
    // tool window, never shown, so it has no place on the taskbar.
    HWND window = CreateWindowExW(WS_EX_TOOLWINDOW, kWindowClass, m_name.c_str(), WS_POPUP, 0, 0,
                                  0, 0, nullptr, nullptr, instance, nullptr);
    if (!window) {
        logWarning(lcApp) << "the tray icon's window could not be made";
        return;
    }
    m_window = window;
    SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    // Run as administrator, the application would not hear Explorer's
    // broadcast from below its own integrity level: let that one through.
    if (const UINT created = taskbarCreatedMessage())
        ChangeWindowMessageFilterEx(window, created, MSGFLT_ALLOW, nullptr);

    // Windows asking to close by a window of the application's other than
    // this one (Native::closeHook()).
    if (!t_closeTarget) {
        m_closeHook = SetWindowsHookExW(WH_GETMESSAGE, &Native::closeHook, nullptr,
                                        GetCurrentThreadId());
        if (m_closeHook)
            t_closeTarget = this;
        else
            logWarning(lcApp) << "the hook on the main thread's messages could not be set";
    }

    add(/*announce=*/false);
}

TrayIcon::~TrayIcon()
{
    if (m_closeHook) {
        UnhookWindowsHookEx(static_cast<HHOOK>(m_closeHook));
        t_closeTarget = nullptr;
    }
    if (m_window) {
        // Whether or not the shell said it took the icon: one it holds
        // after all would otherwise stay behind, answering nothing.
        NOTIFYICONDATAW nid = Native::data(*this);
        Shell_NotifyIconW(NIM_DELETE, &nid);
        // Nothing reaches this object while the window goes.
        SetWindowLongPtrW(static_cast<HWND>(m_window), GWLP_USERDATA, 0);
        DestroyWindow(static_cast<HWND>(m_window));
    }
    // Only a loaded icon is destroyed; the system's shared one is not.
    if (m_icon && m_iconSize > 0)
        DestroyIcon(static_cast<HICON>(m_icon));
}

void TrayIcon::add(bool announce)
{
    if (!m_window)
        return;
    const bool before = m_added;
    // The scale may have changed with the taskbar.
    refreshIcon();

    NOTIFYICONDATAW nid = Native::data(*this);
    // An icon still there -- TaskbarCreated without a restart -- goes
    // first: adding it twice fails.
    Shell_NotifyIconW(NIM_DELETE, &nid);

    nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
    nid.uCallbackMessage = callbackMessage();
    nid.hIcon = static_cast<HICON>(m_icon);
    wcsncpy_s(nid.szTip, m_name.c_str(), _TRUNCATE);
    m_added = Shell_NotifyIconW(NIM_ADD, &nid) != FALSE;
    if (m_added) {
        // The events as version 4 reports them (actionFor()), the
        // keyboard's and the context menu's among them.
        nid.uVersion = NOTIFYICON_VERSION_4;
        Shell_NotifyIconW(NIM_SETVERSION, &nid);
    } else {
        logWarning(lcApp) << "the notification area took no icon";
    }

    if (announce && m_added != before) {
        const bool available = m_added;
        post([available](TrayIcon& icon) { icon.availabilityChanged.emit(available); });
    }
}

bool TrayIcon::taskbarIsLight()
{
    // Windows' own setting for the taskbar and the Start menu, apart from
    // the one for applications; dark where it is not set.
    DWORD value = 0;
    DWORD size = sizeof(value);
    const LSTATUS status = RegGetValueW(
        HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
        L"SystemUsesLightTheme", RRF_RT_REG_DWORD, nullptr, &value, &size);
    return status == ERROR_SUCCESS && value != 0;
}

unsigned TrayIcon::glyphColorFor(bool lightTaskbar)
{
    return lightTaskbar ? 0x000000u : 0xffffffu;
}

void TrayIcon::refreshIcon()
{
    HWND window = static_cast<HWND>(m_window);
    // The small icon at the scale of the display this window stands on --
    // the primary one, whose taskbar holds the notification area. The
    // .ico's own image for that size rather than another one scaled.
    UINT dpi = window ? GetDpiForWindow(window) : 0;
    if (dpi == 0)
        dpi = GetDpiForSystem();
    const int size = GetSystemMetricsForDpi(SM_CXSMICON, dpi);
    const bool light = taskbarIsLight();
    const Mark wanted = mark();
    if (m_icon && m_iconSize == size && m_iconOnLight == light && m_iconMark == wanted)
        return;

    HICON previous = static_cast<HICON>(m_icon);
    const bool previousOwned = m_iconSize > 0;
    // The executable's icon (Nibbler.rc's GLFW_ICON), a white glyph, in
    // the colour of the taskbar's own.
    // Orange: the taskbar's own colour for a window asking to be seen.
    constexpr unsigned kAttention = 0xF7630C;
    // Red: Windows' own (the close button's under the pointer up to
    // Windows 10), 3:1 and more on a dark taskbar and a light one alike,
    // which Windows 11's critical #C42B1C is not on the dark.
    constexpr unsigned kError = 0xE81123;
    const unsigned glyph = glyphColorFor(light);
    void* drawn = nullptr;
    if (wanted == Mark::Error)
        drawn = NibblerWin::applicationIconWithSquareBadge(glyph, kError, size);
    else if (wanted == Mark::Update)
        drawn = NibblerWin::applicationIconWithBadge(glyph, kAttention, size);
    else
        drawn = NibblerWin::applicationIconIn(glyph, size);
    if (HICON made = static_cast<HICON>(drawn)) {
        m_icon = made;
        m_iconSize = size;
        m_iconOnLight = light;
        m_iconMark = wanted;
    } else if (!m_icon) {
        // An executable without one, as a test is: Windows' generic icon.
        m_icon = LoadIconW(nullptr, kGenericIcon);
        m_iconSize = 0;
    }
    if (m_icon == previous)
        return;

    if (m_added) {
        NOTIFYICONDATAW nid = Native::data(*this);
        nid.uFlags = NIF_ICON;
        nid.hIcon = static_cast<HICON>(m_icon);
        Shell_NotifyIconW(NIM_MODIFY, &nid);
    }
    // The shell keeps a copy of its own.
    if (previous && previousOwned)
        DestroyIcon(previous);
}

bool TrayIcon::iconRect(int rect[4]) const
{
    if (!m_added)
        return false;
    NOTIFYICONIDENTIFIER id = {};
    id.cbSize = sizeof(id);
    id.hWnd = static_cast<HWND>(m_window);
    id.uID = kIconId;
    RECT r = {};
    if (FAILED(Shell_NotifyIconGetRect(&id, &r)) || r.right <= r.left || r.bottom <= r.top)
        return false;
    rect[0] = r.left;
    rect[1] = r.top;
    rect[2] = r.right;
    rect[3] = r.bottom;
    return true;
}

void TrayIcon::setAttention(bool attention)
{
    if (m_attention == attention)
        return;
    m_attention = attention;
    refreshIcon();
}

void TrayIcon::setError(bool error)
{
    if (m_error == error)
        return;
    m_error = error;
    refreshIcon();
}

bool TrayIcon::notify(const std::string& title, const std::string& text)
{
    if (!m_added || text.empty())
        return false;
    NOTIFYICONDATAW nid = Native::data(*this);
    nid.uFlags = NIF_INFO;
    wcsncpy_s(nid.szInfoTitle, wide(title).c_str(), _TRUNCATE);
    wcsncpy_s(nid.szInfo, wide(text).c_str(), _TRUNCATE);
    nid.dwInfoFlags = NIIF_NONE | NIIF_NOSOUND;
    return Shell_NotifyIconW(NIM_MODIFY, &nid) != FALSE;
}

void TrayIcon::showMenu(int x, int y)
{
    HMENU menu = CreatePopupMenu();
    if (!menu)
        return;
    const std::wstring open = L"Open " + m_name;
    const std::wstring quit = L"Quit " + m_name;
    AppendMenuW(menu, MF_STRING, kOpenCommand, open.c_str());
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kQuitCommand, quit.c_str());
    // Open in bold, as the double click does it.
    SetMenuDefaultItem(menu, kOpenCommand, FALSE);

    // The menu goes away on a click elsewhere only if its window is the
    // foreground one; the WM_NULL after it lets it close cleanly.
    HWND window = static_cast<HWND>(m_window);
    SetForegroundWindow(window);
    UINT flags = TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_BOTTOMALIGN;
    flags |= GetSystemMetrics(SM_MENUDROPALIGNMENT) ? TPM_RIGHTALIGN : TPM_LEFTALIGN;
    const UINT chosen = static_cast<UINT>(TrackPopupMenuEx(menu, flags, x, y, window, nullptr));
    PostMessageW(window, WM_NULL, 0, 0);
    DestroyMenu(menu);

    if (chosen == kOpenCommand)
        postSignal(&TrayIcon::openRequested);
    else if (chosen == kQuitCommand)
        postSignal(&TrayIcon::quitRequested);
}

void TrayIcon::post(std::function<void(TrayIcon&)> work)
{
    std::weak_ptr<bool> alive = m_alive;
    MainThread::post([this, alive, work = std::move(work)] {
        if (alive.lock())
            work(*this);
    });
}

void TrayIcon::postSignal(Signal<> TrayIcon::*signal)
{
    post([signal](TrayIcon& icon) { (icon.*signal).emit(); });
}

} // namespace nibbler
