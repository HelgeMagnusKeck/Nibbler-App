#pragma once

// A chart with real axes: values over time, two scales side by side, for
// figures that differ twentyfold -- writing and reading speeds.

#include "ThemedWidget.h"

#include <string>
#include <vector>

namespace nibbler {

// Lines over an x axis of seconds, each on the scale at the left or the
// right:
//
//   o Writing, tok/s   o Reading, tok/s
//   600 |    C++ new    | C# new     | 8,000
//   400 |   /\__/\      |  __        | 6,000
//   200 |__/      \_____|_/  \___    | 4,000
//     0 +--------------------------- + 0
//       0 s     30 s     1:00    1:30
//
// Each scale runs from zero to a round figure over its line's highest
// point, in four steps, so the two share their gridlines. The x axis
// starts at zero and grows with the points, never shorter than the least
// span -- until the points are complete (setFitToPoints()): then it ends
// at the last point, so a finished run reaches the right edge. Markers -- where a test began -- are dotted lines with their name
// at the top, left out where it would run into the one before. A line
// is in Nibbler's colour for writing or for reading (Theme::chartWriting,
// Theme::chartReading); the first is faintly filled below.
class XyChart : public ThemedWidget
{
public:
    enum class Scale { Left, Right };
    // A line's colour: by its place (the first in writing's colour, the
    // others in reading's), or the one named.
    enum class Tint { ByPlace, Writing, Reading };

    explicit XyChart(Widget* parent = nullptr);

    // A line and its name in the legend; returns its index.
    int addSeries(const std::string& name, Scale scale, Tint tint = Tint::ByPlace);
    void addPoint(int series, double x, double y);
    void addMarker(double x, const std::string& label);
    // Every point and marker gone; the lines stay.
    void clearPoints();
    struct Point {
        double x;
        double y;
    };
    struct Marker {
        double x;
        std::string label;
    };
    // What clearPoints() clears, to be put back later: for a page that
    // shows one of several sets.
    struct Data {
        std::vector<std::vector<Point>> points;
        std::vector<Marker> markers;
        bool fitToPoints = false;
    };
    Data data() const;
    void setData(Data data);
    // The x axis's least span, in seconds.
    void setMinimumSpan(double seconds);
    // The points are complete: the x axis ends at the last of them, the
    // least span no longer kept. clearPoints() switches it off again.
    void setFitToPoints(bool fit);
    // The x axis's span now, in seconds.
    double xSpan() const;
    // A scale's least top, for when its lines are low or not there yet.
    void setScaleFloor(Scale scale, double floor);
    // What it says while there are no points.
    void setPlaceholder(const std::string& text);

    Size sizeHint() const override;
    Size minimumSizeHint() const override;

protected:
    void paintEvent(Painter& painter) override;

private:
    struct Series {
        std::string name;
        Scale scale;
        Tint tint;
        std::vector<Point> points;
    };

    std::vector<Series> m_series;
    std::vector<Marker> m_markers;
    double m_minimumSpan = 60.0;
    bool m_fitToPoints = false;
    double m_floor[2] = { 1.0, 1.0 };
    std::string m_placeholder;
};

} // namespace nibbler
