#include "PageKit.h"

#include "icons/IconEngine.h"
#include "theme/ThemeManager.h"
#include "ui/Layout.h"
#include "ui/Painter.h"

namespace nibbler {

namespace PageKit {

Widget* stretch(Widget* parent)
{
    auto* widget = new Widget(parent);
    widget->setSizePolicy(SizePolicy::Expanding, SizePolicy::Expanding);
    widget->setAttributeTransparentForMouse(true);
    return widget;
}

Widget* space(Widget* parent, int width, int height)
{
    auto* widget = new Widget(parent);
    widget->setFixedSize(width, height);
    widget->setAttributeTransparentForMouse(true);
    return widget;
}

Widget* row(Widget* parent, int spacing)
{
    auto* widget = new Widget(parent);
    auto* layout = new HBoxLayout(widget);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(spacing);
    return widget;
}

Widget* column(Widget* parent, int spacing)
{
    auto* widget = new Widget(parent);
    auto* layout = new VBoxLayout(widget);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(spacing);
    return widget;
}

Label* label(Widget* parent, const std::string& text, TextStyle style, TextRole role, bool wrap)
{
    auto* widget = new Label(text, style, parent);
    widget->setTextRole(role);
    if (wrap) {
        widget->setWordWrap(true);
        widget->setAlignment(AlignLeft | AlignTop);
    }
    return widget;
}

} // namespace PageKit

AppMark::AppMark(int size, Widget* parent)
    : Widget(parent)
    , m_size(size)
{
    setFixedSize(size, size);
    setAttributeTransparentForMouse(true);
}

void AppMark::paintEvent(Painter& painter)
{
    // A white glyph, in the text's colour: white on the dark theme, dark
    // on the light one.
    const Texture& texture = IconEngine::applicationIcon(m_size, painter.devicePixelRatio());
    if (!texture.isNull())
        painter.drawTexture(RectF(rect()), texture, theme().primaryForegroundColor);
}

} // namespace nibbler
