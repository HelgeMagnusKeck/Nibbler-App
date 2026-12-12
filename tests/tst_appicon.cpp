#define NIBBLER_TEST_SUITE "TestAppIcon"
#include "NibblerTest.h"

#include "app/PageKit.h"
#include "icons/IconEngine.h"
#include "platform/NativeAppIconWin.h"
#include "theme/ThemeManager.h"
#include "ui/Application.h"
#include "ui/Painter.h"
#include "ui/Window.h"
#include "widgets/WindowTitleBar.h"

#include <imgui.h>
#include <imgui_internal.h>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <algorithm>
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
// a white disc that nearly fills the canvas, its mouth open to the edge and
// an eye cut out of it; and where the application draws the mark itself,
// to the theme's colours rather than white.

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

// The pixels mostly clear (alpha under half) that cannot be reached from
// the canvas's edge through others such: the holes cut in the mark.
int enclosedClearPixels(const NibblerWin::IconPixels& p, int* lowestRow)
{
    const int n = p.width;
    std::vector<char> reached(static_cast<size_t>(n) * n, 0);
    std::vector<std::pair<int, int>> todo;
    const auto clear = [&](int x, int y) { return alphaAt(p, x, y) < 128; };
    for (int i = 0; i < n; ++i) {
        for (const auto& [x, y] : { std::pair { i, 0 }, std::pair { i, n - 1 },
                                    std::pair { 0, i }, std::pair { n - 1, i } }) {
            if (clear(x, y) && !reached[size_t(y) * n + x]) {
                reached[size_t(y) * n + x] = 1;
                todo.push_back({ x, y });
            }
        }
    }
    while (!todo.empty()) {
        const auto [x, y] = todo.back();
        todo.pop_back();
        for (const auto& [dx, dy] : { std::pair { 1, 0 }, std::pair { -1, 0 },
                                      std::pair { 0, 1 }, std::pair { 0, -1 } }) {
            const int nx = x + dx, ny = y + dy;
            if (nx < 0 || ny < 0 || nx >= n || ny >= n || reached[size_t(ny) * n + nx]
                || !clear(nx, ny))
                continue;
            reached[size_t(ny) * n + nx] = 1;
            todo.push_back({ nx, ny });
        }
    }
    int count = 0;
    *lowestRow = -1;
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x)
            if (clear(x, y) && !reached[size_t(y) * n + x]) {
                ++count;
                *lowestRow = y;
            }
    return count;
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
// dark taskbar; a disc that nearly fills the canvas; its mouth open from
// the centre to the right edge; an eye cut out of it above the mouth.
NIBBLER_TEST_CASE(windows_theMarkIsAWhiteNibbler)
{
    for (int size : { 16, 24, 32, 48, 256 }) {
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

        // Nearly filling the canvas: no more than a thirty-second of it
        // clear above, below and to the left, and a pixel at least.
        const int margin = std::max(1, size / 32) + 1;
        NIBBLER_VERIFY(top <= margin);
        NIBBLER_VERIFY(bottom >= size - 1 - margin);
        NIBBLER_VERIFY(left <= margin);

        // The mouth: clear at the right edge, level with the centre, and
        // opaque opposite it.
        NIBBLER_COMPARE(alphaAt(icon, size - 1 - margin, size / 2), 0);
        NIBBLER_COMPARE(alphaAt(icon, margin + 1, size / 2), 255);

        // The eye: a hole the edge does not reach, in the upper half.
        int lowestRow = -1;
        NIBBLER_VERIFY(enclosedClearPixels(icon, &lowestRow) > 0);
        NIBBLER_VERIFY(lowestRow < size / 2);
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

// Where the application draws the mark -- the title bar, the pages -- it
// is tinted to the theme: white on the dark one, dark on the light one,
// never the white glyph on a light page.
NIBBLER_TEST_CASE(theMarkTakesTheThemesColours)
{
    using namespace nibbler;
    Application app("Nibbler test", Size(800, 600));
    Window window;
    window.resize(800, 600);
    auto* bar = new WindowTitleBar(&window, &window);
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

        ImDrawList barList(ImGui::GetDrawListSharedData());
        paintInto(barList, *bar);
        const int iconSize = titleBarStyle().iconSize;
        const Texture& barTexture = IconEngine::applicationIcon(iconSize, 1.0f);
        NIBBLER_VERIFY(!barTexture.isNull());
        const Color expected =
            window.isActiveWindow() ? t.titleForeground : t.titleInactiveForeground;
        NIBBLER_COMPARE(colourDrawnIn(barList, barTexture.id), expected.toImU32());
    }
    ThemeManager::instance().setWindowStyle(WindowStyle::Dark);
}
