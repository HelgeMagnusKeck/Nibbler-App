#include "WindowGeometry.h"

#include <cmath>

namespace nibbler::WindowGeometry {

namespace {

// Fraction of the screen used when the saved geometry cannot fit on it.
constexpr double kFallbackScreenFraction = 0.75;

// How far a saved place may stand past its screen and still count as on
// it: the rounding the two carry at a fractional display scale. On Windows
// both are whole logical units made from native pixels, rounded opposite
// ways -- a window's corner cut down to a whole unit and its size rounded
// up (Window::frame()), a work area left with the whole units inside it
// (Application::screens()) -- so a window flush with an edge of the work
// area comes out a unit past it, two left of or above the primary monitor,
// where the cut rounds towards zero. So does every window Windows snaps
// against the taskbar or a screen's edge: at 150 % on 2560 x 1600 the left
// half is 854 x 1019 on a work area of 1706 x 1018.
constexpr int kRoundingSlack = 2;

// A saved position of (-1, -1) is the sentinel for "never stored".
bool hasSavedPosition(const Rect& saved)
{
    return saved.x != -1 || saved.y != -1;
}

Rect centredOn(const Rect& screen, const Size& size)
{
    return Rect(screen.x + (screen.width - size.width) / 2,
                screen.y + (screen.height - size.height) / 2,
                size.width, size.height);
}

} // namespace

Rect resolve(const Rect& saved, const Size& fallbackSize, const std::vector<Rect>& screens)
{
    if (screens.empty())
        return Rect(Point(0, 0), fallbackSize);

    const Size size = (saved.width > 0 && saved.height > 0) ? saved.size() : fallbackSize;

    // Pick the screen the saved position lands on, else the primary.
    Rect target = screens.front();
    if (hasSavedPosition(saved)) {
        const Rect candidate(saved.topLeft(), size);
        for (const Rect& screen : screens) {
            if (candidate.intersects(screen)) {
                target = screen;
                break;
            }
        }
    }

    // A saved place is given the rounding it may carry (kRoundingSlack).
    // None saved, the window is centred, and has to fit outright.
    const int slack = hasSavedPosition(saved) ? kRoundingSlack : 0;
    bool fits = size.width <= target.width + slack && size.height <= target.height + slack;
    if (fits && hasSavedPosition(saved)) {
        // It also has to stay fully inside that screen at the saved spot --
        // all four edges: a rectangle that meets no screen falls back to
        // the primary, and one left of it or above it, from a monitor gone
        // since, would otherwise pass on its right and bottom edges alone
        // and open off screen.
        fits = saved.x >= target.x - slack && saved.y >= target.y - slack
            && saved.x + size.width <= target.x + target.width + slack
            && saved.y + size.height <= target.y + target.height + slack;

        if (fits)
            return Rect(saved.topLeft(), size);
    }

    if (fits)
        return centredOn(target, size);

    // Too big for the screen it landed on -- typically the window was
    // last on a larger monitor that is no longer attached.
    const Size reduced(static_cast<int>(std::lround(target.width * kFallbackScreenFraction)),
                       static_cast<int>(std::lround(target.height * kFallbackScreenFraction)));
    return centredOn(target, reduced);
}

} // namespace nibbler::WindowGeometry
