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
// the nibble grid in white -- four squares, the bottom-right one hollow,
// centred, their sides on whole pixels at every size -- and where the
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

// The runs of opaque pixels along row `y` of the icon (columns when
// `column`), each as its first and last pixel.
std::vector<std::pair<int, int>> opaqueRuns(const NibblerWin::IconPixels& p, int at, bool column)
{
    std::vector<std::pair<int, int>> runs;
    for (int i = 0; i < p.width; ++i) {
        const int alpha = column ? alphaAt(p, at, i) : alphaAt(p, i, at);
        if (alpha != 255)
            continue;
        if (!runs.empty() && runs.back().second == i - 1)
            runs.back().second = i;
        else
            runs.push_back({ i, i });
    }
    return runs;
}

// How many pixels along row `y` (or the column) are neither clear nor
// opaque: none where the line crosses only the cells' straight sides.
int partialPixels(const NibblerWin::IconPixels& p, int at, bool column)
{
    int partial = 0;
    for (int i = 0; i < p.width; ++i) {
        const int alpha = column ? alphaAt(p, at, i) : alphaAt(p, i, at);
        partial += alpha != 0 && alpha != 255;
    }
    return partial;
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
// clear at the corners and the mark opaque in the middle of its top-left
// cell.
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
        NIBBLER_COMPARE(alphaAt(icon, size * 28 / 100, size * 28 / 100), 255);
    }
}

// The mark: one colour, white, as the taskbar's glyphs are on Windows 11's
// dark taskbar; the nibble grid -- two rows of two square cells, three
// solid and the bottom-right one a ring -- centred on the canvas and
// filling most of it. Each size is drawn on its own with the grid on whole
// pixels: a line through the middle of a row of cells crosses only clear
// and opaque pixels, and the ring's hole stays open down to 16 px.
NIBBLER_TEST_CASE(windows_theMarkIsAWhiteNibbleGrid)
{
    for (int size : { 16, 20, 24, 30, 32, 36, 40, 48, 60, 64, 72, 80, 96, 256 }) {
        NIBBLER_DATA_ROW(std::to_string(size) + " px");
        const NibblerWin::IconPixels icon = NibblerWin::applicationIcon(size);
        NIBBLER_COMPARE(icon.width, size);

        int coloured = 0;
        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x)
                coloured += alphaAt(icon, x, y) > 0 && rgbAt(icon, x, y) != 0xffffffu;
        NIBBLER_COMPARE(coloured, 0);

        // The top row of cells, across and down through the middle of the
        // top-left one: two solid cells each way, at the same places, as
        // much clear before the first as after the second.
        const int firstMiddle = size * 28 / 100;
        const auto across = opaqueRuns(icon, firstMiddle, false);
        const auto down = opaqueRuns(icon, firstMiddle, true);
        NIBBLER_COMPARE(int(across.size()), 2);
        NIBBLER_VERIFY(across == down);
        NIBBLER_COMPARE(partialPixels(icon, firstMiddle, false), 0);
        NIBBLER_COMPARE(partialPixels(icon, firstMiddle, true), 0);
        const auto [left, leftEnd] = across[0];
        const auto [right, rightEnd] = across[1];
        const int cell = leftEnd - left + 1;
        NIBBLER_COMPARE(rightEnd - right + 1, cell);
        NIBBLER_COMPARE(left, size - 1 - rightEnd);
        NIBBLER_VERIFY(right - leftEnd - 1 >= 2);          // the gap
        NIBBLER_VERIFY(left >= 1);                         // a margin
        NIBBLER_VERIFY(rightEnd - left + 1 >= size * 3 / 4);

        // The gap between the cells clear right across and down.
        const int middle = size / 2;
        NIBBLER_VERIFY(opaqueRuns(icon, middle, false).empty());
        NIBBLER_VERIFY(opaqueRuns(icon, middle, true).empty());
        NIBBLER_COMPARE(alphaAt(icon, middle, middle), 0);

        // The bottom row, through the middle of its cells: the solid cell
        // where the top-left one is, then the ring as wide as a cell, its
        // two sides as thick as each other round a hole of 2 px or more;
        // the same down through the right-hand column.
        const int lastMiddle = size - 1 - firstMiddle;
        for (const bool column : { false, true }) {
            NIBBLER_DATA_ROW(std::to_string(size) + (column ? " px, the right column" : " px, the bottom row"));
            const auto runs = opaqueRuns(icon, lastMiddle, column);
            NIBBLER_COMPARE(partialPixels(icon, lastMiddle, column), 0);
            NIBBLER_COMPARE(int(runs.size()), 3);
            NIBBLER_VERIFY(runs[0] == across[0]);
            NIBBLER_COMPARE(runs[1].first, right);
            NIBBLER_COMPARE(runs[2].second, rightEnd);
            const int ring = runs[1].second - runs[1].first + 1;
            NIBBLER_VERIFY(ring >= 1);
            NIBBLER_COMPARE(runs[2].second - runs[2].first + 1, ring);
            NIBBLER_VERIFY(cell - 2 * ring >= 2);
        }
        // The hole clear at its middle; the solid cells opaque at theirs.
        NIBBLER_COMPARE(alphaAt(icon, lastMiddle, lastMiddle), 0);
        NIBBLER_COMPARE(alphaAt(icon, firstMiddle, firstMiddle), 255);
        NIBBLER_COMPARE(alphaAt(icon, lastMiddle, firstMiddle), 255);
        NIBBLER_COMPARE(alphaAt(icon, firstMiddle, lastMiddle), 255);
        NIBBLER_COMPARE(alphaAt(icon, 0, 0), 0);
        NIBBLER_COMPARE(alphaAt(icon, size - 1, size - 1), 0);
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

// The tray icon's two marks at its bottom right, cut clear of the mark: the
// update's orange dot and the error's red square, its corners rounded, its
// sides whole pixels flush with the icon's edges. Neither reaches the
// top-left cell.
NIBBLER_TEST_CASE(windows_theMarksForAnUpdateAndAnError)
{
    for (int size : { 16, 24, 32 }) {
        NIBBLER_DATA_ROW(std::to_string(size) + " px");
        void* squareHandle = NibblerWin::applicationIconWithSquareBadge(0xffffffu, 0xE81123u, size);
        void* dotHandle = NibblerWin::applicationIconWithBadge(0xffffffu, 0xF7630Cu, size);
        NIBBLER_VERIFY(squareHandle != nullptr);
        NIBBLER_VERIFY(dotHandle != nullptr);
        const NibblerWin::IconPixels square = NibblerWin::iconPixels(squareHandle, size);
        const NibblerWin::IconPixels dot = NibblerWin::iconPixels(dotHandle, size);
        DestroyIcon(static_cast<HICON>(squareHandle));
        DestroyIcon(static_cast<HICON>(dotHandle));
        NIBBLER_COMPARE(square.width, size);

        const int side = std::max(3, static_cast<int>(std::lround(size * 0.38)));
        const int first = size - side;
        const int middle = first + side / 2;
        // Its middle row and column red and opaque from its edge to the
        // icon's, the row and column before it clear.
        int wrong = 0;
        for (int i = first; i < size; ++i) {
            wrong += alphaAt(square, i, middle) != 255 || rgbAt(square, i, middle) != 0xE81123u;
            wrong += alphaAt(square, middle, i) != 255 || rgbAt(square, middle, i) != 0xE81123u;
        }
        NIBBLER_COMPARE(wrong, 0);
        NIBBLER_COMPARE(alphaAt(square, first - 1, middle), 0);
        NIBBLER_COMPARE(alphaAt(square, middle, first - 1), 0);
        // Square, not round: solid next to its top-left corner, the
        // corner itself rounded off.
        NIBBLER_COMPARE(alphaAt(square, first + 1, first + 1), 255);
        NIBBLER_VERIFY(alphaAt(square, size - 1, size - 1) < 255);

        // The dot orange at its middle; nothing in the icon's corner.
        const int centre = size - static_cast<int>(size * 0.19f) - 1;
        NIBBLER_COMPARE(rgbAt(dot, centre, centre), 0xF7630Cu);
        NIBBLER_COMPARE(alphaAt(dot, centre, centre), 255);
        NIBBLER_COMPARE(alphaAt(dot, size - 1, size - 1), 0);

        // The top-left cell as the mark has it.
        const int cell = size * 28 / 100;
        NIBBLER_COMPARE(alphaAt(square, cell, cell), 255);
        NIBBLER_COMPARE(rgbAt(square, cell, cell), 0xffffffu);
        NIBBLER_COMPARE(alphaAt(dot, cell, cell), 255);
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
