#pragma once

#include "ui/Font.h"

namespace nibbler {

// The styles of Windows 11's type ramp, smallest first.
enum class TextStyle {
    Caption,
    Body,
    BodyStrong,
    BodyLarge,
    Subtitle,
    Title,
    TitleLarge,
    Display,
};

// Windows 11's type, as its design guidance sets it: Segoe UI Variable, at
// the sizes and weights of WinUI 3's type ramp, each on its own line
// height.
namespace Typography {

// A window's title, as Windows 11 sets it in its title bar: 12 px regular,
// the Caption style (TitleBarStyle).
Font windowTitle();

// The ramp: Caption 12 regular, Body 14 regular, Body Strong 14 semibold,
// Body Large 18 regular, Subtitle 20 semibold, Title 28 semibold, Title
// Large 40 semibold, Display 68 semibold.
Font caption();
Font body();
Font bodyStrong();
Font bodyLarge();
Font subtitle();
Font title();
Font titleLarge();
Font display();

// A console's text: the monospaced face at 12, on Caption's line height.
Font console();

// The font of `style`.
Font font(TextStyle style);

// The height of a line of text in `font`, as the ramp sets it: 16, 20, 20,
// 24, 28, 36, 52 and 92 for the styles above. Lines of text are stacked at
// this pitch rather than at the face's own ascent and descent, which runs
// tighter. A size the ramp does not have gets a third more than its size,
// rounded up to an even number.
int lineHeight(const Font& font);
int lineHeight(TextStyle style);

} // namespace Typography
} // namespace nibbler
