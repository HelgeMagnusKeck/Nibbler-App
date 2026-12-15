// The non-client handling of a frameless window: a subclass of its window
// procedure. See the header for what it does.
#include "NativeWindowWin.h"

#include "core/logging/LogCategories.h"
#include "ui/Application.h"
#include "ui/Window.h"
#include "widgets/WindowTitleBar.h"

#include <windows.h>
#include <windowsx.h>
#include <dwmapi.h>
#include <timeapi.h>

#include <imgui.h>

#include <cfloat>
#include <cmath>
#include <map>
#include <memory>
#include <vector>

namespace nibbler::NativeWindow {

namespace {

// The window property the filter hangs its state off, so the window
// procedure finds it the way GLFW ("GLFW") and the ImGui backend
// ("IMGUI_VIEWPORT") find theirs.
constexpr wchar_t kFilterProperty[] = L"NIBBLER_HITTEST";

// The timer that draws while Windows runs a move or a resize; see
// WM_ENTERSIZEMOVE below. Neither GLFW nor the ImGui backend sets timers
// on a window, so any id is free.
constexpr UINT_PTR kLiveFrameTimer = 1;

// Matched to WindowResizeHandler's grab: a band along each edge, and a wider
// square at each corner so the diagonal grab is something to aim at.
//
// In logical units, like the widget geometry the hit test compares them
// with: Windows hands it client pixels, which it divides by the window's
// display scale first (displayScale below, platform/DisplayScale.h).
constexpr int kBorderWidth = 10;
constexpr int kCornerSize = 16;
// Over the window's own buttons the band is this thin, corner and all: at
// the full width it would take the top and the right of close, a third of
// it, and a click there would start a resize instead.
constexpr int kButtonBorderWidth = 2;

constexpr WPARAM kMaxButton = HTMAXBUTTON;

// Client pixels per logical unit: the scale of the monitor the window is
// on, as GLFW reads it for the window's content scale.
float displayScale(HWND hwnd)
{
    const UINT dpi = GetDpiForWindow(hwnd);
    return dpi > 0 ? static_cast<float>(dpi) / USER_DEFAULT_SCREEN_DPI : 1.0f;
}

struct HitTestFilter {
    Window* window = nullptr;        // null once the Window died ahead of its HWND
    HWND hwnd = nullptr;             // null once the HWND died ahead of its Window
    WNDPROC previousProc = nullptr;  // what the HWND ran before the subclass
    bool maxButtonHovered = false;   // the synthetic hover state pushed into
                                     // the maximise button for Win11 Snap
                                     // Layouts
    bool trackingNcLeave = false;    // whether TrackMouseEvent(TME_NONCLIENT)
                                     // is currently armed, over any part the
                                     // hit test made non-client
};

// One filter per window, for as long as the window lives.
std::map<const Window*, std::unique_ptr<HitTestFilter>>& filters()
{
    static std::map<const Window*, std::unique_ptr<HitTestFilter>> instance;
    return instance;
}

// Filters whose window is gone but whose procedure is still in an HWND's
// chain, kept until that HWND is destroyed.
std::vector<std::unique_ptr<HitTestFilter>>& orphans()
{
    static std::vector<std::unique_ptr<HitTestFilter>> instance;
    return instance;
}

LRESULT CALLBACK hitTestProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);

HitTestFilter* filterOf(HWND hwnd)
{
    return static_cast<HitTestFilter*>(GetPropW(hwnd, kFilterProperty));
}

bool runsOurProc(HWND hwnd)
{
    return GetWindowLongPtrW(hwnd, GWLP_WNDPROC) == reinterpret_cast<LONG_PTR>(&hitTestProc);
}

// Whether the filter is still the one on its HWND. The property dies with
// the window, so a handle value the OS has since recycled does not pass.
bool isHooked(const HitTestFilter* filter)
{
    return filter->hwnd && IsWindow(filter->hwnd) && filterOf(filter->hwnd) == filter;
}

// Takes the subclass off the filter's HWND. Returns false when it cannot
// come off cleanly: a procedure someone put on top of ours calls back into
// ours, so ours has to stay in the chain, and its state with it, until the
// HWND is destroyed.
bool unhook(HitTestFilter* filter)
{
    if (!isHooked(filter)) {
        filter->hwnd = nullptr;
        return true;
    }
    if (!runsOurProc(filter->hwnd))
        return false;
    RemovePropW(filter->hwnd, kFilterProperty);
    SetWindowLongPtrW(filter->hwnd, GWLP_WNDPROC,
                      reinterpret_cast<LONG_PTR>(filter->previousProc));
    filter->hwnd = nullptr;
    return true;
}

bool hook(HitTestFilter* filter, HWND hwnd)
{
    const LONG_PTR previous =
        SetWindowLongPtrW(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&hitTestProc));
    if (!previous)
        return false;
    filter->hwnd = hwnd;
    filter->previousProc = reinterpret_cast<WNDPROC>(previous);
    filter->maxButtonHovered = false;
    filter->trackingNcLeave = false;
    SetPropW(hwnd, kFilterProperty, filter);
    return true;
}

// Frees an orphaned filter once its HWND is gone. One whose window still
// lives stays in the map, ready for the window's next HWND.
void releaseIfOrphan(HitTestFilter* filter)
{
    auto& list = orphans();
    for (auto it = list.begin(); it != list.end(); ++it) {
        if (it->get() == filter) {
            list.erase(it);
            return;
        }
    }
}

// The Window is going away. Its filter comes off the HWND, or stays behind
// as an orphan where it cannot.
void uninstall(const Window* window)
{
    const auto it = filters().find(window);
    if (it == filters().end())
        return;
    std::unique_ptr<HitTestFilter> filter = std::move(it->second);
    filters().erase(it);
    filter->window = nullptr;
    if (!unhook(filter.get()))
        orphans().push_back(std::move(filter));
}

// Drives the synthetic hover visual on the maximize button while the OS
// owns the cursor (HTMAXBUTTON region).
//
// Called straight through: the call only flips the button's hover flag and
// asks for a frame, and the message arrives from the loop's own event pump,
// so there is nothing to re-enter.
void pushMaxHover(const HitTestFilter& filter, bool hovered)
{
    if (WindowTitleBar* tb = WindowTitleBar::forWindow(filter.window))
        tb->setMaximizeButtonHovered(hovered);
}

// The pointer has left the parts the hit test makes non-client -- an edge,
// a corner, the caption, the maximise button. GLFW tracks the client area
// alone, and heard the pointer leave it for them: a window with the focus
// is then handed the pointer where it stands (the backend asks GLFW for it
// every frame, ImGui_ImplGlfw_UpdateMouseData), and what lies under the
// band lights up -- the title bar's buttons reach the top edge. Leaving
// the window from there nobody would hear, and the button would stay lit
// until whatever drew the next frame, if any. So the pointer is taken
// away from the window now, unless it went back into its client area,
// which is GLFW's to report -- or onto another of the application's
// windows, whose own messages place it -- and a frame is asked for.
void pointerLeftNonClientArea(HWND hwnd)
{
    POINT at = {};
    HWND under = GetCursorPos(&at) ? WindowFromPoint(at) : nullptr;
    if (under == hwnd)
        return;
    DWORD process = 0;
    if (under)
        GetWindowThreadProcessId(under, &process);
    if (process != GetCurrentProcessId() && ImGui::GetCurrentContext())
        ImGui::GetIO().AddMousePosEvent(-FLT_MAX, -FLT_MAX);
    if (Application* app = Application::instanceOrNull())
        app->requestRepaint();
}

// WM_NCACTIVATE as DefWindowProc answers it, which is how DWM learns
// whether the window is active -- and what DefWindowProc paints with it,
// even with the -1 that asks it not to: a white line two pixels high
// inside the top and the bottom edge, for a frame, each time the window
// came active. Without WS_VISIBLE for the call it paints nothing, and DWM
// hears of the activation all the same.
LRESULT ncActivateUnpainted(HWND hwnd, WPARAM active)
{
    const LONG style = GetWindowLongW(hwnd, GWL_STYLE);
    if (style & WS_VISIBLE)
        SetWindowLongW(hwnd, GWL_STYLE, style & ~WS_VISIBLE);
    const LRESULT result = DefWindowProcW(hwnd, WM_NCACTIVATE, active, -1);
    if (style & WS_VISIBLE)
        SetWindowLongW(hwnd, GWL_STYLE, style);
    return result;
}

// The filter proper. Returns true, with `*result` set, when the message is
// answered here rather than passed on down the chain.
bool filterMessage(HitTestFilter& filter, HWND hwnd, UINT message, WPARAM wParam,
                   LPARAM lParam, LRESULT* result)
{
    Window* window = filter.window;

    // ---------------------------------------------------------
    // WM_ENTERSIZEMOVE / WM_TIMER / WM_EXITSIZEMOVE -- keep drawing
    // while Windows moves or sizes the window
    // ---------------------------------------------------------
    // Dragging a window by its caption or an edge runs Windows' own modal
    // loop inside DefWindowProc, and glfwWaitEvents does not return until
    // the mouse is let go: the application's loop stops turning -- no
    // frame, no timer, no post from another thread -- and the window would
    // freeze for the length of a move. (A resize is spared only because
    // each size step reaches the framebuffer-size callback, which draws.)
    // That loop does dispatch timer messages, so one runs for as long as it
    // does, and each tick draws a frame the way the resize callbacks do:
    // Application::renderFrame draws, ticks timers and drains posts, and
    // never pumps events. GLFW is told of the loop's start and end too.
    if (message == WM_ENTERSIZEMOVE) {
        SetTimer(hwnd, kLiveFrameTimer, USER_TIMER_MINIMUM, nullptr);
        return false;
    }
    if (message == WM_EXITSIZEMOVE) {
        KillTimer(hwnd, kLiveFrameTimer);
        return false;
    }
    if (message == WM_TIMER && wParam == kLiveFrameTimer) {
        // As often as the timer allows; the frame waits for the vertical
        // blank (Renderer::finishFrame()), which is what paces it.
        if (Application* app = Application::instanceOrNull())
            app->renderFrame();
        *result = 0;
        return true;
    }

    // ---------------------------------------------------------
    // WM_NCACTIVATE -- tell DWM, paint no frame
    // ---------------------------------------------------------
    // GLFW answers it itself for a window without its decorations, so
    // that no title bar is drawn, and DefWindowProc never hears of it --
    // which is how DWM learns that the window is active. Mica and acrylic
    // would then show their inactive fallback, a flat grey, the whole time.
    // So a window with a background effect has it go to DefWindowProc,
    // unpainted (ncActivateUnpainted()). A window without an effect is
    // left to GLFW: there is nothing there for DWM to change.
    if (message == WM_NCACTIVATE && showsBackgroundEffect(window)) {
        *result = ncActivateUnpainted(hwnd, wParam);
        return true;
    }

    // ---------------------------------------------------------
    // WM_ERASEBKGND -- the window's own surface clear
    // ---------------------------------------------------------
    // The frames go to a DirectComposition visual over the window
    // (D3D11Renderer), and under it DWM still composes the window's GDI
    // surface, which nothing draws into: GLFW answers this message without
    // painting. Where the frame is transparent -- over Mica, all of it but
    // the content -- that surface shows. Shown from hidden straight into
    // maximised, as the main window comes up when it was left maximised
    // (MainWindow::applyPendingWindowState(), before glfwShowWindow), the
    // surface is left as the system made it, which showed white, and
    // stayed so: a white sheet over the whole window, and once restored
    // and maximised again over the rectangle it had restored, as the
    // surface keeps its old pixels when it grows. Black there is clear, the frame
    // being extended into the whole client area (setBackgroundEffect());
    // without an effect the opaque frame covers it.
    if (message == WM_ERASEBKGND) {
        RECT client = {};
        GetClientRect(hwnd, &client);
        FillRect(reinterpret_cast<HDC>(wParam), &client,
                 static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
        *result = 1;
        return true;
    }
    // Active now: a background effect's material that waited for it goes
    // on (NativeWindow::setBackgroundEffect()). The message goes on to
    // GLFW as ever.
    if (message == WM_ACTIVATE && LOWORD(wParam) != WA_INACTIVE) {
        applyPendingBackgroundEffect(window);
        return false;
    }

    // ---------------------------------------------------------
    // WM_SYSCOMMAND while fullscreen -- out of it first
    // ---------------------------------------------------------
    // A maximise (the bar's button, a double click on it, Win+Up) leaves
    // fullscreen and goes on to maximise; a restore is the leaving itself,
    // back to how the window stood. A minimised fullscreen window is
    // restored to fullscreen, as Windows does by itself.
    if (message == WM_SYSCOMMAND && isBorderlessFullScreen(window)) {
        const WPARAM command = wParam & 0xFFF0;
        if (command == SC_MAXIMIZE) {
            leaveBorderlessFullScreen(window);
            return false;
        }
        if (command == SC_RESTORE && !IsIconic(hwnd)) {
            leaveBorderlessFullScreen(window);
            *result = 0;
            return true;
        }
        if (command == SC_MOVE || command == SC_SIZE) {
            *result = 0;
            return true;
        }
    }

    // ---------------------------------------------------------
    // WM_SYSCOMMAND SC_MAXIMIZE in a window of one size -- refused
    // ---------------------------------------------------------
    // Its styles have no maximise box (NativeWindow::setResizable()), which
    // keeps the caption's double click and Snap from maximising it; Win+Up
    // and anything else that asks with SC_MAXIMIZE are refused here, as
    // DefWindowProc would carry them out.
    if (message == WM_SYSCOMMAND && (wParam & 0xFFF0) == SC_MAXIMIZE
        && !(GetWindowLongW(hwnd, GWL_STYLE) & WS_MAXIMIZEBOX)) {
        *result = 0;
        return true;
    }

    // ---------------------------------------------------------
    // WM_NCCALCSIZE -- adjust only when maximized
    // ---------------------------------------------------------
    if (message == WM_NCCALCSIZE) {
        if (wParam) {
            auto* params = reinterpret_cast<NCCALCSIZE_PARAMS*>(lParam);

            WINDOWPLACEMENT wp;
            wp.length = sizeof(wp);
            GetWindowPlacement(hwnd, &wp);

            if (wp.showCmd == SW_MAXIMIZE) {
                HMONITOR monitor = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
                MONITORINFO mi;
                mi.cbSize = sizeof(mi);
                GetMonitorInfoW(monitor, &mi);

                const RECT work = mi.rcWork;

                params->rgrc[0].left = work.left;
                params->rgrc[0].top = work.top;
                params->rgrc[0].right = work.right;
                params->rgrc[0].bottom = work.bottom;
            }
        }

        // Answering 0 here, without DefWindowProc, is what makes the whole
        // window client area: the styles ask for a caption and a frame,
        // and this is where they are declined.
        *result = 0;
        return true;
    }

    // ---------------------------------------------------------
    // WM_GETMINMAXINFO -- keep consistent with NCCALCSIZE
    // ---------------------------------------------------------
    if (message == WM_GETMINMAXINFO) {
        // GLFW's procedure first: it applies the limits the main window
        // was given through glfwSetWindowSizeLimits, and there is no
        // other way to read those back.
        CallWindowProcW(filter.previousProc, hwnd, message, wParam, lParam);

        auto* mmi = reinterpret_cast<MINMAXINFO*>(lParam);

        HMONITOR monitor = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi;
        mi.cbSize = sizeof(mi);
        GetMonitorInfoW(monitor, &mi);

        const RECT& work = mi.rcWork;

        mmi->ptMaxPosition.x = work.left - mi.rcMonitor.left;
        mmi->ptMaxPosition.y = work.top - mi.rcMonitor.top;
        mmi->ptMaxSize.x = work.right - work.left;
        mmi->ptMaxSize.y = work.bottom - work.top;

        // Enforce the window's minimum size. This filter consumes
        // WM_GETMINMAXINFO, so the widget-side minimum -- the window's own
        // and its layout's, folded together the way the layout would --
        // has to be propagated here. In logical units, so in the window's pixels here.
        const Size minimum = window->minimumSize().expandedTo(window->minimumSizeHint());
        const float scale = displayScale(hwnd);
        if (minimum.width > 0)
            mmi->ptMinTrackSize.x = static_cast<LONG>(std::lround(minimum.width * scale));
        if (minimum.height > 0)
            mmi->ptMinTrackSize.y = static_cast<LONG>(std::lround(minimum.height * scale));

        *result = 0;
        return true;
    }

    // ---------------------------------------------------------
    // WM_NCHITTEST -- hit test filtering
    // ---------------------------------------------------------
    if (message == WM_NCHITTEST) {
        // Fullscreen, there is nothing to resize or move the window by,
        // and no snap flyout: the bar and its buttons are client area.
        if (isBorderlessFullScreen(window)) {
            *result = HTCLIENT;
            return true;
        }
        // Win32's client pixels, then divided down into the logical units
        // the title bar and the border sizes are in. The window's logical
        // size is rounded up as Window::frame() rounds it.
        POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
        ScreenToClient(hwnd, &pt);

        RECT rc;
        GetClientRect(hwnd, &rc);

        const float scale = displayScale(hwnd);
        const int lx = static_cast<int>(std::floor(pt.x / scale));
        const int ly = static_cast<int>(std::floor(pt.y / scale));
        const int w = static_cast<int>(std::ceil(rc.right / scale - 0.01f));
        const int h = static_cast<int>(std::ceil(rc.bottom / scale - 0.01f));

        // The custom title bar publishes itself against its window (see
        // WindowTitleBar::forWindow). None -- a window without a
        // custom bar -- means the message is not ours to answer.
        WindowTitleBar* tb = WindowTitleBar::forWindow(window);
        if (!tb)
            return false;

        // The bar reports its regions in its own coordinates. It sits at
        // the window's top edge, so they double as window coordinates;
        // its origin is carried along all the same.
        const Point barOrigin = tb->mapTo(window, Point(0, 0));
        const int titleBarHeight = barOrigin.y + tb->titleBarHeight();

        // Over the window's own buttons, and the pane toggle at the other
        // end, the buttons but for their outermost pixels.
        const Rect buttons = tb->windowButtonsRect().translated(barOrigin.x, barOrigin.y);
        const Rect toggle = tb->paneToggleRect().translated(barOrigin.x, barOrigin.y);
        const bool onButtons = (!buttons.isEmpty() && buttons.contains(lx, ly))
                               || (!toggle.isEmpty() && toggle.contains(lx, ly));
        const int border = onButtons ? kButtonBorderWidth : kBorderWidth;
        const int corner = onButtons ? kButtonBorderWidth : kCornerSize;

        // Maximised there is nothing to resize: the edges are the content's,
        // the screen's corner close's -- where a maximised window is closed
        // without aiming, and where the corner swallowed the click. Nor in
        // a window of one size (NativeWindow::setResizable()), whose
        // styles have no sizing frame.
        const LONG style = GetWindowLongW(hwnd, GWL_STYLE);
        if (!IsZoomed(hwnd) && (style & WS_THICKFRAME)) {
            // Corners
            if (lx <= corner && ly <= corner) {
                *result = HTTOPLEFT;
                return true;
            }
            if (lx >= w - corner && ly <= corner) {
                *result = HTTOPRIGHT;
                return true;
            }
            if (lx <= corner && ly >= h - corner) {
                *result = HTBOTTOMLEFT;
                return true;
            }
            if (lx >= w - corner && ly >= h - corner) {
                *result = HTBOTTOMRIGHT;
                return true;
            }

            // Edges
            if (lx <= border) {
                *result = HTLEFT;
                return true;
            }
            if (lx >= w - border) {
                *result = HTRIGHT;
                return true;
            }
            if (ly <= border) {
                *result = HTTOP;
                return true;
            }
            if (ly >= h - border) {
                *result = HTBOTTOM;
                return true;
            }
        }

        // Below the bar is ordinary client area.
        if (ly > titleBarHeight)
            return false;
        // Above it, where the bar does not reach the window's top edge,
        // caption: the window dragged by it, and maximised by a double
        // click, as by the bar's own drag region.
        if (ly < barOrigin.y) {
            *result = HTCAPTION;
            return true;
        }

        // Win11 Snap Layouts: returning HTMAXBUTTON here is the only OS
        // contract needed -- Windows shows the flyout after its hover
        // delay and DefWindowProc translates the click into SC_MAXIMIZE
        // (same WM_SYSCOMMAND the title-bar button would otherwise post).
        // An empty rect means the button is hidden or unavailable.
        const Rect maxRect = tb->maximizeButtonRect().translated(barOrigin.x, barOrigin.y);
        if (!maxRect.isEmpty() && (style & WS_MAXIMIZEBOX) && lx >= maxRect.x
            && lx < maxRect.x + maxRect.width) {
            *result = HTMAXBUTTON;
            return true;
        }

        // Only the bar's drag region is caption; the window buttons and the
        // pane toggle stay client area so they keep getting their mouse
        // events.
        if (tb->isDragArea(Point(lx - barOrigin.x, ly - barOrigin.y))) {
            *result = HTCAPTION;
            return true;
        }

        *result = HTCLIENT;
        return true;
    }

    // ---------------------------------------------------------
    // WM_NCLBUTTONDOWN / WM_NCLBUTTONUP / WM_NCLBUTTONDBLCLK on
    // HTMAXBUTTON -- DefWindowProc would enter a modal loop tracking a
    // button this window does not draw, so the click is taken here and
    // WM_SYSCOMMAND posted directly. The queued sys-command runs outside
    // the message handler and is the same path the title-bar button
    // already uses.
    // ---------------------------------------------------------
    if ((message == WM_NCLBUTTONDOWN || message == WM_NCLBUTTONDBLCLK) && wParam == kMaxButton) {
        *result = 0;
        return true;
    }

    if (message == WM_NCLBUTTONUP && wParam == kMaxButton) {
        WINDOWPLACEMENT wp = {};
        wp.length = sizeof(wp);
        GetWindowPlacement(hwnd, &wp);
        const WPARAM cmd = (wp.showCmd == SW_MAXIMIZE) ? SC_RESTORE : SC_MAXIMIZE;
        PostMessageW(hwnd, WM_SYSCOMMAND, cmd, 0);
        *result = 0;
        return true;
    }

    // ---------------------------------------------------------
    // WM_NCMOUSEMOVE / WM_NCMOUSELEAVE / WM_MOUSEMOVE --
    // drive the synthetic hover visual on the maximize button
    // while the OS owns the cursor (HTMAXBUTTON region), and
    // hear the pointer leave the window from any non-client
    // part (pointerLeftNonClientArea()).
    // ---------------------------------------------------------
    if (message == WM_NCMOUSEMOVE) {
        const bool overMax = (wParam == kMaxButton);

        if (!filter.trackingNcLeave) {
            TRACKMOUSEEVENT tme = {};
            tme.cbSize = sizeof(tme);
            tme.dwFlags = TME_LEAVE | TME_NONCLIENT;
            tme.hwndTrack = hwnd;
            if (TrackMouseEvent(&tme))
                filter.trackingNcLeave = true;
        }

        if (overMax != filter.maxButtonHovered) {
            filter.maxButtonHovered = overMax;
            pushMaxHover(filter, overMax);
        }
        // Let the chain still see this message (cursor updates etc.)
        return false;
    }

    if (message == WM_NCMOUSELEAVE) {
        filter.trackingNcLeave = false;
        if (filter.maxButtonHovered) {
            filter.maxButtonHovered = false;
            pushMaxHover(filter, false);
        }
        pointerLeftNonClientArea(hwnd);
        return false;
    }

    if (message == WM_MOUSEMOVE && filter.maxButtonHovered) {
        // Cursor moved into client area -- clear stale hover from the
        // non-client side.
        filter.maxButtonHovered = false;
        pushMaxHover(filter, false);
        return false;
    }

    return false;
}

LRESULT CALLBACK hitTestProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
    HitTestFilter* filter = filterOf(hwnd);
    if (!filter) {
        // Cannot happen while hooked: the property and the procedure go
        // on and come off together.
        return DefWindowProcW(hwnd, message, wParam, lParam);
    }
    const WNDPROC previous = filter->previousProc;

    if (message == WM_NCDESTROY) {
        // The last message the HWND gets: the subclass comes off, and the
        // state goes with it unless a living window is waiting to reuse
        // it on its next HWND.
        RemovePropW(hwnd, kFilterProperty);
        if (runsOurProc(hwnd))
            SetWindowLongPtrW(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(previous));
        filter->hwnd = nullptr;
        releaseIfOrphan(filter);
        return CallWindowProcW(previous, hwnd, message, wParam, lParam);
    }

    LRESULT result = 0;
    if (filter->window && filterMessage(*filter, hwnd, message, wParam, lParam, &result))
        return result;
    return CallWindowProcW(previous, hwnd, message, wParam, lParam);
}

// The procedure the HWND of a popup with a background effect ran before
// enablePopupBackdrop() put popupBackdropProc() in front of it.
constexpr wchar_t kPopupProcProperty[] = L"NIBBLER_POPUP_PROC";

// A popup's share of the filter above: WM_NCACTIVATE to DefWindowProc,
// unpainted, so DWM hears of the activation, and the material that waited
// for it put on. Everything else goes on as it came.
LRESULT CALLBACK popupBackdropProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
    const auto previous = reinterpret_cast<WNDPROC>(GetPropW(hwnd, kPopupProcProperty));
    if (!previous)
        return DefWindowProcW(hwnd, message, wParam, lParam);
    if (message == WM_NCACTIVATE)
        return ncActivateUnpainted(hwnd, wParam);
    if (message == WM_ACTIVATE && LOWORD(wParam) != WA_INACTIVE)
        applyPendingBackgroundEffectOn(hwnd);
    if (message == WM_NCDESTROY) {
        RemovePropW(hwnd, kPopupProcProperty);
        SetWindowLongPtrW(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(previous));
    }
    return CallWindowProcW(previous, hwnd, message, wParam, lParam);
}

} // namespace

void enablePopupBackdrop(Window* window)
{
    HWND hwnd = window ? static_cast<HWND>(window->platformHandleRaw()) : nullptr;
    if (!hwnd || GetPropW(hwnd, kPopupProcProperty))
        return;
    // The property before the procedure, so the procedure never runs
    // without it.
    const LONG_PTR previous = GetWindowLongPtrW(hwnd, GWLP_WNDPROC);
    if (!previous)
        return;
    SetPropW(hwnd, kPopupProcProperty, reinterpret_cast<HANDLE>(previous));
    SetWindowLongPtrW(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&popupBackdropProc));
}

void installHitTestFilter(Window* window)
{
    if (!window)
        return;
    HWND hwnd = static_cast<HWND>(window->platformHandleRaw());
    if (!hwnd)
        return;

    std::unique_ptr<HitTestFilter>& slot = filters()[window];
    if (!slot) {
        slot = std::make_unique<HitTestFilter>();
        slot->window = window;
        // A filter left installed past the Window holds a dangling Window*
        // -- and if the OS recycles the HWND it would answer another
        // window's messages with it.
        window->destroyed.connect(window, [window] { uninstall(window); });
    }
    HitTestFilter* filter = slot.get();
    if (filter->hwnd == hwnd && isHooked(filter))
        return;

    // The HWND changed -- the OS window was destroyed and recreated -- so
    // the filter moves to the new one. Where the old chain will not let it
    // go, the old state stays behind for that chain and the window gets a
    // fresh one.
    if (!unhook(filter)) {
        filter->window = nullptr;
        orphans().push_back(std::move(slot));
        slot = std::make_unique<HitTestFilter>();
        slot->window = window;
        filter = slot.get();
    }
    if (!hook(filter, hwnd))
        logWarning(lcUi) << "could not subclass the window procedure for the hit-test filter";
}

void releaseButtonsNotHeld()
{
    if (!ImGui::GetCurrentContext())
        return;
    // ImGui's buttons are the logical ones; GetAsyncKeyState reads the
    // physical, which swapped buttons trade round.
    const bool swapped = GetSystemMetrics(SM_SWAPBUTTON) != 0;
    const int keys[] = { swapped ? VK_RBUTTON : VK_LBUTTON, swapped ? VK_LBUTTON : VK_RBUTTON,
                         VK_MBUTTON };
    ImGuiIO& io = ImGui::GetIO();
    for (int button = 0; button < 3; ++button) {
        const bool held = (GetAsyncKeyState(keys[button]) & 0x8000) != 0;
        if (io.MouseDown[button] && !held)
            io.AddMouseButtonEvent(button, false);
    }
}

bool isShellCloak(unsigned long cloaked)
{
    // DWM_CLOAKED_INHERITED comes with the cloak it took from an owner,
    // the shell's or the application's, and says nothing of its own.
    return (cloaked & DWM_CLOAKED_SHELL) != 0;
}

bool isCloakedByShell(void* hwnd)
{
    DWORD cloaked = 0;
    return hwnd
        && SUCCEEDED(DwmGetWindowAttribute(static_cast<HWND>(hwnd), DWMWA_CLOAKED, &cloaked,
                                           sizeof(cloaked)))
        && isShellCloak(cloaked);
}

namespace {
bool g_fineTimer = false;
} // namespace

void beginFineTimer()
{
    if (g_fineTimer)
        return;
    g_fineTimer = timeBeginPeriod(1) == TIMERR_NOERROR;
    if (!g_fineTimer)
        logWarning(lcApp) << "the system timer would not go to 1 ms; frame pacing follows its 15.6 ms";
}

void endFineTimer()
{
    if (!g_fineTimer)
        return;
    timeEndPeriod(1);
    g_fineTimer = false;
}

// ---------------------------------------------------------------------
// Fullscreen
// ---------------------------------------------------------------------

namespace {

// Marks a fullscreen window on its HWND, which the mark dies with, so a
// handle value the OS recycles is never taken for one.
constexpr wchar_t kFullScreenProperty[] = L"NIBBLER_FULLSCREEN";

// The styles fullscreen takes away: the frame the shell would otherwise
// count as the window's own, which keeps the taskbar in front of it.
constexpr LONG kFrameStyles = WS_CAPTION | WS_THICKFRAME | WS_MAXIMIZEBOX;

// Where a fullscreen window stood before, to put it back there.
struct WindowedState {
    WINDOWPLACEMENT placement{};
    LONG frameStyles = 0;
};

std::map<HWND, WindowedState>& windowedStates()
{
    static std::map<HWND, WindowedState> states;
    return states;
}

HWND hwndOf(const Window* window)
{
    return window ? static_cast<HWND>(window->platformHandleRaw()) : nullptr;
}

// DWMWA_WINDOW_CORNER_PREFERENCE and two of its values, by their numbers:
// dwmapi.h names them only in the newer Windows SDKs.
constexpr DWORD kDwmWindowCornerPreference = 33;
constexpr DWORD kDwmCornerDoNotRound = 1; // DWMWCP_DONOTROUND
constexpr DWORD kDwmCornerRound = 2;      // DWMWCP_ROUND

void setCornerPreference(HWND hwnd, DWORD preference)
{
    DwmSetWindowAttribute(hwnd, kDwmWindowCornerPreference, &preference, sizeof(preference));
}

} // namespace

bool isBorderlessFullScreen(const Window* window)
{
    HWND hwnd = hwndOf(window);
    return hwnd && GetPropW(hwnd, kFullScreenProperty) != nullptr;
}

void enterBorderlessFullScreen(Window* window)
{
    HWND hwnd = hwndOf(window);
    if (!hwnd || isBorderlessFullScreen(window))
        return;
    WindowedState state;
    state.placement.length = sizeof(state.placement);
    MONITORINFO monitor = {};
    monitor.cbSize = sizeof(monitor);
    if (!GetWindowPlacement(hwnd, &state.placement)
        || !GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &monitor))
        return;
    const LONG style = GetWindowLongW(hwnd, GWL_STYLE);
    state.frameStyles = style & kFrameStyles;
    windowedStates()[hwnd] = state;
    // Before the window changes, so that whatever it answers meanwhile --
    // the hit test, the resize the application hears of -- is fullscreen.
    SetPropW(hwnd, kFullScreenProperty, reinterpret_cast<HANDLE>(1));

    const RECT& screen = monitor.rcMonitor;
    if (IsZoomed(hwnd)) {
        // Out of the maximised state first, which keeps a window to the
        // work area (WM_NCCALCSIZE): restored straight onto the monitor,
        // so that no frame is drawn at the normal size on the way.
        // rcNormalPosition is in workspace coordinates, off the work
        // area's corner; the SetWindowPos below has the last word anyway.
        WINDOWPLACEMENT normal = state.placement;
        normal.showCmd = SW_SHOWNORMAL;
        const LONG dx = monitor.rcWork.left - monitor.rcMonitor.left;
        const LONG dy = monitor.rcWork.top - monitor.rcMonitor.top;
        normal.rcNormalPosition = { screen.left - dx, screen.top - dy, screen.right - dx,
                                    screen.bottom - dy };
        SetWindowPlacement(hwnd, &normal);
    }
    SetWindowLongW(hwnd, GWL_STYLE, style & ~kFrameStyles);
    setCornerPreference(hwnd, kDwmCornerDoNotRound);
    // A row taller than the monitor. A window over exactly the monitor's
    // rectangle may be taken off the compositor and presented directly --
    // borderless or not -- and that is the switch the desktop stalls on,
    // well over a second with the window showing its old layout meanwhile,
    // and what hides any other window behind it. One pixel past the edge
    // keeps it composited: fullscreen in a tenth of that.
    SetWindowPos(hwnd, HWND_TOP, screen.left, screen.top, screen.right - screen.left,
                 screen.bottom - screen.top + 1, SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
}

void leaveBorderlessFullScreen(Window* window)
{
    HWND hwnd = hwndOf(window);
    if (!hwnd || !isBorderlessFullScreen(window))
        return;
    RemovePropW(hwnd, kFullScreenProperty);
    const auto it = windowedStates().find(hwnd);
    if (it == windowedStates().end())
        return;
    const WindowedState state = it->second;
    windowedStates().erase(it);
    SetWindowLongW(hwnd, GWL_STYLE, GetWindowLongW(hwnd, GWL_STYLE) | state.frameStyles);
    setCornerPreference(hwnd, kDwmCornerRound);
    SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    // Maximised again, or back on its normal rectangle.
    SetWindowPlacement(hwnd, &state.placement);
}

} // namespace nibbler::NativeWindow
