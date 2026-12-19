#pragma once

#include "ThemedWidget.h"
#include "core/Signal.h"

namespace nibbler {

// A page taller than its window: one widget, the content, laid out at the
// area's width and as tall as it asks to be, moved up and down by the
// mouse wheel and by a scroll bar along the area's right edge.
//
// The bar is WinUI's: over the content rather than beside it, a thin line
// while the pointer is elsewhere, a wider thumb while it is over the bar,
// which it drags. It shows only while there is something to scroll to.
class ScrollArea : public ThemedWidget
{
public:
    explicit ScrollArea(Widget* parent = nullptr);

    // Takes `content` in as the widget scrolled; the one before it goes.
    void setContent(Widget* content);
    Widget* content() const { return m_content; }

    // How far the content is scrolled, in pixels from its top, and how far
    // it can be.
    int scrollPosition() const { return m_scroll; }
    void setScrollPosition(int position);
    int maximumScroll() const;

    // Scrolls as little as it takes to show all of `widget`, a widget in
    // the content, with `margin` round it -- its top where it is taller
    // than the area.
    void ensureVisible(const Widget* widget, int margin = 16);

    // The content moved: by the wheel, the bar, a call, or a change of its
    // height that left it scrolled past its end.
    Signal<> scrolled;

    Size sizeHint() const override;
    Size minimumSizeHint() const override;

protected:
    void arrangeChildren() override;
    void wheelEvent(WheelEvent& e) override;

private:
    class Bar;

    // The content's height at the area's width.
    int contentHeight() const;
    void place();

    Widget* m_content = nullptr;
    Bar* m_bar = nullptr;
    int m_scroll = 0;
};

} // namespace nibbler
