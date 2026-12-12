#include "BoxPainter.h"

#include "ui/Painter.h"

#include <algorithm>

namespace nibbler::BoxPainter {

namespace {

constexpr float kPi = 3.14159265358979f;

// What ImGui's anti-aliased fill asks of an outline. The fill lays its
// fringe over the outline by moving each point in along the bisector of
// its corner -- half a fringe over the cosine of half the turn there --
// and lays its own triangles on the points so moved. Every edge's inner
// copy comes out shorter than the edge by half a fringe times the tangent
// of half the turn at each end, and an edge shorter than that comes out
// reversed: the inner outline folds over itself, and the triangles laid
// on it cover some pixels twice, which a translucent fill shows. The
// fringe is a device pixel, a logical one at most (_FringeScale is one
// over the framebuffer scale), so the limits below are worked for a whole
// pixel, which serves every display, and each is rounded up from the
// exact figure, clear of float rounding. Only an outline less than a
// fringe across has no room for it, whatever its corners: the inner copies
// of its two sides cross. That holds but for float rounding where an arc
// of several hundred pixels meets a short straight edge, thousands of
// pixels out: the outline turns there by less than rounding moves its
// points, and can fold by a hair -- some hundred-thousandths of a pixel
// covered twice.
//
// How far each limit below moves the outline is measured from the box
// asked for, its corners true quarter circles. The chords arc() traces lie
// inside those by up to r (1 - cos 15), 0.034 r, besides.

// A radius this small is a square corner: arc() puts a single point at its
// centre.
constexpr float kSquare = 0.01f;

// The smallest radius traced round. arc() gives every radius under 3 three
// segments, each turning 30 degrees: chords of 2r sin 15 whose inner copies
// are tan 15 shorter, so the arc folds below r = 1 / (2 cos 15) = 0.518 --
// below 0.573 where it meets another arc and gives up its end point, the
// corner before then turning by up to 36 degrees. A corner rounded by less
// is traced square, which moves its outline by 0.414 r at most -- a
// quarter of a pixel.
constexpr float kMinRound = 0.6f;

// The least straight edge left between a round corner and a square one:
// the square corner's turn takes half a fringe off its inner copy, and the
// turn into the arc at most another tan 7.5 / 2, 0.566 together. A round
// corner nearer than that is made smaller, which moves its outline by
// 0.414 of what it gives up -- a quarter of a pixel at most -- or square,
// should that take it under kMinRound. Only a corner rounded by less than
// the two together, 1.2, can be squared so, and its outline then moves by
// 0.414 r: half a pixel at most.
constexpr float kMinBesideSquare = 0.6f;

// The least straight edge left between two round corners, the turns into
// whose arcs take tan 7.5 = 0.132 off its inner copy at most. With less,
// the two arcs meet, and the first gives up its end point to the second's
// start, never more than this far along, which moves the outline by under
// a twentieth of a pixel. Where arcs meet exactly -- a capsule's ends, a
// disc, radii clamped to fit -- the two are the same point but for float
// rounding: cos and sin are not exact at a right angle, nor is
// (right - r) + r always right. The edge a rounding error long between
// them points wherever the rounding sent it, and ImGui normalises it all
// the same, throwing the fringe at both its ends wide.
constexpr float kMinBetweenRound = 0.2f;

// Clamps the radii so that adjacent corners on the same edge can never
// claim more than that edge's length between them -- otherwise the arcs
// overlap and the outline self-intersects on small widgets -- and so that
// none is below nought, which would set its corner's point outside the
// rect and let the corners beside it claim more than their edges.
BoxRadii clampToRect(const RectF& rect, BoxRadii radii)
{
    radii.topLeft = std::max(radii.topLeft, 0.0f);
    radii.topRight = std::max(radii.topRight, 0.0f);
    radii.bottomRight = std::max(radii.bottomRight, 0.0f);
    radii.bottomLeft = std::max(radii.bottomLeft, 0.0f);

    const auto limit = [](float& a, float& b, float extent) {
        const float total = a + b;
        if (total > extent && total > 0) {
            const float scale = extent / total;
            a *= scale;
            b *= scale;
        }
    };

    limit(radii.topLeft, radii.topRight, rect.width);
    limit(radii.bottomLeft, radii.bottomRight, rect.width);
    limit(radii.topLeft, radii.bottomLeft, rect.height);
    limit(radii.topRight, radii.bottomRight, rect.height);

    return radii;
}

// The radii path() traces `rect` with: clamped to it, every corner too
// small to keep round made square, and every round corner beside a square
// one made small enough to leave their side kMinBesideSquare of straight
// edge.
BoxRadii tracedRadii(const RectF& rect, const BoxRadii& radii)
{
    BoxRadii r = clampToRect(rect, radii);
    for (float* radius : { &r.topLeft, &r.topRight, &r.bottomRight, &r.bottomLeft }) {
        if (*radius > kSquare && *radius < kMinRound)
            *radius = 0.0f;
    }
    const auto leaveStraight = [](float& radius, float other, float extent) {
        if (radius < kMinRound || other > kSquare)
            return;
        radius = std::min(radius, extent - other - kMinBesideSquare);
        if (radius < kMinRound)
            radius = 0.0f;
    };
    leaveStraight(r.topLeft, r.topRight, rect.width);
    leaveStraight(r.topLeft, r.bottomLeft, rect.height);
    leaveStraight(r.topRight, r.topLeft, rect.width);
    leaveStraight(r.topRight, r.bottomRight, rect.height);
    leaveStraight(r.bottomRight, r.bottomLeft, rect.width);
    leaveStraight(r.bottomRight, r.topRight, rect.height);
    leaveStraight(r.bottomLeft, r.bottomRight, rect.width);
    leaveStraight(r.bottomLeft, r.topLeft, rect.height);
    return r;
}

// Whether the corners of radii `a` and `b`, as tracedRadii() leaves them,
// meet on a side `extent` long: both round, with less than
// kMinBetweenRound of straight edge between them.
bool meet(float a, float b, float extent)
{
    return a >= kMinRound && b >= kMinRound && extent - a - b < kMinBetweenRound;
}

// How many segments arc() divides a quarter arc of `radius` into.
int arcSegments(float radius)
{
    return std::max(3, static_cast<int>(radius / 1.5f) + 2);
}

// How many points arc() appends for a corner of `radius`.
int arcPoints(float radius)
{
    return radius <= kSquare ? 1 : arcSegments(radius) + 1;
}

// Appends a quarter arc about `centre` from `startDeg` sweeping 90
// degrees clockwise (screen coordinates), including the end point.
void arc(std::vector<PointF>& out, const PointF& centre, float radius, float startDeg)
{
    if (radius <= kSquare) {
        out.push_back(centre);
        return;
    }
    const int segments = arcSegments(radius);
    for (int i = 0; i <= segments; ++i) {
        const float a = (startDeg + 90.0f * i / segments) * kPi / 180.0f;
        out.emplace_back(centre.x + radius * std::cos(a), centre.y + radius * std::sin(a));
    }
}

} // namespace

std::vector<PointF> path(const RectF& rect, const BoxRadii& radii)
{
    std::vector<PointF> result;
    if (rect.isEmpty())
        return result;

    if (radii.isNull()) {
        result = { { rect.left(), rect.top() }, { rect.right(), rect.top() },
                   { rect.right(), rect.bottom() }, { rect.left(), rect.bottom() } };
        return result;
    }

    const BoxRadii r = tracedRadii(rect, radii);
    // Room for every point at once: growing the vector point by point
    // costs more than tracing the arcs.
    result.reserve(arcPoints(r.topLeft) + arcPoints(r.topRight) + arcPoints(r.bottomRight)
                   + arcPoints(r.bottomLeft));

    // Clockwise from the top-left corner, in screen coordinates: the
    // arc angles run 180 -> 270 (top-left), 270 -> 360 (top-right),
    // 0 -> 90 (bottom-right), 90 -> 180 (bottom-left). An arc that meets
    // the next gives up its end point to the next one's start.
    arc(result, { rect.left() + r.topLeft, rect.top() + r.topLeft }, r.topLeft, 180.0f);
    if (meet(r.topLeft, r.topRight, rect.width))
        result.pop_back();
    arc(result, { rect.right() - r.topRight, rect.top() + r.topRight }, r.topRight, 270.0f);
    if (meet(r.topRight, r.bottomRight, rect.height))
        result.pop_back();
    arc(result, { rect.right() - r.bottomRight, rect.bottom() - r.bottomRight }, r.bottomRight, 0.0f);
    if (meet(r.bottomRight, r.bottomLeft, rect.width))
        result.pop_back();
    arc(result, { rect.left() + r.bottomLeft, rect.bottom() - r.bottomLeft }, r.bottomLeft, 90.0f);
    if (meet(r.bottomLeft, r.topLeft, rect.height))
        result.pop_back();
    return result;
}

void paint(Painter& painter, const RectF& rect, const Color& background, const BoxRadii& radii)
{
    if (rect.isEmpty() || !background.isValid() || background.a == 0)
        return;

    painter.save();
    if (radii.isNull()) {
        painter.fillRect(rect, background);
    } else {
        // Traced here rather than drawn as ImGui's rounded rect, which
        // keeps every radius a pixel short of half the rect and would
        // flatten a capsule's ends. path() leaves the outline convex and
        // its fringe room not to fold, so it is fanned rather than
        // ear-clipped.
        const BoxRadii r = clampToRect(rect, radii);
        painter.fillConvexPolygon(path(rect, radii), background);
        // Ground for subpixel text, its corners taken at the largest.
        painter.noteOpaqueGround(rect, background,
                                 std::max({ r.topLeft, r.topRight, r.bottomRight, r.bottomLeft }));
    }
    painter.restore();
}

} // namespace nibbler::BoxPainter
