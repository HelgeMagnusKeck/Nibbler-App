#pragma once

#include "ThemedWidget.h"

#include <optional>
#include <vector>

namespace nibbler {

// The scale a sparkline draws `samples` on: the largest sample, or `floor`
// where that is larger -- so a quiet series stays low rather than being
// blown up to fill the height. Never below the smallest positive number,
// so an all-zero series has a scale to stand on.
double sparklineScale(const std::vector<std::optional<double>>& samples, double floor);

// Where `samples` lie in `area`: one point per sample, spread evenly
// across the area's width from its left edge to its right -- or, with
// `capacity` slots and fewer samples, in the last of them, so a series that
// grows runs in from the right -- and up from its bottom edge by the
// sample's share of the scale (sparklineScale()), a sample below zero
// taken as zero. A gap (no value) breaks the line: the result is the runs
// of points between the gaps, each a line of its own, one point long where
// a sample stands alone.
std::vector<std::vector<PointF>> sparklineRuns(const std::vector<std::optional<double>>& samples,
                                               double floor, const RectF& area, int capacity = 0);

// A series drawn small, as a line with no axes: a 1.5 px accent line over a
// faint accent fill below it, fading to the bottom (sparklineRuns()). For
// the last minute of a throughput, say, one sample a second.
//
// It stretches across the width it is given; 24 px high unless its layout
// gives it more.
class Sparkline : public ThemedWidget
{
public:
    explicit Sparkline(Widget* parent = nullptr);

    const std::vector<std::optional<double>>& samples() const { return m_samples; }
    void setSamples(std::vector<std::optional<double>> samples);

    // The least top of the scale (sparklineScale()).
    double floor() const { return m_floor; }
    void setFloor(double floor);

    // How many samples the width holds; 0, as many as there are.
    int capacity() const { return m_capacity; }
    void setCapacity(int capacity);

    Size sizeHint() const override;
    Size minimumSizeHint() const override;

protected:
    void paintEvent(Painter& painter) override;

private:
    std::vector<std::optional<double>> m_samples;
    double m_floor = 0.0;
    int m_capacity = 0;
};

} // namespace nibbler
