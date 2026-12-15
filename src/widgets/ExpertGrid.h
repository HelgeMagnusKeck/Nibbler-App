#pragma once

// The Model view's drawings: the heat grid of the model's routed experts,
// layer by layer, and the line of the last tokens written.

#include "AnimationTicker.h"
#include "ThemedWidget.h"
#include "core/Signal.h"

#include <array>
#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

struct ImDrawList;
struct ImVec2;

namespace nibbler {

class ExpertActivity;
class ExpertOrder;

// A layers x experts grid (layer 0 at the top), each cell as hot as
// ExpertActivity says: the latest token's experts in full writing blue,
// the others fading to the ground over about a second. Labels sparse --
// every 8th layer at the left, experts 0, 64, 128, 192 and 255 under it --
// and at the right of each row a small bar: the share of the layer's
// experts the last few tokens used. Over a cell, a tooltip says how many
// of the last tokens used it; with nothing being written the grid fades
// out under a hint.
//
// Over the heat, dimmed a little, the paths (setShowPaths(), on by
// default): for each token a line through its rank-0 expert's cell in
// every layer, its other experts as small dots on the rows. The newest
// token's in the accent, the 8 before it fading with their age; the token
// the pointer is over in the token line, and the one pinned there by a
// click, in the warm accent, thicker, its text by the line's start. Esc
// lets the pin go. At most 11 lines of 40 points a frame (and the casings
// of 3), drawn from
// buffers kept between frames.
//
// The columns follow an ExpertOrder where one is set (setOrder()): each
// layer's experts in the order learned from the routes, gliding to their
// new places as it changes, or by number. The labels under the grid say
// which: "Experts (sorted by routing)", or the numbers. The tooltip names
// the expert under the pointer by its number either way.
//
// The grid is the activity's clock: each frame it paints, it advances the
// activity by the time since the last, and keeps its frames coming while
// the activity moves (refreshAnimation(), after new tokens). Cells are
// drawn straight into the draw list, one rectangle a row for the ground
// and one a lit cell: 10,240 cells at most, nothing allocated.
//
// Cells sit on whole device pixels with exactly kGapPixels device pixels
// between rows and between columns, at any size and scale: 256 columns
// rarely divide the width, so the remainder is spread and cells differ by
// at most a pixel, while every gap stays the same (asked for 2026-12-15).
// Their grounds are drawn cell by cell, so the gaps show between empty
// cells too; the share bars' rows have the same gaps.
//
// Cells only (setCellsOnly()), as the tray flyout shows it in its chart's
// place: the heat cells alone, the whole widget: no labels, no share bars,
// no paths, no tooltip and no hint over an idle grid, and the mouse goes
// through to what lies beneath. A direction too narrow for the gaps --
// 256 columns need 766 device pixels with them, the flyout has 540 at
// 150 % -- packs its cells without them; the other keeps them.
class ExpertGrid : public ThemedWidget
{
public:
    explicit ExpertGrid(ExpertActivity* activity, Widget* parent = nullptr);
    // Out of line: the path buffer's ImVec2 is only declared here.
    ~ExpertGrid() override;

    // Starts or stops the frames to suit the activity: after tokens came,
    // or the page was shown or hidden.
    void refreshAnimation();
    bool isAnimating() const { return m_ticker.isRunning(); }

    // The cell at `pos` (widget coordinates): its layer and expert, false
    // where `pos` is over none.
    bool cellAt(const Point& pos, int& layer, int& expert) const;
    // The tooltip's text for a cell.
    std::string cellText(int layer, int expert) const;

    // Between neighbouring rows and columns, in device pixels.
    static constexpr int kGapPixels = 2;
    // The device pixels a logical one spans: the painter's, taken each
    // frame (before the first, 1). Set here by the tests.
    void setDevicePixelRatio(float ratio);
    float devicePixelRatio() const { return m_dpr; }
    // The cell at `column` (fractional while it glides) of `layer`, in
    // widget coordinates, its edges on device pixels.
    RectF cellRect(int layer, float column) const;

    // The heat cells alone, the whole widget (see above); off, the Model
    // view's grid with its labels, bars, paths and tooltip.
    void setCellsOnly(bool cellsOnly);
    bool cellsOnly() const { return m_cellsOnly; }
    // What is laid out round the cells, in widget coordinates: the cells'
    // bounds, the share bars' column (empty where there are none), the
    // labels' line under the grid and the layer labels' gutter at its left
    // (empty where there are none), and the gaps between columns and rows
    // in device pixels. For the tests and the flyout.
    struct Parts {
        RectF cells;
        RectF bars;
        RectF labels;
        RectF gutter;
        int columnGap = 0;
        int rowGap = 0;
        // Whether the paths, the tooltip and the idle hint can show.
        bool paths = false;
        bool tooltip = false;
        bool idleHint = false;
    };
    Parts parts() const;

    // The order the columns follow; null for the experts by number. Its
    // glide is advanced with the activity.
    void setOrder(ExpertOrder* order);
    ExpertOrder* order() const { return m_order; }
    // Where the expert is drawn in its layer: its column, fractional while
    // it glides.
    float columnOf(int layer, int expert) const;
    // The label under the grid in the learned order.
    static constexpr const char* kSortedAxisText = "Experts (sorted by routing)";

    // The paths over the heat, or the heat alone.
    void setShowPaths(bool show);
    bool showPaths() const { return m_showPaths; }
    // The centre of a cell (widget coordinates): where a path passes.
    PointF cellCentre(int layer, int expert) const;
    // A path's points, one a layer from layer 0: the centre of each
    // layer's rank-0 expert's cell. `experts` layer-major, as a token's.
    void pathPoints(const uint16_t* experts, std::vector<PointF>& out) const;
    // What Esc does: lets the pinned token go. Whether one was pinned.
    bool cancelPin();
    // The text by the highlighted path's start, empty with none: the
    // hovered token's, else the pinned one's.
    std::string pathLabel() const;

    // The hint over an idle grid.
    static constexpr const char* kWaitingText = "Waiting for tokens \xE2\x80\x93 send a request to the model";

    Size sizeHint() const override;
    Size minimumSizeHint() const override;

protected:
    void paintEvent(Painter& painter) override;
    void showEvent() override;
    void hideEvent() override;
    void mouseMoveEvent(MouseEvent& e) override;
    void leaveEvent() override;

private:
    // Logical units for the labels and the hit tests, device pixels
    // (relative to the widget's corner) for the cells.
    struct Geometry {
        float gridX = 0;
        float gridY = 0;
        float gridW = 0;
        float gridH = 0;
        float barX = 0;
        float barW = 0;
        float labelsY = 0;
        float lineH = 0;
        float dpr = 1;
        int layers = 1;
        int columns = 1;
        int gridXd = 0;
        int gridWd = 0;
        int barXd = 0;
        int barWd = 0;
        // The device pixels of all the cells across a row and down a
        // column, the gaps left out.
        int colCells = 1;
        int rowCells = 1;
        // Between columns and between rows, in device pixels: kGapPixels,
        // or none in cells only where a direction has no room for them.
        int gapX = kGapPixels;
        int gapY = kGapPixels;
        // A column's left edge and width, a row's top and height, from the
        // grid's corner; column `count` is the edge past the last.
        int colLeft(int c) const { return c * gapX + static_cast<int>(static_cast<long long>(c) * colCells / columns); }
        int colWidth(int c) const { return colLeft(c + 1) - colLeft(c) - gapX; }
        int rowTop(int l) const { return l * gapY + static_cast<int>(static_cast<long long>(l) * rowCells / layers); }
        int rowHeight(int l) const { return rowTop(l + 1) - rowTop(l) - gapY; }
        // Between two columns' edges while a cell glides.
        int colLeftAt(float column) const;
        // The column, or row, whose cell (with the gap after it) holds the
        // device pixel `d` from the grid's corner.
        int columnAt(int d) const;
        int rowAt(int d) const;
    };
    Geometry layout() const;
    // Whether the order is used: set, and of the activity's shape.
    bool ordered() const;
    void paintPaths(ImDrawList* list, const PointF& origin, const Geometry& g);
    // One path into the draw list, its dots first; `cased` on a dark
    // casing.
    void addPath(ImDrawList* list, const PointF& origin, const Geometry& g, const uint16_t* experts,
                 const Color& color, float alpha, float width, float dotAlpha, bool cased);

    ExpertActivity* m_activity;
    ExpertOrder* m_order = nullptr;
    float m_dpr = 1.0f;
    AnimationTicker m_ticker;
    std::chrono::steady_clock::time_point m_lastFrame;
    bool m_hasFrame = false;
    Point m_hover;
    bool m_hovering = false;
    // The tooltip's text, and what it was made for: kind (-1 none, 0 a
    // cell, 1 a bar), layer, expert or distinct count, uses, window.
    std::array<int, 5> m_tipKey { -1, 0, 0, 0, 0 };
    std::string m_tip;
    bool m_showPaths = true;
    bool m_cellsOnly = false;
    // A path's points in the draw list's coordinates, kept between frames.
    std::vector<ImVec2> m_points;
    // The label by the highlighted path's start, and whose it is: the
    // token's seq, doubled, plus one where it is hovered.
    int64_t m_labelSeq = -1;
    std::string m_label;
};

// The last tokens written, as one running line ending at the right edge:
// the newest in the accent, the older ones quieter, the oldest cut off at
// the left.
//
// The pointer over a token highlights its path in the grid; a click pins
// it (ExpertActivity::togglePin()), and the pinned token is marked here
// while it is on the line. Either says so (tokenTraced), so the page can
// put the paths on where they were off: a token traced with no path drawn
// shows nothing.
class TokenLine : public ThemedWidget
{
public:
    explicit TokenLine(ExpertActivity* activity, Widget* parent = nullptr);

    // The recent token (ExpertActivity's index, 0 the oldest) drawn at
    // `pos`, -1 where none is.
    int tokenAt(const Point& pos) const;

    // A token pointed at or clicked.
    Signal<> tokenTraced;

    Size sizeHint() const override;
    Size minimumSizeHint() const override;

protected:
    void paintEvent(Painter& painter) override;
    void mouseMoveEvent(MouseEvent& e) override;
    void mousePressEvent(MouseEvent& e) override;
    void leaveEvent() override;
    void hideEvent() override;

private:
    // The token under the pointer, as the activity's hovered one.
    void updateHover();

    ExpertActivity* m_activity;
    Point m_pointer;
    bool m_hovering = false;
};

} // namespace nibbler
