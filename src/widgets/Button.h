#pragma once

#include "ButtonStyle.h"
#include "ThemedWidget.h"
#include "icons/IconSpec.h"

#include <functional>

namespace nibbler {

// The one button widget in the app: an icon on a ground that answers to
// the pointer, as the title bar's window buttons are.
//
// What varies is the style. Pick a look by handing over a style builder,
// usually one of the ButtonStyle presets:
//
//     auto* close = new Button(&ButtonStyle::windowCloseButton, this);
//
// A builder rather than a finished style, because the presets read the
// live theme: keeping the function lets the button re-resolve its colours
// when the scheme changes.
class Button : public ThemedWidget
{
public:
    using StyleBuilder = std::function<ButtonStyle()>;

    explicit Button(StyleBuilder styleBuilder, Widget* parent = nullptr);

    const IconSpec& icon() const { return m_icon; }
    void setIcon(const IconSpec& icon);

    // Replaces the style builder and re-resolves immediately.
    void setStyleBuilder(StyleBuilder styleBuilder);
    const ButtonStyle& style() const { return m_style; }

    // Lets native code drive the hover visual when the OS owns the cursor
    // over a non-client area.
    void setExtraHovered(bool hovered);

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
    void onThemeChanged() override;
    void enabledChangeEvent() override;

private:
    // A disabled button answers to nothing, so it shows no hover either.
    bool isHovered() const { return isEnabled() && (m_hovered || m_extraHovered); }

    Color currentBackground() const;
    Color currentIconColor() const;

    void rebuildStyle();

    StyleBuilder m_styleBuilder;
    ButtonStyle m_style;
    IconSpec m_icon;

    bool m_hovered = false;
    bool m_extraHovered = false;
    bool m_pressed = false;
};

} // namespace nibbler
