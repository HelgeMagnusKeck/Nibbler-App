#include "ThemedWidget.h"

#include "theme/ThemeManager.h"

namespace nibbler {

ThemedWidget::ThemedWidget(Widget* parent)
    : Widget(parent)
{
    ThemeManager::instance().themeChanged.connect(this, [this] { onThemeChanged(); });
}

} // namespace nibbler
