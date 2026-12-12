#pragma once

#include "ui/Widget.h"

namespace nibbler {

// Base class for the widgets that draw in the theme's colours.
//
// It subscribes the widget to ThemeManager::themeChanged, which arrives as
// onThemeChanged(): the default repaints; a subclass that resolves colours
// ahead of painting overrides it to resolve them again, then calls the
// base.
class ThemedWidget : public Widget
{
public:
    explicit ThemedWidget(Widget* parent = nullptr);
};

} // namespace nibbler
