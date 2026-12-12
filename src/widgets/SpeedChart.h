#pragma once

// The tray flyout's two speeds in one chart: writing and reading as two
// lines over the last minute, with their figures in the chart's top corners.

#include "ThemedWidget.h"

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
// between them on the top line, the figures under the names. The lines
// take the whole width, edge to edge, from the top of the band under the
// figures down; faint dotted rules mark the scale's top and its middle,
// between the insets. A zero lies on the bottom edge, and the line under
// it -- its owner's, in the flyout the footer's hairline -- is the plot's
// zero.
//
// The first series (left corner) in the accent, the second (right corner)
// in the chart's second colour (Theme::chartSecondary). Each line has a
// scale of its own (sparklineScale(), with the floor): reading runs some
// twenty times faster than writing, and on one scale the writing line
// would lie flat along the bottom; the corners give the figures. Each line
// is a smooth curve through its samples and fades to nothing below it.
class SpeedChart : public ThemedWidget
{
public:
    explicit SpeedChart(Widget* parent = nullptr);

    // The names over the figures, left and right.
    void setCaptions(const std::string& left, const std::string& right);
    // A line centred between the names, in their font and colour.
    void setTitle(const std::string& title);
    const std::string& title() const { return m_title; }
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

    Size sizeHint() const override;
    Size minimumSizeHint() const override;

protected:
    void paintEvent(Painter& painter) override;

private:
    struct Series {
        std::string caption;
        std::string value;
        std::vector<std::optional<double>> samples;
    };

    // The figures' baseline, and the band of the dotted rules under them.
    float baseline() const;
    RectF ruleBand() const;

    Series m_left;
    Series m_right;
    std::string m_title;
    std::string m_unit;
    double m_floor = 0.0;
    int m_capacity = 0;
    int m_insetLeft = 0;
    int m_insetTop = 0;
    int m_insetRight = 0;
    int m_chartHeight = 0;
};

} // namespace nibbler
