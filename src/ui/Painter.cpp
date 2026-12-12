#include "Painter.h"

#include "Font.h"
#include "platform/Renderer.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cmath>


namespace nibbler {

Painter::Painter(ImDrawList* list, const PointF& origin, const RectF& clip)
    : m_list(list)
    , m_origin(origin)
    , m_deviceOrigin(origin)
    , m_clip(clip)
    , m_trackOpaque(FontManager::instance().subpixelText())
{
    m_list->PushClipRect(ImVec2(clip.x, clip.y), ImVec2(clip.right(), clip.bottom()), true);
    ++m_clipDepth;
}

Painter::~Painter()
{
    while (!m_stack.empty())
        restore();
    while (m_clipDepth-- > 0)
        m_list->PopClipRect();
}

void Painter::translate(float dx, float dy)
{
    m_origin.x += dx;
    m_origin.y += dy;
}

void Painter::save()
{
    m_stack.push_back({ m_origin, m_clip, m_pen, m_font, false });
}

void Painter::restore()
{
    if (m_stack.empty())
        return;
    const State& state = m_stack.back();
    if (state.pushedClip) {
        m_list->PopClipRect();
        --m_clipDepth;
    }
    m_origin = state.origin;
    m_clip = state.clip;
    m_pen = state.pen;
    m_font = state.font;
    m_stack.pop_back();
}

void Painter::setClipRect(const RectF& rect)
{
    // Recorded on the current save() frame, so restore() pops it. With
    // no frame open, a frame is opened for it.
    if (m_stack.empty())
        save();
    const PointF a = map({ rect.x, rect.y });
    m_list->PushClipRect(ImVec2(a.x, a.y), ImVec2(a.x + rect.width, a.y + rect.height), true);
    ++m_clipDepth;
    m_stack.back().pushedClip = true;
    // The clip in force, for anything that asks.
    const ImVec4 clip = m_list->_ClipRectStack.back();
    m_clip = RectF(clip.x, clip.y, clip.z - clip.x, clip.w - clip.y);
}

int Painter::cornerFlags(int roundCornerFlags)
{
    if (roundCornerFlags == 0)
        return ImDrawFlags_RoundCornersAll;
    int out = 0;
    if (roundCornerFlags & RoundTopLeft) out |= ImDrawFlags_RoundCornersTopLeft;
    if (roundCornerFlags & RoundTopRight) out |= ImDrawFlags_RoundCornersTopRight;
    if (roundCornerFlags & RoundBottomLeft) out |= ImDrawFlags_RoundCornersBottomLeft;
    if (roundCornerFlags & RoundBottomRight) out |= ImDrawFlags_RoundCornersBottomRight;
    return out == 0 ? ImDrawFlags_RoundCornersNone : out;
}

void Painter::fillRect(const RectF& rect, const Color& c)
{
    if (!c.isValid() || c.a == 0 || rect.isEmpty())
        return;
    const PointF a = map({ rect.x, rect.y });
    m_list->AddRectFilled(ImVec2(a.x, a.y), ImVec2(a.x + rect.width, a.y + rect.height),
                          c.toImU32());
    noteOpaque(RectF(a.x, a.y, rect.width, rect.height), c);
}

void Painter::drawRect(const RectF& rect)
{
    const PointF a = map({ rect.x, rect.y });
    const ImVec2 lo(a.x, a.y);
    const ImVec2 hi(a.x + rect.width, a.y + rect.height);
    if (!m_pen.none && m_pen.color.a > 0)
        m_list->AddRect(lo, hi, m_pen.color.toImU32(), 0.0f, m_pen.width, 0);
}

void Painter::drawRoundedRect(const RectF& rect, float radius, int roundCornerFlags)
{
    const PointF a = map({ rect.x, rect.y });
    const ImVec2 lo(a.x, a.y);
    const ImVec2 hi(a.x + rect.width, a.y + rect.height);
    const int flags = cornerFlags(roundCornerFlags);
    if (!m_pen.none && m_pen.color.a > 0)
        m_list->AddRect(lo, hi, m_pen.color.toImU32(), radius, m_pen.width, flags);
}

void Painter::fillRoundedRect(const RectF& rect, float radius, const Color& c, int roundCornerFlags)
{
    if (!c.isValid() || c.a == 0 || rect.isEmpty())
        return;
    const PointF a = map({ rect.x, rect.y });
    const int flags = cornerFlags(roundCornerFlags);
    m_list->AddRectFilled(ImVec2(a.x, a.y), ImVec2(a.x + rect.width, a.y + rect.height), c.toImU32(),
                          radius, flags);
    noteOpaque(RectF(a.x, a.y, rect.width, rect.height), c, radius, flags);
}

void Painter::fillConvexPolygon(const std::vector<PointF>& points, const Color& c)
{
    if (points.size() < 3 || !c.isValid() || c.a == 0)
        return;
    std::vector<ImVec2> mapped;
    mapped.reserve(points.size());
    for (const PointF& p : points) {
        const PointF m = map(p);
        mapped.emplace_back(m.x, m.y);
    }
    m_list->AddConvexPolyFilled(mapped.data(), static_cast<int>(mapped.size()), c.toImU32());
}

void Painter::fillCircle(const PointF& center, float radius, const Color& c)
{
    if (!c.isValid() || c.a == 0 || radius <= 0.0f)
        return;
    const PointF m = map(center);
    m_list->AddCircleFilled(ImVec2(m.x, m.y), radius, c.toImU32());
    noteOpaque(RectF(m.x - radius, m.y - radius, 2.0f * radius, 2.0f * radius), c, radius,
               ImDrawFlags_RoundCornersAll);
}

void Painter::drawCircle(const PointF& center, float radius, const Color& c, float width)
{
    if (!c.isValid() || c.a == 0 || radius <= 0.0f || width <= 0.0f)
        return;
    const PointF m = map(center);
    m_list->AddCircle(ImVec2(m.x, m.y), radius, c.toImU32(), 0, width);
}

void Painter::drawArc(const PointF& center, float radius, float startRad, float endRad,
                      const Color& c, float width)
{
    if (!c.isValid() || c.a == 0 || radius <= 0.0f || width <= 0.0f || startRad == endRad)
        return;
    const PointF m = map(center);
    m_list->PathArcTo(ImVec2(m.x, m.y), radius, startRad, endRad);
    m_list->PathStroke(c.toImU32(), width, ImDrawFlags_None);
}

void Painter::drawPolyline(const std::vector<PointF>& points, const Color& c, float width)
{
    if (points.size() < 2 || !c.isValid() || c.a == 0 || width <= 0.0f)
        return;
    std::vector<ImVec2> mapped;
    mapped.reserve(points.size());
    for (const PointF& p : points) {
        const PointF m = map(p);
        mapped.emplace_back(m.x, m.y);
    }
    m_list->AddPolyline(mapped.data(), static_cast<int>(mapped.size()), c.toImU32(), width,
                        ImDrawFlags_None);
}

void Painter::fillAreaBelow(const std::vector<PointF>& line, float baseline, const Color& top,
                            const Color& bottom)
{
    const Color low = bottom.isValid() ? bottom : top;
    if (line.size() < 2 || !top.isValid() || (top.a == 0 && low.a == 0))
        return;

    // The shade goes by height alone, from the line's highest point down:
    // a colour that is linear in y is linear across every triangle, so the
    // rasteriser's interpolation between the corners draws it exactly.
    float highest = baseline;
    for (const PointF& p : line)
        highest = std::min(highest, p.y);
    const float span = baseline - highest;
    const auto shade = [&](float y) {
        const float t = span > 0.0f ? std::clamp((y - highest) / span, 0.0f, 1.0f) : 0.0f;
        const auto mix = [t](int a, int b) {
            return static_cast<int>(std::lround(a + (b - a) * t));
        };
        return Color(mix(top.r, low.r), mix(top.g, low.g), mix(top.b, low.b), mix(top.a, low.a))
            .toImU32();
    };

    const ImDrawListFlags savedFlags = m_list->Flags;
    m_list->Flags &= ~ImDrawListFlags_AntiAliasedFill;
    const ImVec2 uv = m_list->_Data->TexUvWhitePixel;
    const float base = map({ 0.0f, baseline }).y;
    const ImU32 baseColor = shade(baseline);
    const int quads = static_cast<int>(line.size()) - 1;
    m_list->PrimReserve(quads * 6, quads * 4);
    for (int i = 0; i < quads; ++i) {
        const PointF a = map(line[i]);
        const PointF b = map(line[i + 1]);
        const auto first = static_cast<ImDrawIdx>(m_list->_VtxCurrentIdx);
        m_list->PrimWriteVtx(ImVec2(a.x, a.y), uv, shade(line[i].y));
        m_list->PrimWriteVtx(ImVec2(b.x, b.y), uv, shade(line[i + 1].y));
        m_list->PrimWriteVtx(ImVec2(b.x, base), uv, baseColor);
        m_list->PrimWriteVtx(ImVec2(a.x, base), uv, baseColor);
        m_list->PrimWriteIdx(first);
        m_list->PrimWriteIdx(static_cast<ImDrawIdx>(first + 1));
        m_list->PrimWriteIdx(static_cast<ImDrawIdx>(first + 2));
        m_list->PrimWriteIdx(first);
        m_list->PrimWriteIdx(static_cast<ImDrawIdx>(first + 2));
        m_list->PrimWriteIdx(static_cast<ImDrawIdx>(first + 3));
    }
    m_list->Flags = savedFlags;
}

void Painter::drawText(const RectF& rect, int flags, const std::string& text)
{
    if (text.empty() || m_pen.none)
        return;

    const FontMetrics metrics(m_font);
    ImFont* font = metrics.imFont();
    if (!font)
        return;
    const float size = metrics.imSize();
    // Measured whatever the alignment: beginText() needs the box to tell
    // whether the text lies on opaque ground.
    const float width = metrics.horizontalAdvanceF(text);
    // The box the glyphs are drawn into, not the rounded-up one the
    // layout reserved -- see FontMetrics::renderAscent.
    const float height = metrics.renderHeight();

    float x = rect.x;
    if (flags & AlignRight)
        x = rect.right() - width;
    else if (flags & AlignHCenter)
        x = rect.x + (rect.width - width) / 2.0f;

    float y = rect.y;
    if (flags & AlignBottom) {
        y = rect.bottom() - height;
    } else if (flags & AlignVCenter) {
        // On the capitals rather than on the font's box. The ascent
        // carries the face's internal leading and the descent is
        // shorter than it, so a centred box leaves the text sitting low
        // -- three quarters of a pixel of it in a title bar, against an
        // icon beside it that is centred on its own bounds. Where there
        // is no 'H' to measure, the box is all there is.
        const float capCenter = metrics.capCenter();
        y = capCenter > 0.0f ? rect.y + rect.height / 2.0f - capCenter
                             : rect.y + (rect.height - height) / 2.0f;
    }

    // ImGui puts the glyphs' ascent line at the position it is given.
    //
    // Snapped to the device pixel, not the logical one, and across as
    // well as down: on a 2x display a half-pixel of placement is a whole
    // pixel on the screen, and at 1.5 a whole logical pixel is half a
    // device pixel every other time. The glyphs' advances and offsets
    // are whole device pixels (hinted), so a text that starts on one
    // stays on them.
    const PointF at = snapToDevice(map({ x, y }));
    const ImVec4 clip(m_clip.x, m_clip.y, m_clip.right(), m_clip.bottom());
    // ImGui snaps text to the logical pixel of its own accord, which
    // throws away the half-pixel `at` was just placed on. The position
    // is already on the device grid -- the finer of the two on a 2x
    // display -- so keep it.
    const ImDrawListFlags savedFlags = m_list->Flags;
    m_list->Flags |= ImDrawListFlags_TextNoPixelSnap;
    // The glyphs' box, and a device pixel either side for the subpixel
    // filter's spread.
    const float bleed = 1.0f / (m_dpr > 0.0f ? m_dpr : 1.0f);
    const TextPass pass = beginText(RectF(at.x - bleed, at.y, width + 2.0f * bleed, height));
    font->RenderText(m_list, size, ImVec2(at.x, at.y), m_pen.color.toImU32(), clip,
                     text.c_str(), text.c_str() + text.size(), 0.0f, true);
    endText(pass);
    m_list->Flags = savedFlags;
}

void Painter::noteOpaqueGround(const RectF& rect, const Color& fill, float radius)
{
    const PointF a = map({ rect.x, rect.y });
    noteOpaque(RectF(a.x, a.y, rect.width, rect.height), fill, radius,
               ImDrawFlags_RoundCornersAll);
}

void Painter::noteOpaque(const RectF& screenRect, const Color& fill, float radius, int corners)
{
    // Only what is opaque in the end: the opacity in force counts too.
    if (!m_trackOpaque || fill.a != 255)
        return;
    m_opaque.push_back({ screenRect, radius, corners, m_clip });
}

bool Painter::onOpaqueGround(const RectF& box) const
{
    const auto inside = [](const OpaqueArea& area, float x, float y) {
        const RectF& r = area.rect;
        if (x < r.x || y < r.y || x > r.right() || y > r.bottom())
            return false;
        if (x < area.clip.x || y < area.clip.y || x > area.clip.right() || y > area.clip.bottom())
            return false;
        const float radius = area.radius;
        if (radius <= 0.0f)
            return true;
        // In a rounded corner's square, within the arc.
        const bool left = x < r.x + radius;
        const bool right = x > r.right() - radius;
        const bool top = y < r.y + radius;
        const bool bottom = y > r.bottom() - radius;
        int corner = 0;
        if (top && left)
            corner = ImDrawFlags_RoundCornersTopLeft;
        else if (top && right)
            corner = ImDrawFlags_RoundCornersTopRight;
        else if (bottom && left)
            corner = ImDrawFlags_RoundCornersBottomLeft;
        else if (bottom && right)
            corner = ImDrawFlags_RoundCornersBottomRight;
        if (corner == 0 || (area.corners & corner) == 0)
            return true;
        const float cx = left ? r.x + radius : r.right() - radius;
        const float cy = top ? r.y + radius : r.bottom() - radius;
        return (x - cx) * (x - cx) + (y - cy) * (y - cy) <= radius * radius;
    };
    // The latest first: what the text lies on was most often filled just
    // before it. All four corners in one area is all of the box, the area
    // being convex.
    for (auto it = m_opaque.rbegin(); it != m_opaque.rend(); ++it) {
        if (inside(*it, box.x, box.y) && inside(*it, box.right(), box.y)
            && inside(*it, box.x, box.bottom()) && inside(*it, box.right(), box.bottom()))
            return true;
    }
    return false;
}

Painter::TextPass Painter::beginText(const RectF& screenBox)
{
    if (!FontManager::instance().subpixelText())
        return TextPass::Plain;
    const bool subpixel = onOpaqueGround(screenBox);
    m_list->AddCallback(subpixel ? &Renderer::subpixelText : &Renderer::greyText, nullptr);
    return subpixel ? TextPass::Subpixel : TextPass::Grey;
}

void Painter::endText(TextPass pass)
{
    if (pass == TextPass::Plain)
        return;
    // The backend's own state back.
    if (const ImDrawCallback reset = ImGui::GetPlatformIO().DrawCallback_ResetRenderState)
        m_list->AddCallback(reset, nullptr);
}

int Painter::beginTextRun(const RectF& rect)
{
    const PointF a = map({ rect.x, rect.y });
    return static_cast<int>(beginText(RectF(a.x, a.y, rect.width, rect.height)));
}

void Painter::endTextRun(int run)
{
    endText(static_cast<TextPass>(run));
}

void Painter::drawTexture(const RectF& rect, const Texture& texture, const Color& tint)
{
    if (texture.isNull())
        return;
    const PointF a = map({ rect.x, rect.y });
    m_list->AddImage(ImTextureRef(static_cast<ImTextureID>(texture.id)), ImVec2(a.x, a.y),
                     ImVec2(a.x + rect.width, a.y + rect.height), ImVec2(0, 0), ImVec2(1, 1),
                     tint.toImU32());
}

} // namespace nibbler
