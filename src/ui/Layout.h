#pragma once

#include "core/Geometry.h"

#include <vector>

namespace nibbler {

class Widget;

// Arranges a widget's children in a row or a column: each sized by its
// hint, its minimum and maximum and its size policy, with any room left
// over shared out by stretch factor -- or, with none given, among those
// that expand.
//
// A widget whose height depends on its width (Widget::hasHeightForWidth():
// a label that wraps, a box holding one) is given the height it needs at
// the width it gets: in a column, that is the column's width; in a row,
// its share of the row's. The layout then has height for width itself, so
// a box nested in a box is sized alike.
//
// A layout is owned by the widget it arranges (Widget::setLayout()); its
// widgets are that widget's children.
class Layout
{
public:
    enum class Direction { LeftToRight, TopToBottom };

    explicit Layout(Direction direction, Widget* parent = nullptr);
    virtual ~Layout() = default;
    Layout(const Layout&) = delete;
    Layout& operator=(const Layout&) = delete;

    // The widget this layout arranges the children of; set by
    // Widget::setLayout().
    Widget* parentWidget() const { return m_parentWidget; }

    void setContentsMargins(int left, int top, int right, int bottom);
    void setSpacing(int spacing);

    // Appends `widget`, which gets `stretch` shares of the room left over.
    // With `alignment` (Align flags) it stands at its hint inside the
    // room it is given, aligned so; with none it fills that room.
    void addWidget(Widget* widget, int stretch = 0, int alignment = 0);
    void insertWidget(int index, Widget* widget, int stretch = 0, int alignment = 0);
    // Removes `widget` from the layout without deleting it.
    void removeWidget(Widget* widget);

    // The size the widgets on show ask for, and the least they take. Where
    // a widget's height follows its width, the height is the one at the
    // width the parent widget has now.
    Size sizeHint() const;
    Size minimumSize() const;
    // Whether a widget on show in the layout has height for width, and the
    // height the layout needs at `width`, the margins included.
    bool hasHeightForWidth() const;
    int heightForWidth(int width) const;
    // Whether the layout wants extra space along an axis.
    bool expandsHorizontally() const { return expands(true); }
    bool expandsVertically() const { return expands(false); }
    // Drops the cached hints, so the next query computes them afresh.
    // Widget::updateGeometry() calls it for every layout on the way up,
    // and a layout is invalidated before it is run.
    void invalidate() { m_cache = HintCache(); }
    // Lays the widgets out into `rect`, in the parent widget's coordinates.
    void setGeometry(const Rect& rect);

private:
    friend class Widget;
    // Takes the widgets added before there was a parent into it.
    void setParentWidget(Widget* widget);

    struct Item {
        Widget* widget = nullptr;
        int stretch = 0;
        int alignment = 0;   // Align flags; 0 fills the cell

        // Hidden: given no room and no spacing.
        bool isEmpty() const;
        bool expanding(bool horizontal) const;
        // Whether the layout takes the widget's height from its width:
        // it has height for width, and its height is not pinned.
        bool followsWidth() const;
        // The width the widget takes in a cell `cellWidth` wide, and the
        // height it needs at `width`, within its own limits.
        int widthIn(int cellWidth) const;
        int heightAt(int width) const;
        void setGeometry(const Rect& cell) const;
    };

    bool horizontal() const { return m_direction == Direction::LeftToRight; }
    bool expands(bool horizontal) const;
    // The room the spacing between the widgets on show takes.
    int gaps() const;
    // The width the hints are worked out at: the parent widget's, where a
    // widget's height follows it; -1, for none, otherwise.
    int knownWidth() const;
    // The hint or the minimum of the widgets on show, with the spacing
    // between them and the margins round them; at `width`, the layout's
    // own, where that is known (not -1) and a widget's height follows it.
    Size extent(bool minimum, int width) const;
    // What each item gets along the layout's axis out of `space`, the
    // spacing already taken off. A column's widgets that have height for
    // width ask for their height at `innerWidth`, the column's width; -1
    // leaves them at their hints.
    std::vector<int> sizesAlong(int space, int innerWidth) const;

    // The hints, kept from one query to the next. A layout is asked for
    // them several times per pass -- by its parent's chain and by its own
    // -- and each answer walks the whole subtree, so without a cache the
    // cost multiplies by the nesting depth. A hint that follows the
    // parent's width is kept with that width, and worked out again at
    // another.
    struct HintCache {
        Size hint;
        Size minimum;
        bool hintValid = false;
        bool minimumValid = false;
        int hintWidth = -1;
        int minimumWidth = -1;
        // The last heightForWidth(): the width asked about, and the answer.
        int forWidth = -1;
        int heightForWidth = -1;
        // hasHeightForWidth(): -1 until asked.
        int followsWidth = -1;
    };
    mutable HintCache m_cache;

    Direction m_direction;
    Widget* m_parentWidget = nullptr;
    std::vector<Item> m_items;
    Margins m_margins { 0, 0, 0, 0 };
    int m_spacing = 6;
};

class HBoxLayout : public Layout
{
public:
    explicit HBoxLayout(Widget* parent = nullptr) : Layout(Direction::LeftToRight, parent) {}
};

class VBoxLayout : public Layout
{
public:
    explicit VBoxLayout(Widget* parent = nullptr) : Layout(Direction::TopToBottom, parent) {}
};

} // namespace nibbler
