#pragma once

#include <vector>

// The executable's icon resource, read through Win32; implemented in
// NativeAppIconWin.cpp.
namespace NibblerWin {

// A square RGBA image with straight (non-premultiplied) alpha, which is
// what the renderer blends with. Empty when there is nothing to show.
struct IconPixels {
    int width = 0;
    int height = 0;
    std::vector<unsigned char> rgba;
};

// The executable's own icon (GLFW_ICON, packaging/windows/Nibbler.ico) at
// `pixelSize` square: the image the .ico holds for that size, drawn for
// it, as the shell takes it -- not the large one scaled down. Empty where
// the executable has none (the tests).
IconPixels applicationIcon(int pixelSize);

// The image of `icon` (an HICON) at `pixelSize` square, as straight RGBA.
// Empty where it cannot be read.
IconPixels iconPixels(void* icon, int pixelSize);

// The executable's icon at `pixelSize` in one colour: every pixel `rgb`
// (0xRRGGBB), the mark's shape and edges kept in the alpha -- the tray
// icon in the taskbar's own glyph colour. An HICON the caller destroys;
// null where the executable has no icon.
void* applicationIconIn(unsigned rgb, int pixelSize);
// The same with a round badge at its bottom right in `badgeRgb`, cut
// clear of the mark by a ring of nothing: an update waiting.
void* applicationIconWithBadge(unsigned rgb, unsigned badgeRgb, int pixelSize);
// The same with a square badge there instead: the server failed
// (IconBadge.h draws both).
void* applicationIconWithSquareBadge(unsigned rgb, unsigned badgeRgb, int pixelSize);

} // namespace NibblerWin
