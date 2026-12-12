#pragma once

#include "core/Geometry.h"

namespace nibbler {

class Window;

// Which edges a resize drags, as a bitmask.
enum Edge {
    NoEdge = 0,
    LeftEdge = 1 << 0,
    RightEdge = 1 << 1,
    TopEdge = 1 << 2,
    BottomEdge = 1 << 3,
};
using Edges = int;

// Windows decoration and event handling for the frameless windows.
//
// This applies the styles that keep a frameless window a normal
// application window (taskbar thumbnail, Aero Snap), has DWM round its
// corners and keeps DWM's own border, in the system's colour: nothing the
// application draws has to follow the window's outline.
namespace NativeWindow {

// Installs the hooks on `window`. Safe to call more than once.
void init(Window* window, bool resizable);

// Whether the user can change the window's size: its sizing frame and its
// maximise box, which the hit test's resize edges and Snap Layouts follow,
// as do the caption's double click, Aero Snap and Win+Up. For a window
// init() has run on; a window not resizable should be neither maximised
// nor fullscreen, which the caller sees to first.
void setResizable(Window* window, bool resizable);
bool isResizable(const Window* window);

// A popup's look, as Windows 11 draws its flyouts: rounded corners and the
// system's border round them. A popup's platform window is made anew each
// time it is shown, so this runs as it is shown (Application's show hook).
void initPopup(Window* window);

// Brings the DWM window border up to date with the window's state: the
// system's own, and none in full screen.
void updateBorder(Window* window);

// Keeps a shown window out of the compositor's picture. Windows composites
// a window the moment it is shown, before the application has drawn into
// it, and shows it white until the first frame arrives -- so the main
// window comes up cloaked and is uncloaked once a frame is on it (see
// Window::framePresented). To the application a cloaked window is shown
// like any other and draws as usual.
void setCloaked(Window* window, bool cloaked);

// Maximise / restore, with the system's animation.
void maximizeWithAnimation(Window* window);
void restoreWithAnimation(Window* window);
bool isMaximized(const Window* window);
bool isFullScreen(const Window* window);
bool isMinimized(const Window* window);
void showFullScreen(Window* window);
void showNormal(Window* window);
void showMinimized(Window* window);

// Hands a window drag to Windows' own move loop from the current
// mouse-down. Returns false where it cannot be run, leaving the caller to
// move the window itself.
bool startSystemMove(Window* window);

// Hands a resize to Windows' own resize loop. Returns false where it will
// not be run.
bool startSystemResize(Window* window, Edges edges);

// The system's material behind the window -- `effect` one of
// PersonalizationSettings::BackgroundEffect*, as Backdrop::effectFor()
// gives it for this system -- or none: Mica or acrylic through DWM. `dark`
// picks the material's dark appearance. The window is left to draw what is
// to lie over it (Renderer::setTransparentBackground()).
void setBackgroundEffect(Window* window, int effect, bool dark);

// For a popup that is to show a background effect, before
// setBackgroundEffect(): lets DWM hear when its platform window is active,
// which GLFW keeps from it for a window without decorations -- the
// material would show its inactive fallback, a flat grey, the whole time --
// and puts the material on again once it is (the main window has this from
// its hit-test filter). Once per platform window; it comes off as the HWND
// is destroyed.
void enablePopupBackdrop(Window* window);

} // namespace NativeWindow
} // namespace nibbler
