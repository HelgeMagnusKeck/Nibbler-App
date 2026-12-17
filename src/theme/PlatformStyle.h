#pragma once

#include "core/Geometry.h"
#include "ui/Font.h"

namespace nibbler {

// How Windows 11 draws a window's title bar, as its own design guidance
// (WinUI 3 TitleBar, Fluent) sets it out: 32 px tall, 16 px in, and caption
// buttons 46 x 32 filling the bar's height at the right, close turning red
// under the pointer. Where the window has a navigation pane, its toggle
// comes first, as WinUI's TitleBar carries it: a caption button with the
// navigation's 20 px glyph. Nibbler's toggle and title read as one of the
// navigation's items, at the user's wish: the title in the items' Body
// style (Segoe UI Variable 14 px regular, not Windows' 12 px Caption), the
// glyph over the items' icons and the title where their text starts
// (titleBarStyle() takes both from NavigationStyle). Nibbler's bar shows
// no application icon; the taskbar and Alt+Tab do.
struct TitleBarStyle {
    int height = 32;
    // The title's size in pixels: the navigation items' Body.
    int titleFontSize = 14;
    Font::Weight titleWeight = Font::Weight::Normal;
    // Where the title starts with nothing before it.
    int titleInset = 16;

    // The caption buttons the application draws.
    int buttonWidth = 46;
    int buttonHeight = 32;
    int minimizeGlyph = 10;
    int maximizeGlyph = 10;
    int closeGlyph = 10;
    // The navigation pane's toggle, a caption button at the bar's left:
    // the navigation's own glyph, at its size (20, a step above WinUI's
    // 16, at the user's wish, as the navigation's icons); its width, which
    // centres the glyph over the items' icons, and the room before the
    // title, which starts it where the items' text starts. WinUI's are 46
    // and 4; titleBarStyle() sets these two from NavigationStyle.
    int paneToggleGlyph = 20;
    int paneToggleWidth = 46;
    int paneToggleTitleGap = 4;
};

TitleBarStyle titleBarStyle();

// The metrics of Windows 11's controls, as WinUI 3's theme resources set
// them: the corner radii, the standard control height, a button's padding,
// the check box and radio button, the progress bar, and the spacings its
// design guidance lays pages out on.
struct ControlStyle {
    // A control's corners -- a button, a check box, an InfoBar
    // (ControlCornerRadius) -- and those of what lies over the page -- a
    // card, a flyout, a dialog (OverlayCornerRadius).
    int controlCornerRadius = 4;
    int overlayCornerRadius = 8;

    // The height of a standard control: a button, a text box.
    int controlHeight = 32;
    // The edge round a control (ButtonBorderThemeThickness).
    int controlBorderWidth = 1;
    // A button's padding round its content (ButtonPadding), inside the
    // border.
    Margins buttonPadding { 11, 5, 11, 6 };
    // The least width of a dialog's buttons -- a wizard's Back and Next.
    int dialogButtonMinWidth = 120;
    // An icon in a control, and the room between it and the text after it.
    int controlIconSize = 16;
    int iconTextGap = 8;

    // A check box's box (CheckBoxSize) and a radio button's circle
    // (RadioButtonOuterEllipseSize), and the room before their text.
    int checkBoxSize = 20;
    int radioButtonSize = 20;
    int toggleTextGap = 8;
    // The checked radio button's dot: at rest, under the pointer and
    // pressed (RadioButtonCheckGlyphSize and its states).
    int radioDotSize = 12;
    int radioDotHoverSize = 14;
    int radioDotPressedSize = 10;
    // The check in a checked box.
    int checkGlyphSize = 12;
    // A check box's and a radio button's row (CheckBoxMinHeight).
    int toggleRowHeight = 32;

    // The progress bar: its track, a line across, and the indicator over
    // it, rounded at its ends (ProgressBarTrackHeight, ProgressBarMinHeight).
    int progressTrackHeight = 1;
    int progressIndicatorHeight = 3;
    // The progress ring's sizes: small, medium and the default.
    int progressRingSmall = 16;
    int progressRingMedium = 20;
    int progressRingLarge = 32;

    // The spacings pages are laid out on (the Fluent spacing ramp).
    int spacingXSmall = 4;
    int spacingSmall = 8;
    int spacingMedium = 12;
    int spacingLarge = 16;
    int spacingXLarge = 24;

    // A text box (TextBox, PasswordBox): the room round its text inside
    // the border (TextControlThemePadding), its least width, the accent
    // line along its foot while it has the focus, and the button at its
    // right end -- the password's reveal -- with the room round it
    // (HelperButtonThemePadding).
    Margins textBoxPadding { 10, 5, 6, 6 };
    int textBoxMinWidth = 64;
    int textBoxFocusStroke = 2;
    int textBoxButtonWidth = 30;
    int textBoxButtonMargin = 4;

    // A toggle switch: its track, a pill 40 x 20; its knob at rest, under
    // the pointer, and pressed, when it stretches; the room between the
    // switch and its On or Off.
    int toggleSwitchWidth = 40;
    int toggleSwitchHeight = 20;
    int toggleKnobSize = 12;
    int toggleKnobHoverSize = 14;
    int toggleKnobPressedWidth = 17;
    int toggleSwitchTextGap = 12;

    // A slider (Slider): its track, a line 4 high rounded at its ends
    // (SliderTrackThemeHeight); its thumb, a disc 20 across
    // (SliderHorizontalThumbWidth); the accent dot in the thumb at rest,
    // under the pointer and pressed (SliderInnerThumbWidth and the scales
    // of its states).
    int sliderTrackHeight = 4;
    int sliderThumbSize = 20;
    int sliderDotSize = 12;
    int sliderDotHoverSize = 14;
    int sliderDotPressedSize = 10;

    // A scroll bar along the right edge of what it scrolls: the room it
    // answers the pointer in, and its thumb, a thin line until the pointer
    // is over the bar, `scrollBarInset` in from the edge.
    int scrollBarWidth = 12;
    int scrollThumbThin = 2;
    int scrollThumbWide = 6;
    int scrollBarInset = 3;
    // A notch of the mouse wheel: three lines of 16.
    int wheelStep = 48;
};

ControlStyle controlStyle();

// Windows 11 Settings' pages: groups of rows (SettingsCard, as the
// Settings app and the Windows Community Toolkit lay them out), each row a
// card of its own -- its name and a line under it on the left, its
// control on the right -- 4 px corners, 16 px padding, at least 68 tall,
// 4 apart; a group's heading 30 above its first row and 8 over it.
struct SettingsCardStyle {
    int minHeight = 68;
    Margins padding { 16, 12, 16, 12 };
    int cornerRadius = 4;
    int rowSpacing = 4;
    int groupSpacing = 30;
    int headingGap = 8;
    // Between the text and the control, and the least the control takes.
    int contentGap = 16;
    int controlMinWidth = 120;
    // A text box in a row: its width.
    int textBoxWidth = 240;
};

SettingsCardStyle settingsCardStyle();

// The tray flyout, framed as Windows 11's Quick Settings flyout is: 360
// wide. Along the bottom, on the flyout's own ground under a hairline the
// whole width, a footer 34 high: the play/stop button and the gear, 34
// square, at the sides, the line of text between them right against them,
// a pixel under their middle. A button's hover fill takes its whole square,
// rounded only in the window's bottom corner it lies in
// (OverlayCornerRadius). Above the footer, 10 in from the sides and 8
// from the top -- tighter than Quick Settings' 24, so the chart has the
// room -- the speeds as one SpeedChart standing on the hairline: the
// names, with the app's name and version centred between them, the
// figures 2 under them, and the dotted rules' band 10 under the figures'
// baseline, 119 high, where the chart's lines run, the whole width,
// edge to edge. (Readout, the speeds' tile before, side by side 24 apart, keeps
// its metrics: the figure 6 under the name, the graph 10 under the
// baseline, 40 high.)
struct QuickSettingsStyle {
    int flyoutWidth = 360;
    int padding = 10;
    // Above the content, a little less, so the top line sits close under
    // the window's edge.
    int paddingTop = 8;
    int readoutGap = 24;
    int captionGap = 6;
    int unitGap = 6;
    int graphGap = 10;
    int graphHeight = 40;
    // The speed chart (SpeedChart): its plot's height, and its gap under
    // the figures' baseline.
    int chartHeight = 119;
    int chartGap = 10;
    // The footer's tiles: the buttons' edge (and the footer's height),
    // the gaps between them, the text's room at either end of the middle
    // one, and the play/stop glyph, a size up from the gear's 16 as the
    // flyout's main action.
    int footerButtonSize = 34;
    int footerGap = 0;
    int footerTextInset = 0;
    int footerToggleIconSize = 20;
};

QuickSettingsStyle quickSettingsStyle();

// The main window's navigation, as WinUI's NavigationView lays out Windows
// 11's Settings: a pane at the left, 232 wide while open -- the longest
// item's text and room after it, narrower than Settings' 296, which has
// longer names to fit -- and 48 when it shows the icons alone, open by
// itself where the window is 1008 wide or more. In it, 4 in from its
// sides, the items (the hamburger is in the title bar, TitleBarStyle), 36
// high and 4 apart: a 20 px icon centred in the first 40, the text 44 in. The
// selected item lies on a subtle fill, rounded by 4, with a 3 x 16 accent
// pill at its left edge. The pages beside the pane keep 20 from it (half
// WinUI's 40, at the user's wish) and 40 from the right edge, and take the
// width between; their title 28 px,
// 8 under the title bar.
struct NavigationStyle {
    int paneWidth = 232;
    int compactWidth = 48;
    int openThreshold = 1008;
    int inset = 4;
    int itemHeight = 36;
    int itemSpacing = 4;
    int iconColumn = 40;
    int textLeft = 44;
    int pillWidth = 3;
    int pillHeight = 16;
    // The pages' margins, beside the pane and at the right edge: their
    // content takes the rest of the width.
    int pageLeft = 20;
    int pageMargin = 40;
    int pageTop = 8;
};

NavigationStyle navigationStyle();

// The interface font's size in pixels: 14, Windows 11's Body style.
int defaultBodyFontSize();

} // namespace nibbler
