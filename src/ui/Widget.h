#pragma once

#include "core/Geometry.h"
#include "core/Object.h"
#include "Event.h"
#include "Painter.h"

#include <memory>
#include <vector>

namespace nibbler {

class Layout;
class Window;

// How a widget wants to be sized along one axis.
enum class SizePolicy {
    Fixed,            // sizeHint() only
    Minimum,          // sizeHint() is the minimum; may grow
    Maximum,          // sizeHint() is the maximum; may shrink
    Preferred,        // sizeHint() preferred; may grow or shrink
    Expanding,        // like Preferred, and takes extra space first
    MinimumExpanding, // like Minimum, and takes extra space first
    Ignored,          // sizeHint() ignored; takes whatever it is given
};

// The retained widget everything on screen is drawn with.
//
// A widget has a parent, children, a rectangle in its parent's
// coordinates, a layout, and event hooks: paintEvent, the mouse events,
// enter and leave, show and hide, resize. The window at the root of the
// tree dispatches events from ImGui's input state and paints the tree
// into its draw list every frame; nothing here talks to ImGui directly.
//
// Ownership: a widget owns its children and deletes them with itself, so
// `new Thing(parent)` hands the new widget to its parent.
class Widget : public Object
{
public:
    explicit Widget(Widget* parent = nullptr);
    ~Widget() override;

    // ---- tree ----
    Widget* parentWidget() const { return m_parent; }
    void setParent(Widget* parent);
    const std::vector<Widget*>& children() const { return m_children; }
    // The top-level window this widget belongs to, or null when it is
    // not in one.
    Window* window() const;
    bool isWindow() const { return m_isWindow; }

    // ---- geometry, in the parent's coordinates ----
    const Rect& geometry() const { return m_geometry; }
    void setGeometry(const Rect& rect);
    void resize(int w, int h);
    Point pos() const { return m_geometry.topLeft(); }
    Size size() const { return m_geometry.size(); }
    int width() const { return m_geometry.width; }
    int height() const { return m_geometry.height; }
    int x() const { return m_geometry.x; }
    int y() const { return m_geometry.y; }
    // The widget's own rectangle: (0, 0, width, height).
    Rect rect() const { return Rect(0, 0, m_geometry.width, m_geometry.height); }

    Point mapToGlobal(const Point& p) const;
    Point mapFromGlobal(const Point& p) const;
    Point mapTo(const Widget* ancestor, const Point& p) const;

    // ---- size ----
    virtual Size sizeHint() const;
    virtual Size minimumSizeHint() const;
    // Whether the height the widget needs depends on the width it is given
    // -- text that wraps -- and that height at `width`. A layout gives
    // such a widget the height it asks for at the width it gets
    // (Layout::heightForWidth()). Neither, by default: a widget with a
    // layout answers for its layout, one without answers false and -1.
    virtual bool hasHeightForWidth() const;
    virtual int heightForWidth(int width) const;
    Size minimumSize() const { return m_minimumSize; }
    Size maximumSize() const { return m_maximumSize; }
    void setMinimumSize(int w, int h);
    void setFixedSize(int w, int h);
    void setFixedSize(const Size& s) { setFixedSize(s.width, s.height); }
    void setFixedHeight(int h);
    int minimumWidth() const { return m_minimumSize.width; }
    int minimumHeight() const { return m_minimumSize.height; }
    int maximumWidth() const { return m_maximumSize.width; }
    int maximumHeight() const { return m_maximumSize.height; }
    // No limit: the largest size a widget may be given.
    static constexpr int kSizeMax = 16777215;

    SizePolicy horizontalPolicy() const { return m_hPolicy; }
    SizePolicy verticalPolicy() const { return m_vPolicy; }
    void setSizePolicy(SizePolicy horizontal, SizePolicy vertical);

    // The size a layout should give the widget: the hint bounded by the
    // minimum and maximum, per policy. Implemented by the layout engine;
    // here so widgets not in a layout can be sized alike.
    Size effectiveMinimumSize() const;
    Size effectiveMaximumSize() const;
    Size effectiveSizeHint() const;

    // ---- layout ----
    Layout* layout() const { return m_layout.get(); }
    // Takes ownership. The layout arranges this widget's children.
    void setLayout(Layout* layout);
    // Marks the geometry as needing recalculation; the window re-lays
    // out before the next paint.
    void updateGeometry();
    // Runs the layout now, for callers that need positions before the
    // frame gets to it.
    void activateLayout();

    // ---- visibility and state ----
    bool isVisible() const;            // visible, and every ancestor visible
    bool isHidden() const { return !m_visible; }
    void setVisible(bool visible);
    void show() { setVisible(true); }
    void hide() { setVisible(false); }
    bool isEnabled() const;            // enabled, and every ancestor enabled
    void setEnabled(bool enabled);

    // Requests a repaint. Every widget repaints every frame anyway; the
    // request only wakes an idle loop for the frame that shows the change
    // (Application::requestRepaint()) -- and not for a widget off the
    // screen: showing it asks for its frames itself (setVisible(),
    // updateGeometry()).
    void update();

    // ---- interaction ----
    CursorShape cursor() const { return m_cursor; }
    void setCursor(CursorShape cursor);
    bool hasCursor() const { return m_hasCursor; }

    // Whether the widget hears mouse moves with no button down.
    void setMouseTracking(bool tracking) { m_mouseTracking = tracking; }
    bool hasMouseTracking() const { return m_mouseTracking; }

    // Directs every mouse event to this widget until releaseMouse().
    void grabMouse();
    void releaseMouse();

    // Left out when the window looks for the widget under the pointer, so
    // the press goes to what lies beneath it.
    void setAttributeTransparentForMouse(bool transparent) { m_transparentForMouse = transparent; }

    // ---- the frame ----
    // Paints this widget and its children. `painter` is set up in the
    // widget's coordinates.
    void render(Painter& painter);

    // Finds the deepest visible child at `pos` (in this widget's
    // coordinates) that takes the mouse, or this widget.
    Widget* childAt(const Point& pos) const;

    // Hooks the window calls; each dispatches to the virtual handlers.
    void dispatchMousePress(MouseEvent& e);
    void dispatchMouseRelease(MouseEvent& e);
    void dispatchMouseMove(MouseEvent& e);
    void dispatchMouseDoubleClick(MouseEvent& e);
    void dispatchEnter(const Point& pos);
    void dispatchLeave();
    // To this widget, then up its parents until one accepts it, the window
    // last. `e.pos` is in this widget's coordinates, and moved for each.
    void dispatchWheel(WheelEvent& e);

protected:
    virtual void paintEvent(Painter& painter);
    // Painted after the children, for chrome that sits over them.
    virtual void paintOverlay(Painter& painter);
    virtual void resizeEvent(const Size& oldSize, const Size& newSize);
    virtual void moveEvent();
    virtual void showEvent();
    virtual void hideEvent();
    virtual void mousePressEvent(MouseEvent& e);
    virtual void mouseReleaseEvent(MouseEvent& e);
    virtual void mouseMoveEvent(MouseEvent& e);
    virtual void mouseDoubleClickEvent(MouseEvent& e);
    virtual void enterEvent(const Point& pos);
    virtual void leaveEvent();
    virtual void enabledChangeEvent();
    // The default ignores it, for the parent to take.
    virtual void wheelEvent(WheelEvent& e);
    // The colour scheme changed. The default repaints.
    virtual void onThemeChanged();
    // Places the children of a widget without a layout, as the layout
    // places them for one that has one: when the widget has been resized
    // or a size below it has changed (updateGeometry()), before the
    // children are laid out in turn. Nothing by default.
    virtual void arrangeChildren();

    // For the window.
    friend class Window;
    friend class Application;
    void setIsWindow(bool isWindow) { m_isWindow = isWindow; }
    void setWindow(Window* window) { m_window = window; }
    void relayoutIfNeeded();
    void applyShowState(bool nowVisible);

private:
    // The policy-resolved minimum and maximum for a given hint pair, so
    // effectiveSizeHint() asks sizeHint() once rather than three times.
    Size minimumFor(const Size& hint, const Size& minimumHint) const;
    Size maximumFor(const Size& hint) const;
    void addChild(Widget* child);
    void removeChild(Widget* child);

    Widget* m_parent = nullptr;
    Window* m_window = nullptr;
    std::vector<Widget*> m_children;
    std::unique_ptr<Layout> m_layout;
    Rect m_geometry { 0, 0, 100, 30 };
    Size m_minimumSize { 0, 0 };
    Size m_maximumSize { kSizeMax, kSizeMax };
    SizePolicy m_hPolicy = SizePolicy::Preferred;
    SizePolicy m_vPolicy = SizePolicy::Preferred;
    CursorShape m_cursor = CursorShape::Arrow;
    bool m_isWindow = false;
    bool m_visible = true;
    bool m_enabled = true;
    bool m_hasCursor = false;
    bool m_mouseTracking = false;
    bool m_transparentForMouse = false;
    bool m_layoutDirty = true;
};

} // namespace nibbler
