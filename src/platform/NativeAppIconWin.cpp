#include "NativeAppIconWin.h"

#include <windows.h>

#include <algorithm>
#include <cmath>

namespace NibblerWin {

IconPixels iconPixels(void* handle, int pixelSize)
{
    IconPixels out;
    HICON icon = static_cast<HICON>(handle);
    if (!icon || pixelSize <= 0)
        return out;

    ICONINFO info {};
    if (GetIconInfo(icon, &info) && info.hbmColor) {
        BITMAPINFO bmi {};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = pixelSize;
        bmi.bmiHeader.biHeight = -pixelSize;   // top-down
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;

        std::vector<unsigned char> bgra(static_cast<size_t>(pixelSize) * pixelSize * 4);
        HDC dc = GetDC(nullptr);
        const int rows = GetDIBits(dc, info.hbmColor, 0, static_cast<UINT>(pixelSize),
                                   bgra.data(), &bmi, DIB_RGB_COLORS);
        ReleaseDC(nullptr, dc);
        if (rows == pixelSize) {
            // An icon's 32-bit image carries straight alpha; only the
            // channel order differs.
            out.width = pixelSize;
            out.height = pixelSize;
            out.rgba.resize(bgra.size());
            for (size_t i = 0; i < bgra.size(); i += 4) {
                out.rgba[i] = bgra[i + 2];
                out.rgba[i + 1] = bgra[i + 1];
                out.rgba[i + 2] = bgra[i];
                out.rgba[i + 3] = bgra[i + 3];
            }
        }
    }
    if (info.hbmColor)
        DeleteObject(info.hbmColor);
    if (info.hbmMask)
        DeleteObject(info.hbmMask);
    return out;
}

IconPixels applicationIcon(int pixelSize)
{
    if (pixelSize <= 0)
        return {};

    // The .ico's image for this size where it has one; Windows scales the
    // nearest otherwise.
    HICON icon = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), L"GLFW_ICON",
                                               IMAGE_ICON, pixelSize, pixelSize,
                                               LR_DEFAULTCOLOR));
    if (!icon)
        return {};
    IconPixels out = iconPixels(icon, pixelSize);
    DestroyIcon(icon);
    return out;
}

namespace {
void* makeIcon(unsigned rgb, int pixelSize, bool badge, unsigned badgeRgb);
}

void* applicationIconIn(unsigned rgb, int pixelSize)
{
    return makeIcon(rgb, pixelSize, false, 0);
}

void* applicationIconWithBadge(unsigned rgb, unsigned badgeRgb, int pixelSize)
{
    return makeIcon(rgb, pixelSize, true, badgeRgb);
}

namespace {

void* makeIcon(unsigned rgb, int pixelSize, bool badge, unsigned badgeRgb)
{
    const IconPixels pixels = applicationIcon(pixelSize);
    if (pixels.rgba.empty())
        return nullptr;

    // A 32-bit top-down DIB, straight alpha as an icon's is, in the one
    // colour; the mask is unused where the image has alpha, so all clear.
    BITMAPV5HEADER header {};
    header.bV5Size = sizeof(header);
    header.bV5Width = pixelSize;
    header.bV5Height = -pixelSize;
    header.bV5Planes = 1;
    header.bV5BitCount = 32;
    header.bV5Compression = BI_BITFIELDS;
    header.bV5RedMask = 0x00ff0000;
    header.bV5GreenMask = 0x0000ff00;
    header.bV5BlueMask = 0x000000ff;
    header.bV5AlphaMask = 0xff000000;

    void* bits = nullptr;
    HDC dc = GetDC(nullptr);
    HBITMAP colour = CreateDIBSection(dc, reinterpret_cast<BITMAPINFO*>(&header), DIB_RGB_COLORS,
                                      &bits, nullptr, 0);
    ReleaseDC(nullptr, dc);
    if (!colour || !bits) {
        if (colour)
            DeleteObject(colour);
        return nullptr;
    }
    auto* out = static_cast<unsigned char*>(bits);
    const unsigned char red = static_cast<unsigned char>((rgb >> 16) & 0xff);
    const unsigned char green = static_cast<unsigned char>((rgb >> 8) & 0xff);
    const unsigned char blue = static_cast<unsigned char>(rgb & 0xff);
    for (size_t i = 0; i < pixels.rgba.size(); i += 4) {
        out[i] = blue;
        out[i + 1] = green;
        out[i + 2] = red;
        out[i + 3] = pixels.rgba[i + 3];
    }
    if (badge) {
        // A dot of about a third of the icon at its bottom right, and a
        // clear ring round it a twelfth of the icon wide, edges smoothed
        // over one pixel.
        const float r = pixelSize * 0.19f;
        const float ring = std::max(1.0f, pixelSize / 12.0f);
        const float cx = pixelSize - r - 0.5f, cy = pixelSize - r - 0.5f;
        for (int y = 0; y < pixelSize; ++y) {
            for (int x = 0; x < pixelSize; ++x) {
                const float d = std::sqrt((x - cx) * (x - cx) + (y - cy) * (y - cy));
                unsigned char* p = out + (static_cast<size_t>(y) * pixelSize + x) * 4;
                const float dot = std::clamp(r + 0.5f - d, 0.0f, 1.0f);
                const float clearOut = std::clamp(d - (r + ring) + 0.5f, 0.0f, 1.0f);
                if (dot > 0.0f) {
                    p[0] = static_cast<unsigned char>(badgeRgb & 0xff);
                    p[1] = static_cast<unsigned char>((badgeRgb >> 8) & 0xff);
                    p[2] = static_cast<unsigned char>((badgeRgb >> 16) & 0xff);
                    p[3] = static_cast<unsigned char>(std::max<float>(dot * 255.0f, p[3] * clearOut));
                } else {
                    p[3] = static_cast<unsigned char>(p[3] * clearOut);
                }
            }
        }
    }
    // All clear: rows of whole 16-bit words, zero.
    const std::vector<unsigned char> clear(static_cast<size_t>((pixelSize + 15) / 16) * 2 * pixelSize, 0);
    HBITMAP mask = CreateBitmap(pixelSize, pixelSize, 1, 1, clear.data());

    ICONINFO info {};
    info.fIcon = TRUE;
    info.hbmColor = colour;
    info.hbmMask = mask;
    HICON icon = CreateIconIndirect(&info);
    DeleteObject(colour);
    if (mask)
        DeleteObject(mask);
    return icon;
}

} // namespace

} // namespace NibblerWin
