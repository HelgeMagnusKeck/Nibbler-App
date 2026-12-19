#pragma once

#include "ThemedWidget.h"
#include "core/Signal.h"

#include <string>
#include <vector>

namespace nibbler {

class ComboBoxPopup;

// A drop-down list as WinUI 3 draws one (ComboBox): closed, a Standard
// push button's box with the current item's text at the left and a small
// chevron at the right; a click opens the items in a list of their own
// below it -- above, where the screen has no room below -- and a click on
// one makes it current.
//
// The list is a popup window (Window::Kind::Popup) on the flyout's ground,
// rounded, bordered and shadowed by DWM as the tray flyout is, at least as
// wide as the box. Unlike the flyout it never takes the focus: the window
// the box is in stays active and keeps its look (and its Mica) while the
// list is up, as it does in WinUI, where the list is part of the window.
// So the list is put away by hand: a click anywhere outside it (on the box
// itself too), Escape, the wheel outside it, the window moving or losing
// the focus, the box hidden or disabled.
//
// activated reaches its slots on the turn after the click, once the list
// is gone, so a slot may rebuild the page the box is on, the box with it.
class ComboBox : public ThemedWidget
{
public:
    explicit ComboBox(Widget* parent = nullptr);
    ~ComboBox() override;

    void setItems(const std::vector<std::string>& items);
    const std::vector<std::string>& items() const { return m_items; }

    // -1 for none.
    int currentIndex() const { return m_current; }
    // From code: emits nothing.
    void setCurrentIndex(int index);
    std::string currentText() const;

    bool isPopupVisible() const;

    // The widest item, the padding and the chevron; WinUI's control height.
    Size sizeHint() const override;
    Size minimumSizeHint() const override;

    // The user picked item `index` -- also when it was the current one.
    Signal<int> activated;

protected:
    void paintEvent(Painter& painter) override;
    void enterEvent(const Point& pos) override;
    void leaveEvent() override;
    void mousePressEvent(MouseEvent& e) override;
    void mouseReleaseEvent(MouseEvent& e) override;
    void enabledChangeEvent() override;
    void hideEvent() override;

private:
    friend class ComboBoxPopup;

    void openPopup();
    void closePopup();
    // The list's choice, on the turn after the click.
    void choose(int index);
    // The room the text and chevron take, without the box's own width.
    int contentWidth() const;

    std::vector<std::string> m_items;
    int m_current = -1;
    bool m_hovered = false;
    bool m_pressed = false;
    // The press that put the list away: its release must not open it again.
    bool m_pressClosed = false;
    // Made on the first open: a popup registers with the application as
    // it is made, which must exist by then.
    ComboBoxPopup* m_popup = nullptr;
    // To the window the box is in, while the list is up.
    Connection m_windowActive;
    Connection m_windowMoved;
};

} // namespace nibbler
