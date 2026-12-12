#pragma once

#include <cstdint>
#include <string>

namespace nibbler {

// An RGBA colour.
//
// Built from the "#rrggbb" / "#aarrggbb" strings the theme table holds.
// An invalid colour -- from an empty or unparsable string, or made with
// no value at all -- stands for "no colour set", which a style tells
// apart from a real one.
struct Color {
    uint8_t r = 0;
    uint8_t g = 0;
    uint8_t b = 0;
    uint8_t a = 255;
    bool valid = false;

    Color() = default;
    Color(int r_, int g_, int b_, int a_ = 255)
        : r(static_cast<uint8_t>(r_)), g(static_cast<uint8_t>(g_)),
          b(static_cast<uint8_t>(b_)), a(static_cast<uint8_t>(a_)), valid(true)
    {
    }

    bool isValid() const { return valid; }
    int alpha() const { return a; }

    // Parses "#rrggbb" and "#aarrggbb", alpha first. Anything else yields
    // an invalid colour.
    static Color fromString(const std::string& text);

    // "#rrggbb", or "#aarrggbb" when the alpha is not 255. Empty when
    // invalid.
    std::string name() const;

    // The colour with `alpha` (0..255) in place of its own.
    Color withAlpha(int alpha) const
    {
        Color c = *this;
        c.a = static_cast<uint8_t>(alpha);
        return c;
    }

    // Packed as ImGui wants it: ABGR in a 32-bit word.
    uint32_t toImU32() const
    {
        return (static_cast<uint32_t>(a) << 24) | (static_cast<uint32_t>(b) << 16)
             | (static_cast<uint32_t>(g) << 8) | static_cast<uint32_t>(r);
    }

    bool operator==(const Color& o) const
    {
        return valid == o.valid && r == o.r && g == o.g && b == o.b && a == o.a;
    }
    bool operator!=(const Color& o) const { return !(*this == o); }

    static Color transparent() { return Color(0, 0, 0, 0); }
    static Color white() { return Color(255, 255, 255); }
};

} // namespace nibbler
