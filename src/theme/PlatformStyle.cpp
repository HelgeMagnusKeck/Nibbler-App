#include "PlatformStyle.h"

namespace nibbler {

TitleBarStyle titleBarStyle()
{
    // The defaults are Windows 11's.
    return TitleBarStyle{};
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
