#pragma once

// The main window's navigation, as Windows 11's Settings app has it: a pane
// at the left with the pages' items, and the page chosen beside it; the
// hamburger that opens and closes the pane is in the title bar.

#include "ThemedWidget.h"
#include "core/Signal.h"

#include <memory>
#include <string>
#include <vector>

namespace nibbler {

class Button;

// A navigation pane and the room beside it (NavigationStyle), under the
// window's title bar, which carries the pane's toggle:
//
//   [=] Nibbler                                    (the title bar)
//   |[] Home               |  Page title
//    [] Network            |
//    [] Model and memory   |  ...the page the application shows here...
//
// The pane lies on the window's own ground -- the background effect where
// the window shows one -- and paints only its items: the one under the
// pointer and the selected one on a subtle fill, the selected one with the
// accent pill at its left edge.
//
// Open, the pane shows the items' texts; closed, the icons alone, 48
// wide. The toggle opens and closes it (setPaneToggle()); it opens by
// itself as the view grows past NavigationStyle::openThreshold and closes
// as it shrinks under it, the user's choice holding until then.
//
// What the items stand for is the application's: selecting one, by a click
// or setSelectedIndex(), says so through selectionChanged, and the
// application shows the page in content().
class NavigationView : public Widget
{
public:
    explicit NavigationView(Widget* parent = nullptr);
    ~NavigationView() override;

    // Adds an item at the end: its text and its 20 px icon, an SVG
    // resource. Returns its index.
    int addItem(const std::string& text, const std::string& icon);
    int count() const { return static_cast<int>(m_items.size()); }
    std::string itemText(int index) const;
    // Takes an item out of the pane, or puts it back, its index kept: a
    // page that does not apply now. A hidden item selected gives way to the
    // first.
    void setItemHidden(int index, bool hidden);
    bool isItemHidden(int index) const;

    // The item selected, -1 for none. Selecting another announces it.
    int selectedIndex() const { return m_selected; }
    void setSelectedIndex(int index);

    // Whether the pane shows the items' texts.
    bool isPaneOpen() const { return m_open; }
    void setPaneOpen(bool open);

    // The button that opens and closes the pane -- the title bar's
    // (WindowTitleBar::paneToggle()), as WinUI puts it there. A click on it
    // opens a closed pane and closes an open one; it is shown while the
    // view is and hidden while the view is (the setup's window has no
    // pane, and no toggle). Not owned; let go of if it goes first.
    void setPaneToggle(Button* toggle);

    // The room right of the pane, for the pages: a column without margins.
    Widget* content() const { return m_content; }

    // The selected item's index, after a click on it or setSelectedIndex().
    Signal<int> selectionChanged;

protected:
    void resizeEvent(const Size& oldSize, const Size& newSize) override;
    void showEvent() override;
    void hideEvent() override;

private:
    class Item;
    class Pane;

    // The toggle on show while the view is, as far as it is its own say:
    // shown or hidden by itself, not by a window put away.
    void showToggle();

    Pane* m_pane;
    Button* m_toggle = nullptr;
    std::shared_ptr<const bool> m_toggleAlive;
    std::vector<Item*> m_items;
    Widget* m_content;
    int m_selected = -1;
    bool m_open = true;
    // Whether the view stood past the threshold at the last resize; -1
    // before the first.
    int m_wide = -1;
};

} // namespace nibbler
