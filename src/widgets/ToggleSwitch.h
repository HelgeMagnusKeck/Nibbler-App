#pragma once

#include "ThemedWidget.h"
#include "core/Signal.h"

#include <string>

namespace nibbler {

// A toggle switch as WinUI 3 draws one, laid out as Windows 11's Settings
// lays it out in a row: "On" or "Off" in the Body style, then 12 px on,
// the switch -- a pill 40 x 20 with a knob in it, at the left while off,
// at the right while on. Off, the pill is the alternative fill inside the
// strong stroke and the knob the secondary text colour; on, the pill is
// the accent and the knob the text on it. The knob grows under the pointer
// and stretches while pressed.
//
// A click anywhere on it flips it.
class ToggleSwitch : public ThemedWidget
{
public:
    explicit ToggleSwitch(Widget* parent = nullptr);

    bool isOn() const { return m_on; }
    // Takes the state, and says so (toggled) where it changed.
    void setOn(bool on);

    // What it says beside the switch: "On" and "Off" unless set.
    void setStateTexts(const std::string& on, const std::string& off);

    bool isHovered() const { return isEnabled() && m_hovered; }
    bool isPressed() const { return m_pressed; }

    Size sizeHint() const override;
    Size minimumSizeHint() const override;

    // The state changed, by a click or by a call.
    Signal<bool> toggled;

protected:
    void paintEvent(Painter& painter) override;
    void enterEvent(const Point& pos) override;
    void leaveEvent() override;
    void mousePressEvent(MouseEvent& e) override;
    void mouseReleaseEvent(MouseEvent& e) override;
    void enabledChangeEvent() override;

private:
    int textWidth() const;

    bool m_on = false;
    bool m_hovered = false;
    bool m_pressed = false;
    std::string m_onText = "On";
    std::string m_offText = "Off";
};

} // namespace nibbler
