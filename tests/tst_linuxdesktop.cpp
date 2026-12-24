#define NIBBLER_TEST_SUITE "TestLinuxDesktop"
#include "NibblerTest.h"

#include "app/AppUpdater.h"
#include "net/GitHubRelease.h"
#include "platform/NativeAppIconLinux.h"
#include "platform/Renderer.h"
#include "theme/Backdrop.h"
#include "core/settings/PersonalizationSettings.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <vector>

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

// The colour at (x, y) as 0xRRGGBB.
unsigned rgbAt(const NibblerLinux::IconPixels& icon, int x, int y)
{
    const unsigned char* p = icon.rgba.data() + (static_cast<size_t>(y) * icon.width + x) * 4;
    return (unsigned(p[0]) << 16) | (unsigned(p[1]) << 8) | unsigned(p[2]);
}

std::vector<unsigned char> readBytes(const std::string& relativePath)
{
    std::ifstream in(std::string(NIBBLER_SOURCE_DIR) + "/" + relativePath, std::ios::binary);
    return std::vector<unsigned char>(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

uint32_t bigEndian(const std::vector<unsigned char>& bytes, size_t at)
{
    return (uint32_t(bytes[at]) << 24) | (uint32_t(bytes[at + 1]) << 16) | (uint32_t(bytes[at + 2]) << 8)
           | uint32_t(bytes[at + 3]);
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

// The error's mark: a red square in the same corner, its sides whole
// pixels flush with the icon's edges, its corners rounded, a ring of
// nothing round it -- as the Windows tray icon draws it (IconBadge.h).
NIBBLER_TEST_CASE(mark_errorBadgeIsASquare)
{
    for (const int size : { 16, 24, 32 }) {
        NIBBLER_DATA_ROW(std::to_string(size) + " px");
        const NibblerLinux::IconPixels icon =
            NibblerLinux::applicationIconWithSquareBadge(0xFFFFFF, 0xE81123, size);
        NIBBLER_COMPARE(icon.width, size);
        const int side = std::max(3, static_cast<int>(std::lround(size * 0.38)));
        const int first = size - side;
        const int middle = first + side / 2;
        int wrong = 0;
        for (int i = first; i < size; ++i) {
            wrong += alphaAt(icon, i, middle) != 255 || rgbAt(icon, i, middle) != 0xE81123u;
            wrong += alphaAt(icon, middle, i) != 255 || rgbAt(icon, middle, i) != 0xE81123u;
        }
        NIBBLER_COMPARE(wrong, 0);
        NIBBLER_COMPARE(alphaAt(icon, first - 1, middle), 0);
        NIBBLER_COMPARE(alphaAt(icon, middle, first - 1), 0);
        NIBBLER_COMPARE(alphaAt(icon, first + 1, first + 1), 255);
        NIBBLER_VERIFY(alphaAt(icon, size - 1, size - 1) < 255);
        // The top-left cell is untouched by it.
        const int cell = size * 28 / 100;
        NIBBLER_COMPARE(alphaAt(icon, cell, cell), 255);
        NIBBLER_COMPARE(rgbAt(icon, cell, cell), 0xFFFFFFu);
    }
}

// The desktop's icon: the white mark on a dark rounded backplate, so it
// shows on a light dock as on a dark one. The plate's corners are clear,
// its middle edges the application's dark ground; the mark's solid cells
// white; the hollow cell's middle the plate showing through.
NIBBLER_TEST_CASE(desktopIcon_standsTheMarkOnAPlate)
{
    for (const int size : { 16, 24, 32, 48, 64, 128, 256 }) {
        NIBBLER_DATA_ROW(std::to_string(size));
        const NibblerLinux::IconPixels icon = NibblerLinux::applicationIconOnPlate(size);
        NIBBLER_COMPARE(icon.width, size);
        NIBBLER_COMPARE(icon.height, size);
        NIBBLER_COMPARE(icon.rgba.size(), static_cast<size_t>(size) * size * 4);
        // The canvas's corners clear: the plate is rounded and inset.
        NIBBLER_COMPARE(alphaAt(icon, 0, 0), 0);
        NIBBLER_COMPARE(alphaAt(icon, size - 1, 0), 0);
        NIBBLER_COMPARE(alphaAt(icon, size - 1, size - 1), 0);
        // The plate between the cells and the edge, on every side: opaque,
        // the dark ground.
        const int plateInset = (64 * size + 512) / 1024;
        const int edge = plateInset + 1;
        const int middle = size / 2;
        for (const auto& [x, y] : { std::pair { middle, edge }, std::pair { middle, size - 1 - edge },
                                    std::pair { edge, middle }, std::pair { size - 1 - edge, middle } }) {
            NIBBLER_COMPARE(alphaAt(icon, x, y), 255);
            NIBBLER_COMPARE(rgbAt(icon, x, y), 0x202020u);
        }
        // A solid cell's middle: white and opaque. The mark sits on the
        // 768 square 128 in, its cells about a fifth of the canvas across.
        const int markInset = (128 * size + 512) / 1024;
        const int inner = size - 2 * markInset;
        const int solid = markInset + inner / 4 + (inner >= 32 ? 1 : 0);
        NIBBLER_COMPARE(alphaAt(icon, solid, solid), 255);
        NIBBLER_COMPARE(rgbAt(icon, solid, solid), 0xFFFFFFu);
        // The hollow cell's middle: the plate, not a hole to the desktop.
        const int hollow = size - 1 - solid;
        NIBBLER_COMPARE(alphaAt(icon, hollow, hollow), 255);
        NIBBLER_COMPARE(rgbAt(icon, hollow, hollow), 0x202020u);
    }
    NIBBLER_VERIFY(NibblerLinux::applicationIconOnPlate(0).rgba.empty());
    // The mark the pages tint stays as it was: no plate.
    NIBBLER_COMPARE(alphaAt(NibblerLinux::applicationIcon(32), 16, 2), 0);
}

// The launcher's icon in the archive: tools/make-icons.py's PNGs, one for
// each size of the desktop's icon theme that publish/Linux/package.sh packs,
// each 8-bit RGBA at its size, its corner clear (the plate's rounding).
NIBBLER_TEST_CASE(desktopIcon_pngsForTheArchive)
{
    for (const int size : { 16, 24, 32, 48, 64, 96, 128, 256 }) {
        NIBBLER_DATA_ROW(std::to_string(size));
        const std::vector<unsigned char> png =
            readBytes("packaging/linux/nibbler-app-" + std::to_string(size) + ".png");
        NIBBLER_VERIFY(png.size() > 33);
        if (png.size() <= 33)
            continue;
        const unsigned char signature[] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n' };
        NIBBLER_VERIFY(std::equal(std::begin(signature), std::end(signature), png.begin()));
        NIBBLER_VERIFY(std::string(png.begin() + 12, png.begin() + 16) == "IHDR");
        NIBBLER_COMPARE(bigEndian(png, 16), static_cast<uint32_t>(size));
        NIBBLER_COMPARE(bigEndian(png, 20), static_cast<uint32_t>(size));
        // 8 bits a channel, colour type 6: RGBA.
        NIBBLER_COMPARE(static_cast<int>(png[24]), 8);
        NIBBLER_COMPARE(static_cast<int>(png[25]), 6);
    }
    // package.sh takes them from there, not from the Windows .ico.
    const std::vector<unsigned char> script = readBytes("publish/Linux/package.sh");
    const std::string text(script.begin(), script.end());
    NIBBLER_VERIFY(text.find("packaging/linux/nibbler-app-$size.png") != std::string::npos);
    NIBBLER_VERIFY(text.find("Nibbler.ico") == std::string::npos);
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
