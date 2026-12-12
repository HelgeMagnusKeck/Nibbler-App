#pragma once

#include "theme/Color.h"

#include <string>

namespace nibbler {

// How one icon should be drawn.
//
// A plain value type: widgets read it directly at paint time. An icon is
// an SVG resource (`svg`, a path such as ":/nibbler/icons/close.svg").
struct IconSpec {
    std::string svg;

    // Edge length of the square the icon is drawn into, in logical pixels.
    int size = 16;

    // Per-interaction-state tints. Containers pick one and pass it to
    // IconEngine; `color` is the resting state.
    Color color = Color::white();
    Color hoverColor = Color::white();
    Color pressedColor = Color::white();

    static IconSpec svgIcon(const std::string& path, int size)
    {
        IconSpec spec;
        spec.svg = path;
        spec.size = size;
        return spec;
    }

    IconSpec& tinted(const Color& rest, const Color& hover, const Color& press)
    {
        color = rest;
        hoverColor = hover;
        pressedColor = press;
        return *this;
    }

    bool isEmpty() const { return svg.empty(); }

    // Tint for the given interaction state, falling back to `color` when
    // the state-specific colour was never set.
    Color colorFor(bool hovered, bool pressed) const
    {
        if (pressed && pressedColor.isValid())
            return pressedColor;
        if (hovered && hoverColor.isValid())
            return hoverColor;
        return color;
    }
};

} // namespace nibbler
