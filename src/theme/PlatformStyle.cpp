#include "PlatformStyle.h"

namespace nibbler {

TitleBarStyle titleBarStyle()
{
    // The defaults are Windows 11's, but for the pane toggle and the title,
    // which line up with the navigation's items: the glyph's middle over
    // the items' icons (4 in, then the middle of the 40 px icon column:
    // 24, so the toggle is 48 wide), the title where their text starts
    // (4 + 44 = 48, right after the toggle).
    TitleBarStyle style;
    const NavigationStyle nav = navigationStyle();
    style.paneToggleWidth = 2 * (nav.inset + nav.iconColumn / 2);
    style.paneToggleTitleGap = nav.inset + nav.textLeft - style.paneToggleWidth;
    return style;
}

ControlStyle controlStyle()
{
    // The defaults are Windows 11's.
    return ControlStyle{};
}

QuickSettingsStyle quickSettingsStyle()
{
    return QuickSettingsStyle{};
}

SettingsCardStyle settingsCardStyle()
{
    // The defaults are Windows 11 Settings'.
    return SettingsCardStyle{};
}

NavigationStyle navigationStyle()
{
    // The defaults are Windows 11 Settings'.
    return NavigationStyle{};
}

int defaultBodyFontSize()
{
    return 14;
}

} // namespace nibbler
