#include "Slider.h"

#include "ControlPainter.h"
#include "theme/PlatformStyle.h"
#include "theme/ThemeManager.h"

#include <algorithm>
#include <cmath>

namespace nibbler {

Slider::Slider(Widget* parent)
    : ThemedWidget(parent)
{
    setSizePolicy(SizePolicy::Preferred, SizePolicy::Fixed);
}

void Slider::setStepCount(int steps)
{
    steps = std::max(2, steps);
    if (m_steps == steps)
        return;
    m_steps = steps;
    update();
    // A value past the new last step comes back to it, and says so.
    setValue(m_value);
}

void Slider::setValue(int index)
{
    index = std::clamp(index, 0, m_steps - 1);
    if (m_value == index)
        return;
    m_value = index;
    update();
    valueChanged.emit(index);
}

float Slider::stepPosition(int index) const
{
    // The thumb's edge on the track's ends at the first and the last step.
    const float radius = static_cast<float>(controlStyle().sliderThumbSize) / 2.0f;
    const float room = std::max(0.0f, static_cast<float>(width()) - 2.0f * radius);
    return radius + room * static_cast<float>(std::clamp(index, 0, m_steps - 1))
                        / static_cast<float>(m_steps - 1);
}

int Slider::stepAt(int x) const
{
    const float radius = static_cast<float>(controlStyle().sliderThumbSize) / 2.0f;
    const float room = static_cast<float>(width()) - 2.0f * radius;
    if (room <= 0.0f)
        return m_value;
    const float along = (static_cast<float>(x) - radius) / room;
    const int index = static_cast<int>(std::lround(along * static_cast<float>(m_steps - 1)));
    return std::clamp(index, 0, m_steps - 1);
}

Size Slider::sizeHint() const
{
    // Room for the steps to be told apart; a page gives it the width it
    // wants it at.
    const ControlStyle style = controlStyle();
    return Size(std::max(settingsCardStyle().controlMinWidth, m_steps * style.sliderThumbSize / 2),
                style.controlHeight);
}

Size Slider::minimumSizeHint() const
{
    const ControlStyle style = controlStyle();
    return Size(2 * style.sliderThumbSize, style.controlHeight);
}

void Slider::paintEvent(Painter& painter)
{
    const Theme& t = theme();
    const ControlStyle style = controlStyle();
    const bool enabled = isEnabled();

    const float middle = static_cast<float>(height()) / 2.0f;
    const float trackHeight = static_cast<float>(style.sliderTrackHeight);
    const float radius = trackHeight / 2.0f;
    const float thumbX = stepPosition(m_value);
    const float top = middle - trackHeight / 2.0f;

    // The track in two parts, so the accent and the strong fill, a wash,
    // never lie one over the other. Each part's inner end is under the
    // thumb. ControlStrongFillColorDefault, the track's colour in WinUI, is
    // the strong stroke's value; its disabled form is near enough the
    // stroke's.
    const Color rest = enabled ? t.controlStrongStroke : t.controlStrongStrokeDisabled;
    const Color done = enabled ? t.accentFill : t.accentFillDisabled;
    const float right = static_cast<float>(width());
    if (right > thumbX)
        painter.fillRoundedRect(RectF(thumbX, top, right - thumbX, trackHeight), radius, rest,
                                RoundAll);
    if (thumbX > 0.0f)
        painter.fillRoundedRect(RectF(0.0f, top, thumbX, trackHeight), radius, done, RoundAll);

    // The thumb: a raised disc, the accent dot in it.
    const float thumb = static_cast<float>(style.sliderThumbSize);
    const RectF box(thumbX - thumb / 2.0f, middle - thumb / 2.0f, thumb, thumb);
    ControlPainter::paintDisc(painter, box, t.controlSolidFill, t.controlStroke,
                              t.controlStrokeBottom);
    const int dot = !enabled    ? style.sliderDotSize
                  : m_pressed   ? style.sliderDotPressedSize
                  : isHovered() ? style.sliderDotHoverSize
                                : style.sliderDotSize;
    const Color dotColor = !enabled    ? t.accentFillDisabled
                         : m_pressed   ? t.accentFillPressed
                         : isHovered() ? t.accentFillHover
                                       : t.accentFill;
    painter.fillCircle(box.center(), static_cast<float>(dot) / 2.0f, dotColor);
}

void Slider::enterEvent(const Point& pos)
{
    m_hovered = true;
    update();
    ThemedWidget::enterEvent(pos);
}

void Slider::leaveEvent()
{
    // A drag goes on past the slider's edges: the window sends the moves to
    // the widget pressed, and no leave until the button is let go.
    m_hovered = false;
    update();
    ThemedWidget::leaveEvent();
}

void Slider::enabledChangeEvent()
{
    if (!isEnabled())
        m_pressed = false;
    update();
    ThemedWidget::enabledChangeEvent();
}

void Slider::mousePressEvent(MouseEvent& e)
{
    if (e.button != MouseButton::Left) {
        ThemedWidget::mousePressEvent(e);
        return;
    }
    m_pressed = true;
    update();
    setValue(stepAt(e.pos.x));
}

void Slider::mouseMoveEvent(MouseEvent& e)
{
    if (!m_pressed) {
        ThemedWidget::mouseMoveEvent(e);
        return;
    }
    setValue(stepAt(e.pos.x));
}

void Slider::mouseReleaseEvent(MouseEvent& e)
{
    if (e.button != MouseButton::Left) {
        ThemedWidget::mouseReleaseEvent(e);
        return;
    }
    const bool wasPressed = m_pressed;
    m_pressed = false;
    update();
    if (!wasPressed)
        return;
    // Where it was let go: a release can come in the frame of the last move,
    // ahead of it.
    setValue(stepAt(e.pos.x));
    released.emit(m_value);
}

} // namespace nibbler
