#pragma once

// The tray flyout's two speeds in one chart: writing and reading as two
// lines over the last minute, with their figures in the chart's top corners.

#include "ThemedWidget.h"
#include "core/Signal.h"

#include <optional>
#include <string>
#include <vector>

namespace nibbler {

// Two series drawn together, without axes, on the flyout's own ground:
//
//   o Writing      Nibbler 0.1.0      o Reading
//   52.3 tok/s                    1,234 tok/s
//   .  .  .  .  .  .  .  .  .  .  .  .  .  .
//   ____/\___/\_____/--\_____/\_____/\______  (two lines)
//   -----------------------------------------  (the owner's line)
//
// The texts keep to the insets (setInsets()): the names and a title
// between them on the top line, the figures under the names, and a
// subtitle under the title, between the figures. The lines
// take the whole width, edge to edge, from the top of the band under the
// figures down; faint dotted rules mark the scale's top and its middle,
// between the insets. A zero lies on the bottom edge, and the line under
// it -- its owner's, in the flyout the footer's hairline -- is the plot's
// zero.
//
// The left series -- writing -- in Theme::chartWriting, the right one --
// reading -- in Theme::chartReading, Nibbler's own colours rather than the
// accent. Each line has a scale of its own (sparklineScale(), with the
// floor): reading runs some twenty times faster than writing, and on one
// scale the writing line would lie flat along the bottom; the corners give
// the figures. Each line is a smooth curve through its samples and fades
// to nothing below it.
//
// Another drawing can take the lines' place (setPlotWidget()): the chart
// keeps that widget on the plot, and draws neither lines nor rules while
// it shows; the texts stay. A plot made clickable (setPlotClickable())
// shows the pointing hand over it and says when it is clicked.
//
// A cover (setPlotCover()) -- the flyout's error -- lies over the plot
// while it shows, whichever drawing is on it: the lines, the rules and the
// plot widget give way to it, the plot takes no click, and the texts stay.
// The chart's size is the same with it as without.
class SpeedChart : public ThemedWidget
{
public:
    explicit SpeedChart(Widget* parent = nullptr);

    // The names over the figures, left and right.
    void setCaptions(const std::string& left, const std::string& right);
    // A line centred between the names, in their font and colour.
    void setTitle(const std::string& title);
    const std::string& title() const { return m_title; }
    // A second line under the title, in its font and colour, between the
    // figures; elided where it would reach them.
    void setSubtitle(const std::string& subtitle);
    const std::string& subtitle() const { return m_subtitle; }
    // The figures, as they are to be read ("52.3"), and their one unit.
    void setValues(const std::string& left, const std::string& right);
    void setUnit(const std::string& unit);
    const std::string& leftValue() const { return m_left.value; }
    const std::string& rightValue() const { return m_right.value; }

    // The series, oldest first, nullopt for a gap (sparklineRuns()).
    void setSamples(std::vector<std::optional<double>> left,
                    std::vector<std::optional<double>> right);
    // The least top of either scale.
    void setFloor(double floor);
    // How many samples the width holds, so a series that grows runs in
    // from the right; 0, as many as there are.
    void setCapacity(int capacity);

    // The texts' room from the left, top and right edges; the lines go
    // to the edges.
    void setInsets(int left, int top, int right);
    // The plot's height under the figures; 0, the flyout's
    // (QuickSettingsStyle::chartHeight).
    void setChartHeight(int height);

    // The lines' area: the whole width, from the scale's top under the
    // figures to the bottom edge. Where the plot widget goes, and what a
    // click switches.
    Rect plotRect() const;
    // A widget drawn on the plot in the lines' place while
    // setPlotWidgetShown(true); the chart takes it as its child.
    void setPlotWidget(Widget* widget);
    Widget* plotWidget() const { return m_plotWidget; }
    void setPlotWidgetShown(bool shown);
    bool plotWidgetShown() const { return m_plotWidgetShown; }
    // The pointing hand over the plot, and plotClicked on a left click in
    // it (pressed and let go there).
    void setPlotClickable(bool clickable);
    bool plotClickable() const { return m_plotClickable; }
    Signal<> plotClicked;

    // A widget over the plot while setPlotCoverShown(true), in
    // plotCoverRect(); the chart takes it as its child.
    void setPlotCover(Widget* widget);
    Widget* plotCover() const { return m_plotCover; }
    void setPlotCoverShown(bool shown);
    bool plotCoverShown() const { return m_plotCover && m_plotCoverShown; }
    // Where the cover goes: the plot within the side insets, from its top
    // to the chart's gap (QuickSettingsStyle::chartGap) above the bottom
    // edge -- the gap it keeps under the figures.
    Rect plotCoverRect() const;

    Size sizeHint() const override;
    Size minimumSizeHint() const override;

protected:
    void paintEvent(Painter& painter) override;
    void resizeEvent(const Size& oldSize, const Size& newSize) override;
    void mouseMoveEvent(MouseEvent& e) override;
    void mousePressEvent(MouseEvent& e) override;
    void mouseReleaseEvent(MouseEvent& e) override;

private:
    struct Series {
        std::string caption;
        std::string value;
        std::vector<std::optional<double>> samples;
    };

    // The figures' baseline, and the band of the dotted rules under them.
    float baseline() const;
    RectF ruleBand() const;
    void placePlotWidget();
    // The plot widget on show: chosen, and no cover over it.
    void showPlotWidget();

    Series m_left;
    Series m_right;
    std::string m_title;
    std::string m_subtitle;
    std::string m_unit;
    double m_floor = 0.0;
    int m_capacity = 0;
    int m_insetLeft = 0;
    int m_insetTop = 0;
    int m_insetRight = 0;
    int m_chartHeight = 0;
    Widget* m_plotWidget = nullptr;
    bool m_plotWidgetShown = false;
    Widget* m_plotCover = nullptr;
    bool m_plotCoverShown = false;
    bool m_plotClickable = false;
    bool m_plotPressed = false;
};

} // namespace nibbler
