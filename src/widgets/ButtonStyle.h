#pragma once

#include "BoxPainter.h"
#include "theme/Color.h"

namespace nibbler {

// Everything that distinguishes one button from another.
//
// There is a single Button widget and the constants live in this
// struct; the named factories below are its presets.
//
// Colours are resolved from the current theme when the factory runs, so a
// style must be rebuilt on a theme change; Button does that for the
// style it was constructed with.
struct ButtonStyle {
    // The size the button asks for, unless its icon needs more.
    int defaultWidth = 0;
    int defaultHeight = 0;

    BoxRadii radii;

    // Background, per interaction state.
    Color background = Color::transparent();
    Color hoverBackground = Color::transparent();
    Color pressedBackground = Color::transparent();

    // The window's own buttons, as Windows 11 draws its caption buttons
    // (TitleBarStyle, Theme::windowButtonHover): 46 x 32 squares.
    static ButtonStyle windowButton();
    // Close among them, red under the pointer.
    static ButtonStyle windowCloseButton();
};

} // namespace nibbler
