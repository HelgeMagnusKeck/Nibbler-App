#pragma once

#include "core/Geometry.h"
#include "theme/Color.h"

namespace nibbler {

class Painter;

// The surfaces Windows 11's controls stand on, drawn as WinUI draws them:
// a fill inside a one-pixel edge rather than under it. The fills and the
// edges are mostly washes, and a wash laid over another would come out
// darker or lighter than either is meant to be where they overlap.
namespace ControlPainter {

// A rounded box: `fill` inside a 1 px edge in `stroke`, the edge's bottom
// row in `bottomStroke` -- a control's raised look (ControlElevationBorder):
// the bottom edge darker on a light ground, lighter on a dark one. An
// invalid or transparent colour leaves its part out; with no edge at all
// the fill takes the whole box.
void paintBox(Painter& painter, const RectF& box, float radius, const Color& fill,
              const Color& stroke, const Color& bottomStroke = Color());

// The same for a disc as wide as `box` is high, centred in it.
void paintDisc(Painter& painter, const RectF& box, const Color& fill, const Color& stroke,
               const Color& bottomStroke = Color());

} // namespace ControlPainter
} // namespace nibbler
