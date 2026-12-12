#include "ButtonStyle.h"

#include "theme/PlatformStyle.h"
#include "theme/ThemeManager.h"

namespace nibbler {

ButtonStyle ButtonStyle::windowButton()
{
    // Windows' caption buttons: squares filling the bar, washes over
    // whatever the bar is, the theme's colour or the material.
    const Theme& t = theme();
    const TitleBarStyle bar = titleBarStyle();
    ButtonStyle s;
    s.defaultWidth = bar.buttonWidth;
    s.defaultHeight = bar.buttonHeight;
    s.background = t.windowButtonBackground;
    s.hoverBackground = t.windowButtonHover;
    s.pressedBackground = t.windowButtonPressed;
    return s;
}

ButtonStyle ButtonStyle::windowCloseButton()
{
    const Theme& t = theme();
    ButtonStyle s = windowButton();
    s.hoverBackground = t.closeButtonHover;
    s.pressedBackground = t.closeButtonPressed;
    return s;
}

} // namespace nibbler
