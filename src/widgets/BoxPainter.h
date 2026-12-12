#pragma once

#include "core/Geometry.h"
#include "theme/Color.h"

#include <cmath>
#include <vector>

namespace nibbler {

class Painter;

// Per-corner radii, in logical pixels.
struct BoxRadii {
    float topLeft = 0;
    float topRight = 0;
    float bottomRight = 0;
    float bottomLeft = 0;

    static BoxRadii uniform(float radius) { return { radius, radius, radius, radius }; }

    bool isNull() const
    {
        return std::fabs(topLeft) < 1e-6f && std::fabs(topRight) < 1e-6f
            && std::fabs(bottomRight) < 1e-6f && std::fabs(bottomLeft) < 1e-6f;
    }
};

// Draws the rounded box a button sits on.
namespace BoxPainter {

// The outline of a box with the given per-corner radii, as a closed
// polygon: convex, clockwise on the screen, and traced so that ImGui's
// anti-aliased fill can fan it without its fringe folding over -- a corner
// rounded by too little for the fringe comes out square, and two arcs that
// meet on a side share the point where they meet. Either way the outline
// stays within half a pixel of the box asked for.
std::vector<PointF> path(const RectF& rect, const BoxRadii& radii);

// Fills `rect` with `background`, its corners rounded by `radii`.
void paint(Painter& painter, const RectF& rect, const Color& background,
           const BoxRadii& radii = {});

} // namespace BoxPainter
} // namespace nibbler
