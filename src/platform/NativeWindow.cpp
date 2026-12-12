#include "NativeWindow.h"

#include "NativeWindowWin.h"
#include "core/settings/PersonalizationSettings.h"
#include "ui/Window.h"

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3native.h>
#include <windows.h>
#include <dwmapi.h>

namespace nibbler::NativeWindow {

namespace {

GLFWwindow* glfwOf(const Window* window)
{
    return static_cast<GLFWwindow*>(window->platformHandle());
}

HWND handleOf(const Window* window)
{
    return static_cast<HWND>(window->platformHandleRaw());
}

// DWM's attributes and values by their numbers, which dwmapi.h names only
// in the newer Windows SDKs: Windows 11's, and the dark mode Windows 10 has.
constexpr DWORD kDwmUseImmersiveDarkMode = 20;     // DWMWA_USE_IMMERSIVE_DARK_MODE
constexpr DWORD kDwmWindowCornerPreference = 33;   // DWMWA_WINDOW_CORNER_PREFERENCE
constexpr DWORD kDwmBorderColor = 34;              // DWMWA_BORDER_COLOR
constexpr DWORD kDwmSystemBackdropType = 38;       // DWMWA_SYSTEMBACKDROP_TYPE
constexpr DWORD kDwmCornerRound = 2;               // DWMWCP_ROUND
constexpr COLORREF kDwmColorDefault = 0xFFFFFFFF;  // DWMWA_COLOR_DEFAULT
constexpr COLORREF kDwmColorNone = 0xFFFFFFFE;     // DWMWA_COLOR_NONE
constexpr int kBackdropNone = 1;                   // DWMSBT_NONE
constexpr int kBackdropMica = 2;                   // DWMSBT_MAINWINDOW
constexpr int kBackdropAcrylic = 3;                // DWMSBT_TRANSIENTWINDOW

// Mark a window whose framebuffer DWM composites with its alpha, with the
// material it shows (its DWMSBT type), and one whose material waits for
// the window to be active, with the same; see setBackgroundEffect().
constexpr wchar_t kBackdropProperty[] = L"NIBBLER_BACKDROP";
constexpr wchar_t kPendingBackdropProperty[] = L"NIBBLER_BACKDROP_PENDING";

void setBackdropType(HWND hwnd, int type)
{
    DwmSetWindowAttribute(hwnd, kDwmSystemBackdropType, &type, sizeof(type));
}

// The material set again through none, so that DWM makes it anew rather
// than keep the one it has.
void remakeMaterial(HWND hwnd, int type)
{
    setBackdropType(hwnd, kBackdropNone);
    setBackdropType(hwnd, type);
}

// A change to the window's frame -- its material, its border colour --
// made while it is not the active window leaves the material in its
// inactive form, a flat grey, whatever activation comes after: Mica stays
// #202020 and acrylic #545454 for good. Made while the window is active it
// comes up as it should -- so the material is set again at the next
// activation (WM_ACTIVATE, NativeWindowWin.cpp;
// applyPendingBackgroundEffect()). Meanwhile the window shows the inactive
// form, as any inactive window does.
void renewMaterialOnActivation(HWND hwnd)
{
    const auto type = reinterpret_cast<intptr_t>(GetPropW(hwnd, kBackdropProperty));
    if (type > kBackdropNone && GetActiveWindow() != hwnd)
        SetPropW(hwnd, kPendingBackdropProperty, reinterpret_cast<HANDLE>(type));
}

// Nothing before Windows 11, which has no such attribute.
void enableRoundedCorners(HWND hwnd)
{
    const DWORD preference = kDwmCornerRound;
    DwmSetWindowAttribute(hwnd, kDwmWindowCornerPreference, &preference,
                          sizeof(preference));
    renewMaterialOnActivation(hwnd);
}

void enableBorderColor(HWND hwnd, COLORREF color)
{
    DwmSetWindowAttribute(hwnd, kDwmBorderColor, &color, sizeof(color));
    renewMaterialOnActivation(hwnd);
}

// The system's own border, as on every other window -- in the accent where
// the user has Windows show it on title bars and borders -- and none in
// full screen.
COLORREF effectiveBorderColor(const Window* window)
{
    return isFullScreen(window) ? kDwmColorNone : kDwmColorDefault;
}

// WS_CAPTION and WS_MINIMIZEBOX are required even on a frameless window
// for the shell to treat it as a normal application window (taskbar
// thumbnail, minimise animation). WS_THICKFRAME is what grants resizing
// and Aero Snap.
void applyWindowStyle(HWND hwnd, bool resizable)
{
    LONG style = GetWindowLong(hwnd, GWL_STYLE);
    style |= WS_CAPTION | WS_MINIMIZEBOX;
    if (resizable)
        style |= WS_THICKFRAME | WS_MAXIMIZEBOX;
    else
        style &= ~(WS_THICKFRAME | WS_MAXIMIZEBOX);
    SetWindowLong(hwnd, GWL_STYLE, style);
    // SWP_NOACTIVATE above all: without it SetWindowPos activates the
    // window, and this runs as it comes up -- so a window asked to appear
    // without the focus would take it anyway.
    SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
}

} // namespace

void init(Window* window, bool resizable)
{
    if (!window || !window->platformHandleRaw())
        return;
    HWND hwnd = handleOf(window);
    // The filter before the styles: the frame change that comes with them
    // is answered by its WM_NCCALCSIZE, which keeps the whole window client
    // area. Answered by the default one, it takes a caption's and a
    // border's room off the client area for a moment, and a window resized
    // meanwhile goes on drawing as if it still had them: its title bar cut
    // off, the rest stretched to fill.
    installHitTestFilter(window);
    applyWindowStyle(hwnd, resizable);
    enableRoundedCorners(hwnd);
    enableBorderColor(hwnd, effectiveBorderColor(window));
}

void setResizable(Window* window, bool resizable)
{
    if (!window || !window->platformHandleRaw())
        return;
    applyWindowStyle(handleOf(window), resizable);
}

bool isResizable(const Window* window)
{
    if (!window || !window->platformHandleRaw())
        return false;
    const LONG style = GetWindowLong(handleOf(window), GWL_STYLE);
    return (style & WS_THICKFRAME) && (style & WS_MAXIMIZEBOX);
}

void initPopup(Window* window)
{
    if (!window || !window->platformHandleRaw())
        return;
    HWND hwnd = handleOf(window);
    enableRoundedCorners(hwnd);
    enableBorderColor(hwnd, kDwmColorDefault);
}

void updateBorder(Window* window)
{
    if (!window || !window->platformHandleRaw())
        return;
    enableBorderColor(handleOf(window), effectiveBorderColor(window));
}

void setCloaked(Window* window, bool cloaked)
{
    if (!window || !window->platformHandleRaw())
        return;
    const BOOL value = cloaked ? TRUE : FALSE;
    DwmSetWindowAttribute(handleOf(window), DWMWA_CLOAK, &value, sizeof(value));
}

void maximizeWithAnimation(Window* window)
{
    if (!window || !window->platformHandleRaw())
        return;
    SendMessage(handleOf(window), WM_SYSCOMMAND, SC_MAXIMIZE, 0);
}

void restoreWithAnimation(Window* window)
{
    if (!window || !window->platformHandleRaw())
        return;
    SendMessage(handleOf(window), WM_SYSCOMMAND, SC_RESTORE, 0);
}

bool isMaximized(const Window* window)
{
    return window && window->platformHandle()
        && glfwGetWindowAttrib(static_cast<GLFWwindow*>(window->platformHandle()), GLFW_MAXIMIZED);
}

bool isFullScreen(const Window* window)
{
    return isBorderlessFullScreen(window);
}

bool isMinimized(const Window* window)
{
    return window && window->platformHandle()
        && glfwGetWindowAttrib(static_cast<GLFWwindow*>(window->platformHandle()), GLFW_ICONIFIED);
}

void showFullScreen(Window* window)
{
    if (!window || !window->platformHandle())
        return;
    enterBorderlessFullScreen(window);
}

void showNormal(Window* window)
{
    if (!window || !window->platformHandle())
        return;
    // Out of fullscreen is back to how the window stood before it,
    // maximised if it was; minimised meanwhile, it comes back fullscreen.
    if (!isBorderlessFullScreen(window))
        glfwRestoreWindow(glfwOf(window));
    else if (IsIconic(handleOf(window)))
        ShowWindow(handleOf(window), SW_RESTORE);
    else
        leaveBorderlessFullScreen(window);
}

void showMinimized(Window* window)
{
    if (window && window->platformHandle())
        glfwIconifyWindow(static_cast<GLFWwindow*>(window->platformHandle()));
}

bool startSystemMove(Window* window)
{
    if (!window || !window->platformHandleRaw())
        return false;
    ReleaseCapture();
    // Returns once the move is over, the button's release taken by it.
    SendMessage(handleOf(window), WM_NCLBUTTONDOWN, HTCAPTION, 0);
    releaseButtonsNotHeld();
    return true;
}

bool startSystemResize(Window* window, Edges edges)
{
    if (!window || !window->platformHandleRaw() || !edges)
        return false;
    const bool l = edges & LeftEdge, r = edges & RightEdge, t = edges & TopEdge,
               b = edges & BottomEdge;
    const WPARAM hit = l && t ? HTTOPLEFT
                     : r && t ? HTTOPRIGHT
                     : l && b ? HTBOTTOMLEFT
                     : r && b ? HTBOTTOMRIGHT
                     : l      ? HTLEFT
                     : r      ? HTRIGHT
                     : t      ? HTTOP
                     : b      ? HTBOTTOM
                              : HTNOWHERE;
    ReleaseCapture();
    // Returns once the resize is over, the button's release taken by it.
    SendMessage(handleOf(window), WM_NCLBUTTONDOWN, hit, 0);
    releaseButtonsNotHeld();
    return true;
}

void setBackgroundEffect(Window* window, int effect, bool dark)
{
    HWND hwnd = handleOf(window);
    if (!hwnd)
        return;
    const bool on = effect != 0;
    const bool wasOn = GetPropW(hwnd, kBackdropProperty) != nullptr;
    if (on != wasOn) {
        // Alpha in the framebuffer that DWM composites: blur-behind with
        // an empty region turns it on, as GLFW does for a transparent
        // window; on Windows 10 and later it blurs nothing.
        DWM_BLURBEHIND blur {};
        blur.dwFlags = DWM_BB_ENABLE | DWM_BB_BLURREGION;
        blur.fEnable = on ? TRUE : FALSE;
        HRGN region = on ? CreateRectRgn(0, 0, -1, -1) : nullptr;
        blur.hRgnBlur = region;
        DwmEnableBlurBehindWindow(hwnd, &blur);
        if (region)
            DeleteObject(region);
        // The frame into the whole client area, so the backdrop lies under
        // it.
        const MARGINS margins = on ? MARGINS { -1, -1, -1, -1 } : MARGINS { 0, 0, 0, 0 };
        DwmExtendFrameIntoClientArea(hwnd, &margins);
    }
    const BOOL darkMode = dark ? TRUE : FALSE;
    DwmSetWindowAttribute(hwnd, kDwmUseImmersiveDarkMode, &darkMode, sizeof(darkMode));
    // Windows 11 22H2 and later, which Backdrop::effectFor() holds the
    // effect to.
    const bool mica = effect == PersonalizationSettings::BackgroundEffectMica;
    const int backdrop = !on ? kBackdropNone : mica ? kBackdropMica : kBackdropAcrylic;
    setBackdropType(hwnd, backdrop);
    RemovePropW(hwnd, kPendingBackdropProperty);
    if (on)
        SetPropW(hwnd, kBackdropProperty, reinterpret_cast<HANDLE>(static_cast<intptr_t>(backdrop)));
    else
        RemovePropW(hwnd, kBackdropProperty);
    renewMaterialOnActivation(hwnd);
}

void applyPendingBackgroundEffect(Window* window)
{
    applyPendingBackgroundEffectOn(handleOf(window));
}

void applyPendingBackgroundEffectOn(void* handle)
{
    HWND hwnd = static_cast<HWND>(handle);
    if (!hwnd)
        return;
    const auto pending = reinterpret_cast<intptr_t>(GetPropW(hwnd, kPendingBackdropProperty));
    if (pending == 0)
        return;
    RemovePropW(hwnd, kPendingBackdropProperty);
    remakeMaterial(hwnd, static_cast<int>(pending));
}

bool showsBackgroundEffect(const Window* window)
{
    HWND hwnd = handleOf(window);
    return hwnd && GetPropW(hwnd, kBackdropProperty) != nullptr;
}

} // namespace nibbler::NativeWindow
