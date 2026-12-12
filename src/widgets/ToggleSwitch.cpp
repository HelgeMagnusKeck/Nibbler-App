#include "ToggleSwitch.h"

#include "ControlPainter.h"
#include "theme/PlatformStyle.h"
#include "theme/ThemeManager.h"
#include "theme/Typography.h"
#include "ui/Font.h"

#include <algorithm>

namespace nibbler {

ToggleSwitch::ToggleSwitch(Widget* parent)
    : ThemedWidget(parent)
{
    setSizePolicy(SizePolicy::Fixed, SizePolicy::Fixed);
}

void ToggleSwitch::setOn(bool on)
{
    if (m_on == on)
        return;
    m_on = on;
    update();
    toggled.emit(on);
}

void ToggleSwitch::setStateTexts(const std::string& on, const std::string& off)
{
    m_onText = on;
    m_offText = off;
    updateGeometry();
    update();
}

int ToggleSwitch::textWidth() const
{
    // The wider of the two, so the switch stays where it is as it flips.
    const FontMetrics metrics(Typography::body());
    return std::max(metrics.horizontalAdvance(m_onText), metrics.horizontalAdvance(m_offText));
}

Size ToggleSwitch::sizeHint() const
{
    const ControlStyle style = controlStyle();
    const int text = textWidth();
    return Size(text + (text > 0 ? style.toggleSwitchTextGap : 0) + style.toggleSwitchWidth,
                style.controlHeight);
}

Size ToggleSwitch::minimumSizeHint() const
{
    return sizeHint();
}

void ToggleSwitch::paintEvent(Painter& painter)
{
    const Theme& t = theme();
    const ControlStyle style = controlStyle();
    const bool enabled = isEnabled();

    // The text, right-aligned against the switch.
    const int text = textWidth();
    const float trackLeft = static_cast<float>(width() - style.toggleSwitchWidth);
    if (text > 0) {
        painter.save();
        painter.setFont(Typography::body());
        painter.setPen(enabled ? t.primaryForegroundColor : t.disabledForegroundColor);
        painter.drawText(RectF(0.0f, 0.0f, trackLeft - static_cast<float>(style.toggleSwitchTextGap),
                               static_cast<float>(height())),
                         AlignLeft | AlignVCenter, m_on ? m_onText : m_offText);
        painter.restore();
    }

    const float trackWidth = static_cast<float>(style.toggleSwitchWidth);
    const float trackHeight = static_cast<float>(style.toggleSwitchHeight);
    const RectF track(trackLeft, (static_cast<float>(height()) - trackHeight) / 2.0f, trackWidth,
                      trackHeight);
    const float radius = trackHeight / 2.0f;

    Color knob;
    if (m_on) {
        const Color fill = !enabled    ? t.accentFillDisabled
                         : m_pressed   ? t.accentFillPressed
                         : isHovered() ? t.accentFillHover
                                       : t.accentFill;
        ControlPainter::paintBox(painter, track, radius, fill, Color());
        knob = enabled ? t.textOnAccentColor : t.textOnAccentDisabledColor;
    } else {
        const Color fill = !enabled    ? Color()
                         : m_pressed   ? t.controlAltFillPressed
                         : isHovered() ? t.controlAltFillHover
                                       : t.controlAltFill;
        ControlPainter::paintBox(painter, track, radius, fill,
                                 enabled ? t.controlStrongStroke : t.controlStrongStrokeDisabled);
        knob = enabled ? t.secondaryForegroundColor : t.disabledForegroundColor;
    }

    // The knob: 12 at rest, 14 under the pointer, stretched to 17 across
    // while pressed, its centre 10 in from the track's end it is at.
    const float size = static_cast<float>(
        enabled && (m_pressed || m_hovered) ? style.toggleKnobHoverSize : style.toggleKnobSize);
    const float knobWidth = enabled && m_pressed ? static_cast<float>(style.toggleKnobPressedWidth)
                                                 : size;
    const float inset = trackHeight / 2.0f;
    float centre = m_on ? track.right() - inset : track.x + inset;
    // Stretched towards the middle, as WinUI stretches it.
    if (knobWidth > size)
        centre += (m_on ? -1.0f : 1.0f) * (knobWidth - size) / 2.0f;
    const RectF knobBox(centre - knobWidth / 2.0f, track.y + (trackHeight - size) / 2.0f, knobWidth,
                        size);
    painter.fillRoundedRect(knobBox, size / 2.0f, knob, RoundAll);
}

void ToggleSwitch::enterEvent(const Point& pos)
{
    m_hovered = true;
    update();
    ThemedWidget::enterEvent(pos);
}

void ToggleSwitch::leaveEvent()
{
    m_hovered = false;
    m_pressed = false;
    update();
    ThemedWidget::leaveEvent();
}

void ToggleSwitch::enabledChangeEvent()
{
    if (!isEnabled())
        m_pressed = false;
    update();
    ThemedWidget::enabledChangeEvent();
}

void ToggleSwitch::mousePressEvent(MouseEvent& e)
{
    if (e.button != MouseButton::Left) {
        ThemedWidget::mousePressEvent(e);
        return;
    }
    m_pressed = true;
    update();
}

void ToggleSwitch::mouseReleaseEvent(MouseEvent& e)
{
    if (e.button != MouseButton::Left) {
        ThemedWidget::mouseReleaseEvent(e);
        return;
    }
    const bool wasPressed = m_pressed;
    m_pressed = false;
    update();
    if (wasPressed && rect().contains(e.pos))
        setOn(!m_on);
}

} // namespace nibbler
