#pragma once

#include "theme/Color.h"

#include <vector>

namespace nibbler {

// The colours of the main window's background effect: which effect this
// system shows, and what the window lays over the system's material.
// Pure arithmetic -- see WindowBackdrop for what each widget paints.
namespace Backdrop {

// The effect this system shows for `stored`, one of
// PersonalizationSettings::BackgroundEffect*: Mica or acrylic as stored on
// Windows 11 22H2 and later, and none on an earlier Windows, whose DWM
// draws no system backdrop.
int effectFor(int stored);

// The effects a choice offers here, in the order it lists them: None
// first, then Mica, then Acrylic; None alone where there is no material to
// show.
std::vector<int> offeredEffects();

// What the main window lays over the material, with straight alpha: `tint`
// at `tintOpacity` percent, over the whole of the material. Fully
// transparent at none.
Color fill(const Color& tint, int tintOpacity);

// `color` with its channels multiplied by its alpha: what a framebuffer
// the system composites as premultiplied holds for it, to write back
// where something has painted over it.
Color premultiplied(const Color& color);

} // namespace Backdrop
} // namespace nibbler
