#pragma once

#include "ToggleControl.h"
#include "core/Object.h"
#include "core/Signal.h"

#include <vector>

namespace nibbler {

class RadioGroup;

// A radio button as WinUI 3 draws one: a 20 px circle outlined in the
// strong stroke colour, filled with the accent and a dot in the colour on
// it once chosen -- the dot 12 px, 14 under the pointer, 10 pressed; the
// text right of it. A click anywhere on the row chooses it.
//
// Radio buttons are exclusive within a RadioGroup. One in no group is
// checked by a click and stays so.
class RadioButton : public ToggleControl
{
public:
    explicit RadioButton(Widget* parent = nullptr);
    explicit RadioButton(const std::string& text, Widget* parent = nullptr);
    ~RadioButton() override;

    // In a group, checking it chooses it there, and clearing the one
    // chosen leaves the group with none. Emits toggled() on a change.
    void setChecked(bool checked);

    // The group it is in, or null.
    RadioGroup* group() const { return m_group; }

protected:
    void activate() override;
    void paintMark(Painter& painter, const RectF& box) override;

private:
    friend class RadioGroup;
    RadioGroup* m_group = nullptr;
};

// The radio buttons of which one at most is chosen: choosing one clears
// the one chosen before. A plain Object, not a widget -- the buttons stand
// wherever their layout puts them -- kept by whatever keeps the buttons,
// typically as a member of the page:
//
//     m_group.addButton(new RadioButton("Every day", this));
//     m_group.addButton(new RadioButton("Every week", this));
//     m_group.setSelectedIndex(0);
//     m_group.selectionChanged.connect(this, [this](int index) { ... });
//
// A button deleted leaves the group; the group deleted lets its buttons go.
class RadioGroup : public Object
{
public:
    RadioGroup() = default;
    ~RadioGroup() override;

    // Adds `button` at the end, out of any group it was in, and returns its
    // index. A button checked as it joins becomes the choice.
    int addButton(RadioButton* button);
    // Takes `button` out; the indices after it move down one. Taking the
    // chosen one out leaves none chosen.
    void removeButton(RadioButton* button);

    const std::vector<RadioButton*>& buttons() const { return m_buttons; }
    int count() const { return static_cast<int>(m_buttons.size()); }
    int indexOf(const RadioButton* button) const;

    // The chosen button's index, or -1 for none.
    int selectedIndex() const { return m_selected; }
    // Chooses the button at `index`, or none with -1; anything else is
    // ignored. Emits selectionChanged() on a change.
    void setSelectedIndex(int index);

    // The choice changed, by a click or by a call; -1 for none.
    Signal<int> selectionChanged;

private:
    std::vector<RadioButton*> m_buttons;
    int m_selected = -1;
};

} // namespace nibbler
