#pragma once

// The tray icon's marks at its bottom right, over the application's mark:
// a dot while an update waits, a square while the server has failed. One
// drawing for both platforms (NativeAppIconWin.cpp, NativeAppIconLinux.cpp).

#include <algorithm>
#include <cmath>

namespace nibbler::IconBadge {

enum class Shape { Dot, Square };

// Lays the badge in `rgb` (0xRRGGBB) over an icon `size` pixels square, 4
// bytes a pixel with straight alpha last, red at byte `redAt` and blue at
// 2 - `redAt` (0 for RGBA, 2 for Windows' BGRA), and clears a ring of
// nothing round it, so it stands apart from the mark.
//
// The dot: about a third of the icon across, the ring a twelfth of it
// wide, both edges smoothed over a pixel. The square: as wide, in whole
// pixels flush with the corner, its own corners rounded by a quarter of
// its side as the mark's cells are, the ring whole pixels too: crisp at
// 16 px.
inline void draw(unsigned char* pixels, int size, Shape shape, unsigned rgb, int redAt)
{
    const unsigned char red = static_cast<unsigned char>((rgb >> 16) & 0xff);
    const unsigned char green = static_cast<unsigned char>((rgb >> 8) & 0xff);
    const unsigned char blue = static_cast<unsigned char>(rgb & 0xff);
    const auto paint = [&](unsigned char* p, float badge, float keep) {
        if (badge > 0.0f) {
            p[redAt] = red;
            p[1] = green;
            p[2 - redAt] = blue;
            p[3] = static_cast<unsigned char>(std::max<float>(badge * 255.0f, p[3] * keep));
        } else {
            p[3] = static_cast<unsigned char>(p[3] * keep);
        }
    };

    if (shape == Shape::Dot) {
        const float r = size * 0.19f;
        const float ring = std::max(1.0f, size / 12.0f);
        const float cx = size - r - 0.5f, cy = size - r - 0.5f;
        for (int y = 0; y < size; ++y) {
            for (int x = 0; x < size; ++x) {
                const float d = std::sqrt((x - cx) * (x - cx) + (y - cy) * (y - cy));
                paint(pixels + (static_cast<size_t>(y) * size + x) * 4,
                      std::clamp(r + 0.5f - d, 0.0f, 1.0f),
                      std::clamp(d - (r + ring) + 0.5f, 0.0f, 1.0f));
            }
        }
        return;
    }

    // The square's distance from a pixel's middle, negative inside: whole
    // pixels in from its edges, rounded at the corners.
    const int side = std::max(3, static_cast<int>(std::lround(size * 0.38)));
    const float half = side / 2.0f;
    const float corner = side / 4.0f;
    const float centre = size - half;
    const float ring = std::max(1.0f, std::round(size / 12.0f));
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            const float qx = std::abs(x + 0.5f - centre) - (half - corner);
            const float qy = std::abs(y + 0.5f - centre) - (half - corner);
            const float outside = std::hypot(std::max(qx, 0.0f), std::max(qy, 0.0f));
            const float d = outside + std::min(std::max(qx, qy), 0.0f) - corner;
            paint(pixels + (static_cast<size_t>(y) * size + x) * 4, std::clamp(0.5f - d, 0.0f, 1.0f),
                  std::clamp(d - ring + 0.5f, 0.0f, 1.0f));
        }
    }
}

} // namespace nibbler::IconBadge
