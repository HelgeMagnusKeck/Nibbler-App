#include "Color.h"

#include "core/utils/StringUtils.h"

namespace nibbler {

namespace {

int hexValue(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

// The byte the two hex digits at `pos` spell, or -1 where they are not
// both hex digits.
int hexByte(const std::string& digits, size_t pos)
{
    const int high = hexValue(digits[pos]);
    const int low = hexValue(digits[pos + 1]);
    return high < 0 || low < 0 ? -1 : high * 16 + low;
}

} // namespace

Color Color::fromString(const std::string& text)
{
    const std::string s = trimmed(text);
    if (s.empty() || s[0] != '#')
        return Color();

    const std::string digits = s.substr(1);
    if (digits.size() != 6 && digits.size() != 8)
        return Color();

    // Three bytes, or four with the alpha first.
    int bytes[4] = {};
    const size_t count = digits.size() / 2;
    for (size_t i = 0; i < count; ++i) {
        bytes[i] = hexByte(digits, 2 * i);
        if (bytes[i] < 0)
            return Color();
    }
    return count == 3 ? Color(bytes[0], bytes[1], bytes[2])
                      : Color(bytes[1], bytes[2], bytes[3], bytes[0]);
}

std::string Color::name() const
{
    if (!valid)
        return {};
    if (a != 255)
        return format("#%02x%02x%02x%02x", a, r, g, b);
    return format("#%02x%02x%02x", r, g, b);
}

} // namespace nibbler
