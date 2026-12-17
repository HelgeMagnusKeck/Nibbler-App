#include "Theme.h"

#include <algorithm>

namespace nibbler {

namespace {

// The colour table: one column per scheme, Dark and Light. Colours are
// #RRGGBB, or #AARRGGBB for a wash laid over what is under it.
//
// Windows 11 -- WinUI 3's theme resources, each row the resource Theme.h
// names for it: SolidBackgroundFillColorBase for the window and its title
// bar, the TextFillColor family for text, AccentFillColorDefault for the
// default accent (#0078D4 as the system shows it, Light2 on dark and Dark1
// on light), the subtle fills for the caption buttons; close is #C42B1C. A
// flyout's ground is the solid colour its acrylic stands on where the
// system draws none. The window's border is the system's own.
//
// Changed for AA, each to the least that meets it on every ground it is
// drawn on -- the window, a card, a flyout, a card on a flyout, a layer
// and the four InfoBar backgrounds:
//   * Light's inactive title, #868686 from tertiary text, is #6E6E6E.
//   * Tertiary text, #969696 and #868686 as the washes composite on the
//     window, is #A4A4A4 and #6B6B6B: WinUI's falls under 4.5:1 on the
//     InfoBar backgrounds (and Light's on the window too). Both are opaque,
//     as the other text colours are, so the contrast does not move with
//     what lies under them.
//   * Light's caution, #9D5D00, is #9C5C00, for text on the critical
//     InfoBar's background.
//   * Light's pressed accent, AccentFillColorTertiary at 80 %, is at 83.5 %
//     (#D5): white text on it fell to 4.2:1 over the lighter grounds.
//   * The selection in a text box is the system accent (#0078D4) on Dark,
//     as WinUI has it, which the white text meets at 4.5:1; on Light, where
//     the text stays dark rather than turning white as WinUI's does, it is
//     the accent's pale tint #B3D7F3 (7.3:1).
// Disabled text keeps WinUI's washes: WCAG asks no contrast of a control
// that cannot be used.
//
// The charts' two colours are Nibbler's own, not Windows': writing blue,
// reading orange, as the README and the server's dashboard draw them.
// Light's orange, #F47230, is 2.6:1 on the window and 2.7:1 on a flyout,
// under the 3:1 a graph asks for; it stays the user's colour, and the
// figures beside each line say its value in text.
constexpr int kColumns = kWindowStyleCount;

struct ColorRow {
    Color Theme::*field;
    const char* value[kColumns];
};

// clang-format off
const ColorRow kTable[] = {
    //                                         Dark        Light
    { &Theme::windowBackground,             { "#202020",   "#f3f3f3" } },
    { &Theme::titleBarBackground,           { "#202020",   "#f3f3f3" } },
    { &Theme::titleBarInactiveBackground,   { "#202020",   "#f3f3f3" } },
    { &Theme::titleForeground,              { "#ffffff",   "#1a1a1a" } },
    { &Theme::titleInactiveForeground,      { "#969696",   "#6e6e6e" } },

    { &Theme::primaryForegroundColor,       { "#ffffff",   "#1a1a1a" } },
    { &Theme::secondaryForegroundColor,     { "#cccccc",   "#5c5c5c" } },
    { &Theme::tertiaryForegroundColor,      { "#a4a4a4",   "#6b6b6b" } },
    { &Theme::disabledForegroundColor,      { "#5dffffff", "#5c000000" } },
    { &Theme::accentTextColor,              { "#99ebff",   "#003e92" } },
    { &Theme::textOnAccentColor,            { "#000000",   "#ffffff" } },
    { &Theme::textOnAccentDisabledColor,    { "#87ffffff", "#ffffff" } },
    { &Theme::primaryAccentColor,           { "#60cdff",   "#005fb8" } },

    { &Theme::accentFill,                   { "#60cdff",   "#005fb8" } },
    { &Theme::accentFillHover,              { "#e660cdff", "#e6005fb8" } },
    { &Theme::accentFillPressed,            { "#cc60cdff", "#d5005fb8" } },
    { &Theme::accentFillDisabled,           { "#28ffffff", "#37000000" } },
    { &Theme::accentControlStroke,          { "#14ffffff", "#14ffffff" } },
    { &Theme::accentControlStrokeBottom,    { "#23000000", "#66000000" } },
    { &Theme::controlFill,                  { "#0fffffff", "#b3ffffff" } },
    { &Theme::controlFillHover,             { "#15ffffff", "#80f9f9f9" } },
    { &Theme::controlFillPressed,           { "#08ffffff", "#4df9f9f9" } },
    { &Theme::controlFillDisabled,          { "#0bffffff", "#4df9f9f9" } },
    { &Theme::controlStroke,                { "#12ffffff", "#0f000000" } },
    { &Theme::controlStrokeBottom,          { "#18ffffff", "#29000000" } },
    { &Theme::controlStrongStroke,          { "#8bffffff", "#72000000" } },
    { &Theme::controlStrongStrokeDisabled,  { "#28ffffff", "#37000000" } },
    { &Theme::controlAltFill,               { "#19000000", "#06000000" } },
    { &Theme::controlAltFillHover,          { "#0bffffff", "#0f000000" } },
    { &Theme::controlAltFillPressed,        { "#12ffffff", "#18000000" } },
    { &Theme::controlSolidFill,             { "#454545",   "#ffffff" } },
    { &Theme::subtleFillHover,              { "#0fffffff", "#09000000" } },
    { &Theme::subtleFillPressed,            { "#0affffff", "#06000000" } },
    { &Theme::controlFillInputActive,       { "#b31e1e1e", "#ffffff" } },
    { &Theme::textSelectionBackground,      { "#0078d4",   "#b3d7f3" } },

    { &Theme::cardBackground,               { "#0dffffff", "#b3ffffff" } },
    { &Theme::cardStroke,                   { "#19000000", "#0f000000" } },
    { &Theme::layerBackground,              { "#4c3a3a3a", "#80ffffff" } },
    { &Theme::dividerStroke,                { "#15ffffff", "#0f000000" } },
    { &Theme::flyoutBackground,             { "#2c2c2c",   "#f9f9f9" } },
    { &Theme::flyoutStroke,                 { "#33000000", "#0f000000" } },
    { &Theme::flyoutAcrylicTint,            { "#8f1c1c1c", "#80f9f9f9" } },
    { &Theme::flyoutFooterBackground,       { "#202020",   "#f3f3f3" } },
    { &Theme::chartWriting,                 { "#338ced",   "#257de0" } },
    { &Theme::chartReading,                 { "#e76624",   "#f47230" } },
    { &Theme::consoleBackground,            { "#141414",   "#ffffff" } },

    { &Theme::successColor,                 { "#6ccb5f",   "#0f7b0f" } },
    { &Theme::cautionColor,                 { "#fce100",   "#9c5c00" } },
    { &Theme::criticalColor,                { "#ff99a4",   "#c42b1c" } },
    { &Theme::successBackground,            { "#393d1b",   "#dff6dd" } },
    { &Theme::cautionBackground,            { "#433519",   "#fff4ce" } },
    { &Theme::criticalBackground,           { "#442726",   "#fde7e9" } },
    { &Theme::attentionBackground,          { "#08ffffff", "#80f6f6f6" } },

    { &Theme::windowButtonBackground,       { "#00000000", "#00000000" } },
    { &Theme::windowButtonHover,            { "#0fffffff", "#09000000" } },
    { &Theme::windowButtonPressed,          { "#0affffff", "#06000000" } },
    { &Theme::closeButtonHover,             { "#c42b1c",   "#c42b1c" } },
    { &Theme::closeButtonPressed,           { "#e6c42b1c", "#e6c42b1c" } },
};
// clang-format on

} // namespace

Color Theme::textColor(TextRole role) const
{
    switch (role) {
    case TextRole::Primary:   return primaryForegroundColor;
    case TextRole::Secondary: return secondaryForegroundColor;
    case TextRole::Tertiary:  return tertiaryForegroundColor;
    case TextRole::Accent:    return accentTextColor;
    case TextRole::Success:   return successColor;
    case TextRole::Caution:   return cautionColor;
    case TextRole::Critical:  return criticalColor;
    case TextRole::OnAccent:  return textOnAccentColor;
    case TextRole::Disabled:  return disabledForegroundColor;
    }
    return primaryForegroundColor;
}

Theme Theme::forStyle(WindowStyle style)
{
    const int column = std::clamp(static_cast<int>(style), 0, kWindowStyleCount - 1);

    Theme t;
    for (const ColorRow& row : kTable)
        t.*(row.field) = Color::fromString(row.value[column]);
    return t;
}

} // namespace nibbler
