#include "RadioButton.h"

#include "ControlPainter.h"
#include "theme/PlatformStyle.h"
#include "theme/ThemeManager.h"

#include <algorithm>

namespace nibbler {

// ---------------------------------------------------------------------
// RadioButton
// ---------------------------------------------------------------------

RadioButton::RadioButton(Widget* parent)
    : RadioButton(std::string(), parent)
{
}

RadioButton::RadioButton(const std::string& text, Widget* parent)
    : ToggleControl(text, controlStyle().radioButtonSize, parent)
{
}

RadioButton::~RadioButton()
{
    if (m_group)
        m_group->removeButton(this);
}

void RadioButton::setChecked(bool checked)
{
    if (!m_group) {
        applyChecked(checked);
        return;
    }
    if (checked)
        m_group->setSelectedIndex(m_group->indexOf(this));
    else if (isChecked())
        m_group->setSelectedIndex(-1);
}

void RadioButton::activate()
{
    setChecked(true);
}

void RadioButton::paintMark(Painter& painter, const RectF& box)
{
    const Theme& t = theme();
    const ControlStyle style = controlStyle();
    const bool enabled = isEnabled();

    if (!isChecked()) {
        const Color fill = !enabled    ? Color()
                         : isPressed() ? t.controlAltFillPressed
                         : isHovered() ? t.controlAltFillHover
                                       : t.controlAltFill;
        ControlPainter::paintDisc(painter, box, fill,
                                  enabled ? t.controlStrongStroke : t.controlStrongStrokeDisabled);
        return;
    }

    const Color fill = !enabled    ? t.accentFillDisabled
                     : isPressed() ? t.accentFillPressed
                     : isHovered() ? t.accentFillHover
                                   : t.accentFill;
    ControlPainter::paintDisc(painter, box, fill, Color());
    const int dot = !enabled     ? style.radioDotSize
                  : isPressed()  ? style.radioDotPressedSize
                  : isHovered()  ? style.radioDotHoverSize
                                 : style.radioDotSize;
    painter.fillCircle(box.center(), dot / 2.0f,
                       enabled ? t.textOnAccentColor : t.textOnAccentDisabledColor);
}

// ---------------------------------------------------------------------
// RadioGroup
// ---------------------------------------------------------------------

RadioGroup::~RadioGroup()
{
    for (RadioButton* button : m_buttons)
        button->m_group = nullptr;
}

int RadioGroup::addButton(RadioButton* button)
{
    if (!button)
        return -1;
    if (button->m_group == this)
        return indexOf(button);
    if (button->m_group)
        button->m_group->removeButton(button);
    button->m_group = this;
    m_buttons.push_back(button);
    const int index = count() - 1;
    if (button->isChecked())
        setSelectedIndex(index);
    return index;
}

void RadioGroup::removeButton(RadioButton* button)
{
    const int index = indexOf(button);
    if (index < 0)
        return;
    m_buttons.erase(m_buttons.begin() + index);
    button->m_group = nullptr;
    if (m_selected == index) {
        m_selected = -1;
        selectionChanged.emit(-1);
    } else if (m_selected > index) {
        // The same button, one place down.
        --m_selected;
    }
}

int RadioGroup::indexOf(const RadioButton* button) const
{
    const auto found = std::find(m_buttons.begin(), m_buttons.end(), button);
    return found == m_buttons.end() ? -1 : static_cast<int>(found - m_buttons.begin());
}

void RadioGroup::setSelectedIndex(int index)
{
    if (index < -1 || index >= count() || index == m_selected)
        return;
    m_selected = index;
    // The one cleared first, so a slot on toggled() never sees two chosen.
    for (int i = 0; i < count(); ++i) {
        if (i != index)
            m_buttons[i]->applyChecked(false);
    }
    if (index >= 0)
        m_buttons[index]->applyChecked(true);
    selectionChanged.emit(index);
}

} // namespace nibbler
