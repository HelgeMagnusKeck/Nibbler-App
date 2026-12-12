#include "ToggleControl.h"

#include "theme/PlatformStyle.h"
#include "theme/ThemeManager.h"
#include "theme/Typography.h"
#include "ui/Font.h"

#include <algorithm>

namespace nibbler {

ToggleControl::ToggleControl(const std::string& text, int markSize, Widget* parent)
    : ThemedWidget(parent)
    , m_text(text)
    , m_font(Typography::body())
    , m_markSize(markSize)
{
    setSizePolicy(SizePolicy::Preferred, SizePolicy::Fixed);
}

void ToggleControl::setText(const std::string& text)
{
    if (m_text == text)
        return;
    m_text = text;
    updateGeometry();
    update();
}

void ToggleControl::setFont(const Font& font)
{
    if (m_font.pixelSize == font.pixelSize && m_font.weight == font.weight
        && m_font.monospace == font.monospace)
        return;
    m_font = font;
    updateGeometry();
    update();
}

void ToggleControl::applyChecked(bool checked)
{
    if (m_checked == checked)
        return;
    m_checked = checked;
    update();
    toggled.emit(checked);
}

Size ToggleControl::sizeHint() const
{
    const ControlStyle style = controlStyle();
    int width = m_markSize;
    if (!m_text.empty())
        width += style.toggleTextGap + FontMetrics(m_font).horizontalAdvance(m_text);
    return Size(width, std::max(style.toggleRowHeight, m_markSize));
}

Size ToggleControl::minimumSizeHint() const
{
    // The mark, at least; the text is elided before the mark is lost.
    return Size(m_markSize, sizeHint().height);
}

void ToggleControl::paintEvent(Painter& painter)
{
    const int top = (height() - m_markSize) / 2;
    paintMark(painter, RectF(0.0f, static_cast<float>(top), static_cast<float>(m_markSize),
                             static_cast<float>(m_markSize)));
    if (m_text.empty())
        return;

    const Theme& t = theme();
    const int left = m_markSize + controlStyle().toggleTextGap;
    const Font& font = m_font;
    painter.save();
    painter.setFont(font);
    painter.setPen(isEnabled() ? t.primaryForegroundColor : t.disabledForegroundColor);
    painter.drawText(RectF(static_cast<float>(left), 0.0f, static_cast<float>(width() - left),
                           static_cast<float>(height())),
                     AlignLeft | AlignVCenter,
                     FontMetrics(font).elidedText(m_text, std::max(0, width() - left)));
    painter.restore();
}

void ToggleControl::enterEvent(const Point& pos)
{
    m_hovered = true;
    update();
    ThemedWidget::enterEvent(pos);
}

void ToggleControl::leaveEvent()
{
    m_hovered = false;
    m_pressed = false;
    update();
    ThemedWidget::leaveEvent();
}

void ToggleControl::enabledChangeEvent()
{
    if (!isEnabled())
        m_pressed = false;
    update();
    ThemedWidget::enabledChangeEvent();
}

void ToggleControl::mousePressEvent(MouseEvent& e)
{
    if (e.button != MouseButton::Left) {
        ThemedWidget::mousePressEvent(e);
        return;
    }
    m_pressed = true;
    update();
}

void ToggleControl::mouseReleaseEvent(MouseEvent& e)
{
    if (e.button != MouseButton::Left) {
        ThemedWidget::mouseReleaseEvent(e);
        return;
    }
    const bool wasPressed = m_pressed;
    m_pressed = false;
    update();
    if (!wasPressed || !rect().contains(e.pos))
        return;
    activate();
    clicked.emit();
}

} // namespace nibbler
