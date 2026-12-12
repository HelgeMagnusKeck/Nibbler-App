#pragma once

#include "ThemedWidget.h"
#include "core/Signal.h"
#include "ui/Font.h"

#include <string>

namespace nibbler {

// What a check box and a radio button share, as WinUI 3 lays them out: a
// mark 20 px across at the left of a 32 px row, the text 8 px after it in
// the Body style, and a click anywhere on the row acting on the control.
// The mark answers to the pointer and to a press; the subclass draws it
// and decides what a click does.
//
// The row takes the width its layout gives it (and with it the clicks
// beside the text); it asks for the mark and the text.
class ToggleControl : public ThemedWidget
{
public:
    const std::string& text() const { return m_text; }
    void setText(const std::string& text);
    // The text's font: Body unless a row wants its name to stand out.
    const Font& font() const { return m_font; }
    void setFont(const Font& font);

    bool isChecked() const { return m_checked; }

    // The state the mark is drawn in.
    bool isHovered() const { return isEnabled() && m_hovered; }
    bool isPressed() const { return m_pressed; }

    Size sizeHint() const override;
    Size minimumSizeHint() const override;

    // The state changed, by a click or by a call.
    Signal<bool> toggled;
    // A left-button press released on the row.
    Signal<> clicked;

protected:
    ToggleControl(const std::string& text, int markSize, Widget* parent);

    // Takes the state and says so (toggled), asking no one.
    void applyChecked(bool checked);
    // What a click does.
    virtual void activate() = 0;
    // Draws the mark into `box`, in this widget's coordinates.
    virtual void paintMark(Painter& painter, const RectF& box) = 0;

    void paintEvent(Painter& painter) override;
    void enterEvent(const Point& pos) override;
    void leaveEvent() override;
    void mousePressEvent(MouseEvent& e) override;
    void mouseReleaseEvent(MouseEvent& e) override;
    void enabledChangeEvent() override;

private:
    std::string m_text;
    Font m_font;
    int m_markSize;
    bool m_checked = false;
    bool m_hovered = false;
    bool m_pressed = false;
};

} // namespace nibbler
