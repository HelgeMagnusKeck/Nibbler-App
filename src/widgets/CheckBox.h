#pragma once

#include "ToggleControl.h"

namespace nibbler {

// A check box as WinUI 3 draws one: a 20 px box with 4 px corners,
// outlined in the strong stroke colour while clear, filled with the accent
// and a check in the colour on it once checked; the text right of it. A
// click anywhere on the row checks or clears it.
//
//     auto* box = new CheckBox("Start with Windows", this);
//     box->toggled.connect(this, [this](bool on) { ... });
class CheckBox : public ToggleControl
{
public:
    explicit CheckBox(Widget* parent = nullptr);
    explicit CheckBox(const std::string& text, Widget* parent = nullptr);

    // Emits toggled() when the state changes.
    void setChecked(bool checked);

protected:
    void activate() override;
    void paintMark(Painter& painter, const RectF& box) override;
};

} // namespace nibbler
