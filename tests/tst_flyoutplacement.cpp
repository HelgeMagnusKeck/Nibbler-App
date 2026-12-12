#define NIBBLER_TEST_SUITE "TestFlyoutPlacement"
#include "NibblerTest.h"

#include "app/FlyoutPlacement.h"
#include "app/TrayFlyout.h"

#include <ostream>

using namespace nibbler;

// Where the tray icon's flyout goes: over the taskbar, a margin clear of
// it, beside the icon, never past the work area. All in native pixels, as
// Windows reports the icon and the monitors.

namespace nibbler {

inline std::ostream& operator<<(std::ostream& stream, const PointF& point)
{
    return stream << "PointF(" << point.x << ", " << point.y << ')';
}

inline std::ostream& operator<<(std::ostream& stream, FlyoutPlacement::Edge edge)
{
    switch (edge) {
    case FlyoutPlacement::Edge::Bottom: return stream << "Bottom";
    case FlyoutPlacement::Edge::Top: return stream << "Top";
    case FlyoutPlacement::Edge::Left: return stream << "Left";
    case FlyoutPlacement::Edge::Right: return stream << "Right";
    }
    return stream;
}

inline bool operator==(const PointF& a, const PointF& b)
{
    return a.x == b.x && a.y == b.y;
}

} // namespace nibbler

namespace {

using FlyoutPlacement::Edge;

// A 2560x1600 display with Windows 11's taskbar, 72 pixels high at 150 %,
// along its bottom.
const RectF kMonitor(0, 0, 2560, 1600);
const RectF kWorkOverBottomBar(0, 0, 2560, 1528);
// An icon in the notification area, near the clock.
const RectF kIcon(2300, 1540, 48, 48);

constexpr float kWidth = 540;
constexpr float kHeight = 600;
constexpr float kMargin = 18;

} // namespace

NIBBLER_TEST_CASE(theTaskbarsEdgeIsWhereTheWorkAreaLeavesRoom)
{
    NIBBLER_COMPARE(FlyoutPlacement::taskbarEdge(kMonitor, kWorkOverBottomBar, kIcon),
                    Edge::Bottom);
    NIBBLER_COMPARE(FlyoutPlacement::taskbarEdge(kMonitor, RectF(0, 72, 2560, 1528),
                                                 RectF(2300, 12, 48, 48)),
                    Edge::Top);
    NIBBLER_COMPARE(FlyoutPlacement::taskbarEdge(kMonitor, RectF(90, 0, 2470, 1600),
                                                 RectF(20, 1500, 48, 48)),
                    Edge::Left);
    NIBBLER_COMPARE(FlyoutPlacement::taskbarEdge(kMonitor, RectF(0, 0, 2470, 1600),
                                                 RectF(2490, 1500, 48, 48)),
                    Edge::Right);
}

NIBBLER_TEST_CASE(aTaskbarThatHidesItselfGoesByTheIcon)
{
    // The work area is the whole monitor; the icon, shown for the click,
    // is on the taskbar's edge.
    NIBBLER_COMPARE(FlyoutPlacement::taskbarEdge(kMonitor, kMonitor, kIcon), Edge::Bottom);
    NIBBLER_COMPARE(FlyoutPlacement::taskbarEdge(kMonitor, kMonitor, RectF(2300, 10, 48, 48)),
                    Edge::Top);
    NIBBLER_COMPARE(FlyoutPlacement::taskbarEdge(kMonitor, kMonitor, RectF(4, 800, 48, 48)),
                    Edge::Left);
}

NIBBLER_TEST_CASE(overTheTaskbarAtTheBottomCentredOnTheIcon)
{
    const PointF pos = FlyoutPlacement::place(RectF(1200, 1540, 48, 48), kMonitor,
                                              kWorkOverBottomBar, kWidth, kHeight, kMargin);
    // Centred across on the icon's centre, 1224.
    NIBBLER_COMPARE(pos.x, 1224.0f - kWidth / 2);
    // A margin above the work area's bottom.
    NIBBLER_COMPARE(pos.y, 1528.0f - kMargin - kHeight);
}

NIBBLER_TEST_CASE(nearTheCornerItKeepsAMarginFromTheEdge)
{
    // Centred on the icon it would run past the right edge.
    const PointF pos = FlyoutPlacement::place(kIcon, kMonitor, kWorkOverBottomBar, kWidth,
                                              kHeight, kMargin);
    NIBBLER_COMPARE(pos.x, 2560.0f - kMargin - kWidth);
    NIBBLER_COMPARE(pos.y, 1528.0f - kMargin - kHeight);

    // And past the left one, an icon at the far left.
    const PointF left = FlyoutPlacement::place(RectF(10, 1540, 48, 48), kMonitor,
                                               kWorkOverBottomBar, kWidth, kHeight, kMargin);
    NIBBLER_COMPARE(left.x, kMargin);
}

NIBBLER_TEST_CASE(onTheOtherEdgesTheSameTurned)
{
    const PointF top = FlyoutPlacement::place(RectF(1200, 12, 48, 48), kMonitor,
                                              RectF(0, 72, 2560, 1528), kWidth, kHeight, kMargin);
    NIBBLER_COMPARE(top.y, 72.0f + kMargin);
    NIBBLER_COMPARE(top.x, 1224.0f - kWidth / 2);

    const PointF left = FlyoutPlacement::place(RectF(20, 800, 48, 48), kMonitor,
                                               RectF(90, 0, 2470, 1600), kWidth, kHeight, kMargin);
    NIBBLER_COMPARE(left.x, 90.0f + kMargin);
    NIBBLER_COMPARE(left.y, 824.0f - kHeight / 2);

    const PointF right = FlyoutPlacement::place(RectF(2490, 1500, 48, 48), kMonitor,
                                                RectF(0, 0, 2470, 1600), kWidth, kHeight, kMargin);
    NIBBLER_COMPARE(right.x, 2470.0f - kMargin - kWidth);
    // Kept a margin above the work area's bottom.
    NIBBLER_COMPARE(right.y, 1600.0f - kMargin - kHeight);
}

NIBBLER_TEST_CASE(overATaskbarThatHidesItselfAboveTheIcon)
{
    // The taskbar shown for the click covers the work area's bottom: the
    // flyout stands clear of the icon rather than of the work area.
    const PointF pos = FlyoutPlacement::place(kIcon, kMonitor, kMonitor, kWidth, kHeight,
                                              kMargin);
    NIBBLER_COMPARE(pos.y, 1540.0f - kMargin - kHeight);
}

NIBBLER_TEST_CASE(onASecondMonitorItsOwnWorkArea)
{
    // A monitor to the left of the primary one, its taskbar at the bottom.
    const RectF monitor(-1920, 200, 1920, 1080);
    const RectF work(-1920, 200, 1920, 1032);
    const PointF pos = FlyoutPlacement::place(RectF(-100, 1240, 32, 32), monitor, work, kWidth,
                                              kHeight, kMargin);
    NIBBLER_COMPARE(pos.x, 0.0f - kMargin - kWidth);
    NIBBLER_COMPARE(pos.y, 1232.0f - kMargin - kHeight);
}

NIBBLER_TEST_CASE(aFlyoutLargerThanTheWorkAreaKeepsItsCornerOnIt)
{
    const RectF work(0, 0, 400, 300);
    const PointF pos = FlyoutPlacement::place(RectF(380, 310, 16, 16), RectF(0, 0, 400, 340), work,
                                              kWidth, kHeight, kMargin);
    NIBBLER_COMPARE(pos, PointF(kMargin, kMargin));
}


// ---------------------------------------------------------------------
// What a click on the icon does
// ---------------------------------------------------------------------

NIBBLER_TEST_CASE(aClickShowsTheFlyoutOrPutsItAway)
{
    FlyoutToggle toggle;
    NIBBLER_VERIFY(toggle.clickShows(/*visible=*/false, 1000.0));
    NIBBLER_VERIFY(!toggle.clickShows(/*visible=*/true, 1000.0));
}

NIBBLER_TEST_CASE(theClickThatTookTheFocusLeavesItPutAway)
{
    // The click on the icon took the focus from the flyout, which went;
    // the click itself arrives just after.
    FlyoutToggle toggle;
    toggle.hiddenByFocusLoss(5000.0);
    NIBBLER_VERIFY(!toggle.clickShows(false, 5000.0 + 120.0));
    NIBBLER_VERIFY(!toggle.clickShows(false, 5000.0 + FlyoutToggle::ReopenGuardMs));
    // A click a while later is a click of its own.
    NIBBLER_VERIFY(toggle.clickShows(false, 5000.0 + FlyoutToggle::ReopenGuardMs + 1.0));
    // A clock that went back does not keep it away.
    NIBBLER_VERIFY(toggle.clickShows(false, 10.0));
}
