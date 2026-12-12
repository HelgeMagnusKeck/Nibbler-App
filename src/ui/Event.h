#pragma once

#include "core/Geometry.h"

namespace nibbler {

// The mouse events the widget layer dispatches. Positions are in the
// receiving widget's coordinates; globalPos is in screen coordinates.

enum class MouseButton { None = 0, Left = 1, Right = 2, Middle = 4 };

enum class CursorShape {
    Arrow,
    PointingHand,
    SizeVer,
    SizeHor,
    SizeFDiag,
    SizeBDiag,
    // Over text that can be edited.
    IBeam,
};

struct MouseEvent {
    Point pos;          // widget coordinates
    Point globalPos;    // screen coordinates
    MouseButton button = MouseButton::None;   // the button that changed
    int buttons = 0;    // buttons held, as a MouseButton mask
    bool accepted = true;

    void accept() { accepted = true; }
    void ignore() { accepted = false; }
};

// A turn of the mouse wheel, or a swipe on a touchpad, over a widget. It
// goes to the widget under the pointer, and up its parents until one
// accepts it.
struct WheelEvent {
    Point pos;          // widget coordinates
    // Notches of the wheel: positive away from the user (up), as Windows
    // counts them; a touchpad gives fractions.
    float deltaY = 0.0f;
    float deltaX = 0.0f;
    bool accepted = false;

    void accept() { accepted = true; }
    void ignore() { accepted = false; }
};

} // namespace nibbler
