#include "Separator.h"

#include "theme/ThemeManager.h"

namespace nibbler {

Separator::Separator(Widget* parent)
    : Separator(Orientation::Horizontal, parent)
{
}

Separator::Separator(Orientation orientation, Widget* parent)
    : ThemedWidget(parent)
{
    m_orientation = orientation == Orientation::Horizontal ? Orientation::Vertical
                                                           : Orientation::Horizontal;
    setOrientation(orientation);
}

void Separator::setOrientation(Orientation orientation)
{
    if (m_orientation == orientation)
        return;
    m_orientation = orientation;
    if (orientation == Orientation::Horizontal)
        setSizePolicy(SizePolicy::Expanding, SizePolicy::Fixed);
    else
        setSizePolicy(SizePolicy::Fixed, SizePolicy::Expanding);
    update();
}

Size Separator::sizeHint() const
{
    return m_orientation == Orientation::Horizontal ? Size(0, 1) : Size(1, 0);
}

Size Separator::minimumSizeHint() const
{
    return sizeHint();
}

void Separator::paintEvent(Painter& painter)
{
    const Color color = theme().dividerStroke;
    if (m_orientation == Orientation::Horizontal)
        painter.fillRect(RectF(0.0f, static_cast<float>(height() / 2), static_cast<float>(width()),
                               1.0f),
                         color);
    else
        painter.fillRect(RectF(static_cast<float>(width() / 2), 0.0f, 1.0f,
                               static_cast<float>(height())),
                         color);
}

} // namespace nibbler
