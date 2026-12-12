#pragma once

#include "core/Geometry.h"
#include "theme/Color.h"
#include "Font.h"

#include <cmath>
#include <string>
#include <vector>

struct ImDrawList;

namespace nibbler {

// Where text goes in its rectangle, and a widget in its layout cell.
enum Align {
    AlignLeft = 1 << 0,
    AlignRight = 1 << 1,
    AlignHCenter = 1 << 2,
    AlignTop = 1 << 4,
    AlignBottom = 1 << 5,
    AlignVCenter = 1 << 6,
};

// Per-corner rounding for drawRoundedRect / fillRoundedRect.
enum RoundCorners {
    RoundTopLeft = 1 << 0,
    RoundTopRight = 1 << 1,
    RoundBottomLeft = 1 << 2,
    RoundBottomRight = 1 << 3,
    RoundAll = RoundTopLeft | RoundTopRight | RoundBottomLeft | RoundBottomRight,
    RoundTop = RoundTopLeft | RoundTopRight,
    RoundBottom = RoundBottomLeft | RoundBottomRight,
};

struct Pen {
    Color color;
    float width = 1.0f;
    bool none = false;

    Pen() : none(true) {}
    Pen(const Color& c, float w = 1.0f) : color(c), width(w), none(!c.isValid()) {}
};

// A pixel image the painter can draw: a texture of the renderer's with its
// logical size. Made by IconEngine.
struct Texture {
    // What the renderer calls the image: an ImTextureID, wide enough to
    // hold a pointer because that is what the renderer's texture is (a
    // shader resource view).
    unsigned long long id = 0;
    int pixelWidth = 0;
    int pixelHeight = 0;
    // Logical size, after dividing by the device pixel ratio it was
    // rasterised at.
    float width = 0;
    float height = 0;

    bool isNull() const { return id == 0; }
};

// Draws into an ImDrawList in a widget's own coordinates.
//
// A Painter is handed to a widget's paintEvent with its origin at the
// widget's top-left corner and its clip at the widget's rectangle. It
// keeps a pen and a font, saved and restored as a stack, with the origin
// and the clip, and fills and outlines rectangles, rounded rectangles,
// convex polygons and circles, strokes arcs and lines, and draws text and
// textures. Coordinates are logical pixels; ImGui rasterises them at the
// display's density.
class Painter
{
public:
    Painter(ImDrawList* list, const PointF& origin, const RectF& clip);
    ~Painter();

    Painter(const Painter&) = delete;
    Painter& operator=(const Painter&) = delete;

    // ---- state ----
    void setPen(const Pen& pen) { m_pen = pen; }
    void setPen(const Color& color) { setPen(Pen(color, 1.0f)); }
    void setFont(const Font& font) { m_font = font; }

    // Offsets every coordinate that follows.
    void translate(float dx, float dy);
    void save();
    void restore();

    // Restricts what follows to `rect` (intersected with the clip in
    // force). Balanced by restore().
    void setClipRect(const RectF& rect);

    // Pixels per logical unit of the surface being painted, for
    // rasterising at the display's density.
    float devicePixelRatio() const { return m_dpr; }
    void setDevicePixelRatio(float dpr) { m_dpr = dpr; }

    // ---- shapes ----
    void fillRect(const RectF& rect, const Color& color);
    // The pen round the edge.
    void drawRect(const RectF& rect);
    void drawRoundedRect(const RectF& rect, float radius, int roundCornerFlags);
    void fillRoundedRect(const RectF& rect, float radius, const Color& color,
                         int roundCornerFlags = 0);
    // Fills a polygon that is convex and wound clockwise on the screen,
    // which this takes as given.
    void fillConvexPolygon(const std::vector<PointF>& points, const Color& color);
    // A disc. Noted as opaque ground where `color` is opaque: as the square
    // round it rounded by the radius at every corner, which is the disc.
    void fillCircle(const PointF& center, float radius, const Color& color);
    // A ring `width` wide, centred on the circle of `radius`.
    void drawCircle(const PointF& center, float radius, const Color& color, float width = 1.0f);
    // Part of that ring, from `startRad` to `endRad`: radians, nought
    // pointing right and growing clockwise on the screen. Its ends are
    // square.
    void drawArc(const PointF& center, float radius, float startRad, float endRad,
                 const Color& color, float width = 1.0f);
    // An open line through `points`, `width` wide and anti-aliased.
    void drawPolyline(const std::vector<PointF>& points, const Color& color, float width = 1.0f);
    // The area between `line`, whose x never goes back, and the horizontal
    // line at `baseline` below it: shaded from `top` at the line's highest
    // point to `bottom` at the baseline -- an invalid `bottom` is `top` all
    // the way down. Drawn as one quad under each segment, without an
    // anti-aliased edge: neighbouring quads would each lay a translucent
    // fringe over their shared side and show it as a seam. A line drawn
    // over the top covers the edge left aliased there. Not noted as
    // opaque ground: it is no rectangle.
    void fillAreaBelow(const std::vector<PointF>& line, float baseline, const Color& top,
                       const Color& bottom = Color());
    // A fill whose shape the painter cannot tell -- a polygon -- noted as
    // opaque ground all the same where `fill` is opaque: as `rect` rounded
    // by `radius` at every corner, which it must lie within. See drawText().
    void noteOpaqueGround(const RectF& rect, const Color& fill, float radius);

    // ---- text ----
    // Draws `text` in `rect` with the Align flags, in the pen colour and
    // the current font. Single line; no wrapping.
    //
    // Where the glyphs carry subpixel coverage (FontManager::subpixelText():
    // ClearType on), the text is drawn through the renderer's text shader:
    // as subpixel text where the whole of it lies on a ground this painter
    // has filled opaque, and as greyscale text where it does not -- over
    // the background effect, which subpixel text would fringe in colour.
    void drawText(const RectF& rect, int flags, const std::string& text);

    // ---- images ----
    void drawTexture(const RectF& rect, const Texture& texture, const Color& tint = Color::white());

    // ---- what ImGui draws into the same list itself: a text field ----
    ImDrawList* drawList() const { return m_list; }
    // `p`, in this painter's coordinates, in the draw list's: the screen's.
    PointF mapToList(const PointF& p) const { return map(p); }
    // The clip in force, in the draw list's coordinates.
    const RectF& clipRect() const { return m_clip; }
    // Opens a run of text that something else draws into the list --
    // ImGui's own text input -- inside `rect`, so that it is drawn as
    // drawText() draws its own: through the renderer's text shader where
    // the glyphs carry subpixel coverage, as subpixel text on opaque
    // ground. Closed by endTextRun(), handed what this returns.
    int beginTextRun(const RectF& rect);
    void endTextRun(int run);

private:
    struct State {
        PointF origin;
        RectF clip;
        Pen pen;
        Font font;
        bool pushedClip;
    };

    // An area this painter has filled with an opaque colour, in screen
    // coordinates: a rectangle, rounded at the corners in `corners`
    // (ImDrawFlags) by `radius`, cut to the clip in force when it was
    // filled.
    struct OpaqueArea {
        RectF rect;
        float radius;
        int corners;
        RectF clip;
    };
    // Notes a fill of `rect`, mapped, as opaque ground if it is.
    void noteOpaque(const RectF& screenRect, const Color& fill, float radius = 0.0f,
                    int corners = 0);
    // Whether all of `screenBox` lies on ground filled opaque before now.
    bool onOpaqueGround(const RectF& screenBox) const;

    // How a run of text is drawn; see drawText().
    enum class TextPass { Plain, Subpixel, Grey };
    TextPass beginText(const RectF& screenBox);
    void endText(TextPass pass);

    PointF map(const PointF& p) const { return { m_origin.x + p.x, m_origin.y + p.y }; }
    // `p`, a mapped point, moved to the nearest whole device pixel. The
    // grid is the window's own: its corner (m_deviceOrigin) is device
    // pixel 0, whatever logical position it has. Snapping a widget's own
    // coordinates instead would hold only at whole scales -- at 1.5 a
    // widget at an odd logical offset would put everything it snapped
    // half a device pixel off again, and its text smeared over two pixel
    // columns.
    // Across, the nearest -- the nearest whole logical pixel at a whole
    // scale, where that is on the grid anyway; down, ties go up the
    // screen rather than down. Centring text lands on one exactly -- the
    // cap band of the UI face at 14 sits a quarter pixel off the device
    // grid in a box of even height, every time -- and rounding would take
    // every one of them a device pixel below the middle.
    PointF snapToDevice(const PointF& p) const
    {
        const float grid = m_dpr > 0.0f ? m_dpr : 1.0f;
        const float across = grid == std::round(grid) ? 1.0f : grid;
        return { m_deviceOrigin.x + std::round((p.x - m_deviceOrigin.x) * across) / across,
                 m_deviceOrigin.y + std::ceil((p.y - m_deviceOrigin.y) * grid - 0.5f) / grid };
    }
    static int cornerFlags(int roundCornerFlags);

    ImDrawList* m_list;
    PointF m_origin;
    // The window's corner, where the device pixels start; see
    // snapToDevice().
    PointF m_deviceOrigin;
    RectF m_clip;
    float m_dpr = 1.0f;
    Pen m_pen;
    Font m_font;
    std::vector<State> m_stack;
    int m_clipDepth = 0;
    // Whether fills are noted as opaque ground at all: only where text
    // can be drawn as subpixel text.
    bool m_trackOpaque = false;
    std::vector<OpaqueArea> m_opaque;
};

} // namespace nibbler
