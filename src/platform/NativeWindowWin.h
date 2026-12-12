#pragma once

namespace nibbler {

class Window;

namespace NativeWindow {

// The non-client handling for a frameless window, implemented in
// NativeWindowWin.cpp.
//
// A subclass of the window procedure GLFW put on the HWND (GWLP_WNDPROC),
// which sees the messages ahead of GLFW's and the ImGui backend's. It
// answers WM_NCCALCSIZE so the frame the window styles ask for is never
// drawn, WM_GETMINMAXINFO so a maximised window fills the work area and
// keeps the widgets' minimum size, and WM_NCHITTEST with the resize
// borders, the title bar's drag region as caption and its maximise button
// as HTMAXBUTTON -- which is what keeps native drag, resize,
// double-click-to-maximise, Aero Snap and the Windows 11 Snap Layouts
// flyout working on a window with no native chrome. The bar is reached
// through WindowTitleBar::forWindow().
// The pointer leaving the window from one of those parts, which GLFW --
// tracking the client area alone -- never hears of, it hears of itself.

// Subclasses the window's HWND. Safe to call more than once: a second
// call on the same HWND does nothing, and one after the OS window was
// destroyed and recreated moves the filter to the new handle. The subclass
// comes off when the HWND is destroyed or the Window is, whichever is
// first.
void installHitTestFilter(Window* window);

// A background effect's material that setBackgroundEffect() left waiting
// for the window to be active -- set while it is not, DWM makes it in its
// inactive form -- put on now; nothing where none waits. On activation,
// from the hit-test filter.
void applyPendingBackgroundEffect(Window* window);
// The same by the HWND, for a window procedure that has no Window to hand.
void applyPendingBackgroundEffectOn(void* hwnd);

// True while the window shows a background effect's material.
bool showsBackgroundEffect(const Window* window);

// After Windows' own move or resize loop (startSystemMove(),
// startSystemResize()), run from a press the application saw: the loop
// takes the button's release for itself, GLFW never hears of it, and ImGui
// would go on holding the button -- so the next press, a duplicate to ImGui,
// would be no press at all. Whatever button the system does not hold now is
// let go here.
void releaseButtonsNotHeld();

// Fullscreen: the window over the whole of its monitor, without its frame
// styles and with square corners, but an ordinary window still, composited
// like any other -- not GLFW's monitor fullscreen (glfwSetWindowMonitor),
// which makes it topmost and has the driver present it directly: a window
// opened over it -- the system's, another application's -- comes up behind
// it, and the whole desktop stalls on the switch for well over a second.
// Where the window stood -- maximised or not, and its normal rectangle -- is
// put back on the way out. While fullscreen the hit test has no borders or
// caption to offer, and a maximise or a restore asked for (the bar's button,
// Win+Up) leaves fullscreen first.
bool isBorderlessFullScreen(const Window* window);
void enterBorderlessFullScreen(Window* window);
void leaveBorderlessFullScreen(Window* window);

// Whether DWMWA_CLOAKED's value `cloaked` is the shell's cloak, which keeps
// a window out of view for as long as the user is elsewhere -- the window
// on a virtual desktop other than the one shown -- rather than the
// application's own (NativeWindow::setCloaked(), the main window's while
// its first frames go up, and off again a frame or two later).
bool isShellCloak(unsigned long cloaked);
// Whether the window `hwnd`, an HWND, wears the shell's cloak now; false for
// null. DWM takes up what is presented in such a window as in any other, so
// a present that went through says nothing of a screen; the renderer asks
// this as it presents (Renderer::presentedLastFrame()). Read from DWM in
// some five nanoseconds: nothing to keep.
bool isCloakedByShell(void* hwnd);

// The system timer at one millisecond for as long as the application
// runs, which the loop's waits are only as fine as.
//
// The loop sleeps in glfwWaitEventsTimeout -- MsgWaitForMultipleObjects --
// until the next timer is due, and Windows ends such a wait on its own
// tick, 15.6 ms unless the process asks for finer: a frame timer would be
// met up to 15 ms late and the frame after it early to make up, a steady
// 60 fps going out 6 to 29 ms apart. Since Windows 10 2004 the request is the
// process's own, and Windows 11 drops it while the windows are hidden.
// Balanced: a second begin or an end without a begin does nothing.
void beginFineTimer();
void endFineTimer();

} // namespace NativeWindow
} // namespace nibbler
