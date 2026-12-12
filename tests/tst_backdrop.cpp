#define NIBBLER_TEST_SUITE "TestBackdrop"
#include "NibblerTest.h"

#include "core/settings/PersonalizationSettings.h"
#include "theme/Backdrop.h"

#include <cstdlib>
#include <string>
#include <vector>

using namespace nibbler;

// The main window's background effect: what it lays over the system's
// material -- the page's colour at its opacity, the material whole under
// it -- and the settings it is made of.

namespace {

using P = PersonalizationSettings;

bool near(int a, int b)
{
    return std::abs(a - b) <= 1;
}

} // namespace

NIBBLER_TEST_CASE(fill_noTint_isNothing)
{
    const Color fill = Backdrop::fill(Color(255, 0, 0), 0);
    NIBBLER_COMPARE(fill.alpha(), 0);
}

NIBBLER_TEST_CASE(fill_isTheTintAtItsOpacity)
{
    // The tint at 60 %: the tint's colour, 60 % of it.
    const Color fill = Backdrop::fill(Color(200, 100, 50), 60);
    NIBBLER_VERIFY(near(fill.alpha(), 153));
    NIBBLER_COMPARE(fill.r, 200);
    NIBBLER_COMPARE(fill.g, 100);
    NIBBLER_COMPARE(fill.b, 50);
}

NIBBLER_TEST_CASE(fill_holdsTheOpacityToPercent)
{
    const Color over = Backdrop::fill(Color(255, 255, 255), 250);
    NIBBLER_COMPARE(over.alpha(), 255);
    NIBBLER_COMPARE(over.r, 255);
    NIBBLER_COMPARE(Backdrop::fill(Color(255, 255, 255), -40).alpha(), 0);
}

NIBBLER_TEST_CASE(premultiplied_scalesTheChannels)
{
    const Color p = Backdrop::premultiplied(Color(200, 100, 50, 128));
    NIBBLER_VERIFY(near(p.r, 100));
    NIBBLER_VERIFY(near(p.g, 50));
    NIBBLER_VERIFY(near(p.b, 25));
    NIBBLER_COMPARE(p.alpha(), 128);
}

NIBBLER_TEST_CASE(effectFor_asWindowsHasThem)
{
    NIBBLER_COMPARE(Backdrop::effectFor(P::BackgroundEffectNone), P::BackgroundEffectNone);
    NIBBLER_COMPARE(Backdrop::effectFor(42), P::BackgroundEffectNone);
    const std::vector<int> offered = Backdrop::offeredEffects();
    NIBBLER_COMPARE(offered.front(), P::BackgroundEffectNone);
    // Windows 11 22H2 and later: Mica and acrylic, each as stored. Before
    // it: None alone, whatever is stored.
    if (offered.size() == 1) {
        NIBBLER_COMPARE(Backdrop::effectFor(P::BackgroundEffectMica), P::BackgroundEffectNone);
        NIBBLER_COMPARE(Backdrop::effectFor(P::BackgroundEffectAcrylic), P::BackgroundEffectNone);
    } else {
        const std::vector<int> all = { P::BackgroundEffectNone, P::BackgroundEffectMica,
                                       P::BackgroundEffectAcrylic };
        NIBBLER_COMPARE(offered, all);
        NIBBLER_COMPARE(Backdrop::effectFor(P::BackgroundEffectMica), P::BackgroundEffectMica);
        NIBBLER_COMPARE(Backdrop::effectFor(P::BackgroundEffectAcrylic),
                        P::BackgroundEffectAcrylic);
    }
}

NIBBLER_TEST_CASE(settings_micaAtFirst_andHeldToWhatThereIs)
{
    P p;
    // Mica until another is chosen, as Windows 11's Settings app has it.
    NIBBLER_COMPARE(P::DefaultBackgroundEffect, P::BackgroundEffectMica);
    NIBBLER_COMPARE(p.backgroundEffect(), P::BackgroundEffectMica);
    NIBBLER_COMPARE(p.tintOpacity(), P::DefaultTintOpacity);
    // From the settings database, so held to what there is: the default
    // for one there is not.
    p.setBackgroundEffect(P::BackgroundEffectAcrylic);
    p.setBackgroundEffect(7);
    NIBBLER_COMPARE(p.backgroundEffect(), P::DefaultBackgroundEffect);
    p.setTintOpacity(140);
    NIBBLER_COMPARE(p.tintOpacity(), 100);
    p.setTintOpacity(-5);
    NIBBLER_COMPARE(p.tintOpacity(), 0);
}

NIBBLER_TEST_CASE(settings_storedUnderTheirKeys)
{
    P p;
    std::string key;
    Variant value;
    p.settingChanged.connect([&key, &value](const std::string& k, const Variant& v) {
        key = k;
        value = v;
    });
    // A key of its own since Mica became the default: the old one held
    // None, which no one had chosen.
    p.setBackgroundEffect(P::BackgroundEffectAcrylic);
    NIBBLER_COMPARE(key, std::string("Settings/Personalization/windowBackdrop"));
    NIBBLER_COMPARE(value.get<int>(), P::BackgroundEffectAcrylic);
    p.setTintOpacity(30);
    NIBBLER_COMPARE(key, std::string("Settings/Personalization/tintOpacity"));
    NIBBLER_COMPARE(value.get<int>(), 30);

    p.resetToDefaults();
    NIBBLER_COMPARE(p.backgroundEffect(), P::DefaultBackgroundEffect);
    NIBBLER_COMPARE(p.tintOpacity(), P::DefaultTintOpacity);
}
