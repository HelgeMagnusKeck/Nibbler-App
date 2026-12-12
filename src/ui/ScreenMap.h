#pragma once

#include "core/Geometry.h"

#include <vector>

namespace nibbler {

// How a desktop measured in the operating system's own pixels maps onto
// the logical units the widgets are laid out in, monitor by monitor.
//
// Windows hands a per-monitor-aware process physical pixels for
// everything -- window positions and sizes, the mouse, the monitors -- and
// leaves the scaling the user picked (125 %, 150 % ...) to the
// application. This is the conversion: each monitor keeps its native
// top-left corner and its area shrinks by its own scale.
// A position then means the same spot whichever monitor the main window
// happens to be on, which one desktop-wide factor could not give -- saved
// window positions stay where they were. The price is gaps between the
// logical rectangles of monitors at different scales; a point in a gap
// belongs to the nearest monitor.
//
// Pure arithmetic, so it can be tested without a display.
class ScreenMap
{
public:
    struct Monitor {
        RectF native;        // the whole monitor, in native pixels
        RectF nativeWork;    // its work area: the monitor less the taskbar
        float scale = 1.0f;  // native pixels per logical unit
        const void* handle = nullptr;  // GLFW's own monitor, carried along
    };

    void setMonitors(std::vector<Monitor> monitors);
    const std::vector<Monitor>& monitors() const { return m_monitors; }

    // A point on the desktop, from one space to the other. With no
    // monitors, both are the identity.
    PointF toLogical(const PointF& native) const;
    PointF toNative(const PointF& logical) const;

    // The scale of the monitor a point is on, or nearest to.
    float scaleAtNative(const PointF& native) const;
    float scaleAtLogical(const PointF& logical) const;

    // A monitor, and its work area, in logical units.
    static RectF logicalRect(const Monitor& monitor);
    static RectF logicalWorkRect(const Monitor& monitor);

private:
    const Monitor* atNative(const PointF& point) const;
    const Monitor* atLogical(const PointF& point) const;

    std::vector<Monitor> m_monitors;
};

} // namespace nibbler
