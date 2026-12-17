#pragma once

#include "Color.h"

namespace nibbler {

// The two colour schemes. Values match the `windowStyle` index persisted by
// PersonalizationSettings, so they can be cast to and from int.
enum class WindowStyle {
    Dark = 0,
    Light = 1,
};
inline constexpr int kWindowStyleCount = 2;

// A scheme on a light ground rather than a dark one: what the system's
// material and the window buttons' washes follow.
inline bool isLightStyle(WindowStyle style)
{
    return style == WindowStyle::Light;
}

// What a piece of text says by its colour, which the scheme resolves
// (Theme::textColor()): the main text, quieter and quietest text, a link,
// a status, text on an accent fill, and text that cannot be acted on.
enum class TextRole {
    Primary,
    Secondary,
    Tertiary,
    Accent,
    Success,
    Caution,
    Critical,
    OnAccent,
    Disabled,
};

// A fully resolved colour scheme.
//
// Dark and Light are taken from Windows 11's design system, WinUI 3's theme
// resources; each colour below names the resource it is. Where its own
// colour for text falls short of WCAG 2.2 AA -- 4.5:1 for text, 3:1 for
// glyphs and accents (tests/tst_theme.cpp) -- it is taken darker or
// lighter, hue kept, until it meets it; Theme.cpp says where.
//
// A colour with an alpha below 255 is a wash, as WinUI has it: laid over
// whatever the control stands on. Its contrast is judged as composited
// over each ground it is drawn on.
//
// Widgets read the scheme in force through ThemeManager::instance().theme()
// (or the free `theme()` helper), never by building one themselves.
struct Theme {
    // The window's own background, under its content.
    Color windowBackground;
    // The main window's background effect as this system shows it
    // (Backdrop::effectFor()), and what the window lays over the system's
    // material: the window's colour at its opacity (Backdrop::fill()). No
    // effect, no fill.
    int backgroundEffect = 0;
    Color backdropFill;

    // The title bar while the window has the focus and while it has not,
    // and the title -- and the window buttons' glyphs -- on it.
    Color titleBarBackground;
    Color titleBarInactiveBackground;
    Color titleForeground;
    Color titleInactiveForeground;

    // ---- text ----
    // The main colour, the quieter one and the quietest
    // (TextFillColorPrimary, -Secondary, -Tertiary).
    Color primaryForegroundColor;
    Color secondaryForegroundColor;
    Color tertiaryForegroundColor;
    // Text that cannot be acted on (TextFillColorDisabled). WCAG exempts
    // the text of a control that is not available, so this is the one
    // text colour not held to 4.5:1.
    Color disabledForegroundColor;
    // A link, and any text in the accent (AccentTextFillColorPrimary).
    Color accentTextColor;
    // Text and glyphs on an accent fill (TextOnAccentFillColorPrimary), and
    // on a disabled one (TextOnAccentFillColorDisabled).
    Color textOnAccentColor;
    Color textOnAccentDisabledColor;

    // The system's default accent.
    Color primaryAccentColor;

    // ---- controls ----
    // The fill of an accent control -- an accent button, a checked box --
    // at rest, under the pointer, pressed and disabled
    // (AccentFillColorDefault, -Secondary, -Tertiary, -Disabled).
    Color accentFill;
    Color accentFillHover;
    Color accentFillPressed;
    Color accentFillDisabled;
    // An accent control's raised edge: the border, and its bottom edge
    // (ControlStrokeColorOnAccentDefault, -Secondary).
    Color accentControlStroke;
    Color accentControlStrokeBottom;
    // The fill of a standard control -- a button -- by state
    // (ControlFillColorDefault, -Secondary, -Tertiary, -Disabled).
    Color controlFill;
    Color controlFillHover;
    Color controlFillPressed;
    Color controlFillDisabled;
    // A standard control's raised edge (ControlElevationBorder): the
    // border, and the bottom edge that lifts it (ControlStrokeColorDefault,
    // -Secondary).
    Color controlStroke;
    Color controlStrokeBottom;
    // The outline that identifies a control on its own -- a radio button's
    // circle, a check box, a progress bar's track -- and its disabled
    // form (ControlStrongStrokeColorDefault, -Disabled). Held to 3:1.
    Color controlStrongStroke;
    Color controlStrongStrokeDisabled;
    // The inside of an unchecked check box or radio button, by state
    // (ControlAltFillColorSecondary, -Tertiary, -Quarternary).
    Color controlAltFill;
    Color controlAltFillHover;
    Color controlAltFillPressed;
    // An opaque control fill, for what lies over another part of a control
    // -- a slider's thumb over its track (ControlSolidFillColorDefault).
    Color controlSolidFill;
    // A subtle control -- a button with no fill at rest -- under the
    // pointer and pressed (SubtleFillColorSecondary, -Tertiary).
    Color subtleFillHover;
    Color subtleFillPressed;
    // A text box's fill while it has the focus (ControlFillColorInputActive;
    // at rest and under the pointer it has a standard control's), and what
    // lies behind the text selected in it: WinUI's is the accent, with the
    // text turned white on it, but the text box here keeps the text's own
    // colour, so on Light it is a pale accent that dark text meets AA on.
    Color controlFillInputActive;
    Color textSelectionBackground;

    // ---- surfaces ----
    // A card and its edge (CardBackgroundFillColorDefault,
    // CardStrokeColorDefault); a layer, the ground of a page's content
    // area (LayerFillColorDefault); a line between parts
    // (DividerStrokeColorDefault).
    Color cardBackground;
    Color cardStroke;
    Color layerBackground;
    Color dividerStroke;
    // A flyout's own ground, solid, and its edge (SurfaceStrokeColorFlyout).
    Color flyoutBackground;
    Color flyoutStroke;
    // Laid over the acrylic DWM puts behind a flyout (DWMSBT_TRANSIENTWINDOW),
    // which is lighter and bluer than the shell's own flyouts -- Quick
    // Settings, the network and the volume -- so that it comes out as
    // theirs: in Dark measured against Quick Settings over the same
    // wallpaper (#313d4d under this, #252a33 under theirs); in Light not
    // yet measured.
    Color flyoutAcrylicTint;
    // The footer along a flyout's foot, as Quick Settings has one: the
    // window's solid ground (SolidBackgroundFillColorBase), darker than
    // the flyout's in Dark and Light alike.
    Color flyoutFooterBackground;
    // The charts' two speeds in Nibbler's own colours, the ones the README
    // and the server's dashboard draw them in: writing a blue, reading an
    // orange, whatever the system's accent is. Only the data takes them;
    // the controls round a chart keep the accent.
    Color chartWriting;
    Color chartReading;
    // A console's ground (ConsoleView): a terminal's, solid under its text.
    Color consoleBackground;

    // ---- status ----
    // The status colours, for marks, bars and text (SystemFillColorSuccess,
    // -Caution, -Critical), and the grounds an InfoBar of each severity
    // lies on (SystemFillColorSuccessBackground, -CautionBackground,
    // -CriticalBackground, and -AttentionBackground for an informational
    // one).
    Color successColor;
    Color cautionColor;
    Color criticalColor;
    Color successBackground;
    Color cautionBackground;
    Color criticalBackground;
    Color attentionBackground;

    // ---- the window's own buttons ----
    // The window buttons the application draws: at rest, under the pointer
    // and pressed, as washes over the title bar; and close's own.
    Color windowButtonBackground;
    Color windowButtonHover;
    Color windowButtonPressed;
    Color closeButtonHover;
    Color closeButtonPressed;

    // The colour text of `role` is drawn in.
    Color textColor(TextRole role) const;

    // The scheme for `style`, from the built-in table.
    static Theme forStyle(WindowStyle style);
};

} // namespace nibbler
