#pragma once

#include <vector>

// The application's mark, drawn in code for Linux, where an executable
// carries no icon resource; implemented in NativeAppIconLinux.cpp. The
// same mark as packaging/windows/Nibbler.ico (tools/make-icons.py says
// how it is laid out): four rounded squares, the bottom-right one hollow,
// each size drawn for itself on a grid of whole pixels.
namespace NibblerLinux {

// A square RGBA image with straight (non-premultiplied) alpha, which is
// what the renderer blends with. Empty when there is nothing to show.
struct IconPixels {
    int width = 0;
    int height = 0;
    std::vector<unsigned char> rgba;
};

// The mark at `pixelSize` square in white, as the .ico has it: what the
// pages tint to the theme.
IconPixels applicationIcon(int pixelSize);

// The desktop's icon: the white mark on a backplate, a rounded square in
// the application's dark ground, so that it shows on light desktops and
// docks as on dark ones (the window's icon; packaging/linux's PNGs, which
// tools/make-icons.py draws the same way, are the launcher's). Windows
// keeps the mark alone, as its shell wants it.
IconPixels applicationIconOnPlate(int pixelSize);

// The mark at `pixelSize` in one colour, `rgb` (0xRRGGBB), its shape and
// edges kept in the alpha: the tray icon in the panel's glyph colour.
IconPixels applicationIconIn(unsigned rgb, int pixelSize);
// The same with a round badge at its bottom right in `badgeRgb`, cut
// clear of the mark by a ring of nothing: an update waiting.
IconPixels applicationIconWithBadge(unsigned rgb, unsigned badgeRgb, int pixelSize);
// The same with a square badge there instead: the server failed
// (IconBadge.h draws both, as on Windows).
IconPixels applicationIconWithSquareBadge(unsigned rgb, unsigned badgeRgb, int pixelSize);

} // namespace NibblerLinux
