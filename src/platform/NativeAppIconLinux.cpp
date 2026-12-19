// The application's mark drawn in code, for Linux -- see NativeAppIconLinux.h.
//
// The same drawing as tools/make-icons.py, which writes the Windows .ico:
// on a 1024 design grid a margin of 120, a gap of 120 between the cells,
// each cell 332 square rounded by 90, the hollow one a ring 60 thick. At
// each size the margin, gap, cells and ring are whole pixels, so sides and
// gaps are crisp; only the rounded corners are smoothed, by the share of a
// pixel the shape covers.
#include "NativeAppIconLinux.h"

#include <algorithm>
#include <cmath>

namespace NibblerLinux {

namespace {

constexpr double kDesign = 1024.0;
constexpr double kMargin = 120.0;
constexpr double kGap = 120.0;
constexpr double kCorner = 90.0;
constexpr double kRing = 60.0;
constexpr double kCell = 332.0;

// The signed distance from (x, y) to the edge of the square `side` across
// from (left, top), its corners rounded by `radius`; negative inside.
double roundedSquare(double x, double y, double left, double top, double side, double radius)
{
    const double half = side / 2.0;
    const double qx = std::abs(x - (left + half)) - (half - radius);
    const double qy = std::abs(y - (top + half)) - (half - radius);
    const double outside = std::hypot(std::max(qx, 0.0), std::max(qy, 0.0));
    return outside + std::min(std::max(qx, qy), 0.0) - radius;
}

struct Mark {
    double cell = 0;
    double ring = 0;
    double corner = 0;
    double innerCorner = 0;
    double near = 0;
    double far = 0;

    explicit Mark(int size)
    {
        const double scale = size / kDesign;
        int margin = std::max(1, static_cast<int>(std::lround(kMargin * scale)));
        const int gap = std::max(2, 2 * static_cast<int>(std::lround(kGap * scale / 2.0)));
        const int cellPx = (size - 2 * margin - gap) / 2;
        margin = (size - gap - 2 * cellPx) / 2;
        cell = cellPx;
        ring = std::max(1, static_cast<int>(std::lround(kRing * scale)));
        corner = cell * kCorner / kCell;
        innerCorner = std::max(0.0, corner - ring);
        near = margin;
        far = margin + cellPx + gap;
    }

    double distance(double x, double y) const
    {
        double d = roundedSquare(x, y, near, near, cell, corner);
        d = std::min(d, roundedSquare(x, y, far, near, cell, corner));
        d = std::min(d, roundedSquare(x, y, near, far, cell, corner));
        const double outer = roundedSquare(x, y, far, far, cell, corner);
        const double hole = roundedSquare(x, y, far + ring, far + ring, cell - 2 * ring, innerCorner);
        return std::min(d, std::max(outer, -hole));
    }
};

void setColor(unsigned char* p, unsigned rgb)
{
    p[0] = static_cast<unsigned char>((rgb >> 16) & 0xff);
    p[1] = static_cast<unsigned char>((rgb >> 8) & 0xff);
    p[2] = static_cast<unsigned char>(rgb & 0xff);
}

} // namespace

IconPixels applicationIconIn(unsigned rgb, int pixelSize)
{
    IconPixels out;
    if (pixelSize <= 0)
        return out;
    out.width = out.height = pixelSize;
    out.rgba.assign(static_cast<size_t>(pixelSize) * pixelSize * 4, 0);
    const Mark mark(pixelSize);
    // Samples a side in a pixel the edge crosses: finer for the small
    // sizes, whose every pixel shows.
    const int n = pixelSize <= 64 ? 16 : 8;
    for (int py = 0; py < pixelSize; ++py) {
        for (int px = 0; px < pixelSize; ++px) {
            const double d = mark.distance(px + 0.5, py + 0.5);
            int alpha = 0;
            if (d <= -0.75) {
                alpha = 255;
            } else if (d < 0.75) {
                int covered = 0;
                for (int sy = 0; sy < n; ++sy)
                    for (int sx = 0; sx < n; ++sx)
                        covered += mark.distance(px + (sx + 0.5) / n, py + (sy + 0.5) / n) < 0 ? 1 : 0;
                alpha = static_cast<int>(std::lround(255.0 * covered / (n * n)));
            }
            if (alpha == 0)
                continue;
            unsigned char* p = out.rgba.data() + (static_cast<size_t>(py) * pixelSize + px) * 4;
            setColor(p, rgb);
            p[3] = static_cast<unsigned char>(alpha);
        }
    }
    return out;
}

IconPixels applicationIcon(int pixelSize)
{
    return applicationIconIn(0xFFFFFF, pixelSize);
}

IconPixels applicationIconWithBadge(unsigned rgb, unsigned badgeRgb, int pixelSize)
{
    IconPixels out = applicationIconIn(rgb, pixelSize);
    if (out.rgba.empty())
        return out;
    // A dot of about a third of the icon at its bottom right, and a clear
    // ring round it a twelfth of the icon wide, edges smoothed over a pixel:
    // as the Windows tray icon shows an update waiting.
    const float r = pixelSize * 0.19f;
    const float ring = std::max(1.0f, pixelSize / 12.0f);
    const float cx = pixelSize - r - 0.5f, cy = pixelSize - r - 0.5f;
    for (int y = 0; y < pixelSize; ++y) {
        for (int x = 0; x < pixelSize; ++x) {
            const float d = std::sqrt((x - cx) * (x - cx) + (y - cy) * (y - cy));
            unsigned char* p = out.rgba.data() + (static_cast<size_t>(y) * pixelSize + x) * 4;
            const float dot = std::clamp(r + 0.5f - d, 0.0f, 1.0f);
            const float clearOut = std::clamp(d - (r + ring) + 0.5f, 0.0f, 1.0f);
            if (dot > 0.0f) {
                setColor(p, badgeRgb);
                p[3] = static_cast<unsigned char>(std::max<float>(dot * 255.0f, p[3] * clearOut));
            } else {
                p[3] = static_cast<unsigned char>(p[3] * clearOut);
            }
        }
    }
    return out;
}

} // namespace NibblerLinux
