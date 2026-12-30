// The Model view's heat grid of the routed experts and its line of tokens
// (ExpertGrid.h).

#include "ExpertGrid.h"

#include "server/ExpertOrder.h"
#include "server/ExpertRoutes.h"
#include "theme/ThemeManager.h"
#include "theme/Typography.h"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cmath>

namespace nibbler {

namespace {

// A row's height: all the room there is (the grid fills its panel), but
// never below this.
constexpr float kMinRow = 4.0f;
// Between the labels and the grid.
constexpr float kLabelGap = 6.0f;
// The bars at the right: each layer's share of distinct experts.
constexpr float kBarGap = 10.0f;
constexpr float kBarWidth = 44.0f;
// A lit cell's opacity at full heat: the latest token's are opaque, the
// ones before it a step below, so the latest stands out.
constexpr float kCurrentAlpha = 255.0f;
constexpr float kTrailAlpha = 190.0f;
// Below this a cell is not drawn: nothing the eye would see.
constexpr int kLeastAlpha = 3;
// The tooltip's padding and its distance from the pointer.
constexpr float kTipPad = 8.0f;
constexpr float kTipOffset = 14.0f;
constexpr int kLayerLabelEvery = 8;
// Under the paths the heat steps back, so the lines read: the writing
// blue and the accent are near in hue (seen live, 2026-12-14).
constexpr float kHeatUnderPaths = 0.45f;
// The older paths a step below the newest, which stands out.
constexpr float kOlderPaths = 0.7f;
// A dark casing under the newest and the highlighted paths, this much
// wider than the line, parts them from the lit cells beneath.
constexpr float kCasing = 3.0f;
constexpr float kCasingAlpha = 0.8f;
// The pinned path's strength while another token is pointed at.
constexpr float kPinnedBehind = 0.5f;
// The paths' widths: the newest, the older ones, the highlighted one.
constexpr float kNewestWidth = 2.0f;
constexpr float kTrailWidth = 1.25f;
constexpr float kHighlightWidth = 3.0f;
// The other experts' dots, against their line's strength.
constexpr float kDotShare = 0.55f;
// The label by the highlighted path's start.
constexpr float kLabelPad = 6.0f;
constexpr float kLabelOffset = 10.0f;
constexpr int kExpertLabels[] = { 0, 64, 128, 192, 255 };

} // namespace

ExpertGrid::ExpertGrid(ExpertActivity* activity, Widget* parent)
    : ThemedWidget(parent)
    , m_activity(activity)
    , m_ticker(this, [this] { return (m_activity && m_activity->animating()) || (m_order && m_order->animating()); })
{
    setSizePolicy(SizePolicy::Expanding, SizePolicy::Expanding);
    setMouseTracking(true);
}

ExpertGrid::~ExpertGrid() = default;

void ExpertGrid::setOrder(ExpertOrder* order)
{
    m_order = order;
    m_tipKey = { -1, 0, 0, 0, 0 };
    m_ticker.refresh();
    update();
}

bool ExpertGrid::ordered() const
{
    return m_order && m_activity && m_order->layers() == m_activity->layers()
        && m_order->experts() == m_activity->experts();
}

float ExpertGrid::columnOf(int layer, int expert) const
{
    return ordered() ? m_order->column(layer, expert) : static_cast<float>(expert);
}

void ExpertGrid::setShowPaths(bool show)
{
    if (show == m_showPaths)
        return;
    m_showPaths = show;
    update();
}

void ExpertGrid::setCellsOnly(bool cellsOnly)
{
    if (cellsOnly == m_cellsOnly)
        return;
    m_cellsOnly = cellsOnly;
    // Nothing to point at: a click goes to what lies beneath (the
    // flyout's chart, which switches the graph).
    setAttributeTransparentForMouse(cellsOnly);
    setMouseTracking(!cellsOnly);
    m_hovering = false;
    m_tipKey = { -1, 0, 0, 0, 0 };
    updateGeometry();
    update();
}

ExpertGrid::Parts ExpertGrid::parts() const
{
    Parts p;
    if (!m_activity)
        return p;
    const Geometry g = layout();
    p.cells = RectF(g.gridX, g.gridY, g.gridW, g.gridH);
    p.columnGap = g.gapX;
    p.rowGap = g.gapY;
    if (m_cellsOnly)
        return p;
    p.bars = RectF(g.barX, g.gridY, g.barW, g.gridH);
    p.labels = RectF(0.0f, g.labelsY, static_cast<float>(width()), g.lineH);
    p.gutter = RectF(0.0f, g.gridY, g.gridX, g.gridH);
    p.paths = m_showPaths;
    p.tooltip = true;
    p.idleHint = true;
    return p;
}

void ExpertGrid::setDevicePixelRatio(float ratio)
{
    if (!(ratio > 0.0f) || ratio == m_dpr)
        return;
    m_dpr = ratio;
    m_tipKey = { -1, 0, 0, 0, 0 };
    update();
}

int ExpertGrid::Geometry::colLeftAt(float column) const
{
    const float clamped = std::clamp(column, 0.0f, static_cast<float>(columns - 1));
    const int c = static_cast<int>(clamped);
    const float t = clamped - static_cast<float>(c);
    if (t <= 0.0f)
        return colLeft(c);
    return static_cast<int>(std::lround(static_cast<float>(colLeft(c)) * (1.0f - t) + static_cast<float>(colLeft(c + 1)) * t));
}

int ExpertGrid::Geometry::columnAt(int d) const
{
    int c = std::clamp(static_cast<int>(static_cast<long long>(d) * columns / std::max(1, colLeft(columns))), 0, columns - 1);
    while (c + 1 < columns && colLeft(c + 1) <= d)
        ++c;
    while (c > 0 && colLeft(c) > d)
        --c;
    return c;
}

int ExpertGrid::Geometry::rowAt(int d) const
{
    int l = std::clamp(static_cast<int>(static_cast<long long>(d) * layers / std::max(1, rowTop(layers))), 0, layers - 1);
    while (l + 1 < layers && rowTop(l + 1) <= d)
        ++l;
    while (l > 0 && rowTop(l) > d)
        --l;
    return l;
}

RectF ExpertGrid::cellRect(int layer, float column) const
{
    const Geometry g = layout();
    const int nearest = std::clamp(static_cast<int>(std::lround(column)), 0, g.columns - 1);
    return RectF(static_cast<float>(g.gridXd + g.colLeftAt(column)) / g.dpr,
                 static_cast<float>(g.rowTop(layer)) / g.dpr,
                 static_cast<float>(g.colWidth(nearest)) / g.dpr,
                 static_cast<float>(g.rowHeight(layer)) / g.dpr);
}

PointF ExpertGrid::cellCentre(int layer, int expert) const
{
    return cellRect(layer, columnOf(layer, expert)).center();
}

void ExpertGrid::pathPoints(const uint16_t* experts, std::vector<PointF>& out) const
{
    out.clear();
    if (!experts || !m_activity || !m_activity->hasShape())
        return;
    for (int layer = 0; layer < m_activity->layers(); ++layer)
        out.push_back(cellCentre(layer, m_activity->rankZero(experts, layer)));
}

bool ExpertGrid::cancelPin()
{
    if (!m_activity || !m_activity->hasPin())
        return false;
    m_activity->clearPin();
    update();
    return true;
}

std::string ExpertGrid::pathLabel() const
{
    if (!m_activity)
        return {};
    const int hovered = m_activity->recentIndexOf(m_activity->hoveredSeq());
    // Quoted, so a token of spaces shows what it is.
    if (hovered >= 0)
        return "\xE2\x80\x9C" + m_activity->recentText()[static_cast<size_t>(hovered)] + "\xE2\x80\x9D";
    if (m_activity->hasPin())
        return "\xE2\x80\x9C" + m_activity->pinnedText() + "\xE2\x80\x9D \xC2\xB7 pinned";
    return {};
}

void ExpertGrid::addPath(ImDrawList* list, const PointF& origin, const Geometry& g, const uint16_t* experts,
                         const Color& color, float alpha, float width, float dotAlpha, bool cased)
{
    const int layers = m_activity->layers();
    const int topK = m_activity->topK();
    // A dot a little smaller than a cell, at least a pixel and a half.
    const float cellW = static_cast<float>(g.colCells) / static_cast<float>(g.columns) / g.dpr;
    const float cellH = static_cast<float>(g.rowCells) / static_cast<float>(g.layers) / g.dpr;
    const float dot = std::max(1.5f, std::min(cellW, cellH) * 0.7f) / 2.0f;
    // A cell's centre in the draw list, as cellRect() places it.
    auto centreX = [&](int layer, int expert) {
        const float column = columnOf(layer, expert);
        const int nearest = std::clamp(static_cast<int>(std::lround(column)), 0, g.columns - 1);
        return origin.x + (static_cast<float>(g.gridXd + g.colLeftAt(column)) + static_cast<float>(g.colWidth(nearest)) / 2.0f) / g.dpr;
    };
    const ImU32 dotColor = color.withAlpha(static_cast<int>(dotAlpha * 255.0f)).toImU32();
    const bool dots = dotAlpha * 255.0f >= static_cast<float>(kLeastAlpha);
    for (int layer = 0; layer < layers; ++layer) {
        const uint16_t* row = experts + static_cast<size_t>(layer) * static_cast<size_t>(topK);
        const float y = origin.y + (static_cast<float>(g.rowTop(layer)) + static_cast<float>(g.rowHeight(layer)) / 2.0f) / g.dpr;
        m_points[static_cast<size_t>(layer)] = ImVec2(centreX(layer, row[0]), y);
        if (!dots)
            continue;
        for (int k = 1; k < topK; ++k) {
            const float x = centreX(layer, row[k]);
            list->AddRectFilled(ImVec2(x - dot, y - dot), ImVec2(x + dot, y + dot), dotColor);
        }
    }
    // Segment by segment, not as one polyline: a path zigzags across the
    // grid at angles of a few degrees, and a thick polyline's mitred joins
    // break up at such angles (seen live as dashes, 2026-12-14). The
    // opaque lines get round joins; on the faint ones the gap is not seen.
    auto stroke = [&](ImU32 c, float w, bool joins) {
        for (int i = 0; i + 1 < layers; ++i)
            list->AddLine(m_points[static_cast<size_t>(i)], m_points[static_cast<size_t>(i) + 1], c, w);
        if (joins)
            for (int i = 1; i + 1 < layers; ++i)
                list->AddCircleFilled(m_points[static_cast<size_t>(i)], w / 2.0f, c, 8);
    };
    if (cased)
        stroke(theme().windowBackground.withAlpha(static_cast<int>(alpha * kCasingAlpha * 255.0f)).toImU32(),
               width + kCasing, false);
    stroke(color.withAlpha(static_cast<int>(alpha * 255.0f)).toImU32(), width, alpha >= 0.99f);
}

void ExpertGrid::paintPaths(ImDrawList* list, const PointF& origin, const Geometry& g)
{
    // Sized once for the shape; every frame after reuses it.
    if (m_points.size() < static_cast<size_t>(m_activity->layers()))
        m_points.resize(static_cast<size_t>(m_activity->layers()));
    const Theme& t = theme();

    // The trail, oldest first, so the newest lies on top.
    for (int age = m_activity->trailCount() - 1; age >= 0; --age) {
        const float strength = m_activity->trailStrength(age) * (age == 0 ? 1.0f : kOlderPaths);
        if (strength * 255.0f < static_cast<float>(kLeastAlpha))
            continue;
        addPath(list, origin, g, m_activity->trailExperts(age), t.primaryAccentColor, strength,
                age == 0 ? kNewestWidth : kTrailWidth, strength * kDotShare, age == 0);
    }
    // The pinned token's, then the hovered one's over it.
    const uint16_t* pinned = m_activity->pinnedExperts();
    const uint16_t* hovered = m_activity->hoveredSeq() != m_activity->pinnedSeq() ? m_activity->hoveredExperts() : nullptr;
    // Another token pointed at: the pinned one steps back, so the two
    // warm lines are told apart.
    if (pinned)
        addPath(list, origin, g, pinned, t.chartReading, hovered ? kPinnedBehind : 1.0f,
                hovered ? kNewestWidth : kHighlightWidth, hovered ? kPinnedBehind * 0.9f : 0.9f, true);
    if (hovered)
        addPath(list, origin, g, hovered, t.chartReading, 1.0f, kHighlightWidth, 0.9f, true);
}

void ExpertGrid::refreshAnimation()
{
    m_ticker.refresh();
}

// The rows to ask room for before the model's own number is known.
static constexpr int kRowsUnknown = 32;

Size ExpertGrid::sizeHint() const
{
    const int layers = m_activity && m_activity->layers() > 0 ? m_activity->layers() : kRowsUnknown;
    if (m_cellsOnly)
        return Size(320, layers * 3);
    const int lineH = FontMetrics(Typography::caption()).height();
    return Size(640, layers * 9 + lineH + static_cast<int>(kLabelGap));
}

Size ExpertGrid::minimumSizeHint() const
{
    const int layers = m_activity && m_activity->layers() > 0 ? m_activity->layers() : kRowsUnknown;
    if (m_cellsOnly)
        return Size(64, layers);
    const int lineH = FontMetrics(Typography::caption()).height();
    return Size(320, layers * static_cast<int>(kMinRow) + lineH + static_cast<int>(kLabelGap));
}

ExpertGrid::Geometry ExpertGrid::layout() const
{
    Geometry g;
    const FontMetrics metrics(Typography::caption());
    g.lineH = static_cast<float>(metrics.height());
    const float gutter = std::ceil(metrics.horizontalAdvanceF("Layer 32")) + kLabelGap;
    const int layers = std::max(1, m_activity->layers());
    const int experts = std::max(1, m_activity->experts());
    const float d = m_dpr;
    g.dpr = d;
    g.layers = layers;
    g.columns = experts;
    if (m_cellsOnly) {
        // The whole widget, the gaps where a direction has room for them
        // and a device pixel of cell between them.
        const int downD = static_cast<int>(std::floor(static_cast<float>(height()) * d));
        const int acrossD = static_cast<int>(std::floor(static_cast<float>(width()) * d));
        g.gapY = downD >= layers + (layers - 1) * kGapPixels ? kGapPixels : 0;
        g.gapX = acrossD >= experts + (experts - 1) * kGapPixels ? kGapPixels : 0;
        g.rowCells = std::max(layers, downD - (layers - 1) * g.gapY);
        g.colCells = std::max(experts, acrossD - (experts - 1) * g.gapX);
        g.gridXd = 0;
        g.gridWd = g.colCells + (experts - 1) * g.gapX;
        g.barXd = g.gridWd;
        g.barWd = 0;
        g.gridW = static_cast<float>(g.gridWd) / d;
        g.gridH = static_cast<float>(g.rowCells + (layers - 1) * g.gapY) / d;
        g.barX = g.gridW;
        g.labelsY = g.gridH;
        return g;
    }
    // Down: all the room, at least kMinRow a row, and a device pixel of
    // cell between the gaps.
    const float room = std::max(static_cast<float>(height()) - g.lineH - kLabelGap, kMinRow * static_cast<float>(layers));
    g.rowCells = std::max(layers, static_cast<int>(std::floor(room * d)) - (layers - 1) * kGapPixels);
    // Across: the gutter, the cells and their gaps, the bars.
    g.gridXd = static_cast<int>(std::ceil(gutter * d));
    g.barWd = static_cast<int>(std::lround(kBarWidth * d));
    const int barGapD = static_cast<int>(std::lround(kBarGap * d));
    const int across = static_cast<int>(std::floor(static_cast<float>(width()) * d)) - g.gridXd - barGapD - g.barWd;
    g.colCells = std::max(experts, across - (experts - 1) * kGapPixels);
    g.gridWd = g.colCells + (experts - 1) * kGapPixels;
    g.barXd = g.gridXd + g.gridWd + barGapD;
    g.gridX = static_cast<float>(g.gridXd) / d;
    g.gridY = 0.0f;
    g.gridW = static_cast<float>(g.gridWd) / d;
    g.gridH = static_cast<float>(g.rowCells + (layers - 1) * kGapPixels) / d;
    g.barX = static_cast<float>(g.barXd) / d;
    g.barW = static_cast<float>(g.barWd) / d;
    g.labelsY = g.gridY + g.gridH + kLabelGap;
    return g;
}

bool ExpertGrid::cellAt(const Point& pos, int& layer, int& expert) const
{
    if (!m_activity || !m_activity->hasShape())
        return false;
    const Geometry g = layout();
    const float x = static_cast<float>(pos.x) + 0.5f;
    const float y = static_cast<float>(pos.y) + 0.5f;
    if (x < g.gridX || x >= g.gridX + g.gridW || y < g.gridY || y >= g.gridY + g.gridH)
        return false;
    // A gap goes with the cell before it.
    layer = g.rowAt(static_cast<int>(std::floor(y * g.dpr)));
    const int column = g.columnAt(static_cast<int>(std::floor(x * g.dpr)) - g.gridXd);
    expert = column;
    // In the learned order the column's expert, by its number.
    if (ordered())
        expert = std::max(0, m_order->expertAt(layer, static_cast<float>(column) + 0.5f));
    return true;
}

std::string ExpertGrid::cellText(int layer, int expert) const
{
    std::string text = "Layer " + std::to_string(layer) + ", expert " + std::to_string(expert) + ": ";
    const int window = m_activity->windowTokens();
    if (window == 0)
        return text + "no tokens yet";
    return text + "used by " + std::to_string(m_activity->uses(layer, expert)) + " of the last "
         + std::to_string(window) + (window == 1 ? " token" : " tokens");
}

void ExpertGrid::showEvent()
{
    m_hasFrame = false;
    m_ticker.refresh();
}

void ExpertGrid::hideEvent()
{
    m_hovering = false;
    m_ticker.refresh();
}

void ExpertGrid::mouseMoveEvent(MouseEvent& e)
{
    m_hover = e.pos;
    m_hovering = true;
    update();
}

void ExpertGrid::leaveEvent()
{
    m_hovering = false;
    update();
}

void ExpertGrid::paintEvent(Painter& painter)
{
    if (!m_activity || !m_activity->hasShape())
        return;

    // The activity's clock: the time since the last frame painted.
    const auto now = std::chrono::steady_clock::now();
    const double seconds = m_hasFrame ? std::chrono::duration<double>(now - m_lastFrame).count() : 0.0;
    m_lastFrame = now;
    m_hasFrame = true;
    setDevicePixelRatio(painter.devicePixelRatio());
    m_activity->advance(seconds);
    // The order by the clock, not by this grid's frames: the flyout's grid
    // may show it at the same time.
    if (m_order)
        m_order->advanceTo(std::chrono::duration<double>(now.time_since_epoch()).count());
    m_ticker.refresh();

    const Theme& t = theme();
    const Geometry g = layout();
    const int layers = m_activity->layers();
    const int experts = m_activity->experts();
    const int topK = m_activity->topK();

    // Straight into the draw list, on whole device pixels from a corner on
    // one, so every gap comes out the same: the painter would also note
    // each opaque cell as ground for its text.
    ImDrawList* list = painter.drawList();
    const PointF listCorner = painter.mapToList(PointF(0.0f, 0.0f));
    const PointF origin(std::round(listCorner.x * g.dpr) / g.dpr, std::round(listCorner.y * g.dpr) / g.dpr);
    auto deviceRect = [&](int xd, int yd, int wd, int hd, ImU32 colour) {
        const float x0 = origin.x + static_cast<float>(xd) / g.dpr;
        const float y0 = origin.y + static_cast<float>(yd) / g.dpr;
        list->AddRectFilled(ImVec2(x0, y0), ImVec2(x0 + static_cast<float>(wd) / g.dpr, y0 + static_cast<float>(hd) / g.dpr),
                            colour);
    };

    // Each cell's ground, and the share bars' tracks.
    const ImU32 ground = t.controlFill.toImU32();
    const ImU32 shareFill = t.secondaryForegroundColor.withAlpha(110).toImU32();
    for (int layer = 0; layer < layers; ++layer) {
        const int yd = g.rowTop(layer);
        const int hd = g.rowHeight(layer);
        for (int c = 0; c < experts; ++c)
            deviceRect(g.gridXd + g.colLeft(c), yd, g.colWidth(c), hd, ground);
        if (m_cellsOnly)
            continue;
        deviceRect(g.barXd, yd, g.barWd, hd, ground);
        const double share = m_activity->distinctShare(layer);
        const int shareD = static_cast<int>(std::lround(g.barWd * share));
        if (shareD > 0)
            deviceRect(g.barXd, yd, shareD, hd, shareFill);
    }

    // The lit cells.
    const Color hot = t.chartWriting;
    const bool paths = m_showPaths && !m_cellsOnly;
    const float heatScale = paths ? kHeatUnderPaths : 1.0f;
    const std::vector<float>& heat = m_activity->heatGrid();
    auto cell = [&](int layer, int expert, int alpha) {
        const float column = columnOf(layer, expert);
        const int nearest = std::clamp(static_cast<int>(std::lround(column)), 0, experts - 1);
        deviceRect(g.gridXd + g.colLeftAt(column), g.rowTop(layer), g.colWidth(nearest), g.rowHeight(layer),
            hot.withAlpha(alpha).toImU32());
    };
    for (int layer = 0; layer < layers; ++layer) {
        const float* row = heat.data() + static_cast<size_t>(layer) * static_cast<size_t>(experts);
        for (int expert = 0; expert < experts; ++expert) {
            const int alpha = static_cast<int>(row[expert] * kTrailAlpha * heatScale);
            if (alpha >= kLeastAlpha)
                cell(layer, expert, alpha);
        }
    }
    // The latest token's on top, opaque while it is fresh.
    const std::vector<uint16_t>& current = m_activity->currentExperts();
    for (size_t i = 0; i < current.size(); ++i) {
        const int layer = static_cast<int>(i) / topK;
        const float h = heat[static_cast<size_t>(layer) * static_cast<size_t>(experts) + current[i]];
        const int alpha = static_cast<int>(h * kCurrentAlpha * heatScale);
        if (alpha >= kLeastAlpha)
            cell(layer, current[i], alpha);
    }

    // The cells are all there is.
    if (m_cellsOnly)
        return;

    if (paths) {
        paintPaths(list, origin, g);
        // Esc lets the pin go, wherever the keyboard's focus is on the page.
        if (m_activity->hasPin() && ImGui::IsKeyPressed(ImGuiKey_Escape, false))
            cancelPin();
    }

    // The labels: every 8th layer, five experts, and the bars' name.
    painter.save();
    painter.setFont(Typography::caption());
    painter.setPen(t.secondaryForegroundColor);
    const FontMetrics metrics(Typography::caption());
    for (int layer = 0; layer < layers; layer += kLayerLabelEvery) {
        const float y = (static_cast<float>(g.rowTop(layer)) + static_cast<float>(g.rowHeight(layer)) / 2.0f) / g.dpr
                      - g.lineH / 2.0f;
        painter.drawText(RectF(0.0f, y, g.gridX - kLabelGap, g.lineH), AlignRight | AlignVCenter,
                         layer == 0 ? std::string("Layer 0") : std::to_string(layer));
    }
    // In the learned order a column has no one number: the axis says how
    // they are sorted instead.
    const bool sorted = ordered() && m_order->sorted();
    if (sorted)
        painter.drawText(RectF(g.gridX, g.labelsY, g.gridW, g.lineH), AlignLeft | AlignVCenter, kSortedAxisText);
    for (const int expert : kExpertLabels) {
        if (sorted || expert >= experts)
            continue;
        const std::string text = expert == 0 ? std::string("Expert 0") : std::to_string(expert);
        const float w = metrics.horizontalAdvanceF(text) + 1.0f;
        float x = (static_cast<float>(g.gridXd + g.colLeft(expert)) + static_cast<float>(g.colWidth(expert)) / 2.0f) / g.dpr
                - w / 2.0f;
        if (expert == 0)
            x = g.gridX;
        x = std::min(x, g.gridX + g.gridW - w);
        painter.drawText(RectF(x, g.labelsY, w, g.lineH), AlignLeft | AlignVCenter, text);
    }
    painter.drawText(RectF(g.barX - 8.0f, g.labelsY, g.barW + 16.0f, g.lineH), AlignHCenter | AlignVCenter,
                     "Spread");

    // Nothing being written: the hint over the faded grid.
    if (m_activity->idle()) {
        painter.setFont(Typography::body());
        painter.setPen(t.secondaryForegroundColor);
        painter.drawText(RectF(g.gridX, g.gridY, g.gridW, g.gridH), AlignHCenter | AlignVCenter,
                         kWaitingText);
    }
    painter.restore();

    // The highlighted path's text by its start, made again only when the
    // token changes.
    const bool labelHovered = m_activity->hoveredExperts() != nullptr;
    const int64_t labelSeq = !m_showPaths ? -1 : labelHovered ? m_activity->hoveredSeq() : m_activity->pinnedSeq();
    // The key tells a hovered token from the same one pinned: their texts differ.
    const int64_t labelKey = labelSeq < 0 ? -1 : labelSeq * 2 + (labelHovered ? 1 : 0);
    if (labelKey != m_labelSeq) {
        m_labelSeq = labelKey;
        m_label = labelSeq < 0 ? std::string() : pathLabel();
    }
    const uint16_t* labelled = labelSeq < 0 ? nullptr
                             : labelHovered ? m_activity->hoveredExperts()
                                            : m_activity->pinnedExperts();
    if (labelled && !m_label.empty()) {
        painter.save();
        painter.setFont(Typography::caption());
        const PointF start = cellCentre(0, m_activity->rankZero(labelled, 0));
        const float w = metrics.horizontalAdvanceF(m_label) + 2.0f * kLabelPad;
        const float h = g.lineH + kLabelPad;
        float x = start.x + kLabelOffset;
        if (x + w > g.gridX + g.gridW)
            x = start.x - kLabelOffset - w;
        x = std::max(0.0f, x);
        const RectF box(x, std::max(0.0f, start.y - h / 2.0f), w, h);
        painter.fillRoundedRect(box, 4.0f, t.flyoutBackground, RoundAll);
        painter.setPen(Pen(t.chartReading, 1.0f));
        painter.drawRoundedRect(box, 4.0f, RoundAll);
        painter.setPen(t.primaryForegroundColor);
        painter.drawText(box.adjusted(kLabelPad, 0.0f, -kLabelPad, 0.0f), AlignLeft | AlignVCenter, m_label);
        painter.restore();
    }

    // Over a cell or a bar: what it stands for. The text is made again
    // only when what it says changes, not each frame.
    int layer = 0;
    int expert = 0;
    std::array<int, 5> key { -1, 0, 0, 0, 0 };
    if (m_hovering && cellAt(m_hover, layer, expert)) {
        key = { 0, layer, expert, m_activity->uses(layer, expert), m_activity->windowTokens() };
    } else if (m_hovering) {
        const float x = static_cast<float>(m_hover.x);
        const float y = static_cast<float>(m_hover.y);
        if (x >= g.barX && x < g.barX + g.barW && y >= g.gridY && y < g.gridY + g.gridH) {
            layer = g.rowAt(static_cast<int>(std::floor((y + 0.5f) * g.dpr)));
            key = { 1, layer, static_cast<int>(std::lround(m_activity->distinctShare(layer) * experts)), 0, 0 };
        }
    }
    if (key != m_tipKey) {
        m_tipKey = key;
        if (key[0] == 0)
            m_tip = cellText(key[1], key[2]);
        else if (key[0] == 1)
            m_tip = "Layer " + std::to_string(key[1]) + ": " + std::to_string(key[2]) + " of "
                  + std::to_string(experts) + " experts used by the last "
                  + std::to_string(ExpertActivity::kShareWindow) + " tokens";
        else
            m_tip.clear();
    }
    const std::string& tip = m_tip;
    if (!tip.empty()) {
        painter.save();
        painter.setFont(Typography::caption());
        const float w = metrics.horizontalAdvanceF(tip) + 2.0f * kTipPad;
        const float h = g.lineH + 2.0f * kTipPad;
        float x = static_cast<float>(m_hover.x) + kTipOffset;
        float y = static_cast<float>(m_hover.y) + kTipOffset;
        if (x + w > static_cast<float>(width()))
            x = static_cast<float>(m_hover.x) - kTipOffset - w;
        if (y + h > static_cast<float>(height()))
            y = static_cast<float>(m_hover.y) - kTipOffset - h;
        x = std::max(0.0f, x);
        y = std::max(0.0f, y);
        const RectF box(x, y, w, h);
        painter.fillRoundedRect(box, 4.0f, t.flyoutBackground, RoundAll);
        painter.setPen(Pen(t.flyoutStroke, 1.0f));
        painter.drawRoundedRect(box, 4.0f, RoundAll);
        painter.setPen(t.primaryForegroundColor);
        painter.drawText(box.adjusted(kTipPad, 0.0f, -kTipPad, 0.0f), AlignLeft | AlignVCenter, tip);
        painter.restore();
    }
}

// ---- TokenLine ----

TokenLine::TokenLine(ExpertActivity* activity, Widget* parent)
    : ThemedWidget(parent)
    , m_activity(activity)
{
    setSizePolicy(SizePolicy::Expanding, SizePolicy::Fixed);
    setMouseTracking(true);
}

Size TokenLine::sizeHint() const
{
    return Size(320, FontMetrics(Typography::bodyLarge()).height() + 8);
}

Size TokenLine::minimumSizeHint() const
{
    return Size(80, sizeHint().height);
}

int TokenLine::tokenAt(const Point& pos) const
{
    if (!m_activity || pos.y < 0 || pos.y >= height())
        return -1;
    // Laid out as paintEvent() draws them: from the right edge back.
    const FontMetrics metrics(Typography::bodyLarge());
    const std::deque<std::string>& recent = m_activity->recentText();
    const float x = static_cast<float>(pos.x) + 0.5f;
    float right = static_cast<float>(width());
    for (int i = static_cast<int>(recent.size()) - 1; i >= 0 && right > 0.0f; --i) {
        const float left = right - metrics.horizontalAdvanceF(recent[static_cast<size_t>(i)]);
        if (x >= left && x < right)
            return i;
        right = left;
    }
    return -1;
}

void TokenLine::updateHover()
{
    if (!m_activity)
        return;
    const int index = m_hovering ? tokenAt(m_pointer) : -1;
    const int64_t seq = m_activity->recentSeq(index);
    setCursor(index >= 0 ? CursorShape::PointingHand : CursorShape::Arrow);
    if (seq != m_activity->hoveredSeq()) {
        m_activity->setHovered(seq);
        update();
        if (index >= 0)
            tokenTraced.emit();
    }
}

void TokenLine::mouseMoveEvent(MouseEvent& e)
{
    m_pointer = e.pos;
    m_hovering = true;
    updateHover();
}

void TokenLine::mousePressEvent(MouseEvent& e)
{
    if (!m_activity || e.button != MouseButton::Left)
        return;
    m_pointer = e.pos;
    m_hovering = true;
    const int index = tokenAt(e.pos);
    if (index >= 0) {
        m_activity->togglePin(index);
        update();
        tokenTraced.emit();
    }
}

void TokenLine::leaveEvent()
{
    m_hovering = false;
    updateHover();
}

void TokenLine::hideEvent()
{
    m_hovering = false;
    updateHover();
}

void TokenLine::paintEvent(Painter& painter)
{
    if (!m_activity)
        return;
    // The tokens move under a pointer that stands still: what it is over
    // is looked at again each frame.
    if (m_hovering)
        updateHover();
    const Theme& t = theme();
    const Font font = Typography::bodyLarge();
    const FontMetrics metrics(font);
    painter.save();
    painter.setFont(font);
    const std::deque<std::string>& recent = m_activity->recentText();
    const int pinned = m_activity->recentIndexOf(m_activity->pinnedSeq());
    const int hovered = m_activity->recentIndexOf(m_activity->hoveredSeq());
    const float h = static_cast<float>(height());
    float right = static_cast<float>(width());
    for (int i = static_cast<int>(recent.size()) - 1; i >= 0 && right > 0.0f; --i) {
        const std::string& text = recent[static_cast<size_t>(i)];
        const float w = metrics.horizontalAdvanceF(text);
        const float left = right - w;
        if (w > 0.0f) {
            const RectF box(left, 2.0f, w, h - 4.0f);
            // The pinned token marked in the warm accent, the hovered one
            // lifted; their text in the plain foreground, which reads on
            // either.
            if (i == pinned) {
                painter.fillRoundedRect(box, 3.0f, t.chartReading.withAlpha(70), RoundAll);
                painter.fillRect(RectF(left, h - 3.0f, w, 2.0f), t.chartReading);
            } else if (i == hovered) {
                painter.fillRoundedRect(box, 3.0f, t.subtleFillHover, RoundAll);
            }
            const bool newest = i == static_cast<int>(recent.size()) - 1;
            painter.setPen(i == pinned || i == hovered ? t.primaryForegroundColor
                           : newest                   ? t.accentTextColor
                                                      : t.secondaryForegroundColor);
            painter.drawText(RectF(left, 0.0f, w + 1.0f, h), AlignLeft | AlignVCenter, text);
        }
        right = left;
    }
    painter.restore();
}

} // namespace nibbler
