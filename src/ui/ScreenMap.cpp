#include "ScreenMap.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace nibbler {

namespace {

// How far a point lies outside a rectangle; zero inside it.
float distanceTo(const RectF& rect, const PointF& point)
{
    const float dx = std::max({ rect.x - point.x, 0.0f, point.x - rect.right() });
    const float dy = std::max({ rect.y - point.y, 0.0f, point.y - rect.bottom() });
    return std::sqrt(dx * dx + dy * dy);
}

// The monitor whose rectangle -- as `rectOf` gives it -- holds the point,
// or else the one nearest to it.
template <typename RectOf>
const ScreenMap::Monitor* find(const std::vector<ScreenMap::Monitor>& monitors,
                               const PointF& point, RectOf rectOf)
{
    const ScreenMap::Monitor* nearest = nullptr;
    float best = std::numeric_limits<float>::max();
    for (const ScreenMap::Monitor& monitor : monitors) {
        const RectF rect = rectOf(monitor);
        if (rect.contains(point))
            return &monitor;
        const float distance = distanceTo(rect, point);
        if (distance < best) {
            best = distance;
            nearest = &monitor;
        }
    }
    return nearest;
}

float usableScale(float scale)
{
    return scale > 0.0f ? scale : 1.0f;
}

} // namespace

void ScreenMap::setMonitors(std::vector<Monitor> monitors)
{
    for (Monitor& monitor : monitors)
        monitor.scale = usableScale(monitor.scale);
    m_monitors = std::move(monitors);
}

const ScreenMap::Monitor* ScreenMap::atNative(const PointF& point) const
{
    return find(m_monitors, point, [](const Monitor& monitor) { return monitor.native; });
}

const ScreenMap::Monitor* ScreenMap::atLogical(const PointF& point) const
{
    return find(m_monitors, point, [](const Monitor& monitor) { return logicalRect(monitor); });
}

PointF ScreenMap::toLogical(const PointF& native) const
{
    const Monitor* monitor = atNative(native);
    if (!monitor)
        return native;
    const PointF origin(monitor->native.x, monitor->native.y);
    return origin + (native - origin) * (1.0f / monitor->scale);
}

PointF ScreenMap::toNative(const PointF& logical) const
{
    const Monitor* monitor = atLogical(logical);
    if (!monitor)
        return logical;
    const PointF origin(monitor->native.x, monitor->native.y);
    return origin + (logical - origin) * monitor->scale;
}

float ScreenMap::scaleAtNative(const PointF& native) const
{
    const Monitor* monitor = atNative(native);
    return monitor ? monitor->scale : 1.0f;
}

float ScreenMap::scaleAtLogical(const PointF& logical) const
{
    const Monitor* monitor = atLogical(logical);
    return monitor ? monitor->scale : 1.0f;
}

RectF ScreenMap::logicalRect(const Monitor& monitor)
{
    const float scale = usableScale(monitor.scale);
    return RectF(monitor.native.x, monitor.native.y, monitor.native.width / scale,
                 monitor.native.height / scale);
}

RectF ScreenMap::logicalWorkRect(const Monitor& monitor)
{
    const float scale = usableScale(monitor.scale);
    const RectF& work = monitor.nativeWork;
    return RectF(monitor.native.x + (work.x - monitor.native.x) / scale,
                 monitor.native.y + (work.y - monitor.native.y) / scale, work.width / scale,
                 work.height / scale);
}

} // namespace nibbler
