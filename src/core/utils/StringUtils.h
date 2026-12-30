#pragma once

#include <algorithm>
#include <cctype>
#include <cstdarg>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

namespace nibbler {

// The string helpers the application leans on, over std::string holding
// UTF-8.

inline bool startsWith(std::string_view text, std::string_view prefix)
{
    return text.size() >= prefix.size() && text.substr(0, prefix.size()) == prefix;
}

inline std::string toLower(std::string text)
{
    std::transform(text.begin(), text.end(), text.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

inline std::string trimmed(std::string_view text)
{
    size_t begin = 0;
    size_t end = text.size();
    while (begin < end && std::isspace(static_cast<unsigned char>(text[begin])))
        ++begin;
    while (end > begin && std::isspace(static_cast<unsigned char>(text[end - 1])))
        --end;
    return std::string(text.substr(begin, end - begin));
}

// A line as a sentence: begun with a capital and ended with a full stop.
inline std::string asSentence(std::string text)
{
    if (text.empty())
        return text;
    if (text.front() >= 'a' && text.front() <= 'z')
        text.front() = static_cast<char>(text.front() - 'a' + 'A');
    if (text.back() != '.' && text.back() != '!' && text.back() != '?')
        text += '.';
    return text;
}

inline std::vector<std::string> split(std::string_view text, char separator)
{
    std::vector<std::string> parts;
    size_t start = 0;
    while (true) {
        const size_t at = text.find(separator, start);
        const std::string_view part =
            text.substr(start, at == std::string_view::npos ? std::string_view::npos
                                                            : at - start);
        parts.emplace_back(part);
        if (at == std::string_view::npos)
            break;
        start = at + 1;
    }
    return parts;
}

inline std::string replaceAll(std::string text, std::string_view from, std::string_view to)
{
    if (from.empty())
        return text;
    size_t at = 0;
    while ((at = text.find(from, at)) != std::string::npos) {
        text.replace(at, from.size(), to);
        at += to.size();
    }
    return text;
}

// printf-style formatting into a std::string.
inline std::string format(const char* fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    va_list copy;
    va_copy(copy, args);
    const int needed = std::vsnprintf(nullptr, 0, fmt, copy);
    va_end(copy);
    std::string out;
    if (needed > 0) {
        out.resize(static_cast<size_t>(needed));
        std::vsnprintf(out.data(), out.size() + 1, fmt, args);
    }
    va_end(args);
    return out;
}

// The length of the well-formed UTF-8 sequence at `index`, 1 to 4, or 0
// when the bytes there are none: a stray continuation byte, a sequence
// cut short, an overlong form, a surrogate or a code point past U+10FFFF
// (Table 3-7 of the Unicode standard).
inline size_t utf8SequenceLength(std::string_view text, size_t index)
{
    const auto byte = [text](size_t i) { return static_cast<unsigned char>(text[i]); };
    const unsigned char lead = byte(index);
    if (lead < 0x80)
        return 1;
    size_t length = 0;
    // The second byte's range, narrower than a continuation byte's after
    // the leads that would otherwise spell an overlong form, a surrogate
    // or too large a code point.
    unsigned char low = 0x80;
    unsigned char high = 0xBF;
    if (lead >= 0xC2 && lead <= 0xDF) {
        length = 2;
    } else if (lead >= 0xE0 && lead <= 0xEF) {
        length = 3;
        if (lead == 0xE0)
            low = 0xA0;
        else if (lead == 0xED)
            high = 0x9F;
    } else if (lead >= 0xF0 && lead <= 0xF4) {
        length = 4;
        if (lead == 0xF0)
            low = 0x90;
        else if (lead == 0xF4)
            high = 0x8F;
    } else {
        return 0;
    }
    if (index + length > text.size() || byte(index + 1) < low || byte(index + 1) > high)
        return 0;
    for (size_t i = 2; i < length; ++i) {
        if ((byte(index + i) & 0xC0) != 0x80)
            return 0;
    }
    return length;
}

// True when `text` is UTF-8 throughout.
inline bool isValidUtf8(std::string_view text)
{
    for (size_t i = 0; i < text.size();) {
        const size_t length = utf8SequenceLength(text, i);
        if (length == 0)
            return false;
        i += length;
    }
    return true;
}

// Splits UTF-8 text into its code points, each as its own string.
inline std::vector<std::string> utf8Characters(std::string_view text)
{
    std::vector<std::string> chars;
    size_t i = 0;
    while (i < text.size()) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        size_t length = 1;
        if ((c & 0xE0) == 0xC0)
            length = 2;
        else if ((c & 0xF0) == 0xE0)
            length = 3;
        else if ((c & 0xF8) == 0xF0)
            length = 4;
        if (i + length > text.size())
            length = text.size() - i;
        chars.emplace_back(text.substr(i, length));
        i += length;
    }
    return chars;
}

// Decodes one code point at `index`, advancing it.
inline unsigned int utf8Decode(std::string_view text, size_t& index)
{
    const unsigned char c = static_cast<unsigned char>(text[index]);
    unsigned int code = 0;
    size_t length = 1;
    if (c < 0x80) {
        code = c;
    } else if ((c & 0xE0) == 0xC0) {
        code = c & 0x1F;
        length = 2;
    } else if ((c & 0xF0) == 0xE0) {
        code = c & 0x0F;
        length = 3;
    } else {
        code = c & 0x07;
        length = 4;
    }
    for (size_t i = 1; i < length && index + i < text.size(); ++i)
        code = (code << 6) | (static_cast<unsigned char>(text[index + i]) & 0x3F);
    index += length;
    return code;
}

} // namespace nibbler
