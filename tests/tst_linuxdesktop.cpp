#define NIBBLER_TEST_SUITE "TestLinuxDesktop"
#include "NibblerTest.h"

#include "app/AppUpdater.h"
#include "net/GitHubRelease.h"
#include "platform/NativeAppIconLinux.h"
#include "platform/Renderer.h"
#include "theme/Backdrop.h"
#include "core/settings/PersonalizationSettings.h"

#include <optional>
#include <string>

using namespace nibbler;

// What the Linux side of the application does differently from Windows'
// and needs no window or desktop to check: the mark drawn in code (no
// executable carries an icon), no material behind the windows, the update
// that opens the release's page rather than installing.

namespace {

int alphaAt(const NibblerLinux::IconPixels& icon, int x, int y)
{
    return icon.rgba[(static_cast<size_t>(y) * icon.width + x) * 4 + 3];
}

} // namespace

NIBBLER_TEST_CASE(mark_isDrawnAtEachSize)
{
    for (const int size : { 16, 22, 24, 32, 48, 64, 128, 256 }) {
        const NibblerLinux::IconPixels icon = NibblerLinux::applicationIcon(size);
        NIBBLER_COMPARE(icon.width, size);
        NIBBLER_COMPARE(icon.height, size);
        NIBBLER_COMPARE(icon.rgba.size(), static_cast<size_t>(size) * size * 4);
        // The corners clear, the margin round the mark.
        NIBBLER_COMPARE(alphaAt(icon, 0, 0), 0);
        NIBBLER_COMPARE(alphaAt(icon, size - 1, size - 1), 0);
        // A solid cell's middle is solid and white; the hollow cell's middle
        // is open.
        const int quarter = size / 4 + (size >= 32 ? 1 : 0);
        NIBBLER_COMPARE(alphaAt(icon, quarter, quarter), 255);
        const size_t at = (static_cast<size_t>(quarter) * size + quarter) * 4;
        NIBBLER_COMPARE(static_cast<int>(icon.rgba[at]), 255);
        NIBBLER_COMPARE(alphaAt(icon, size - 1 - quarter, size - 1 - quarter), 0);
    }
    NIBBLER_VERIFY(NibblerLinux::applicationIcon(0).rgba.empty());
}

NIBBLER_TEST_CASE(mark_takesTheColourAsked)
{
    const NibblerLinux::IconPixels icon = NibblerLinux::applicationIconIn(0x102030, 32);
    const int q = 9;
    const size_t at = (static_cast<size_t>(q) * 32 + q) * 4;
    NIBBLER_COMPARE(static_cast<int>(icon.rgba[at]), 0x10);
    NIBBLER_COMPARE(static_cast<int>(icon.rgba[at + 1]), 0x20);
    NIBBLER_COMPARE(static_cast<int>(icon.rgba[at + 2]), 0x30);
    NIBBLER_COMPARE(static_cast<int>(icon.rgba[at + 3]), 255);
}

NIBBLER_TEST_CASE(mark_badgeSitsBottomRight)
{
    const int size = 32;
    const NibblerLinux::IconPixels icon = NibblerLinux::applicationIconWithBadge(0xFFFFFF, 0xF7630C, size);
    // The dot's middle: the badge's colour, opaque.
    const int c = size - static_cast<int>(size * 0.19f) - 1;
    const size_t at = (static_cast<size_t>(c) * size + c) * 4;
    NIBBLER_COMPARE(static_cast<int>(icon.rgba[at]), 0xF7);
    NIBBLER_COMPARE(static_cast<int>(icon.rgba[at + 1]), 0x63);
    NIBBLER_COMPARE(static_cast<int>(icon.rgba[at + 2]), 0x0C);
    NIBBLER_COMPARE(alphaAt(icon, c, c), 255);
    // The top-left cell is untouched by it.
    NIBBLER_COMPARE(alphaAt(icon, 9, 9), 255);
}

NIBBLER_TEST_CASE(noMaterialBehindTheWindows)
{
    using P = PersonalizationSettings;
    NIBBLER_COMPARE(Backdrop::effectFor(P::BackgroundEffectMica), static_cast<int>(P::BackgroundEffectNone));
    NIBBLER_COMPARE(Backdrop::effectFor(P::BackgroundEffectAcrylic), static_cast<int>(P::BackgroundEffectNone));
    NIBBLER_COMPARE(Backdrop::offeredEffects().size(), static_cast<size_t>(1));
    // Greyscale text: no subpixel blending in the OpenGL renderer.
    NIBBLER_VERIFY(!Renderer::subpixelTextAvailable());
}

NIBBLER_TEST_CASE(update_takesAReleaseWithoutAnInstaller)
{
    // A release with nothing for Linux to install is still the version to
    // tell of: the update opens its page.
    GitHubRelease::Release release;
    release.tag = "v9.0.0";
    release.version = "9.0.0";
    release.pageUrl = "https://github.com/HelgeMagnusKeck/Nibbler-App/releases/tag/v9.0.0";
    std::string error;
    const std::optional<AppReleaseInfo> info = AppUpdate::fromRelease(release, &error);
    NIBBLER_VERIFY(info.has_value());
    NIBBLER_VERIFY(error.empty());
    NIBBLER_COMPARE(info->version, std::string("9.0.0"));
    NIBBLER_VERIFY(info->installerName.empty());
}

NIBBLER_TEST_CASE(update_readsItsArgument)
{
    NIBBLER_VERIFY(AppUpdate::startedByUpdate(L"/opt/nibbler/Nibbler --updated"));
    NIBBLER_VERIFY(AppUpdate::startedByUpdate(L"Nibbler --UPDATED"));
    NIBBLER_VERIFY(!AppUpdate::startedByUpdate(L"Nibbler"));
    NIBBLER_VERIFY(!AppUpdate::startedByUpdate(L"--updated"));
    NIBBLER_VERIFY(!AppUpdate::startedByUpdate(L"Nibbler --updatedd"));
    NIBBLER_VERIFY(!AppUpdate::startedByUpdate(L""));
}
