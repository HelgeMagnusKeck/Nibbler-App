#include "ControlPainter.h"

#include "BoxPainter.h"
#include "ui/Painter.h"

#include <algorithm>

namespace nibbler::ControlPainter {

namespace {

bool shows(const Color& color)
{
    return color.isValid() && color.a > 0;
}

// Runs `draw` twice, cut to all of `box` but its bottom pixel row and then
// to that row alone, with the colour for each: an edge in two colours
// that never overlap.
template <typename Draw>
void inTwoBands(Painter& painter, const RectF& box, const Color& upper, const Color& lower,
                Draw draw)
{
    const float split = box.bottom() - 1.0f;
    painter.save();
    painter.setClipRect(RectF(box.x - 1.0f, box.y - 1.0f, box.width + 2.0f, split - box.y + 1.0f));
    draw(upper);
    painter.restore();
    painter.save();
    painter.setClipRect(RectF(box.x - 1.0f, split, box.width + 2.0f, 2.0f));
    draw(lower);
    painter.restore();
}

} // namespace

void paintBox(Painter& painter, const RectF& box, float radius, const Color& fill,
              const Color& stroke, const Color& bottomStroke)
{
    if (box.isEmpty())
        return;
    const bool edged = shows(stroke) || shows(bottomStroke);
    const RectF inner = edged ? box.adjusted(1.0f, 1.0f, -1.0f, -1.0f) : box;
    if (shows(fill))
        BoxPainter::paint(painter, inner,
                          fill, BoxRadii::uniform(std::max(0.0f, edged ? radius - 1.0f : radius)));
    if (!edged)
        return;
    const Color lower = bottomStroke.isValid() ? bottomStroke : stroke;
    // ImGui lays a one-pixel outline half a pixel in from the box it is
    // given, so the edge covers the box's outermost pixels; its corners,
    // half a pixel less round, then share their centres with the fill's.
    inTwoBands(painter, box, stroke, lower, [&](const Color& color) {
        if (!shows(color))
            return;
        painter.setPen(Pen(color, 1.0f));
        painter.drawRoundedRect(box, std::max(0.0f, radius - 0.5f), RoundAll);
    });
}

void paintDisc(Painter& painter, const RectF& box, const Color& fill, const Color& stroke,
               const Color& bottomStroke)
{
    if (box.isEmpty())
        return;
    const float radius = std::min(box.width, box.height) / 2.0f;
    const PointF centre = box.center();
    const bool edged = shows(stroke) || shows(bottomStroke);
    if (shows(fill))
        painter.fillCircle(centre, edged ? radius - 1.0f : radius, fill);
    if (!edged)
        return;
    const Color lower = bottomStroke.isValid() ? bottomStroke : stroke;
    const RectF square(centre.x - radius, centre.y - radius, 2.0f * radius, 2.0f * radius);
    inTwoBands(painter, square, stroke, lower, [&](const Color& color) {
        painter.drawCircle(centre, radius - 0.5f, color, 1.0f);
    });
}

} // namespace nibbler::ControlPainter
