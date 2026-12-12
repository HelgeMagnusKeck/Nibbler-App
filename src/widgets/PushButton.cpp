#include "PushButton.h"

#include "ControlPainter.h"
#include "icons/IconEngine.h"
#include "theme/PlatformStyle.h"
#include "theme/ThemeManager.h"
#include "theme/Typography.h"
#include "ui/Font.h"

#include <algorithm>
#include <cmath>

namespace nibbler {

PushButton::PushButton(Widget* parent)
    : PushButton(std::string(), Kind::Standard, parent)
{
}

PushButton::PushButton(const std::string& text, Widget* parent)
    : PushButton(text, Kind::Standard, parent)
{
}

PushButton::PushButton(const std::string& text, Kind kind, Widget* parent)
    : ThemedWidget(parent)
    , m_text(text)
{
    setSizePolicy(SizePolicy::Fixed, SizePolicy::Fixed);
    setKind(kind);
}

void PushButton::setText(const std::string& text)
{
    if (m_text == text)
        return;
    m_text = text;
    updateGeometry();
    update();
}

void PushButton::setIcon(const IconSpec& icon)
{
    const bool resized = icon.isEmpty() != m_icon.isEmpty() || icon.size != m_icon.size;
    m_icon = icon;
    if (resized)
        updateGeometry();
    update();
}

void PushButton::setIcon(const std::string& svg)
{
    setIcon(svg.empty() ? IconSpec() : IconSpec::svgIcon(svg, controlStyle().controlIconSize));
}

void PushButton::setKind(Kind kind)
{
    m_kind = kind;
    // A link points as links do; a button is a button, as Windows has it.
    setCursor(kind == Kind::Hyperlink ? CursorShape::PointingHand : CursorShape::Arrow);
    update();
}

void PushButton::setDialogButton(bool dialogButton)
{
    if (m_dialogButton == dialogButton)
        return;
    m_dialogButton = dialogButton;
    updateGeometry();
}

void PushButton::setRound(bool round)
{
    if (m_round == round)
        return;
    m_round = round;
    updateGeometry();
    update();
}

Size PushButton::sizeHint() const
{
    const ControlStyle style = controlStyle();
    const int height = style.controlHeight;
    // Nothing but an icon, or round: as wide as it is tall.
    if (m_round || m_text.empty())
        return Size(height, height);

    const FontMetrics metrics(Typography::body());
    int content = metrics.horizontalAdvance(m_text);
    if (!m_icon.isEmpty())
        content += m_icon.size + style.iconTextGap;
    int width = 2 * style.controlBorderWidth + style.buttonPadding.left + content
              + style.buttonPadding.right;
    if (m_dialogButton)
        width = std::max(width, style.dialogButtonMinWidth);
    return Size(width, height);
}

Size PushButton::minimumSizeHint() const
{
    return sizeHint();
}

PushButton::Look PushButton::look() const
{
    const Theme& t = theme();
    const bool enabled = isEnabled();
    const bool pressed = enabled && m_pressed;
    const bool hovered = isHovered();
    Look l;
    switch (m_kind) {
    case Kind::Standard:
        l.fill = !enabled ? t.controlFillDisabled
               : pressed  ? t.controlFillPressed
               : hovered  ? t.controlFillHover
                          : t.controlFill;
        // Pressed or disabled, the control lies flat: the edge is one
        // colour all round.
        l.stroke = t.controlStroke;
        l.bottomStroke = enabled && !pressed ? t.controlStrokeBottom : t.controlStroke;
        l.content = !enabled ? t.disabledForegroundColor
                  : pressed  ? t.secondaryForegroundColor
                             : t.primaryForegroundColor;
        break;
    case Kind::Accent:
        l.fill = !enabled ? t.accentFillDisabled
               : pressed  ? t.accentFillPressed
               : hovered  ? t.accentFillHover
                          : t.accentFill;
        if (enabled && !pressed) {
            l.stroke = t.accentControlStroke;
            l.bottomStroke = t.accentControlStrokeBottom;
        }
        // WinUI dims the text of a pressed accent button
        // (TextOnAccentFillColorSecondary), below 4.5:1 on Light's pressed
        // fill; it keeps its colour here.
        l.content = enabled ? t.textOnAccentColor : t.textOnAccentDisabledColor;
        break;
    case Kind::Subtle:
        l.fill = !enabled ? Color()
               : pressed  ? t.subtleFillPressed
               : hovered  ? t.subtleFillHover
                          : Color();
        l.content = !enabled ? t.disabledForegroundColor
                  : pressed  ? t.secondaryForegroundColor
                             : t.primaryForegroundColor;
        break;
    case Kind::Hyperlink:
        l.fill = !enabled ? Color()
               : pressed  ? t.subtleFillPressed
               : hovered  ? t.subtleFillHover
                          : Color();
        // Pressed, the link takes the accent's own colour, as WinUI's does
        // (AccentTextFillColorTertiary).
        l.content = !enabled ? t.disabledForegroundColor
                  : pressed  ? t.primaryAccentColor
                             : t.accentTextColor;
        break;
    }
    return l;
}

void PushButton::paintEvent(Painter& painter)
{
    const ControlStyle style = controlStyle();
    const Look l = look();
    const RectF box(rect());
    if (m_round)
        ControlPainter::paintDisc(painter, box, l.fill, l.stroke, l.bottomStroke);
    else
        ControlPainter::paintBox(painter, box, static_cast<float>(style.controlCornerRadius),
                                 l.fill, l.stroke, l.bottomStroke);

    // The icon and the text as one group, centred in the room inside the
    // padding -- or in the whole button, where there is no text.
    const bool hasText = !m_text.empty() && !m_round;
    const bool hasIcon = !m_icon.isEmpty();
    const int inset = hasText ? style.controlBorderWidth : 0;
    const int left = hasText ? inset + style.buttonPadding.left : 0;
    const int right = hasText ? inset + style.buttonPadding.right : 0;
    const int room = std::max(0, width() - left - right);
    const int iconWidth = hasIcon ? m_icon.size : 0;
    const int gap = hasIcon && hasText ? style.iconTextGap : 0;

    const Font font = Typography::body();
    const FontMetrics metrics(font);
    const std::string text = hasText ? metrics.elidedText(m_text, room - iconWidth - gap)
                                     : std::string();
    const float textWidth = metrics.horizontalAdvanceF(text);
    const float group = static_cast<float>(iconWidth + gap) + textWidth;
    const float x = std::floor(left + (room - group) / 2.0f);

    if (hasIcon)
        IconEngine::paint(painter, Rect(static_cast<int>(x), 0, iconWidth, height()), m_icon,
                          l.content);
    if (!text.empty()) {
        painter.save();
        painter.setFont(font);
        painter.setPen(l.content);
        painter.drawText(RectF(x + iconWidth + gap, 0.0f, textWidth + 1.0f,
                               static_cast<float>(height())),
                         AlignLeft | AlignVCenter, text);
        painter.restore();
    }
}

void PushButton::enterEvent(const Point& pos)
{
    m_hovered = true;
    update();
    ThemedWidget::enterEvent(pos);
}

void PushButton::leaveEvent()
{
    m_hovered = false;
    m_pressed = false;
    update();
    ThemedWidget::leaveEvent();
}

void PushButton::enabledChangeEvent()
{
    // Disabled in the middle of a press -- by its own click -- the press
    // is over, or it would stay drawn held down.
    if (!isEnabled())
        m_pressed = false;
    update();
    ThemedWidget::enabledChangeEvent();
}

void PushButton::mousePressEvent(MouseEvent& e)
{
    if (e.button != MouseButton::Left) {
        ThemedWidget::mousePressEvent(e);
        return;
    }
    m_pressed = true;
    update();
}

void PushButton::mouseReleaseEvent(MouseEvent& e)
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
