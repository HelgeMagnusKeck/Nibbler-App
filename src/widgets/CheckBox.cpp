#include "CheckBox.h"

#include "ControlPainter.h"
#include "icons/IconEngine.h"
#include "theme/PlatformStyle.h"
#include "theme/ThemeManager.h"

namespace nibbler {

CheckBox::CheckBox(Widget* parent)
    : CheckBox(std::string(), parent)
{
}

CheckBox::CheckBox(const std::string& text, Widget* parent)
    : ToggleControl(text, controlStyle().checkBoxSize, parent)
{
}

void CheckBox::setChecked(bool checked)
{
    applyChecked(checked);
}

void CheckBox::activate()
{
    applyChecked(!isChecked());
}

void CheckBox::paintMark(Painter& painter, const RectF& box)
{
    const Theme& t = theme();
    const ControlStyle style = controlStyle();
    const float radius = static_cast<float>(style.controlCornerRadius);
    const bool enabled = isEnabled();

    if (!isChecked()) {
        const Color fill = !enabled     ? Color()
                         : isPressed()  ? t.controlAltFillPressed
                         : isHovered()  ? t.controlAltFillHover
                                        : t.controlAltFill;
        ControlPainter::paintBox(painter, box, radius, fill,
                                 enabled ? t.controlStrongStroke : t.controlStrongStrokeDisabled);
        return;
    }

    const Color fill = !enabled    ? t.accentFillDisabled
                     : isPressed() ? t.accentFillPressed
                     : isHovered() ? t.accentFillHover
                                   : t.accentFill;
    ControlPainter::paintBox(painter, box, radius, fill, Color());
    const IconSpec check = IconSpec::svgIcon(":/nibbler/icons/check.svg", style.checkGlyphSize);
    IconEngine::paint(painter,
                      Rect(static_cast<int>(box.x), static_cast<int>(box.y),
                           static_cast<int>(box.width), static_cast<int>(box.height)),
                      check, enabled ? t.textOnAccentColor : t.textOnAccentDisabledColor);
}

} // namespace nibbler
