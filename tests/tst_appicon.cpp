#define NIBBLER_TEST_SUITE "TestAppIcon"
#include "NibblerTest.h"

#include "app/PageKit.h"
#include "icons/IconEngine.h"
#include "platform/NativeAppIconWin.h"
#include "theme/PlatformStyle.h"
#include "theme/ThemeManager.h"
#include "theme/Typography.h"
#include "ui/Application.h"
#include "ui/Font.h"
#include "ui/Painter.h"
#include "ui/Window.h"
#include "widgets/Button.h"
#include "widgets/NavigationView.h"
#include "widgets/WindowTitleBar.h"

#include <imgui.h>
#include <imgui_internal.h>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <set>
#include <string>
#include <utility>
#include <vector>

// The application icon tools/make-icons.py draws: the .ico holds every size
// Windows asks for, each image square at its size, and the title bar takes
// its icon from the executable's own resource. The tests hold the files to
// their shape, the icon to a clear canvas round an opaque mark, the mark to
// a white brain that nearly fills the canvas, its mouth open to the edge
// and as many grooves cut into it as its size carries; and where the
// application draws the mark itself, to the theme's colours rather than
// white.

namespace {

std::vector<unsigned char> readFile(const std::string& relativePath)
{
    std::ifstream in(std::string(NIBBLER_SOURCE_DIR) + "/" + relativePath, std::ios::binary);
    return std::vector<unsigned char>(std::istreambuf_iterator<char>(in), {});
}

unsigned littleEndian16(const std::vector<unsigned char>& d, size_t at)
{
    return d[at] | (d[at + 1] << 8);
}

uint32_t littleEndian32(const std::vector<unsigned char>& d, size_t at)
{
    return uint32_t(d[at]) | (uint32_t(d[at + 1]) << 8) | (uint32_t(d[at + 2]) << 16)
         | (uint32_t(d[at + 3]) << 24);
}

uint32_t bigEndian32(const std::vector<unsigned char>& d, size_t at)
{
    return (uint32_t(d[at]) << 24) | (uint32_t(d[at + 1]) << 16)
         | (uint32_t(d[at + 2]) << 8) | uint32_t(d[at + 3]);
}

// The width and height of an image an .ico entry holds, from its own
// header: a PNG's IHDR, or a bitmap's BITMAPINFOHEADER, whose height counts
// the colour image and the mask under it together. 0 when it is neither.
std::pair<int, int> imageSize(const std::vector<unsigned char>& d, size_t at, size_t length)
{
    static const unsigned char signature[] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n' };
    if (length >= 24
        && std::equal(std::begin(signature), std::end(signature),
                      d.begin() + static_cast<std::ptrdiff_t>(at)))
        return { int(bigEndian32(d, at + 16)), int(bigEndian32(d, at + 20)) };
    if (length >= 40 && littleEndian32(d, at) >= 40)
        return { int(littleEndian32(d, at + 4)), int(littleEndian32(d, at + 8)) / 2 };
    return { 0, 0 };
}

int alphaAt(const NibblerWin::IconPixels& p, int x, int y)
{
    return p.rgba[(static_cast<size_t>(y) * p.width + x) * 4 + 3];
}

uint32_t rgbAt(const NibblerWin::IconPixels& p, int x, int y)
{
    const unsigned char* px = &p.rgba[(static_cast<size_t>(y) * p.width + x) * 4];
    return (uint32_t(px[0]) << 16) | (uint32_t(px[1]) << 8) | px[2];
}

// Where a point of the mark's unit box (x to the right, y up) lands on the
// icon `size` across, by tools/make-icons.py's fit: the outline's bounding
// box centred, its larger side, the width, reaching both edges.
std::pair<int, int> markPixel(int size, double x, double y)
{
    constexpr double left = -1.015841, right = 1.004279, bottom = -0.8, top = 0.895;
    const double scale = size / std::max(right - left, top - bottom);
    return { int(size / 2.0 + (x - (left + right) / 2) * scale),
             int(size / 2.0 - (y - (bottom + top) / 2) * scale) };
}

// The least alpha at a pixel and the four beside it: a groove cut through
// there, even a thin one at 16 px, leaves one of them well under opaque.
int leastAlphaAround(const NibblerWin::IconPixels& p, std::pair<int, int> at)
{
    int least = 255;
    for (const auto& [dx, dy] : { std::pair { 0, 0 }, std::pair { 1, 0 }, std::pair { -1, 0 },
                                  std::pair { 0, 1 }, std::pair { 0, -1 } })
        least = std::min(least, alphaAt(p, at.first + dx, at.second + dy));
    return least;
}

// The colour the texture `id` was first drawn in in `list`, as ImGui packs
// it; 0 where it was not drawn.
ImU32 colourDrawnIn(const ImDrawList& list, unsigned long long id)
{
    for (const ImDrawCmd& cmd : list.CmdBuffer) {
        if (cmd.TexRef._TexID != static_cast<ImTextureID>(id) || cmd.ElemCount == 0)
            continue;
        return list.VtxBuffer[cmd.VtxOffset + list.IdxBuffer[cmd.IdxOffset]].col;
    }
    return 0;
}

// `widget` painted into a draw list of the test's own, as a frame paints
// the window's.
void paintInto(ImDrawList& list, nibbler::Widget& widget)
{
    list._ResetForNewFrame();
    list._SetPixelDensity(1.0f);
    list.PushClipRect(ImVec2(0, 0), ImVec2(800, 600));
    list.PushTexture(ImGui::GetIO().Fonts->TexRef);
    nibbler::Painter painter(&list, nibbler::PointF(0, 0), nibbler::RectF(0, 0, 800, 600));
    widget.render(painter);
}

} // namespace

// Windows 11 asks for these at its scales (16 at 100 % up to 256), and
// takes the one drawn for a size rather than scaling another.
NIBBLER_TEST_CASE(windows_icoHoldsEverySize)
{
    const auto ico = readFile("packaging/windows/Nibbler.ico");
    NIBBLER_VERIFY(ico.size() > 6);
    NIBBLER_COMPARE(int(littleEndian16(ico, 0)), 0);
    NIBBLER_COMPARE(int(littleEndian16(ico, 2)), 1);   // an icon, not a cursor
    const unsigned count = littleEndian16(ico, 4);
    NIBBLER_VERIFY(ico.size() >= 6 + size_t(count) * 16);

    std::set<int> sizes;
    for (unsigned i = 0; i < count; ++i) {
        const size_t entry = 6 + size_t(i) * 16;
        NIBBLER_DATA_ROW("entry " + std::to_string(i));
        // 0 in the directory is 256.
        const int width = ico[entry] == 0 ? 256 : ico[entry];
        const int height = ico[entry + 1] == 0 ? 256 : ico[entry + 1];
        NIBBLER_COMPARE(height, width);

        const size_t length = littleEndian32(ico, entry + 8);
        const size_t offset = littleEndian32(ico, entry + 12);
        NIBBLER_VERIFY(offset + length <= ico.size());
        const auto [imageWidth, imageHeight] = imageSize(ico, offset, length);
        NIBBLER_COMPARE(imageWidth, width);
        NIBBLER_COMPARE(imageHeight, width);

        sizes.insert(width);
    }
    for (int wanted : { 16, 20, 24, 30, 32, 36, 40, 48, 60, 64, 72, 80, 96, 256 }) {
        NIBBLER_DATA_ROW(std::to_string(wanted) + " px");
        NIBBLER_VERIFY(sizes.count(wanted) == 1);
    }
}

// The title bar's icon: the executable's own, the .ico's image for each
// size rather than the large one scaled -- here at 100 % and 150 % --
// clear at the corners and the mark opaque left of the centre, where the
// mouth is not.
NIBBLER_TEST_CASE(windows_titleBarIconFromTheExecutable)
{
    NIBBLER_VERIFY(NibblerWin::applicationIcon(0).rgba.empty());
    for (int size : { 16, 24 }) {
        NIBBLER_DATA_ROW(std::to_string(size) + " px");
        const NibblerWin::IconPixels icon = NibblerWin::applicationIcon(size);
        NIBBLER_COMPARE(icon.width, size);
        NIBBLER_COMPARE(icon.height, size);
        NIBBLER_COMPARE(icon.rgba.size(), static_cast<size_t>(size) * size * 4);
        NIBBLER_COMPARE(alphaAt(icon, 0, 0), 0);
        NIBBLER_COMPARE(alphaAt(icon, size / 4, size / 2), 255);
    }
}

// The mark: one colour, white, as the taskbar's glyphs are on Windows 11's
// dark taskbar; a brain that nearly fills the canvas, side to side, and
// sits in its middle top to bottom; its mouth open to the right edge; and
// its grooves fewer the smaller it is -- six from 48 px up, the lateral,
// central and temporal ones from 24 to 40 px, the lateral one alone at
// 20 px and below -- each cut where it is drawn and solid where it is not.
NIBBLER_TEST_CASE(windows_theMarkIsAWhiteBrainWithAMouth)
{
    struct Groove {
        const char* name;
        double x, y;     // the curve's midpoint, in the mark's unit box
        int fromSize;    // the least size that carries it
    };
    const Groove grooves[] = {
        { "lateral", -0.2125, 0.09, 0 },
        { "central", -0.08, 0.5875, 24 },
        { "temporal", 0.0775, -0.35375, 24 },
        { "frontal", 0.415, 0.5475, 48 },
    };

    for (int size : { 16, 20, 24, 32, 40, 48, 64, 256 }) {
        NIBBLER_DATA_ROW(std::to_string(size) + " px");
        const NibblerWin::IconPixels icon = NibblerWin::applicationIcon(size);
        NIBBLER_COMPARE(icon.width, size);

        int coloured = 0;
        int top = size, bottom = -1, left = size;
        for (int y = 0; y < size; ++y) {
            for (int x = 0; x < size; ++x) {
                const int alpha = alphaAt(icon, x, y);
                if (alpha > 0 && rgbAt(icon, x, y) != 0xffffffu)
                    ++coloured;
                if (alpha >= 128) {
                    top = std::min(top, y);
                    bottom = std::max(bottom, y);
                    left = std::min(left, x);
                }
            }
        }
        NIBBLER_COMPARE(coloured, 0);

        // Filling the canvas's width, edge to edge (the anti-aliased edge
        // may leave the first column under half opaque); as much clear
        // above as below, give or take a pixel.
        const int margin = std::max(1, size / 32) + 1;
        NIBBLER_VERIFY(left <= 1);
        NIBBLER_VERIFY(std::abs(top - (size - 1 - bottom)) <= 1);
        NIBBLER_VERIFY(bottom - top + 1 >= size * 3 / 4);

        // The mouth: clear at the right edge, level with its apex, and
        // opaque opposite it.
        const int mouthRow = markPixel(size, 0.16, -0.03).second;
        NIBBLER_COMPARE(alphaAt(icon, size - 1 - margin, mouthRow), 0);
        NIBBLER_COMPARE(alphaAt(icon, margin + 1, mouthRow), 255);

        for (const Groove& groove : grooves) {
            NIBBLER_DATA_ROW(std::to_string(size) + " px, the " + groove.name + " groove");
            const int least = leastAlphaAround(icon, markPixel(size, groove.x, groove.y));
            if (size >= groove.fromSize)
                NIBBLER_VERIFY(least <= 160);
            else
                NIBBLER_COMPARE(least, 255);
        }
    }
}

// The mark in another colour, as the tray icon takes it on a light
// taskbar: the same shape, every pixel in the one colour.
NIBBLER_TEST_CASE(windows_theMarkInAnotherColour)
{
    for (int size : { 16, 24 }) {
        NIBBLER_DATA_ROW(std::to_string(size) + " px");
        void* handle = NibblerWin::applicationIconIn(0x123456u, size);
        NIBBLER_VERIFY(handle != nullptr);
        const NibblerWin::IconPixels made = NibblerWin::iconPixels(handle, size);
        DestroyIcon(static_cast<HICON>(handle));
        const NibblerWin::IconPixels white = NibblerWin::applicationIcon(size);
        NIBBLER_COMPARE(made.width, size);
        int wrong = 0;
        for (int y = 0; y < size; ++y) {
            for (int x = 0; x < size; ++x) {
                const int alpha = alphaAt(made, x, y);
                wrong += alpha != alphaAt(white, x, y);
                wrong += alpha > 0 && rgbAt(made, x, y) != 0x123456u;
            }
        }
        NIBBLER_COMPARE(wrong, 0);
    }
}

// Where the application draws the mark -- the pages -- it is tinted to the
// theme: white on the dark one, dark on the light one, never the white
// glyph on a light page. The title bar draws none (its left end is the
// navigation's pane toggle); the taskbar and Alt+Tab show the icon.
NIBBLER_TEST_CASE(theMarkTakesTheThemesColours)
{
    using namespace nibbler;
    Application app("Nibbler test", Size(800, 600));
    Window window;
    window.resize(800, 600);
    auto* bar = new WindowTitleBar(&window, &window);
    bar->setTitle("Nibbler");
    bar->setGeometry(Rect(0, 0, 800, bar->titleBarHeight()));
    AppMark mark(48);
    mark.setGeometry(Rect(0, 0, 48, 48));

    for (const WindowStyle style : { WindowStyle::Dark, WindowStyle::Light }) {
        NIBBLER_DATA_ROW(style == WindowStyle::Dark ? "Dark" : "Light");
        ThemeManager::instance().setWindowStyle(style);
        const Theme& t = theme();

        ImDrawList list(ImGui::GetDrawListSharedData());
        paintInto(list, mark);
        const Texture& markTexture = IconEngine::applicationIcon(48, 1.0f);
        NIBBLER_VERIFY(!markTexture.isNull());
        NIBBLER_COMPARE(colourDrawnIn(list, markTexture.id), t.primaryForegroundColor.toImU32());

        // The bar with its pane toggle shown and without: no mark at any
        // size the bar could have drawn it at.
        for (const bool toggle : { false, true }) {
            NIBBLER_DATA_ROW(std::string(style == WindowStyle::Dark ? "Dark" : "Light")
                             + (toggle ? ", with the pane toggle" : ", without"));
            bar->paneToggle()->setVisible(toggle);
            bar->activateLayout();
            ImDrawList barList(ImGui::GetDrawListSharedData());
            paintInto(barList, *bar);
            for (int size : { 16, 20, 24, 32 }) {
                const Texture& icon = IconEngine::applicationIcon(size, 1.0f);
                NIBBLER_VERIFY(!icon.isNull());
                NIBBLER_COMPARE(colourDrawnIn(barList, icon.id), ImU32(0));
            }
        }
    }
    ThemeManager::instance().setWindowStyle(WindowStyle::Dark);
}

// The title beside the pane toggle looks level with its glyph: the point
// halfway between the middle of a capital ('N') and the middle of a
// lowercase letter ('r') is at the toggle's middle or up to a pixel above
// it (the text snaps to whole pixels), never below. Centred on the
// capitals alone it was half a pixel below here, and the lowercase body
// looked low beside the glyph's middle bar.
NIBBLER_TEST_CASE(theTitleIsLevelWithThePaneToggle)
{
    using namespace nibbler;
    Application app("Nibbler test", Size(800, 600));
    Window window;
    window.resize(800, 600);
    auto* bar = new WindowTitleBar(&window, &window);
    bar->setTitle("Nibbler");
    bar->setGeometry(Rect(0, 0, 800, bar->titleBarHeight()));
    bar->paneToggle()->setVisible(true);
    bar->activateLayout();

    ImDrawList list(ImGui::GetDrawListSharedData());
    paintInto(list, *bar);

    // The only vertices around the title are its glyphs' quads (the bar's
    // fill reaches from 0 to 800, the toggle ends before the title and the
    // window buttons start far after it). The leftmost quad edge is the
    // 'N''s, the rightmost the 'r''s; each edge has the quad's top and
    // bottom corners.
    const Rect title = bar->titleRect();
    std::vector<ImVec2> glyphs;
    for (const ImDrawVert& v : list.VtxBuffer) {
        if (v.pos.x >= float(title.x - 2) && v.pos.x <= float(title.x + title.width + 12))
            glyphs.push_back(v.pos);
    }
    NIBBLER_VERIFY(!glyphs.empty());
    float left = 1e9f, right = -1e9f;
    for (const ImVec2& p : glyphs) {
        left = std::min(left, p.x);
        right = std::max(right, p.x);
    }
    float nTop = 1e9f, nBottom = -1e9f, rTop = 1e9f, rBottom = -1e9f;
    for (const ImVec2& p : glyphs) {
        if (p.x <= left + 0.25f) {
            nTop = std::min(nTop, p.y);
            nBottom = std::max(nBottom, p.y);
        } else if (p.x >= right - 0.25f) {
            rTop = std::min(rTop, p.y);
            rBottom = std::max(rBottom, p.y);
        }
    }
    NIBBLER_VERIFY(nBottom > nTop);
    NIBBLER_VERIFY(rBottom > rTop);
    // The lowercase letter's middle is below the capital's.
    NIBBLER_VERIFY((rTop + rBottom) / 2.0f > (nTop + nBottom) / 2.0f);

    const Rect toggle = bar->paneToggleRect();
    const float toggleMiddle = float(toggle.y) + float(toggle.height) / 2.0f;
    const float level = ((nTop + nBottom) / 2.0f + (rTop + rBottom) / 2.0f) / 2.0f;
    if (level > toggleMiddle || level < toggleMiddle - 1.0f) {
        char message[120];
        std::snprintf(message, sizeof message, "the title's middle is at %.2f, the toggle's at %.2f",
                      double(level), double(toggleMiddle));
        NIBBLER_FAIL(message);
    }
}

// A navigation item's text sits one pixel below centred on its capitals,
// which looked high beside the icons to the user's eye: the capital's
// ('H') middle a pixel below the icon's middle, give or take the half
// pixel the text snaps by.
NIBBLER_TEST_CASE(theNavigationTextIsLevelWithItsIcon)
{
    using namespace nibbler;
    Application app("Nibbler test", Size(800, 600));
    NavigationView nav;
    nav.addItem("Home", ":/nibbler/icons/home.svg");
    nav.setGeometry(Rect(0, 0, 320, 400));
    nav.setPaneOpen(true);
    nav.activateLayout();

    ImDrawList list(ImGui::GetDrawListSharedData());
    paintInto(list, nav);

    // The icon is the only quad in the icon column (the pane's fill reaches
    // across, the text starts after it); the text's glyphs are the only
    // quads after the column.
    const NavigationStyle style = navigationStyle();
    float iconTop = 1e9f, iconBottom = -1e9f;
    std::vector<ImVec2> glyphs;
    for (const ImDrawVert& v : list.VtxBuffer) {
        if (v.pos.x > 8.0f && v.pos.x < float(style.iconColumn))
            iconTop = std::min(iconTop, v.pos.y), iconBottom = std::max(iconBottom, v.pos.y);
        else if (v.pos.x >= float(style.textLeft) && v.pos.x < 300.0f)
            glyphs.push_back(v.pos);
    }
    NIBBLER_VERIFY(iconBottom > iconTop);
    NIBBLER_VERIFY(!glyphs.empty());
    float left = 1e9f, right = -1e9f;
    for (const ImVec2& p : glyphs) {
        left = std::min(left, p.x);
        right = std::max(right, p.x);
    }
    float hTop = 1e9f, hBottom = -1e9f, eTop = 1e9f, eBottom = -1e9f;
    for (const ImVec2& p : glyphs) {
        if (p.x <= left + 0.25f)
            hTop = std::min(hTop, p.y), hBottom = std::max(hBottom, p.y);
        else if (p.x >= right - 0.25f)
            eTop = std::min(eTop, p.y), eBottom = std::max(eBottom, p.y);
    }
    NIBBLER_VERIFY(hBottom > hTop);
    NIBBLER_VERIFY(eBottom > eTop);
    NIBBLER_VERIFY((eTop + eBottom) / 2.0f > (hTop + hBottom) / 2.0f);

    const float iconMiddle = (iconTop + iconBottom) / 2.0f;
    const float capital = (hTop + hBottom) / 2.0f;
    if (capital - iconMiddle < 0.5f || capital - iconMiddle > 1.5f) {
        char message[120];
        std::snprintf(message, sizeof message, "the capital's middle is at %.2f, the icon's at %.2f",
                      double(capital), double(iconMiddle));
        NIBBLER_FAIL(message);
    }
}
