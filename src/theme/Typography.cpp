#include "Typography.h"

#include "PlatformStyle.h"

#include <cmath>
#include <iterator>

namespace nibbler::Typography {

namespace {

// One step of the ramp: its size, its weight and its line height.
struct Step {
    int size;
    Font::Weight weight;
    int lineHeight;
};

// Semibold is Segoe UI Variable's named instance at 600, DemiBold here.
constexpr Step kRamp[] = {
    { 12, Font::Weight::Normal, 16 },    // Caption
    { 14, Font::Weight::Normal, 20 },    // Body
    { 14, Font::Weight::DemiBold, 20 },  // Body Strong
    { 18, Font::Weight::Normal, 24 },    // Body Large
    { 20, Font::Weight::DemiBold, 28 },  // Subtitle
    { 28, Font::Weight::DemiBold, 36 },  // Title
    { 40, Font::Weight::DemiBold, 52 },  // Title Large
    { 68, Font::Weight::DemiBold, 92 },  // Display
};

const Step& step(TextStyle style)
{
    const int index = static_cast<int>(style);
    return kRamp[index >= 0 && index < static_cast<int>(std::size(kRamp)) ? index : 1];
}

} // namespace

Font windowTitle()
{
    const TitleBarStyle style = titleBarStyle();
    return Font(style.titleFontSize, style.titleWeight);
}

Font font(TextStyle style)
{
    const Step& s = step(style);
    return Font(s.size, s.weight);
}

Font caption() { return font(TextStyle::Caption); }
Font body() { return font(TextStyle::Body); }
Font bodyStrong() { return font(TextStyle::BodyStrong); }
Font bodyLarge() { return font(TextStyle::BodyLarge); }
Font subtitle() { return font(TextStyle::Subtitle); }
Font title() { return font(TextStyle::Title); }
Font titleLarge() { return font(TextStyle::TitleLarge); }
Font display() { return font(TextStyle::Display); }

Font console()
{
    Font f(12);
    f.monospace = true;
    return f;
}

int lineHeight(const Font& font)
{
    // The line height goes with the size, whatever the weight: Body and
    // Body Strong share theirs.
    for (const Step& s : kRamp) {
        if (s.size == font.pixelSize)
            return s.lineHeight;
    }
    const int height = static_cast<int>(std::ceil(font.pixelSize * 4.0 / 3.0));
    return height + (height % 2);
}

int lineHeight(TextStyle style)
{
    return step(style).lineHeight;
}

} // namespace nibbler::Typography
