#pragma once

#include "ThemedWidget.h"
#include "core/Signal.h"
#include "icons/IconSpec.h"
#include "theme/Color.h"

#include <string>

namespace nibbler {

// A button as WinUI 3 draws one: text, an icon before it, or both, in the
// Body style on a 32 px control with 4 px corners and WinUI's padding
// (ControlStyle).
//
// Its Kind is its look:
//   * Standard: the control fill inside a raised edge, the bottom of the
//     edge set off from the rest; primary text.
//   * Accent: the accent fill and text on it -- the one action a page
//     leads to, Next or Start.
//   * Subtle: no fill until the pointer is over it.
//   * Hyperlink: accent text and no fill, a link to somewhere else.
// Each has its colours under the pointer, pressed and disabled.
//
// The icon is drawn at its spec's size (16 px is WinUI's) 8 px before the
// text, tinted in the text's colour whatever the spec's own tints. A
// button with no text is square; setRound() makes it a circle as wide as
// it is tall -- a 40 x 40 accent circle with a play glyph, sized with
// setFixedSize(). A dialog's button (setDialogButton()) is 120 px wide at
// least, as a wizard's Back and Next are.
//
// It keeps its size unless told otherwise (SizePolicy::Fixed both ways);
// to stretch across a row, give it another policy.
class PushButton : public ThemedWidget
{
public:
    enum class Kind { Standard, Accent, Subtle, Hyperlink };

    explicit PushButton(Widget* parent = nullptr);
    explicit PushButton(const std::string& text, Widget* parent = nullptr);
    PushButton(const std::string& text, Kind kind, Widget* parent = nullptr);

    const std::string& text() const { return m_text; }
    void setText(const std::string& text);

    // The icon before the text; an empty spec for none.
    const IconSpec& icon() const { return m_icon; }
    void setIcon(const IconSpec& icon);
    // An SVG resource (":/nibbler/icons/play.svg") at WinUI's 16 px.
    void setIcon(const std::string& svg);

    Kind kind() const { return m_kind; }
    void setKind(Kind kind);

    bool isDialogButton() const { return m_dialogButton; }
    void setDialogButton(bool dialogButton);

    bool isRound() const { return m_round; }
    void setRound(bool round);

    // The state the button is drawn in: under the pointer, held down.
    bool isHovered() const { return isEnabled() && m_hovered; }
    bool isPressed() const { return m_pressed; }

    Size sizeHint() const override;
    Size minimumSizeHint() const override;

    // A left-button press released inside the button.
    Signal<> clicked;

protected:
    void paintEvent(Painter& painter) override;
    void enterEvent(const Point& pos) override;
    void leaveEvent() override;
    void mousePressEvent(MouseEvent& e) override;
    void mouseReleaseEvent(MouseEvent& e) override;
    void enabledChangeEvent() override;

private:
    // What the button is drawn in for its state.
    struct Look {
        Color fill;
        Color stroke;
        Color bottomStroke;
        Color content;
    };
    Look look() const;

    std::string m_text;
    IconSpec m_icon;
    Kind m_kind = Kind::Standard;
    bool m_dialogButton = false;
    bool m_round = false;
    bool m_hovered = false;
    bool m_pressed = false;
};

} // namespace nibbler
