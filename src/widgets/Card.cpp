#include "Card.h"

#include "ControlPainter.h"
#include "theme/PlatformStyle.h"
#include "theme/ThemeManager.h"
#include "ui/Layout.h"

namespace nibbler {

Card::Card(Widget* parent)
    : ThemedWidget(parent)
    , m_cornerRadius(controlStyle().overlayCornerRadius)
    , m_padding(controlStyle().spacingLarge)
{
    auto* column = new VBoxLayout;
    column->setSpacing(controlStyle().spacingSmall);
    setContentLayout(column);
}

void Card::setContentLayout(Layout* layout)
{
    if (layout)
        layout->setContentsMargins(m_padding, m_padding, m_padding, m_padding);
    setLayout(layout);
}

void Card::setCornerRadius(int radius)
{
    if (m_cornerRadius == radius)
        return;
    m_cornerRadius = radius;
    update();
}

void Card::setPadding(int padding)
{
    if (m_padding == padding)
        return;
    m_padding = padding;
    if (Layout* own = layout())
        own->setContentsMargins(padding, padding, padding, padding);
    updateGeometry();
}

void Card::paintEvent(Painter& painter)
{
    const Theme& t = theme();
    ControlPainter::paintBox(painter, RectF(rect()), static_cast<float>(m_cornerRadius),
                             t.cardBackground, t.cardStroke);
}

} // namespace nibbler
