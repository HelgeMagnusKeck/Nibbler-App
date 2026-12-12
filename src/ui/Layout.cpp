#include "Layout.h"

#include "Painter.h"
#include "Widget.h"

#include <algorithm>

namespace nibbler {

namespace {

// One item's share of the room along the layout's axis: what it asks for
// going in, the size it is given coming out.
struct LayoutChain {
    int minimum = 0;
    int hint = 0;
    int maximum = Widget::kSizeMax;
    int stretch = 0;
    bool expanding = false;
    bool empty = false;
    int size = 0;   // out
};

// Hands `space` out along the chain: below the sum of minimums everything
// is squeezed to its minimum; between minimums and hints the shortfall is
// taken from every item in proportion to how far its hint stands above its
// minimum; above the hints, the surplus goes to the stretchable items by
// stretch factor, else to the expanding items equally, else to every item
// that can still grow, equally.
void distributeSpace(std::vector<LayoutChain>& chain, int space)
{
    int sumMin = 0, sumHint = 0, sumStretch = 0, expandingCount = 0;
    for (LayoutChain& c : chain) {
        if (c.empty) {
            c.size = 0;
            continue;
        }
        c.hint = std::clamp(c.hint, c.minimum, std::max(c.minimum, c.maximum));
        sumMin += c.minimum;
        sumHint += c.hint;
        sumStretch += c.stretch;
        if (c.expanding)
            ++expandingCount;
    }

    if (space < sumMin) {
        // Not even the minimums fit. A window may be made smaller than its
        // contents' minimums, so the row is squeezed into the space rather
        // than left overflowing it: the children beyond the edge would be
        // drawn over whatever comes after the parent.
        for (LayoutChain& c : chain)
            if (!c.empty)
                c.size = c.minimum;

        // What gives is taken from the items that asked to grow, in
        // proportion to their size, and only from the rest once those
        // have nothing left -- a fixed header keeps its height while the
        // content beside it shrinks.
        const auto squeeze = [&chain](int shortfall, bool flexibleOnly) {
            const auto gives = [flexibleOnly](const LayoutChain& c) {
                return !c.empty && (!flexibleOnly || c.expanding || c.stretch > 0);
            };
            int pool = 0;
            for (const LayoutChain& c : chain)
                if (gives(c))
                    pool += c.size;
            if (pool <= 0 || shortfall <= 0)
                return shortfall;

            const int take = std::min(shortfall, pool);
            int taken = 0;
            LayoutChain* last = nullptr;
            for (LayoutChain& c : chain) {
                if (!gives(c))
                    continue;
                const int give =
                    static_cast<int>(static_cast<long long>(take) * c.size / pool);
                c.size -= give;
                taken += give;
                last = &c;
            }
            if (last && taken < take)
                last->size = std::max(0, last->size - (take - taken));
            return shortfall - take;
        };

        const int shortfall = squeeze(sumMin - space, true);
        squeeze(shortfall, false);
        return;
    }

    if (space < sumHint) {
        const int shortfall = sumHint - space;
        const int room = sumHint - sumMin;
        int taken = 0;
        LayoutChain* last = nullptr;
        for (LayoutChain& c : chain) {
            if (c.empty)
                continue;
            const int give = room > 0
                ? static_cast<int>(static_cast<long long>(shortfall) * (c.hint - c.minimum) / room)
                : 0;
            c.size = c.hint - give;
            taken += give;
            last = &c;
        }
        // Rounding left a pixel or two over; take it from the last one.
        if (last && taken < shortfall)
            last->size -= std::min(shortfall - taken, last->size - last->minimum);
        return;
    }

    // Surplus.
    int surplus = space - sumHint;
    for (LayoutChain& c : chain)
        if (!c.empty)
            c.size = c.hint;

    if (surplus <= 0)
        return;

    if (sumStretch > 0) {
        // Stretch factors share the surplus; an item that hits its
        // maximum hands the rest back and the others go round again.
        std::vector<LayoutChain*> open;
        for (LayoutChain& c : chain)
            if (!c.empty && c.stretch > 0)
                open.push_back(&c);
        while (surplus > 0 && !open.empty()) {
            int stretchSum = 0;
            for (const LayoutChain* c : open)
                stretchSum += c->stretch;
            int given = 0;
            std::vector<LayoutChain*> still;
            for (LayoutChain* c : open) {
                const int share = static_cast<int>(static_cast<long long>(surplus) * c->stretch / stretchSum);
                const int room = c->maximum - c->size;
                const int add = std::min(share, room);
                c->size += add;
                given += add;
                if (c->size < c->maximum)
                    still.push_back(c);
            }
            if (given == 0) {
                // Shares rounded to zero: hand single pixels out.
                for (LayoutChain* c : still) {
                    if (surplus <= 0)
                        break;
                    c->size += 1;
                    --surplus;
                }
                break;
            }
            surplus -= given;
            open = still;
        }
        return;
    }

    // No stretch factors: the expanding items take it, else every item
    // with room.
    std::vector<LayoutChain*> open;
    for (LayoutChain& c : chain) {
        if (c.empty)
            continue;
        if (expandingCount > 0 ? c.expanding : c.maximum > c.size)
            open.push_back(&c);
    }
    while (surplus > 0 && !open.empty()) {
        const int share = std::max(1, surplus / static_cast<int>(open.size()));
        int given = 0;
        std::vector<LayoutChain*> still;
        for (LayoutChain* c : open) {
            if (surplus - given <= 0)
                break;
            const int add = std::min(share, std::min(c->maximum - c->size, surplus - given));
            c->size += add;
            given += add;
            if (c->size < c->maximum)
                still.push_back(c);
        }
        if (given == 0)
            break;
        surplus -= given;
        open = still;
    }
}

} // namespace

// ---------------------------------------------------------------------
// Items
// ---------------------------------------------------------------------

bool Layout::Item::isEmpty() const
{
    return !widget || widget->isHidden();
}

bool Layout::Item::expanding(bool horizontal) const
{
    if (!widget)
        return false;
    const SizePolicy policy = horizontal ? widget->horizontalPolicy() : widget->verticalPolicy();
    // A widget that cannot grow along the axis -- by its policy, or held
    // to one size -- takes no room to spare, whatever is inside it: were it
    // counted, the widgets that can grow would be passed over for it.
    if (policy == SizePolicy::Fixed || policy == SizePolicy::Maximum)
        return false;
    if (horizontal ? widget->maximumWidth() <= widget->minimumWidth()
                   : widget->maximumHeight() <= widget->minimumHeight())
        return false;
    if (policy == SizePolicy::Expanding || policy == SizePolicy::MinimumExpanding)
        return true;
    // A container that may grow is expanding if its layout is.
    if (const Layout* own = widget->layout())
        return horizontal ? own->expandsHorizontally() : own->expandsVertically();
    return false;
}

bool Layout::Item::followsWidth() const
{
    if (!widget || !widget->hasHeightForWidth())
        return false;
    // A height pinned -- by policy, or by a fixed height -- stays pinned.
    const SizePolicy policy = widget->verticalPolicy();
    if (policy == SizePolicy::Fixed || policy == SizePolicy::Ignored)
        return false;
    return widget->minimumHeight() < widget->maximumHeight();
}

int Layout::Item::widthIn(int cellWidth) const
{
    // As setGeometry() places it.
    if (alignment & (AlignLeft | AlignRight | AlignHCenter))
        return std::min(cellWidth, widget->effectiveSizeHint().width);
    return std::min(cellWidth, widget->effectiveMaximumSize().width);
}

int Layout::Item::heightAt(int width) const
{
    const int height = widget->heightForWidth(std::max(0, width));
    const int low = widget->minimumHeight();
    return std::clamp(height, low, std::max(low, widget->maximumHeight()));
}

void Layout::Item::setGeometry(const Rect& cell) const
{
    if (!widget)
        return;
    Rect target = cell;
    const Size maximum = widget->effectiveMaximumSize();
    if (alignment != 0) {
        // An aligned widget takes its hint rather than the cell -- or, where
        // its height follows its width, the height it needs at its own.
        const Size hint = widget->effectiveSizeHint();
        const int w = std::min(cell.width, alignment & (AlignLeft | AlignRight | AlignHCenter)
                                               ? hint.width : std::min(cell.width, maximum.width));
        const int hintHeight = followsWidth() ? heightAt(w) : hint.height;
        const int h = std::min(cell.height, alignment & (AlignTop | AlignBottom | AlignVCenter)
                                                ? hintHeight : std::min(cell.height, maximum.height));
        int x = cell.x;
        int y = cell.y;
        if (alignment & AlignRight) x = cell.right() - w + 1;
        else if (alignment & AlignHCenter) x = cell.x + (cell.width - w) / 2;
        if (alignment & AlignBottom) y = cell.bottom() - h + 1;
        else if (alignment & AlignVCenter) y = cell.y + (cell.height - h) / 2;
        target = Rect(x, y, w, h);
    } else {
        // Never larger than the maximum, centred in what is left.
        if (target.width > maximum.width) {
            target.x += (target.width - maximum.width) / 2;
            target.width = maximum.width;
        }
        if (target.height > maximum.height) {
            target.y += (target.height - maximum.height) / 2;
            target.height = maximum.height;
        }
    }
    widget->setGeometry(target);
}

// ---------------------------------------------------------------------
// Layout
// ---------------------------------------------------------------------

Layout::Layout(Direction direction, Widget* parent)
    : m_direction(direction)
{
    if (parent)
        parent->setLayout(this);
}

void Layout::setParentWidget(Widget* widget)
{
    m_parentWidget = widget;
    if (!widget)
        return;
    for (const Item& item : m_items) {
        if (item.widget)
            item.widget->setParent(widget);
    }
}

void Layout::setContentsMargins(int left, int top, int right, int bottom)
{
    m_margins = Margins(left, top, right, bottom);
    invalidate();
}

void Layout::setSpacing(int spacing)
{
    m_spacing = spacing;
    invalidate();
}

void Layout::addWidget(Widget* widget, int stretch, int alignment)
{
    insertWidget(static_cast<int>(m_items.size()), widget, stretch, alignment);
}

void Layout::insertWidget(int index, Widget* widget, int stretch, int alignment)
{
    if (index < 0 || index > static_cast<int>(m_items.size()))
        index = static_cast<int>(m_items.size());
    if (widget && m_parentWidget && widget->parentWidget() != m_parentWidget)
        widget->setParent(m_parentWidget);
    m_items.insert(m_items.begin() + index, Item { widget, stretch, alignment });
    if (m_parentWidget)
        m_parentWidget->updateGeometry();
}

void Layout::removeWidget(Widget* widget)
{
    const auto found = std::find_if(m_items.begin(), m_items.end(),
                                    [widget](const Item& item) { return item.widget == widget; });
    if (found == m_items.end())
        return;
    m_items.erase(found);
    if (m_parentWidget)
        m_parentWidget->updateGeometry();
}

Size Layout::sizeHint() const
{
    const int width = knownWidth();
    if (!m_cache.hintValid || m_cache.hintWidth != width) {
        m_cache.hint = extent(/*minimum=*/false, width);
        m_cache.hintWidth = width;
        m_cache.hintValid = true;
    }
    return m_cache.hint;
}

Size Layout::minimumSize() const
{
    const int width = knownWidth();
    if (!m_cache.minimumValid || m_cache.minimumWidth != width) {
        m_cache.minimum = extent(/*minimum=*/true, width);
        m_cache.minimumWidth = width;
        m_cache.minimumValid = true;
    }
    return m_cache.minimum;
}

bool Layout::hasHeightForWidth() const
{
    if (m_cache.followsWidth < 0) {
        m_cache.followsWidth = std::any_of(m_items.begin(), m_items.end(), [](const Item& item) {
            return !item.isEmpty() && item.followsWidth();
        });
    }
    return m_cache.followsWidth > 0;
}

int Layout::heightForWidth(int width) const
{
    if (m_cache.forWidth != width) {
        m_cache.heightForWidth = extent(/*minimum=*/false, width).height;
        m_cache.forWidth = width;
    }
    return m_cache.heightForWidth;
}

int Layout::knownWidth() const
{
    // The parent's width is the one the layout is laid out at; before the
    // first pass it is the widget's initial one, a guess the pass that
    // places it corrects.
    return m_parentWidget && hasHeightForWidth() ? m_parentWidget->width() : -1;
}

int Layout::gaps() const
{
    const auto shown = std::count_if(m_items.begin(), m_items.end(),
                                     [](const Item& item) { return !item.isEmpty(); });
    return shown > 1 ? static_cast<int>(shown - 1) * m_spacing : 0;
}

Size Layout::extent(bool minimum, int width) const
{
    // At a width, a widget whose height follows its width counts with the
    // height it needs at the width it would get: the column's, or its share
    // of the row's.
    const bool byWidth = width >= 0 && hasHeightForWidth();
    const int innerWidth = std::max(0, width - m_margins.left - m_margins.right);
    std::vector<int> widths;
    if (byWidth && horizontal())
        widths = sizesAlong(innerWidth - gaps(), -1);

    int along = 0;
    int across = 0;
    int shown = 0;
    for (size_t i = 0; i < m_items.size(); ++i) {
        const Item& item = m_items[i];
        if (item.isEmpty())
            continue;
        Size size = minimum ? item.widget->effectiveMinimumSize()
                            : item.widget->effectiveSizeHint();
        if (byWidth && item.followsWidth())
            size.height = item.heightAt(horizontal() ? widths[i] : item.widthIn(innerWidth));
        if (horizontal()) {
            along += size.width;
            across = std::max(across, size.height);
        } else {
            along += size.height;
            across = std::max(across, size.width);
        }
        ++shown;
    }
    if (shown > 1)
        along += (shown - 1) * m_spacing;
    const int w = horizontal() ? along : across;
    const int h = horizontal() ? across : along;
    return Size(w + m_margins.left + m_margins.right, h + m_margins.top + m_margins.bottom);
}

bool Layout::expands(bool horizontal) const
{
    return std::any_of(m_items.begin(), m_items.end(), [horizontal](const Item& item) {
        return !item.isEmpty() && item.expanding(horizontal);
    });
}

std::vector<int> Layout::sizesAlong(int space, int innerWidth) const
{
    std::vector<LayoutChain> chain;
    chain.reserve(m_items.size());
    for (const Item& item : m_items) {
        LayoutChain c;
        c.empty = item.isEmpty();
        if (!c.empty) {
            const Size hint = item.widget->effectiveSizeHint();
            const Size minimum = item.widget->effectiveMinimumSize();
            const Size maximum = item.widget->effectiveMaximumSize();
            c.hint = horizontal() ? hint.width : hint.height;
            c.minimum = horizontal() ? minimum.width : minimum.height;
            c.maximum = horizontal() ? maximum.width : maximum.height;
            // In a column, a widget whose height follows its width asks
            // for the height it needs at the column's width, and takes no
            // less: its hint was worked out at whatever width it had
            // before, and squeezed it would cut its last lines off.
            if (!horizontal() && innerWidth >= 0 && item.followsWidth()) {
                c.hint = item.heightAt(item.widthIn(innerWidth));
                c.minimum = c.hint;
                c.maximum = std::max(c.maximum, c.hint);
            }
            c.stretch = item.stretch;
            c.expanding = item.expanding(horizontal());
        }
        chain.push_back(c);
    }
    distributeSpace(chain, space);

    std::vector<int> sizes;
    sizes.reserve(chain.size());
    for (const LayoutChain& c : chain)
        sizes.push_back(c.empty ? 0 : c.size);
    return sizes;
}

void Layout::setGeometry(const Rect& rect)
{
    const Rect inner = rect.adjusted(m_margins.left, m_margins.top, -m_margins.right, -m_margins.bottom);

    const int space = (horizontal() ? inner.width : inner.height) - gaps();
    const std::vector<int> sizes = sizesAlong(space, horizontal() ? -1 : inner.width);

    int at = horizontal() ? inner.x : inner.y;
    bool first = true;
    for (size_t i = 0; i < m_items.size(); ++i) {
        if (m_items[i].isEmpty())
            continue;
        if (!first)
            at += m_spacing;
        first = false;
        const int size = sizes[i];
        const Rect cell = horizontal() ? Rect(at, inner.y, size, inner.height)
                                       : Rect(inner.x, at, inner.width, size);
        m_items[i].setGeometry(cell);
        at += size;
    }
}

} // namespace nibbler
