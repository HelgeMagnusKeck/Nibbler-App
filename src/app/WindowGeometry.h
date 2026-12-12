#pragma once

#include "core/Geometry.h"

#include <vector>

namespace nibbler {

// Works out where the main window should open.
//
// A pure function over plain rectangles -- no screens, no windows --
// because the interesting cases are all about monitors that are no
// longer attached or have changed resolution.
namespace WindowGeometry {

// The geometry to open at.
//
// `saved` is what was persisted last run; an invalid or empty size means
// nothing usable was stored, and a position of (-1, -1) means the
// position specifically was never saved. `screens` are the available
// screen geometries in virtual-desktop coordinates, primary first.
//
// The rules, in order:
//
//   * A saved size is honoured; otherwise `fallbackSize` is used.
//   * The window goes to whichever screen the saved position overlaps,
//     falling back to the primary one.
//   * If the window fits on that screen and the saved position keeps it
//     fully on screen, the saved position is used. Both are taken as
//     fitting a unit or two past the screen: what rounding to whole
//     logical units leaves at a fractional display scale.
//   * If there was no saved position, it is centred on that screen.
//   * If the size fits but the saved position does not keep it on
//     screen, it is treated as not fitting: resized and centred as below,
//     not re-centred at its saved size.
//   * If it does not fit at all, it is resized to 75% of the target
//     screen and centred.
Rect resolve(const Rect& saved, const Size& fallbackSize, const std::vector<Rect>& screens);

} // namespace WindowGeometry
} // namespace nibbler
