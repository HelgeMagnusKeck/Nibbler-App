#pragma once

#include "core/Geometry.h"

namespace nibbler {

// Works out where the tray icon's flyout goes, as Windows 11 places its
// own flyouts: over the taskbar, a margin clear of it, beside the icon it
// belongs to, and never past the work area's edges.
//
// A pure function over plain rectangles, all in one space -- the native
// pixels Windows reports the icon and the monitors in -- so the cases can
// be tested without a taskbar: one at the bottom (Windows 11's own), one
// on another edge, one that hides itself, an icon near a corner.
namespace FlyoutPlacement {

// The edge of the monitor the taskbar is on.
enum class Edge { Bottom, Top, Left, Right };

// Where the work area leaves the monitor room for the taskbar. A taskbar
// that hides itself leaves none, and the side of the monitor the icon is
// nearest to is taken; the bottom without one.
Edge taskbarEdge(const RectF& monitor, const RectF& work, const RectF& anchor);

// The flyout's top-left corner for a flyout of `size` that belongs to the
// icon at `anchor`, on the monitor `monitor` with the work area `work`.
//
// Over a taskbar at the bottom, the flyout stands `margin` above the work
// area's bottom -- or above the icon, where the taskbar hides itself --
// centred on the icon across, and kept `margin` inside the work area's
// sides. On the other edges, the same, turned. A flyout larger than the
// work area keeps its top-left corner on it.
PointF place(const RectF& anchor, const RectF& monitor, const RectF& work, float width,
             float height, float margin);

} // namespace FlyoutPlacement
} // namespace nibbler
