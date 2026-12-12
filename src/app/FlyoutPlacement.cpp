#include "FlyoutPlacement.h"

#include <algorithm>

namespace nibbler::FlyoutPlacement {

namespace {

// `start` kept between `low` and `high - length`; at `low` where the
// length does not fit.
float clampSpan(float start, float length, float low, float high)
{
    return std::max(low, std::min(start, high - length));
}

} // namespace

Edge taskbarEdge(const RectF& monitor, const RectF& work, const RectF& anchor)
{
    if (work.bottom() < monitor.bottom())
        return Edge::Bottom;
    if (work.top() > monitor.top())
        return Edge::Top;
    if (work.left() > monitor.left())
        return Edge::Left;
    if (work.right() < monitor.right())
        return Edge::Right;

    // A taskbar that hides itself: the edge the icon is nearest to, the
    // bottom where it is as near to two.
    const PointF centre = anchor.center();
    const float toBottom = monitor.bottom() - centre.y;
    const float toTop = centre.y - monitor.top();
    const float toLeft = centre.x - monitor.left();
    const float toRight = monitor.right() - centre.x;
    const float nearest = std::min(std::min(toBottom, toTop), std::min(toLeft, toRight));
    if (nearest == toBottom)
        return Edge::Bottom;
    if (nearest == toTop)
        return Edge::Top;
    if (nearest == toLeft)
        return Edge::Left;
    return Edge::Right;
}

PointF place(const RectF& anchor, const RectF& monitor, const RectF& work, float width,
             float height, float margin)
{
    const PointF centre = anchor.center();
    const float left = work.left() + margin;
    const float top = work.top() + margin;
    const float right = work.right() - margin;
    const float bottom = work.bottom() - margin;

    PointF pos;
    switch (taskbarEdge(monitor, work, anchor)) {
    case Edge::Bottom:
        pos.x = centre.x - width / 2.0f;
        pos.y = std::min(work.bottom(), anchor.top()) - margin - height;
        break;
    case Edge::Top:
        pos.x = centre.x - width / 2.0f;
        pos.y = std::max(work.top(), anchor.bottom()) + margin;
        break;
    case Edge::Left:
        pos.x = std::max(work.left(), anchor.right()) + margin;
        pos.y = centre.y - height / 2.0f;
        break;
    case Edge::Right:
        pos.x = std::min(work.right(), anchor.left()) - margin - width;
        pos.y = centre.y - height / 2.0f;
        break;
    }
    pos.x = clampSpan(pos.x, width, left, right);
    pos.y = clampSpan(pos.y, height, top, bottom);
    return pos;
}

} // namespace nibbler::FlyoutPlacement
