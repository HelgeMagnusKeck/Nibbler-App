#define NIBBLER_TEST_SUITE "TestScreenMap"
#include "NibblerTest.h"

#include "ui/ScreenMap.h"

#include <cmath>
#include <ostream>

using namespace nibbler;

// How Windows' native pixels map onto logical units, monitor by monitor:
// each monitor keeps its native corner and shrinks by its own scale. The
// laptop this was written on -- a 2560x1440 panel at 150 % -- with an
// external monitor at 100 % beside it is the case that matters.

namespace nibbler {

inline std::ostream& operator<<(std::ostream& stream, const PointF& point)
{
    return stream << "PointF(" << point.x << ", " << point.y << ')';
}

} // namespace nibbler

namespace {

bool near(const PointF& a, const PointF& b)
{
    return std::fabs(a.x - b.x) < 0.01f && std::fabs(a.y - b.y) < 0.01f;
}

bool near(const RectF& a, const RectF& b)
{
    return near(PointF(a.x, a.y), PointF(b.x, b.y))
        && near(PointF(a.width, a.height), PointF(b.width, b.height));
}

ScreenMap::Monitor monitor(float x, float y, float w, float h, float scale)
{
    ScreenMap::Monitor m;
    m.native = RectF(x, y, w, h);
    m.nativeWork = m.native;
    m.scale = scale;
    return m;
}

// The laptop at 150 %, an external monitor at 100 % to its right.
ScreenMap laptopAndExternal()
{
    ScreenMap map;
    map.setMonitors({ monitor(0, 0, 2560, 1440, 1.5f), monitor(2560, 0, 1920, 1080, 1.0f) });
    return map;
}

} // namespace

NIBBLER_TEST_CASE(withoutMonitorsBothWaysAreTheIdentity)
{
    const ScreenMap map;
    NIBBLER_VERIFY(near(map.toLogical(PointF(1234, 567)), PointF(1234, 567)));
    NIBBLER_VERIFY(near(map.toNative(PointF(1234, 567)), PointF(1234, 567)));
    NIBBLER_COMPARE(map.scaleAtLogical(PointF(0, 0)), 1.0f);
}

NIBBLER_TEST_CASE(oneMonitorScalesAboutItsCorner)
{
    ScreenMap map;
    map.setMonitors({ monitor(0, 0, 2560, 1440, 1.5f) });
    NIBBLER_VERIFY(near(map.toLogical(PointF(1500, 900)), PointF(1000, 600)));
    NIBBLER_VERIFY(near(map.toNative(PointF(1000, 600)), PointF(1500, 900)));
    NIBBLER_VERIFY(near(ScreenMap::logicalRect(map.monitors().front()),
                      RectF(0, 0, 2560.0f / 1.5f, 960)));
}

NIBBLER_TEST_CASE(theWorkAreaMapsWithinItsMonitor)
{
    // The taskbar along the top: the work area starts 72 px down.
    ScreenMap::Monitor m = monitor(0, 0, 2560, 1440, 1.5f);
    m.nativeWork = RectF(0, 72, 2560, 1368);
    NIBBLER_VERIFY(near(ScreenMap::logicalWorkRect(m), RectF(0, 48, 2560.0f / 1.5f, 912)));

    // And on a monitor that does not start at the origin.
    ScreenMap::Monitor right = monitor(2560, 0, 2560, 1440, 1.25f);
    right.nativeWork = RectF(2560, 0, 2560, 1392);
    NIBBLER_VERIFY(near(ScreenMap::logicalWorkRect(right), RectF(2560, 0, 2048, 1113.6f)));
}

NIBBLER_TEST_CASE(eachMonitorKeepsItsNativeCorner)
{
    const ScreenMap map = laptopAndExternal();
    // The external monitor is at 100 %: its points stay as they are.
    NIBBLER_VERIFY(near(map.toLogical(PointF(3000, 500)), PointF(3000, 500)));
    NIBBLER_VERIFY(near(map.toNative(PointF(3000, 500)), PointF(3000, 500)));
    // The laptop's last column is two thirds of the way along it.
    NIBBLER_VERIFY(near(map.toLogical(PointF(2559, 9)), PointF(1706, 6)));
    NIBBLER_COMPARE(map.scaleAtNative(PointF(2559, 9)), 1.5f);
    // The shared edge belongs to the monitor that starts there.
    NIBBLER_COMPARE(map.scaleAtNative(PointF(2560, 9)), 1.0f);
}

NIBBLER_TEST_CASE(pointsGoThereAndBack)
{
    const ScreenMap map = laptopAndExternal();
    for (int x = 0; x < 4480; x += 97) {
        for (int y = 0; y < 1080; y += 89) {
            const PointF native(static_cast<float>(x), static_cast<float>(y));
            NIBBLER_VERIFY(near(map.toNative(map.toLogical(native)), native));
        }
    }
}

NIBBLER_TEST_CASE(aPointInAGapBelongsToTheNearestMonitor)
{
    // The laptop's logical width ends at 1706.7 and the external monitor
    // starts at 2560: 2000 lies between them, nearer the laptop.
    const ScreenMap map = laptopAndExternal();
    NIBBLER_COMPARE(map.scaleAtLogical(PointF(2000, 100)), 1.5f);
    NIBBLER_VERIFY(near(map.toNative(PointF(2000, 100)), PointF(3000, 150)));
    NIBBLER_COMPARE(map.scaleAtLogical(PointF(2400, 100)), 1.0f);
}

NIBBLER_TEST_CASE(monitorsLeftOfThePrimaryKeepTheirNegativeCorner)
{
    ScreenMap map;
    map.setMonitors({ monitor(0, 0, 2560, 1440, 1.5f), monitor(-1920, 0, 1920, 1080, 1.0f) });
    NIBBLER_VERIFY(near(map.toLogical(PointF(-100, 50)), PointF(-100, 50)));
    NIBBLER_VERIFY(near(map.toLogical(PointF(300, 150)), PointF(200, 100)));
    NIBBLER_VERIFY(near(ScreenMap::logicalRect(map.monitors()[1]), RectF(-1920, 0, 1920, 1080)));
}

NIBBLER_TEST_CASE(aScaleOfNothingCountsAsOne)
{
    // Some accessibility tools declare virtual monitors with no DPI at all.
    ScreenMap map;
    map.setMonitors({ monitor(0, 0, 1920, 1080, 0.0f) });
    NIBBLER_COMPARE(map.scaleAtLogical(PointF(10, 10)), 1.0f);
    NIBBLER_VERIFY(near(map.toLogical(PointF(800, 600)), PointF(800, 600)));
}
