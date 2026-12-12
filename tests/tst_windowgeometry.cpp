#define NIBBLER_TEST_SUITE "TestWindowGeometry"
#include "NibblerTest.h"

#include "app/WindowGeometry.h"

#include <ostream>

using namespace nibbler;

// Where the main window opens, given what was saved last run and which
// monitors are attached now. The awkward cases -- a monitor that has been
// unplugged, one that shrank, a position that would put the window half
// off screen -- are the reason this is a pure function.

namespace nibbler {

// So a failed comparison reads as a rectangle rather than as <value>.
inline std::ostream& operator<<(std::ostream& stream, const Size& size)
{
    return stream << "Size(" << size.width << ", " << size.height << ')';
}

inline std::ostream& operator<<(std::ostream& stream, const Point& point)
{
    return stream << "Point(" << point.x << ", " << point.y << ')';
}

inline std::ostream& operator<<(std::ostream& stream, const Rect& rect)
{
    return stream << "Rect(" << rect.x << ", " << rect.y << ' ' << rect.width << 'x'
                  << rect.height << ')';
}

} // namespace nibbler

namespace {

// A conventional two-monitor desktop: 1920x1080 primary, a second one to
// its right.
const std::vector<Rect> kTwoScreens {
    Rect(0, 0, 1920, 1080),
    Rect(1920, 0, 1920, 1080),
};
constexpr Size kFallback(1900, 1190);

// Whether the whole of `inner` lies within `outer`. Rect has no such
// member, and only this file wants one.
bool containsRect(const Rect& outer, const Rect& inner)
{
    return inner.left() >= outer.left() && inner.top() >= outer.top()
        && inner.right() <= outer.right() && inner.bottom() <= outer.bottom();
}

} // namespace

NIBBLER_TEST_CASE(savedGeometryIsHonouredWhenItFits)
{
    const Rect saved(100, 50, 1200, 800);
    NIBBLER_COMPARE(WindowGeometry::resolve(saved, kFallback, kTwoScreens), saved);
}

NIBBLER_TEST_CASE(noSavedPositionCentresOnPrimary)
{
    // (-1, -1) is the "never stored a position" sentinel.
    const Rect saved(-1, -1, 1200, 800);
    const Rect result = WindowGeometry::resolve(saved, kFallback, kTwoScreens);

    NIBBLER_COMPARE(result.size(), Size(1200, 800));
    NIBBLER_COMPARE(result.center(), kTwoScreens.front().center());
}

NIBBLER_TEST_CASE(positionSpillingOffScreenIsShrunk)
{
    // The window fits on the screen, but not at the saved position: it
    // would hang off the right edge.
    const Rect saved(1500, 50, 1200, 800);
    const Rect result = WindowGeometry::resolve(saved, kFallback, kTwoScreens);

    // Not moved back on at the saved size: "does it fit at all" and "does
    // it fit there" are one check, and either failing gives the window 75%
    // of the screen, centred on it.
    NIBBLER_COMPARE(result.size(), Size(1440, 810));
    NIBBLER_VERIFY(containsRect(kTwoScreens.front(), result));
}

NIBBLER_TEST_CASE(windowLargerThanScreenIsShrunk)
{
    // Saved from a 4K monitor that is no longer attached.
    const Rect saved(0, 0, 3800, 2000);
    const std::vector<Rect> single { Rect(0, 0, 1920, 1080) };

    const Rect result = WindowGeometry::resolve(saved, kFallback, single);

    // 75% of the screen, centred on it.
    NIBBLER_COMPARE(result.size(), Size(1440, 810));
    NIBBLER_COMPARE(result.center(), single.front().center());
    NIBBLER_VERIFY(containsRect(single.front(), result));
}

NIBBLER_TEST_CASE(picksTheScreenTheSavedPositionLandsOn)
{
    // Saved on the second monitor.
    const Rect saved(2000, 100, 1200, 800);
    NIBBLER_COMPARE(WindowGeometry::resolve(saved, kFallback, kTwoScreens), saved);
}

NIBBLER_TEST_CASE(unpluggedMonitorFallsBackToPrimary)
{
    // Saved on a monitor that is no longer there.
    const Rect saved(3000, 100, 1200, 800);
    const std::vector<Rect> single { Rect(0, 0, 1920, 1080) };

    const Rect result = WindowGeometry::resolve(saved, kFallback, single);

    NIBBLER_VERIFY(containsRect(single.front(), result));
    NIBBLER_COMPARE(result.center(), single.front().center());
}

NIBBLER_TEST_CASE(unpluggedMonitorOnTheLeftFallsBackToPrimary)
{
    // Saved on a monitor left of the primary that is no longer there. The
    // rectangle meets no screen, and at its size it is within the
    // primary's right and bottom edges -- it must still not be kept where
    // nothing can show it.
    const Rect saved(-1500, 100, 1200, 800);
    const std::vector<Rect> single { Rect(0, 0, 1920, 1080) };

    const Rect result = WindowGeometry::resolve(saved, kFallback, single);

    NIBBLER_VERIFY(containsRect(single.front(), result));
    NIBBLER_COMPARE(result.center(), single.front().center());
}

NIBBLER_TEST_CASE(unpluggedMonitorAboveFallsBackToPrimary)
{
    // The same for one that stood above it.
    const Rect saved(100, -1000, 1200, 800);
    const std::vector<Rect> single { Rect(0, 0, 1920, 1080) };

    const Rect result = WindowGeometry::resolve(saved, kFallback, single);

    NIBBLER_VERIFY(containsRect(single.front(), result));
    NIBBLER_COMPARE(result.center(), single.front().center());
}

NIBBLER_TEST_CASE(aMonitorOnTheLeftStillAttachedIsHonoured)
{
    // That place with its monitor there: kept as it is.
    const std::vector<Rect> screens { Rect(0, 0, 1920, 1080), Rect(-1920, 0, 1920, 1080) };
    const Rect saved(-1500, 100, 1200, 800);
    NIBBLER_COMPARE(WindowGeometry::resolve(saved, kFallback, screens), saved);
}

NIBBLER_TEST_CASE(positionSpillingOffTheLeftIsShrunk)
{
    // Hanging off the screen's left edge is taken as hanging off its
    // right is (positionSpillingOffScreenIsShrunk).
    const Rect saved(-100, 50, 1200, 800);
    const Rect result = WindowGeometry::resolve(saved, kFallback, kTwoScreens);

    NIBBLER_COMPARE(result.size(), Size(1440, 810));
    NIBBLER_VERIFY(containsRect(kTwoScreens.front(), result));
}

// Where Windows snapped the window, at a fractional display scale. The
// window's rectangle and the screens' are whole logical units made from
// native pixels, the window's corner cut down and its size rounded up
// (Window::frame()), a work area's whole units inside it kept
// (Application::screens()): a window against the work area's edge comes
// out a unit past it, and is still where it was kept.
NIBBLER_TEST_CASE(halvesSnappedAt150PercentAreHonoured)
{
    // 2560 x 1600 at 150 %, the taskbar's 72 px off the bottom: a work area
    // of 1706.67 x 1018.67 units, 1706 x 1018 of them whole. A half is
    // 1280 x 1528 px, 853.33 x 1018.67 units -- 854 x 1019 rounded up --
    // the right one's corner at 853.33, cut to 853.
    const std::vector<Rect> screen { Rect(0, 0, 1706, 1018) };
    const Rect left(0, 0, 854, 1019);
    const Rect right(853, 0, 854, 1019);
    NIBBLER_COMPARE(WindowGeometry::resolve(left, kFallback, screen), left);
    NIBBLER_COMPARE(WindowGeometry::resolve(right, kFallback, screen), right);
    // A quarter, the bottom right: past the work area on two edges.
    const Rect quarter(853, 509, 854, 510);
    NIBBLER_COMPARE(WindowGeometry::resolve(quarter, kFallback, screen), quarter);
}

NIBBLER_TEST_CASE(halvesSnappedAt175PercentAreHonoured)
{
    // 3840 x 2160 at 175 %, an 84 px taskbar: 2194.29 x 1186.29 units, 2194
    // x 1186 whole. A half, 1920 x 2076 px, is 1097.14 x 1186.29 units.
    const std::vector<Rect> screen { Rect(0, 0, 2194, 1186) };
    const Rect left(0, 0, 1098, 1187);
    const Rect right(1097, 0, 1098, 1187);
    NIBBLER_COMPARE(WindowGeometry::resolve(left, kFallback, screen), left);
    NIBBLER_COMPARE(WindowGeometry::resolve(right, kFallback, screen), right);
}

NIBBLER_TEST_CASE(aHalfSnappedLeftOfThePrimaryIsHonoured)
{
    // The same 150 % monitor left of the primary, its native corner at
    // -2560: its right half's corner, -1706.67, is cut towards zero, to
    // -1706, and the window comes out two units past the work area's
    // whole right edge, -854.
    const std::vector<Rect> screens { Rect(0, 0, 1706, 1018), Rect(-2560, 0, 1706, 1018) };
    const Rect right(-1706, 0, 854, 1019);
    NIBBLER_COMPARE(WindowGeometry::resolve(right, kFallback, screens), right);
}

NIBBLER_TEST_CASE(pastTheRoundingIsOffTheScreenStill)
{
    // Three units off the left edge is a window hanging off it, as in
    // positionSpillingOffTheLeftIsShrunk; and one a unit too big for the
    // screen with no place saved has none of the rounding to allow for.
    const Rect result = WindowGeometry::resolve(Rect(-3, 50, 1200, 800), kFallback, kTwoScreens);
    NIBBLER_COMPARE(result.size(), Size(1440, 810));

    const std::vector<Rect> screen { Rect(0, 0, 1706, 1018) };
    const Rect centred = WindowGeometry::resolve(Rect(-1, -1, 854, 1019), kFallback, screen);
    NIBBLER_VERIFY(containsRect(screen.front(), centred));
}

NIBBLER_TEST_CASE(noSavedSizeUsesTheFallback)
{
    // Nothing was ever saved. The fallback is larger than the screen here,
    // so it is also shrunk to fit.
    const Rect saved(-1, -1, 0, 0);
    const std::vector<Rect> single { Rect(0, 0, 1280, 800) };

    const Rect result = WindowGeometry::resolve(saved, kFallback, single);
    NIBBLER_VERIFY(containsRect(single.front(), result));
}

NIBBLER_TEST_CASE(noScreensStillReturnsSomethingUsable)
{
    // Should never happen, but must not produce a zero-sized window.
    const Rect result = WindowGeometry::resolve(Rect(-1, -1, 0, 0), kFallback, {});
    NIBBLER_COMPARE(result.size(), kFallback);
}
