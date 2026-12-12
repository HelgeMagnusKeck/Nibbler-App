#pragma once

#include "IconSpec.h"
#include "core/Geometry.h"
#include "ui/Painter.h"

namespace nibbler {

// Rasterises icons into textures and draws them tinted, with a cache
// keyed on every input that changes the pixels.
//
// The artwork is rasterised once per size and density as a white shape on
// a transparent ground, and the tint is applied by the vertex colour as it
// is drawn: the alpha channel of the artwork is the mask for a flat fill,
// which is what colouring a monochrome icon amounts to.
//
// Everything here is main-thread only and needs the renderer ready to
// make textures, which is true inside every paintEvent.
namespace IconEngine {

// Draws `spec` in `color`, centred in `rect`. Null artwork draws nothing.
void paint(Painter& painter, const Rect& rect, const IconSpec& spec, const Color& color);

// The application's own icon, `logicalSize` square, rasterised at
// `devicePixelRatio`: the executable's icon resource at that pixel size
// (NibblerWin::applicationIcon()). Null if the executable carries none.
// Cached per size.
const Texture& applicationIcon(int logicalSize, float devicePixelRatio);

// Drops every cached texture.
void clearCache();

} // namespace IconEngine
} // namespace nibbler
