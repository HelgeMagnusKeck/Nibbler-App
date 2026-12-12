#pragma once

// The main window's navigation, as Windows 11's Settings app has it: a pane
// at the left with a hamburger and the pages' items, and the page chosen
// beside it.

#include "ThemedWidget.h"
#include "core/Signal.h"

#include <string>
#include <vector>

namespace nibbler {

// A navigation pane and the room beside it (NavigationStyle):
//
//   [=]                    |  Page title
//   |[] Home               |
//    [] Network            |  ...the page the application shows here...
//    [] Model and memory   |
//
// The pane lies on the window's own ground -- the background effect where
// the window shows one -- and paints only its items: the one under the
// pointer and the selected one on a subtle fill, the selected one with the
// accent pill at its left edge.
//
// Open, the pane shows the items' texts; closed, the icons alone, 48
// wide. The hamburger opens and closes it; it opens by itself as
// the view grows past NavigationStyle::openThreshold and closes as it
// shrinks under it, the user's choice holding until then.
//
// What the items stand for is the application's: selecting one, by a click
// or setSelectedIndex(), says so through selectionChanged, and the
// application shows the page in content().
class NavigationView : public Widget
{
public:
    explicit NavigationView(Widget* parent = nullptr);
    ~NavigationView() override;

    // Adds an item at the end: its text and its 16 px icon, an SVG
    // resource. Returns its index.
    int addItem(const std::string& text, const std::string& icon);
    int count() const { return static_cast<int>(m_items.size()); }
    std::string itemText(int index) const;

    // The item selected, -1 for none. Selecting another announces it.
    int selectedIndex() const { return m_selected; }
    void setSelectedIndex(int index);

    // Whether the pane shows the items' texts.
    bool isPaneOpen() const { return m_open; }
    void setPaneOpen(bool open);

    // The room right of the pane, for the pages: a column without margins.
    Widget* content() const { return m_content; }

    // The selected item's index, after a click on it or setSelectedIndex().
    Signal<int> selectionChanged;

protected:
    void resizeEvent(const Size& oldSize, const Size& newSize) override;

private:
    class Item;
    class Pane;

    Pane* m_pane;
    Item* m_toggle;
    std::vector<Item*> m_items;
    Widget* m_content;
    int m_selected = -1;
    bool m_open = true;
    // Whether the view stood past the threshold at the last resize; -1
    // before the first.
    int m_wide = -1;
};

} // namespace nibbler
