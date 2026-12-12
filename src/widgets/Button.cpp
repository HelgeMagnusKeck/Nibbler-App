#include "Button.h"

#include "BoxPainter.h"
#include "icons/IconEngine.h"
#include "theme/ThemeManager.h"

#include <algorithm>
#include <utility>

namespace nibbler {

namespace {

// Pressed buttons shrink very slightly, a hair in from every edge.
constexpr float kPressedScale = 0.99f;

} // namespace

Button::Button(StyleBuilder styleBuilder, Widget* parent)
    : ThemedWidget(parent)
    , m_styleBuilder(std::move(styleBuilder))
{
    setCursor(CursorShape::PointingHand);
    rebuildStyle();
}

void Button::setIcon(const IconSpec& icon)
{
    // Whether there is one, and its size, are all a layout reads of it: a
    // new glyph or tint the same size only wants painting. The title bar
    // sets its glyphs on every focus change and resize, and need not run
    // the layout each time.
    const bool resized = icon.isEmpty() != m_icon.isEmpty() || icon.size != m_icon.size;
    m_icon = icon;
    if (resized)
        updateGeometry();
    update();
}

void Button::setStyleBuilder(StyleBuilder styleBuilder)
{
    m_styleBuilder = std::move(styleBuilder);
    rebuildStyle();
}

void Button::setExtraHovered(bool hovered)
{
    if (m_extraHovered == hovered)
        return;
    m_extraHovered = hovered;
    update();
}

void Button::rebuildStyle()
{
    if (m_styleBuilder)
        m_style = m_styleBuilder();
    updateGeometry();
    update();
}

void Button::onThemeChanged()
{
    // The presets read the theme, so the style has to be re-resolved
    // rather than just repainted.
    rebuildStyle();
    ThemedWidget::onThemeChanged();
}

Size Button::sizeHint() const
{
    const int iconSize = m_icon.isEmpty() ? 0 : m_icon.size;
    return Size(std::max(iconSize, m_style.defaultWidth),
                std::max(iconSize, m_style.defaultHeight));
}

Size Button::minimumSizeHint() const
{
    return sizeHint();
}

Color Button::currentBackground() const
{
    if (!isEnabled())
        return m_style.background;
    if (m_pressed)
        return m_style.pressedBackground;
    if (isHovered())
        return m_style.hoverBackground;
    return m_style.background;
}

Color Button::currentIconColor() const
{
    if (!isEnabled())
        return theme().secondaryForegroundColor;
    return m_icon.colorFor(isHovered(), m_pressed);
}

void Button::paintEvent(Painter& painter)
{
    painter.save();
    if (m_pressed) {
        // Scale about the centre.
        const float dx = width() * (1.0f - kPressedScale) / 2.0f;
        const float dy = height() * (1.0f - kPressedScale) / 2.0f;
        painter.translate(dx, dy);
    }
    const float scale = m_pressed ? kPressedScale : 1.0f;
    BoxPainter::paint(painter, RectF(0, 0, width() * scale, height() * scale),
                      currentBackground(), m_style.radii);

    // The icon in the middle of the button.
    if (!m_icon.isEmpty()) {
        const Rect column((width() - m_icon.size) / 2, 0, m_icon.size, height());
        IconEngine::paint(painter, column, m_icon, currentIconColor());
    }
    painter.restore();
}

void Button::enterEvent(const Point& pos)
{
    m_hovered = true;
    update();
    ThemedWidget::enterEvent(pos);
}

void Button::enabledChangeEvent()
{
    // Disabled under the pointer, or by its own click: the press it was
    // in the middle of is over, or it would stay drawn pushed in.
    if (!isEnabled())
        m_pressed = false;
    ThemedWidget::enabledChangeEvent();
}

void Button::leaveEvent()
{
    m_hovered = false;
    m_pressed = false;
    update();
    ThemedWidget::leaveEvent();
}

void Button::mousePressEvent(MouseEvent& e)
{
    if (e.button != MouseButton::Left) {
        ThemedWidget::mousePressEvent(e);
        return;
    }
    m_pressed = true;
    update();
}

void Button::mouseReleaseEvent(MouseEvent& e)
{
    if (e.button != MouseButton::Left) {
        ThemedWidget::mouseReleaseEvent(e);
        return;
    }

    const bool wasPressed = m_pressed;
    m_pressed = false;
    update();

    // Only a release inside the button counts.
    if (wasPressed && rect().contains(e.pos))
        clicked.emit();
}

} // namespace nibbler
