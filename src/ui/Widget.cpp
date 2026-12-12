#include "Widget.h"

#include "Application.h"
#include "Layout.h"
#include "Window.h"

#include <algorithm>
#include <functional>

namespace nibbler {

namespace {

// How many times one relayout pass may follow its own answer before the
// frame gives up and leaves the rest to the next one.
constexpr int kLayoutSettlePasses = 4;

} // namespace

Widget::Widget(Widget* parent)
{
    if (parent)
        parent->addChild(this);
}

Widget::~Widget()
{
    if (Application* app = Application::instanceOrNull())
        app->widgetDestroyed(this);
    // Children first, then detach from the parent.
    while (!m_children.empty()) {
        Widget* child = m_children.back();
        child->m_parent = nullptr;
        m_children.pop_back();
        delete child;
    }
    if (m_parent)
        m_parent->removeChild(this);
    m_layout.reset();
}

void Widget::addChild(Widget* child)
{
    child->m_parent = this;
    child->m_window = m_window;
    m_children.push_back(child);
    updateGeometry();
}

void Widget::removeChild(Widget* child)
{
    m_children.erase(std::remove(m_children.begin(), m_children.end(), child), m_children.end());
    if (m_layout)
        m_layout->removeWidget(child);
    updateGeometry();
}

void Widget::setParent(Widget* parent)
{
    if (m_parent == parent)
        return;
    if (m_parent)
        m_parent->removeChild(this);
    m_parent = nullptr;
    m_window = nullptr;
    if (parent)
        parent->addChild(this);
    // The window changes for the whole subtree.
    const std::function<void(Widget*, Window*)> assign = [&](Widget* w, Window* window) {
        w->m_window = window;
        for (Widget* c : w->m_children)
            assign(c, window);
    };
    assign(this, parent ? parent->m_window : nullptr);
}

Window* Widget::window() const
{
    return m_window;
}

// ---------------------------------------------------------------------
// Geometry
// ---------------------------------------------------------------------

void Widget::setGeometry(const Rect& rect)
{
    const Size oldSize = m_geometry.size();
    const bool moved = rect.topLeft() != m_geometry.topLeft();
    m_geometry = rect;
    if (m_geometry.width < 0) m_geometry.width = 0;
    if (m_geometry.height < 0) m_geometry.height = 0;
    if (moved)
        moveEvent();
    if (oldSize != m_geometry.size()) {
        m_layoutDirty = true;
        resizeEvent(oldSize, m_geometry.size());
    }
}

void Widget::resize(int w, int h)
{
    setGeometry(Rect(m_geometry.x, m_geometry.y, w, h));
}

Point Widget::mapToGlobal(const Point& p) const
{
    Point out = p;
    for (const Widget* w = this; w; w = w->m_parent) {
        // A window's own geometry is meaningless; its place is on the
        // screen.
        if (w->m_isWindow) {
            out = out + static_cast<const Window*>(w)->screenPos();
            break;
        }
        out = out + w->pos();
    }
    return out;
}

Point Widget::mapFromGlobal(const Point& p) const
{
    return p - mapToGlobal(Point(0, 0));
}

Point Widget::mapTo(const Widget* ancestor, const Point& p) const
{
    Point out = p;
    for (const Widget* w = this; w && w != ancestor; w = w->m_parent)
        out = out + w->pos();
    return out;
}

// ---------------------------------------------------------------------
// Size
// ---------------------------------------------------------------------

Size Widget::sizeHint() const
{
    if (m_layout)
        return m_layout->sizeHint();
    return Size(-1, -1);
}

Size Widget::minimumSizeHint() const
{
    if (m_layout)
        return m_layout->minimumSize();
    return Size(-1, -1);
}

bool Widget::hasHeightForWidth() const
{
    return m_layout && m_layout->hasHeightForWidth();
}

int Widget::heightForWidth(int width) const
{
    return m_layout ? m_layout->heightForWidth(width) : -1;
}

void Widget::setMinimumSize(int w, int h)
{
    m_minimumSize = Size(std::max(0, w), std::max(0, h));
    if (m_maximumSize.width < m_minimumSize.width) m_maximumSize.width = m_minimumSize.width;
    if (m_maximumSize.height < m_minimumSize.height) m_maximumSize.height = m_minimumSize.height;
    updateGeometry();
}

void Widget::setFixedSize(int w, int h)
{
    m_minimumSize = Size(w, h);
    m_maximumSize = Size(w, h);
    resize(w, h);
    updateGeometry();
}

void Widget::setFixedHeight(int h)
{
    m_minimumSize.height = h;
    m_maximumSize.height = h;
    resize(m_geometry.width, h);
    updateGeometry();
}

void Widget::setSizePolicy(SizePolicy horizontal, SizePolicy vertical)
{
    m_hPolicy = horizontal;
    m_vPolicy = vertical;
    updateGeometry();
}

namespace {

int axisMinimum(SizePolicy policy, int hint, int minimumHint, int explicitMin, int explicitMax)
{
    // The explicit minimum when set, else the minimumSizeHint -- unless
    // the policy pins the hint as the minimum.
    int minimum = explicitMin > 0 ? explicitMin : std::max(0, minimumHint);
    switch (policy) {
    case SizePolicy::Fixed:
    case SizePolicy::Minimum:
    case SizePolicy::MinimumExpanding:
        if (explicitMin <= 0)
            minimum = std::max(0, hint);
        break;
    case SizePolicy::Ignored:
        minimum = explicitMin > 0 ? explicitMin : 0;
        break;
    default:
        break;
    }
    return std::min(minimum, explicitMax);
}

int axisMaximum(SizePolicy policy, int hint, int explicitMin, int explicitMax)
{
    switch (policy) {
    case SizePolicy::Fixed:
    case SizePolicy::Maximum:
        // The hint pins the maximum, but never below the minimum the
        // widget was explicitly given. Without that, a widget with no
        // layout and no sizeHint() of its own (which answers -1) is left
        // with a maximum of zero however it was sized: the layout reserves
        // its cell, clamps it to nothing inside it, and render() skips it
        // for having no height. It is laid out but never painted.
        return std::max(explicitMin, std::min(explicitMax, std::max(0, hint)));
    default:
        return explicitMax;
    }
}

} // namespace

Size Widget::minimumFor(const Size& hint, const Size& minHint) const
{
    return Size(axisMinimum(m_hPolicy, hint.width, minHint.width, m_minimumSize.width, m_maximumSize.width),
                axisMinimum(m_vPolicy, hint.height, minHint.height, m_minimumSize.height, m_maximumSize.height));
}

Size Widget::maximumFor(const Size& hint) const
{
    return Size(axisMaximum(m_hPolicy, hint.width, m_minimumSize.width, m_maximumSize.width),
                axisMaximum(m_vPolicy, hint.height, m_minimumSize.height, m_maximumSize.height));
}

Size Widget::effectiveMinimumSize() const
{
    return minimumFor(sizeHint(), minimumSizeHint());
}

Size Widget::effectiveMaximumSize() const
{
    return maximumFor(sizeHint());
}

Size Widget::effectiveSizeHint() const
{
    // One query each: a layout answers from its cache, but a widget's own
    // sizeHint() can be dear, and every parent asks.
    const Size raw = sizeHint();
    Size hint = raw;
    if (hint.width < 0) hint.width = 0;
    if (hint.height < 0) hint.height = 0;
    const Size minimum = minimumFor(raw, minimumSizeHint());
    const Size maximum = maximumFor(raw);
    if (m_hPolicy == SizePolicy::Ignored) hint.width = minimum.width;
    if (m_vPolicy == SizePolicy::Ignored) hint.height = minimum.height;
    return Size(std::clamp(hint.width, minimum.width, std::max(minimum.width, maximum.width)),
                std::clamp(hint.height, minimum.height, std::max(minimum.height, maximum.height)));
}

// ---------------------------------------------------------------------
// Layout
// ---------------------------------------------------------------------

void Widget::setLayout(Layout* layout)
{
    m_layout.reset(layout);
    if (m_layout)
        m_layout->setParentWidget(this);
    updateGeometry();
}

void Widget::updateGeometry()
{
    // Sizes changed somewhere below; every ancestor's layout has to run
    // again, since a hint may have moved.
    for (Widget* w = this; w; w = w->m_parent) {
        w->m_layoutDirty = true;
        // Its cached hints included the one that moved.
        if (w->m_layout)
            w->m_layout->invalidate();
        if (w->m_isWindow)
            break;
    }
    // Laid out when it is next drawn; off the screen that waits for the
    // show, which asks for frames itself -- setVisible() and addChild()
    // come back here for the parent. A repaint's frame is enough: it lays
    // out before it paints (Window::frame()), and a layout that comes
    // undone inside it asks again for the frame after.
    if (!isVisible())
        return;
    if (Application* app = Application::instanceOrNull())
        app->requestRepaint();
}

void Widget::activateLayout()
{
    // Afresh: whatever the hints were when the parent placed this widget,
    // they are read again at its new size.
    if (m_layout) {
        m_layout->invalidate();
        m_layout->setGeometry(rect());
    }
    m_layoutDirty = false;
    for (Widget* child : m_children)
        child->relayoutIfNeeded();
}

void Widget::relayoutIfNeeded()
{
    // Placing the children may change what they ask for -- a child that
    // answers its new size with a new hint, from its resizeEvent() -- and
    // that marks this widget dirty again from inside its own pass. So
    // the flag is cleared before the pass rather than after it, and the
    // pass runs again until it settles; clearing it afterwards would throw
    // the change away until something else happened to move. The cap is
    // for two rules that cannot agree: they cost a few passes rather than
    // the frame, and the next frame tries again.
    for (int pass = 0; m_layoutDirty && pass < kLayoutSettlePasses; ++pass) {
        m_layoutDirty = false;
        if (m_layout) {
            m_layout->invalidate();
            m_layout->setGeometry(rect());
        } else {
            arrangeChildren();
        }
    }
    for (Widget* child : m_children)
        child->relayoutIfNeeded();
}

void Widget::arrangeChildren() {}

// ---------------------------------------------------------------------
// Visibility
// ---------------------------------------------------------------------

bool Widget::isVisible() const
{
    for (const Widget* w = this; w; w = w->m_parent) {
        if (!w->m_visible)
            return false;
        if (w->m_isWindow)
            return true;
    }
    // Not in a window: hidden.
    return false;
}

void Widget::setVisible(bool visible)
{
    if (m_visible == visible)
        return;
    m_visible = visible;
    if (m_parent)
        m_parent->updateGeometry();
    else
        updateGeometry();
    applyShowState(isVisible());
    if (!visible) {
        if (Application* app = Application::instanceOrNull())
            app->widgetHidden(this);
    }
}

void Widget::applyShowState(bool nowVisible)
{
    if (nowVisible)
        showEvent();
    else
        hideEvent();
    for (Widget* child : m_children) {
        if (child->m_visible)
            child->applyShowState(nowVisible);
    }
}

bool Widget::isEnabled() const
{
    for (const Widget* w = this; w; w = w->m_parent) {
        if (!w->m_enabled)
            return false;
        if (w->m_isWindow)
            break;
    }
    return true;
}

void Widget::setEnabled(bool enabled)
{
    if (m_enabled == enabled)
        return;
    m_enabled = enabled;
    enabledChangeEvent();
    update();
}

void Widget::update()
{
    // A widget off the screen has nothing to show for a frame.
    if (!isVisible())
        return;
    if (Application* app = Application::instanceOrNull())
        app->requestRepaint();
}

// ---------------------------------------------------------------------
// Interaction
// ---------------------------------------------------------------------

void Widget::setCursor(CursorShape cursor)
{
    m_cursor = cursor;
    m_hasCursor = true;
}

void Widget::grabMouse()
{
    if (m_window)
        m_window->setMouseGrab(this);
}

void Widget::releaseMouse()
{
    if (m_window && m_window->mouseGrab() == this)
        m_window->setMouseGrab(nullptr);
}

// ---------------------------------------------------------------------
// The frame
// ---------------------------------------------------------------------

void Widget::render(Painter& painter)
{
    if (!m_visible)
        return;
    if (m_geometry.width <= 0 || m_geometry.height <= 0)
        return;

    paintEvent(painter);

    for (Widget* child : m_children) {
        if (!child->m_visible || child->m_geometry.width <= 0 || child->m_geometry.height <= 0)
            continue;
        painter.save();
        painter.translate(static_cast<float>(child->m_geometry.x),
                          static_cast<float>(child->m_geometry.y));
        // Children are clipped to their own rectangle.
        painter.setClipRect(RectF(0, 0, static_cast<float>(child->m_geometry.width),
                                  static_cast<float>(child->m_geometry.height)));
        child->render(painter);
        painter.restore();
    }

    paintOverlay(painter);
}

Widget* Widget::childAt(const Point& pos) const
{
    // Topmost sibling first: later children are painted over earlier
    // ones.
    for (auto it = m_children.rbegin(); it != m_children.rend(); ++it) {
        Widget* child = *it;
        if (!child->m_visible || child->m_transparentForMouse)
            continue;
        if (!child->m_geometry.contains(pos))
            continue;
        return child->childAt(pos - child->pos());
    }
    return const_cast<Widget*>(this);
}

// Each dispatcher offers the event to the widget, then to its ancestors
// while it is left unaccepted. Two details of it are easy to lose:
//   * the position is re-derived from the one the event arrived with at
//     every step. mapTo() already answers in the ancestor's coordinates,
//     so adding it to the position of the step before would fold in the
//     offsets of everything below it a second time;
//   * a disabled widget does not see the event and does not stop it
//     either: the event carries on at the parent.
void Widget::dispatchMousePress(MouseEvent& e)
{
    const Point start = e.pos;
    for (Widget* w = this; w; w = w->m_parent) {
        e.accepted = w->isEnabled();
        e.pos = w == this ? start : start + mapTo(w, Point(0, 0));
        if (w->isEnabled())
            w->mousePressEvent(e);
        if (e.accepted || w->m_isWindow)
            return;
    }
}

void Widget::dispatchMouseRelease(MouseEvent& e)
{
    const Point start = e.pos;
    for (Widget* w = this; w; w = w->m_parent) {
        e.accepted = w->isEnabled();
        e.pos = w == this ? start : start + mapTo(w, Point(0, 0));
        if (w->isEnabled())
            w->mouseReleaseEvent(e);
        if (e.accepted || w->m_isWindow)
            return;
    }
}

void Widget::dispatchMouseMove(MouseEvent& e)
{
    e.accepted = true;
    if (isEnabled())
        mouseMoveEvent(e);
}

void Widget::dispatchMouseDoubleClick(MouseEvent& e)
{
    const Point start = e.pos;
    for (Widget* w = this; w; w = w->m_parent) {
        e.accepted = w->isEnabled();
        e.pos = w == this ? start : start + mapTo(w, Point(0, 0));
        if (w->isEnabled())
            w->mouseDoubleClickEvent(e);
        if (e.accepted || w->m_isWindow)
            return;
    }
}

void Widget::dispatchEnter(const Point& pos)
{
    enterEvent(pos);
}

void Widget::dispatchLeave()
{
    leaveEvent();
}

void Widget::dispatchWheel(WheelEvent& e)
{
    const Point start = e.pos;
    for (Widget* w = this; w; w = w->m_parent) {
        e.accepted = false;
        e.pos = w == this ? start : start + mapTo(w, Point(0, 0));
        // A disabled part of a page still scrolls with it.
        w->wheelEvent(e);
        if (e.accepted || w->m_isWindow)
            return;
    }
}

// ---------------------------------------------------------------------
// Default handlers
// ---------------------------------------------------------------------

void Widget::paintEvent(Painter&) {}
void Widget::paintOverlay(Painter&) {}
void Widget::resizeEvent(const Size&, const Size&) {}
void Widget::moveEvent() {}
void Widget::showEvent() {}
void Widget::hideEvent() {}
void Widget::mousePressEvent(MouseEvent& e) { e.ignore(); }
void Widget::mouseReleaseEvent(MouseEvent& e) { e.ignore(); }
void Widget::mouseMoveEvent(MouseEvent& e) { e.ignore(); }
// A press by default, which is what keeps a widget that only handles
// presses -- every Button -- from losing the second click of a fast pair.
void Widget::mouseDoubleClickEvent(MouseEvent& e) { mousePressEvent(e); }
void Widget::enterEvent(const Point&) {}
void Widget::leaveEvent() {}
void Widget::enabledChangeEvent() {}
void Widget::wheelEvent(WheelEvent& e) { e.ignore(); }
void Widget::onThemeChanged() { update(); }

} // namespace nibbler
