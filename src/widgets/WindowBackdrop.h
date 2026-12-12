#pragma once

#include "theme/Color.h"

namespace nibbler {

class Widget;
class Window;

// The page over a window's background effect: what a widget paints where
// the page shows, and putting the effect behind a window.
//
// The material lies behind a window that asks for it -- the main window
// (Window::showsBackgroundEffect()) -- under the fill the window lays over
// it (Theme::backdropFill). Whatever is page there, the title bar
// included, is left transparent so the fill and the material show; a
// window that does not ask for it has no material behind it and paints
// the page in the window's own background colour.
namespace WindowBackdrop {

// Whether `widget` stands in a window showing an effect now -- one that
// asks for it, while it has the focus: otherwise everything is painted as
// with no effect, covering the material.
bool behind(const Widget* widget);

// What `widget` paints where the page shows: transparent over the
// effect, the window's own background everywhere else.
Color pageColor(const Widget* widget);

// What was last handed to a window's platform window: which one, and the
// effect and appearance it was given.
struct Applied {
    void* handle = nullptr;
    int effect = 0;
    bool dark = false;
};

// Puts the theme's effect behind `window` -- the system's material, and a
// renderer that leaves transparent what the window leaves so -- or takes
// it away, as far as that differs from `applied`, which it then brings up
// to date. A platform window made anew starts with none. For a window that
// shows the effect, once it has a platform window and on every theme
// change after.
void apply(Window* window, Applied& applied);

} // namespace WindowBackdrop
} // namespace nibbler
