#define NIBBLER_TEST_SUITE "TestTheme"
#include "NibblerTest.h"

#include "core/settings/PersonalizationSettings.h"
#include "theme/Backdrop.h"
#include "theme/PlatformStyle.h"
#include "theme/ThemeManager.h"
#include "theme/Typography.h"
#include "widgets/ButtonStyle.h"

#include <cmath>
#include <string>
#include <utility>
#include <vector>

using namespace nibbler;

// The colour schemes and the title bar: Windows 11's Dark and Light as its
// design system has them, held to WCAG 2.2 AA; and the theme manager
// following the settings -- Dark and no background effect until something
// else is chosen.
//
// Most of the controls' colours are washes, translucent over whatever is
// below them, so their contrast is checked where they are laid: each wash
// over each ground a page has -- the window, a card on it, a flyout, a
// card on that, a layer -- and text over an InfoBar's colours too.

namespace {

using P = PersonalizationSettings;

constexpr WindowStyle kStyles[] = { WindowStyle::Dark, WindowStyle::Light };

// WCAG 2.2's thresholds: 1.4.3 for text, 1.4.11 for the graphics that
// identify a control -- a window button's glyph -- and for an accent.
constexpr double kText = 4.5;
constexpr double kGraphics = 3.0;

std::string nameOf(WindowStyle style)
{
    return style == WindowStyle::Dark ? "Dark" : "Light";
}

double channelLuminance(int value)
{
    const double c = value / 255.0;
    return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
}

double luminance(const Color& color)
{
    return 0.2126 * channelLuminance(color.r) + 0.7152 * channelLuminance(color.g)
         + 0.0722 * channelLuminance(color.b);
}

// `over` laid on the opaque `under`, as one opaque colour.
Color composite(const Color& over, const Color& under)
{
    const double a = over.alpha() / 255.0;
    const auto mix = [a](int top, int bottom) {
        return static_cast<int>(std::lround(a * top + (1.0 - a) * bottom));
    };
    return Color(mix(over.r, under.r), mix(over.g, under.g), mix(over.b, under.b));
}

// WCAG's contrast ratio between two colours, the first laid on the second.
double contrast(const Color& foreground, const Color& background)
{
    const double a = luminance(composite(foreground, background));
    const double b = luminance(background);
    return (std::max(a, b) + 0.05) / (std::min(a, b) + 0.05);
}

// A ground something is drawn on, made opaque, with its name for the
// report.
struct Ground {
    std::string name;
    Color color;
};

// What a control stands on: the window, a card, a flyout, a card in a
// flyout, a layer.
std::vector<Ground> surfaces(const Theme& t)
{
    const Color card = composite(t.cardBackground, t.windowBackground);
    return {
        { "window", t.windowBackground },
        { "card", card },
        { "flyout", t.flyoutBackground },
        { "flyout's footer", t.flyoutFooterBackground },
        { "card in a flyout", composite(t.cardBackground, t.flyoutBackground) },
        { "layer", composite(t.layerBackground, t.windowBackground) },
    };
}

// What text stands on: the surfaces, and an InfoBar's colours, the
// informational one a wash over the window, a flyout and a card.
std::vector<Ground> textGrounds(const Theme& t)
{
    std::vector<Ground> grounds = surfaces(t);
    const Color card = composite(t.cardBackground, t.windowBackground);
    grounds.push_back({ "success bar", t.successBackground });
    grounds.push_back({ "caution bar", t.cautionBackground });
    grounds.push_back({ "critical bar", t.criticalBackground });
    grounds.push_back({ "attention bar", composite(t.attentionBackground, t.windowBackground) });
    grounds.push_back({ "attention bar in a flyout",
                        composite(t.attentionBackground, t.flyoutBackground) });
    grounds.push_back({ "attention bar on a card", composite(t.attentionBackground, card) });
    return grounds;
}

// One pairing, a row of its own: `what` drawn in `foreground` on `ground`
// reaches `threshold`.
void checkContrast(const std::string& what, const Color& foreground, const Color& ground,
                   double threshold)
{
    NIBBLER_DATA_ROW(what);
    NIBBLER_VERIFY(foreground.isValid() && ground.isValid());
    NIBBLER_VERIFY(contrast(foreground, ground) >= threshold);
}

} // namespace

NIBBLER_TEST_CASE(twoStyles_darkAndLight)
{
    NIBBLER_COMPARE(kWindowStyleCount, 2);
    NIBBLER_COMPARE(static_cast<int>(WindowStyle::Dark), P::WindowStyleDark);
    NIBBLER_COMPARE(static_cast<int>(WindowStyle::Light), P::WindowStyleLight);
    NIBBLER_VERIFY(!isLightStyle(WindowStyle::Dark));
    NIBBLER_VERIFY(isLightStyle(WindowStyle::Light));
}

NIBBLER_TEST_CASE(everyColourResolves)
{
    for (const WindowStyle style : kStyles) {
        NIBBLER_DATA_ROW(nameOf(style));
        const Theme t = Theme::forStyle(style);
        for (const Color* color :
             { &t.windowBackground, &t.titleBarBackground, &t.titleBarInactiveBackground,
               &t.titleForeground, &t.titleInactiveForeground, &t.primaryForegroundColor,
               &t.secondaryForegroundColor, &t.tertiaryForegroundColor,
               &t.disabledForegroundColor, &t.accentTextColor, &t.textOnAccentColor,
               &t.textOnAccentDisabledColor, &t.primaryAccentColor, &t.accentFill,
               &t.accentFillHover, &t.accentFillPressed, &t.accentFillDisabled,
               &t.accentControlStroke, &t.accentControlStrokeBottom, &t.controlFill,
               &t.controlFillHover, &t.controlFillPressed, &t.controlFillDisabled,
               &t.controlStroke, &t.controlStrokeBottom, &t.controlStrongStroke,
               &t.controlStrongStrokeDisabled, &t.controlAltFill, &t.controlAltFillHover,
               &t.controlAltFillPressed, &t.controlSolidFill, &t.subtleFillHover, &t.subtleFillPressed,
               &t.controlFillInputActive, &t.textSelectionBackground, &t.cardBackground, &t.cardStroke, &t.layerBackground, &t.dividerStroke,
               &t.flyoutBackground, &t.flyoutStroke, &t.flyoutFooterBackground,
               &t.chartWriting, &t.chartReading, &t.successColor, &t.cautionColor,
               &t.criticalColor, &t.successBackground, &t.cautionBackground,
               &t.criticalBackground, &t.attentionBackground, &t.windowButtonBackground,
               &t.windowButtonHover, &t.windowButtonPressed, &t.closeButtonHover,
               &t.closeButtonPressed })
            NIBBLER_VERIFY(color->isValid());
        // The grounds text stands on are opaque, or washes over one, so its
        // contrast is what it is wherever the window is.
        for (const Color* ground :
             { &t.windowBackground, &t.titleBarBackground, &t.titleBarInactiveBackground,
               &t.flyoutBackground, &t.flyoutFooterBackground, &t.successBackground,
               &t.cautionBackground,
               &t.criticalBackground })
            NIBBLER_COMPARE(ground->alpha(), 255);
        // So are the accent, the charts' and the status colours, which marks
        // are drawn in.
        for (const Color* mark : { &t.primaryAccentColor, &t.accentFill, &t.chartWriting,
                                   &t.chartReading, &t.successColor, &t.cautionColor,
                                   &t.criticalColor })
            NIBBLER_COMPARE(mark->alpha(), 255);
    }
}

NIBBLER_TEST_CASE(textMeetsAA)
{
    for (const WindowStyle style : kStyles) {
        NIBBLER_DATA_ROW(nameOf(style));
        const Theme t = Theme::forStyle(style);
        NIBBLER_VERIFY(contrast(t.primaryForegroundColor, t.windowBackground) >= kText);
        NIBBLER_VERIFY(contrast(t.secondaryForegroundColor, t.windowBackground) >= kText);
        NIBBLER_VERIFY(contrast(t.titleForeground, t.titleBarBackground) >= kText);
        // The title of a window not taking input is text too, though
        // Windows' own tertiary text is dimmer than this.
        NIBBLER_VERIFY(contrast(t.titleInactiveForeground, t.titleBarInactiveBackground)
                     >= kText);
    }
}

NIBBLER_TEST_CASE(windowButtonsAndAccentMeetAA)
{
    for (const WindowStyle style : kStyles) {
        NIBBLER_DATA_ROW(nameOf(style));
        const Theme t = Theme::forStyle(style);
        // A button's glyph on what the button is at rest, under the pointer
        // and pressed, all on the bar.
        for (const Color* wash :
             { &t.windowButtonBackground, &t.windowButtonHover, &t.windowButtonPressed }) {
            const Color ground = composite(*wash, t.titleBarBackground);
            NIBBLER_VERIFY(contrast(t.titleForeground, ground) >= kGraphics);
        }
        NIBBLER_VERIFY(contrast(t.titleInactiveForeground,
                              composite(t.windowButtonBackground, t.titleBarInactiveBackground))
                     >= kGraphics);
        // Close's glyph on close's own colours: white on Windows' red.
        for (const Color* fill : { &t.closeButtonHover, &t.closeButtonPressed }) {
            const Color ground = composite(*fill, t.titleBarBackground);
            NIBBLER_VERIFY(contrast(Color::white(), ground) >= kGraphics);
        }
        NIBBLER_VERIFY(contrast(t.primaryAccentColor, t.windowBackground) >= kGraphics);
    }
}

NIBBLER_TEST_CASE(textRolesMeetAA_onEveryGround)
{
    // Every role text is drawn in but the disabled one -- WCAG asks no
    // contrast of a control that is switched off, and Windows' disabled
    // text is kept as it is -- and but the one meant for the accent.
    const TextRole roles[] = { TextRole::Primary, TextRole::Secondary, TextRole::Tertiary,
                               TextRole::Accent, TextRole::Success, TextRole::Caution,
                               TextRole::Critical };
    for (const WindowStyle style : kStyles) {
        const Theme t = Theme::forStyle(style);
        for (const TextRole role : roles) {
            for (const Ground& ground : textGrounds(t)) {
                checkContrast(nameOf(style) + ", role " + std::to_string(static_cast<int>(role))
                                  + " on the " + ground.name,
                              t.textColor(role), ground.color, kText);
            }
        }
    }
}

NIBBLER_TEST_CASE(textOnTheAccentMeetsAA)
{
    // An accent button's text, and the check and the dot of a check box
    // and a radio button chosen, on the accent at rest, under the pointer
    // and pressed -- the last two washes of it -- wherever the control is.
    for (const WindowStyle style : kStyles) {
        const Theme t = Theme::forStyle(style);
        NIBBLER_COMPARE(t.textColor(TextRole::OnAccent).name(), t.textOnAccentColor.name());
        for (const Ground& ground : surfaces(t)) {
            for (const Color* fill : { &t.accentFill, &t.accentFillHover, &t.accentFillPressed }) {
                checkContrast(nameOf(style) + ", on an accent fill on the " + ground.name,
                              t.textOnAccentColor, composite(*fill, ground.color), kText);
            }
        }
    }
}

NIBBLER_TEST_CASE(buttonTextMeetsAA_inEveryState)
{
    for (const WindowStyle style : kStyles) {
        const Theme t = Theme::forStyle(style);
        const std::string scheme = nameOf(style) + ", ";
        for (const Ground& ground : surfaces(t)) {
            const auto over = [&ground](const Color& wash) {
                return composite(wash, ground.color);
            };
            const std::string on = " on the " + ground.name;
            // A standard button: primary text at rest and under the
            // pointer, secondary pressed.
            checkContrast(scheme + "standard" + on, t.primaryForegroundColor, over(t.controlFill),
                          kText);
            checkContrast(scheme + "standard, hovered" + on, t.primaryForegroundColor,
                          over(t.controlFillHover), kText);
            checkContrast(scheme + "standard, pressed" + on, t.secondaryForegroundColor,
                          over(t.controlFillPressed), kText);
            // A subtle button, alike on its own washes.
            checkContrast(scheme + "subtle, hovered" + on, t.primaryForegroundColor,
                          over(t.subtleFillHover), kText);
            checkContrast(scheme + "subtle, pressed" + on, t.secondaryForegroundColor,
                          over(t.subtleFillPressed), kText);
            // A link: the accent's text colour, the accent itself pressed.
            checkContrast(scheme + "link" + on, t.accentTextColor, ground.color, kText);
            checkContrast(scheme + "link, hovered" + on, t.accentTextColor,
                          over(t.subtleFillHover), kText);
            checkContrast(scheme + "link, pressed" + on, t.primaryAccentColor,
                          over(t.subtleFillPressed), kText);
            // A check box's or a radio button's text stands on the ground.
            checkContrast(scheme + "a toggle's text" + on, t.primaryForegroundColor,
                          ground.color, kText);
        }
    }
}

NIBBLER_TEST_CASE(textFieldsMeetAA_inEveryState)
{
    // A text box's text and its placeholder on the box at rest, under the
    // pointer and taking input, wherever the box is; text chosen on the
    // selection's colour; and a toggle switch's knob, off, on its track.
    for (const WindowStyle style : kStyles) {
        const Theme t = Theme::forStyle(style);
        const std::string scheme = nameOf(style) + ", ";
        for (const Ground& ground : surfaces(t)) {
            const auto over = [&ground](const Color& wash) {
                return composite(wash, ground.color);
            };
            const std::string on = " on the " + ground.name;
            const std::pair<const char*, const Color*> fills[] = {
                { "at rest", &t.controlFill },
                { "hovered", &t.controlFillHover },
                { "taking input", &t.controlFillInputActive },
            };
            for (const auto& [state, fill] : fills) {
                checkContrast(scheme + "text box text, " + state + on, t.primaryForegroundColor,
                              over(*fill), kText);
                checkContrast(scheme + "text box placeholder, " + state + on,
                              t.secondaryForegroundColor, over(*fill), kText);
            }
            checkContrast(scheme + "chosen text" + on, t.primaryForegroundColor,
                          composite(t.textSelectionBackground, over(t.controlFillInputActive)),
                          kText);
            checkContrast(scheme + "toggle switch knob, off" + on, t.secondaryForegroundColor,
                          over(t.controlAltFill), kGraphics);
            checkContrast(scheme + "toggle switch knob, off, hovered" + on,
                          t.secondaryForegroundColor, over(t.controlAltFillHover), kGraphics);
        }
    }
}

NIBBLER_TEST_CASE(controlGraphicsMeetAA)
{
    // What shows a control is there and what state it is in, 3:1 against
    // what is next to it (WCAG 1.4.11): the edge of a check box or a radio
    // button not chosen, a progress bar's track, an upcoming step's
    // circle; the accent -- a chosen box, a progress bar's indicator, a
    // ring, a step done; and the status colours a paused or failed bar is
    // drawn in.
    for (const WindowStyle style : kStyles) {
        const Theme t = Theme::forStyle(style);
        const std::string scheme = nameOf(style) + ", ";
        for (const Ground& ground : surfaces(t)) {
            const std::string on = " on the " + ground.name;
            checkContrast(scheme + "strong stroke" + on, t.controlStrongStroke, ground.color,
                          kGraphics);
            // Unchecked, a box is filled with the alternative wash inside
            // that edge.
            checkContrast(scheme + "strong stroke around the alternative fill" + on,
                          t.controlStrongStroke,
                          composite(t.controlAltFillPressed, ground.color), kGraphics);
            checkContrast(scheme + "accent" + on, t.accentFill, ground.color, kGraphics);
            checkContrast(scheme + "accent, hovered" + on,
                          composite(t.accentFillHover, ground.color), ground.color, kGraphics);
            checkContrast(scheme + "accent, pressed" + on,
                          composite(t.accentFillPressed, ground.color), ground.color, kGraphics);
            checkContrast(scheme + "success" + on, t.successColor, ground.color, kGraphics);
            checkContrast(scheme + "caution" + on, t.cautionColor, ground.color, kGraphics);
            checkContrast(scheme + "critical" + on, t.criticalColor, ground.color, kGraphics);
        }
    }
}

NIBBLER_TEST_CASE(statusMarksMeetAA)
{
    // A status mark is a disc in the status's colour with a glyph in the
    // text-on-accent colour; the neutral one is a disc of the strong
    // stroke. The glyph tells the statuses apart, so it is held to 3:1 on
    // its disc, and the disc to 3:1 on its InfoBar's own colour.
    for (const WindowStyle style : kStyles) {
        const Theme t = Theme::forStyle(style);
        const std::string scheme = nameOf(style) + ", ";
        checkContrast(scheme + "glyph on success", t.textOnAccentColor, t.successColor,
                      kGraphics);
        checkContrast(scheme + "glyph on caution", t.textOnAccentColor, t.cautionColor,
                      kGraphics);
        checkContrast(scheme + "glyph on critical", t.textOnAccentColor, t.criticalColor,
                      kGraphics);
        checkContrast(scheme + "glyph on information", t.textOnAccentColor, t.accentFill,
                      kGraphics);
        for (const Ground& ground : surfaces(t)) {
            checkContrast(scheme + "glyph on neutral on the " + ground.name, t.textOnAccentColor,
                          composite(t.controlStrongStroke, ground.color), kGraphics);
        }
        checkContrast(scheme + "success on its bar", t.successColor, t.successBackground,
                      kGraphics);
        checkContrast(scheme + "caution on its bar", t.cautionColor, t.cautionBackground,
                      kGraphics);
        checkContrast(scheme + "critical on its bar", t.criticalColor, t.criticalBackground,
                      kGraphics);
        checkContrast(scheme + "information on its bar", t.accentFill,
                      composite(t.attentionBackground, t.windowBackground), kGraphics);
    }
}

NIBBLER_TEST_CASE(textRoles_mapToTheirColours)
{
    for (const WindowStyle style : kStyles) {
        NIBBLER_DATA_ROW(nameOf(style));
        const Theme t = Theme::forStyle(style);
        const std::pair<TextRole, const Color*> roles[] = {
            { TextRole::Primary, &t.primaryForegroundColor },
            { TextRole::Secondary, &t.secondaryForegroundColor },
            { TextRole::Tertiary, &t.tertiaryForegroundColor },
            { TextRole::Accent, &t.accentTextColor },
            { TextRole::Success, &t.successColor },
            { TextRole::Caution, &t.cautionColor },
            { TextRole::Critical, &t.criticalColor },
            { TextRole::OnAccent, &t.textOnAccentColor },
            { TextRole::Disabled, &t.disabledForegroundColor },
        };
        for (const auto& [role, colour] : roles) {
            NIBBLER_COMPARE(t.textColor(role).name(), colour->name());
            NIBBLER_COMPARE(t.textColor(role).alpha(), colour->alpha());
        }
        // Text dims from primary down: each role a step quieter.
        NIBBLER_VERIFY(contrast(t.primaryForegroundColor, t.windowBackground)
                       > contrast(t.secondaryForegroundColor, t.windowBackground));
        NIBBLER_VERIFY(contrast(t.secondaryForegroundColor, t.windowBackground)
                       > contrast(t.tertiaryForegroundColor, t.windowBackground));
        NIBBLER_VERIFY(contrast(t.tertiaryForegroundColor, t.windowBackground)
                       > contrast(t.disabledForegroundColor, t.windowBackground));
    }
}

NIBBLER_TEST_CASE(darkIsDark_lightIsLight)
{
    const Theme dark = Theme::forStyle(WindowStyle::Dark);
    const Theme light = Theme::forStyle(WindowStyle::Light);
    NIBBLER_VERIFY(luminance(dark.windowBackground) < 0.05);
    NIBBLER_VERIFY(luminance(light.windowBackground) > 0.7);
}

NIBBLER_TEST_CASE(colours_asWindowsHasThem)
{
    // A colour from each column, so Dark's cannot slip into Light's.
    NIBBLER_COMPARE(Theme::forStyle(WindowStyle::Dark).windowBackground.name(),
                  std::string("#202020"));
    NIBBLER_COMPARE(Theme::forStyle(WindowStyle::Light).windowBackground.name(),
                  std::string("#f3f3f3"));
    NIBBLER_COMPARE(Theme::forStyle(WindowStyle::Light).closeButtonHover.name(),
                  std::string("#c42b1c"));
    NIBBLER_COMPARE(Theme::forStyle(WindowStyle::Dark).accentFill.name(), std::string("#60cdff"));
    NIBBLER_COMPARE(Theme::forStyle(WindowStyle::Light).accentFill.name(),
                  std::string("#005fb8"));
    NIBBLER_COMPARE(Theme::forStyle(WindowStyle::Dark).flyoutBackground.name(),
                  std::string("#2c2c2c"));
    NIBBLER_COMPARE(Theme::forStyle(WindowStyle::Light).flyoutBackground.name(),
                  std::string("#f9f9f9"));
    // The flyout's footer, as Quick Settings', on the window's solid ground.
    NIBBLER_COMPARE(Theme::forStyle(WindowStyle::Dark).flyoutFooterBackground.name(),
                  std::string("#202020"));
    NIBBLER_COMPARE(Theme::forStyle(WindowStyle::Light).flyoutFooterBackground.name(),
                  std::string("#f3f3f3"));
    NIBBLER_COMPARE(Theme::forStyle(WindowStyle::Dark).successColor.name(),
                  std::string("#6ccb5f"));
    NIBBLER_COMPARE(Theme::forStyle(WindowStyle::Light).criticalBackground.name(),
                  std::string("#fde7e9"));
}

// The charts' speeds in Nibbler's own colours, the README's and the
// server dashboard's, whatever the accent: writing blue, reading orange.
NIBBLER_TEST_CASE(chartColours_nibblersOwn)
{
    const Theme dark = Theme::forStyle(WindowStyle::Dark);
    const Theme light = Theme::forStyle(WindowStyle::Light);
    NIBBLER_COMPARE(dark.chartWriting.name(), std::string("#338ced"));
    NIBBLER_COMPARE(light.chartWriting.name(), std::string("#257de0"));
    NIBBLER_COMPARE(dark.chartReading.name(), std::string("#e76624"));
    NIBBLER_COMPARE(light.chartReading.name(), std::string("#f47230"));
}

NIBBLER_TEST_CASE(titleBar_asWindowsDrawsIt)
{
    const TitleBarStyle bar = titleBarStyle();
    NIBBLER_COMPARE(bar.height, 32);
    // The title in the navigation items' Body style (the user's wish, not
    // Windows' 12 px Caption): 14 px, regular, 16 in where nothing stands
    // before it.
    NIBBLER_COMPARE(bar.titleFontSize, 14);
    NIBBLER_COMPARE(static_cast<int>(bar.titleWeight), static_cast<int>(Font::Weight::Normal));
    NIBBLER_COMPARE(Typography::windowTitle().pixelSize, Typography::body().pixelSize);
    NIBBLER_COMPARE(static_cast<int>(Typography::windowTitle().weight),
                    static_cast<int>(Typography::body().weight));
    NIBBLER_COMPARE(bar.titleInset, 16);
    // The navigation's pane toggle before it: the navigation's glyph, 20 px
    // (a step above WinUI's 16, at the user's wish), centred 24 in, over
    // the items' icons, so 48 wide; the title right after it, at 48, where
    // the items' text starts.
    NIBBLER_COMPARE(bar.paneToggleGlyph, 20);
    NIBBLER_COMPARE(bar.paneToggleWidth, 48);
    NIBBLER_COMPARE(bar.paneToggleTitleGap, 0);
    // Caption buttons 46 wide, filling the bar's height.
    NIBBLER_COMPARE(bar.buttonWidth, 46);
    NIBBLER_COMPARE(bar.buttonHeight, 32);
    NIBBLER_COMPARE(bar.buttonHeight, bar.height);
    NIBBLER_COMPARE(bar.minimizeGlyph, 10);
    NIBBLER_COMPARE(bar.maximizeGlyph, 10);
    NIBBLER_COMPARE(bar.closeGlyph, 10);

    // The Body style's size.
    NIBBLER_COMPARE(defaultBodyFontSize(), 14);
}

NIBBLER_TEST_CASE(managerFollowsTheSettings_darkAndMicaAtFirst)
{
    ThemeManager& manager = ThemeManager::instance();
    P p;
    int changes = 0;
    const ScopedConnection counting = manager.themeChanged.connect([&changes] { ++changes; });

    manager.attachSettings(&p);
    NIBBLER_COMPARE(static_cast<int>(manager.windowStyle()), static_cast<int>(WindowStyle::Dark));
    NIBBLER_COMPARE(manager.theme().windowBackground.name(),
                  Theme::forStyle(WindowStyle::Dark).windowBackground.name());
    // Mica at first, where this Windows shows it, with nothing laid over
    // it (the system draws it as it is); the window's own colour before.
    if (manager.theme().backgroundEffect == P::BackgroundEffectMica) {
        NIBBLER_COMPARE(manager.theme().backdropFill.alpha(), 0);
    } else {
        NIBBLER_COMPARE(manager.theme().backgroundEffect, P::BackgroundEffectNone);
        NIBBLER_VERIFY(!manager.theme().backdropFill.isValid());
    }

    const int before = changes;
    p.setWindowStyle(P::WindowStyleLight);
    NIBBLER_VERIFY(changes > before);
    NIBBLER_COMPARE(static_cast<int>(manager.windowStyle()), static_cast<int>(WindowStyle::Light));
    NIBBLER_COMPARE(manager.theme().windowBackground.name(),
                  Theme::forStyle(WindowStyle::Light).windowBackground.name());

    // Acrylic, where this Windows shows it (22H2 and later), lays the
    // window's colour over the material at the chosen opacity.
    p.setBackgroundEffect(P::BackgroundEffectAcrylic);
    p.setTintOpacity(50);
    if (manager.theme().backgroundEffect == P::BackgroundEffectAcrylic) {
        NIBBLER_COMPARE(manager.theme().backdropFill.withAlpha(255).name(),
                      manager.theme().windowBackground.name());
        NIBBLER_VERIFY(std::abs(manager.theme().backdropFill.alpha() - 128) <= 1);
    } else {
        NIBBLER_COMPARE(manager.theme().backgroundEffect, P::BackgroundEffectNone);
    }

    manager.attachSettings(nullptr);
    manager.setWindowStyle(WindowStyle::Dark);
}

NIBBLER_TEST_CASE(windowButtons_wearTheThemesWashes)
{
    ThemeManager& manager = ThemeManager::instance();
    for (const WindowStyle style : kStyles) {
        manager.setWindowStyle(style);
        const Theme& t = manager.theme();
        const TitleBarStyle bar = titleBarStyle();
        const ButtonStyle button = ButtonStyle::windowButton();
        NIBBLER_COMPARE(button.defaultWidth, bar.buttonWidth);
        NIBBLER_COMPARE(button.hoverBackground.name(), t.windowButtonHover.name());
        NIBBLER_COMPARE(button.pressedBackground.name(), t.windowButtonPressed.name());
        const ButtonStyle close = ButtonStyle::windowCloseButton();
        NIBBLER_COMPARE(close.hoverBackground.name(), t.closeButtonHover.name());
    }
    manager.setWindowStyle(WindowStyle::Dark);
}
