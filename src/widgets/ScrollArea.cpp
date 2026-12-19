#include "ScrollArea.h"

#include "theme/PlatformStyle.h"
#include "theme/ThemeManager.h"
#include "ui/Painter.h"

#include <algorithm>
#include <cmath>

namespace nibbler {

// The bar along the area's right edge: the thumb, and the room round it
// that answers the pointer.
class ScrollArea::Bar : public ThemedWidget
{
public:
    explicit Bar(ScrollArea* area)
        : ThemedWidget(area)
        , m_area(area)
    {
        setCursor(CursorShape::Arrow);
    }

    // The thumb, in the bar's coordinates, as wide as it is drawn now.
    RectF thumb() const
    {
        const ControlStyle style = controlStyle();
        const float inset = static_cast<float>(style.scrollBarInset);
        const float track = std::max(0.0f, static_cast<float>(height()) - 2.0f * inset);
        const int content = m_area->contentHeight();
        const float visible = static_cast<float>(m_area->height());
        const float length = content > 0
            ? std::clamp(track * visible / static_cast<float>(content), std::min(track, 24.0f), track)
            : track;
        const int most = m_area->maximumScroll();
        const float top = inset
            + (most > 0 ? (track - length) * static_cast<float>(m_area->scrollPosition())
                              / static_cast<float>(most)
                        : 0.0f);
        const float thick = static_cast<float>(wide() ? style.scrollThumbWide : style.scrollThumbThin);
        return RectF(static_cast<float>(width()) - inset - thick, top, thick, length);
    }

protected:
    void paintEvent(Painter& painter) override
    {
        const RectF box = thumb();
        painter.fillRoundedRect(box, box.width / 2.0f, theme().controlStrongStroke, RoundAll);
    }

    void enterEvent(const Point& pos) override
    {
        m_hovered = true;
        update();
        ThemedWidget::enterEvent(pos);
    }

    void leaveEvent() override
    {
        m_hovered = false;
        update();
        ThemedWidget::leaveEvent();
    }

    void mousePressEvent(MouseEvent& e) override
    {
        if (e.button != MouseButton::Left) {
            ThemedWidget::mousePressEvent(e);
            return;
        }
        const RectF box = thumb();
        if (static_cast<float>(e.pos.y) < box.y || static_cast<float>(e.pos.y) > box.bottom()) {
            // Beside the thumb: a page towards the press.
            const int page = std::max(1, m_area->height() - 48);
            m_area->setScrollPosition(m_area->scrollPosition()
                                      + (static_cast<float>(e.pos.y) < box.y ? -page : page));
            return;
        }
        m_dragging = true;
        m_dragFrom = e.pos.y;
        m_scrollFrom = m_area->scrollPosition();
        update();
    }

    void mouseMoveEvent(MouseEvent& e) override
    {
        if (!m_dragging) {
            ThemedWidget::mouseMoveEvent(e);
            return;
        }
        const RectF box = thumb();
        const float inset = static_cast<float>(controlStyle().scrollBarInset);
        const float room = static_cast<float>(height()) - 2.0f * inset - box.height;
        if (room <= 0.0f)
            return;
        const float moved = static_cast<float>(e.pos.y - m_dragFrom);
        m_area->setScrollPosition(
            m_scrollFrom
            + static_cast<int>(std::lround(moved * static_cast<float>(m_area->maximumScroll()) / room)));
    }

    void mouseReleaseEvent(MouseEvent& e) override
    {
        if (e.button != MouseButton::Left) {
            ThemedWidget::mouseReleaseEvent(e);
            return;
        }
        m_dragging = false;
        update();
    }

private:
    bool wide() const { return m_hovered || m_dragging; }

    ScrollArea* m_area;
    bool m_hovered = false;
    bool m_dragging = false;
    int m_dragFrom = 0;
    int m_scrollFrom = 0;
};

ScrollArea::ScrollArea(Widget* parent)
    : ThemedWidget(parent)
{
    setSizePolicy(SizePolicy::Expanding, SizePolicy::Expanding);
}

void ScrollArea::setContent(Widget* content)
{
    if (m_content == content)
        return;
    delete m_content;
    m_content = content;
    m_scroll = 0;
    if (m_content)
        m_content->setParent(this);
    // Over the content: made after it, or moved after it.
    if (!m_bar)
        m_bar = new Bar(this);
    else {
        m_bar->setParent(nullptr);
        m_bar->setParent(this);
    }
    updateGeometry();
}

int ScrollArea::contentHeight() const
{
    if (!m_content || m_content->isHidden())
        return 0;
    const int h = m_content->hasHeightForWidth() ? m_content->heightForWidth(width())
                                                 : m_content->effectiveSizeHint().height;
    return std::max(h, m_content->effectiveMinimumSize().height);
}

int ScrollArea::maximumScroll() const
{
    return std::max(0, contentHeight() - height());
}

void ScrollArea::setScrollPosition(int position)
{
    const int clamped = std::clamp(position, 0, maximumScroll());
    if (clamped == m_scroll)
        return;
    m_scroll = clamped;
    place();
    update();
    scrolled.emit();
}

void ScrollArea::ensureVisible(const Widget* widget, int margin)
{
    if (!m_content || !widget)
        return;
    const Point at = widget->mapTo(m_content, Point(0, 0));
    const int top = at.y - margin;
    const int bottom = at.y + widget->height() + margin;
    if (top < m_scroll || bottom - top > height())
        setScrollPosition(top);
    else if (bottom > m_scroll + height())
        setScrollPosition(bottom - height());
}

Size ScrollArea::sizeHint() const
{
    const Size content = m_content ? m_content->effectiveSizeHint() : Size(0, 0);
    return Size(content.width, std::min(content.height, 400));
}

Size ScrollArea::minimumSizeHint() const
{
    const Size content = m_content ? m_content->effectiveMinimumSize() : Size(0, 0);
    return Size(content.width, 0);
}

void ScrollArea::arrangeChildren()
{
    // The content may have grown or shrunk below the place it was
    // scrolled to.
    const int before = m_scroll;
    m_scroll = std::clamp(m_scroll, 0, maximumScroll());
    place();
    if (m_scroll != before)
        scrolled.emit();
}

void ScrollArea::place()
{
    if (m_content)
        m_content->setGeometry(Rect(0, -m_scroll, width(), std::max(contentHeight(), height())));
    if (m_bar) {
        const int barWidth = controlStyle().scrollBarWidth;
        m_bar->setGeometry(Rect(width() - barWidth, 0, barWidth, height()));
        m_bar->setVisible(maximumScroll() > 0);
    }
}

void ScrollArea::wheelEvent(WheelEvent& e)
{
    if (maximumScroll() <= 0 || e.deltaY == 0.0f) {
        e.ignore();
        return;
    }
    const int step = controlStyle().wheelStep;
    setScrollPosition(m_scroll - static_cast<int>(std::lround(e.deltaY * static_cast<float>(step))));
    e.accept();
}

} // namespace nibbler
