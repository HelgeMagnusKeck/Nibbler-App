// A chart with real axes: lines over seconds on a scale at either side,
// gridlines, a legend and markers (XyChart.h).

#include "XyChart.h"

#include "theme/ThemeManager.h"
#include "theme/Typography.h"
#include "ui/Font.h"
#include "ui/Painter.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace nibbler {

namespace {

constexpr float kLineWidth = 2.0f;
constexpr int kFillTopAlpha = 0x40;
constexpr int kSteps = 4;
constexpr float kKeyRadius = 3.5f;
constexpr float kKeyGap = 6.0f;
// Between one legend entry and the next.
constexpr float kLegendGap = 20.0f;
// Under the legend, beside the scales' figures and over the time's.
constexpr float kLegendBelow = 10.0f;
constexpr float kLabelGap = 8.0f;
constexpr float kTimeGap = 4.0f;
// Dotted rules: a dot this long, then a gap.
constexpr float kDot = 2.0f;
constexpr float kDotGap = 4.0f;
// The least room between two time figures, and between two marker names.
constexpr float kTimeRoom = 72.0f;
constexpr float kMarkerRoom = 8.0f;

void dottedRow(Painter& painter, float x0, float x1, float y, const Color& color)
{
    for (float x = x0; x < x1; x += kDot + kDotGap)
        painter.fillRect(RectF(x, y, std::min(kDot, x1 - x), 1.0f), color);
}

void dottedColumn(Painter& painter, float x, float y0, float y1, const Color& color)
{
    for (float y = y0; y < y1; y += kDot + kDotGap)
        painter.fillRect(RectF(x, y, 1.0f, std::min(kDot, y1 - y)), color);
}

// The round step at or over `raw`: 1, 2, 2.5 or 5 times a power of ten.
double niceStep(double raw)
{
    if (!(raw > 0.0))
        return 1.0;
    const double power = std::pow(10.0, std::floor(std::log10(raw)));
    const double f = raw / power;
    const double nice = f <= 1.0 ? 1.0 : f <= 2.0 ? 2.0 : f <= 2.5 ? 2.5 : f <= 5.0 ? 5.0 : 10.0;
    return nice * power;
}

// A scale's figure: whole, with thousands apart, or with the decimals a
// step under one needs.
std::string figure(double value, double step)
{
    const int decimals = step >= 1.0 ? 0 : step >= 0.1 ? 1 : 2;
    char buffer[64];
    std::snprintf(buffer, sizeof buffer, "%.*f", decimals, value);
    std::string text = buffer;
    const size_t point = text.find('.');
    const size_t whole = point == std::string::npos ? text.size() : point;
    const size_t first = text[0] == '-' ? 1 : 0;
    for (size_t at = whole; at > first + 3; at -= 3)
        text.insert(at - 3, ",");
    return text;
}

// Seconds as the time axis says them: "45 s", then "1:30", then "1:02:03".
std::string timeText(double seconds)
{
    const long total = std::lround(seconds);
    char buffer[32];
    if (total < 60)
        std::snprintf(buffer, sizeof buffer, "%ld s", total);
    else if (total < 3600)
        std::snprintf(buffer, sizeof buffer, "%ld:%02ld", total / 60, total % 60);
    else
        std::snprintf(buffer, sizeof buffer, "%ld:%02ld:%02ld", total / 3600, total / 60 % 60, total % 60);
    return buffer;
}

// The round time step that gives figures at least `room` apart on `width`
// pixels for `span` seconds.
double timeStep(double span, float width, float room)
{
    static constexpr double kTimeSteps[] = { 1, 2, 5, 10, 15, 30, 60, 120, 300, 600, 900, 1800, 3600, 7200 };
    const double most = std::max(1.0, static_cast<double>(std::floor(width / room)));
    for (const double step : kTimeSteps)
        if (span / step <= most)
            return step;
    return niceStep(span / most);
}

} // namespace

XyChart::XyChart(Widget* parent)
    : ThemedWidget(parent)
{
    setSizePolicy(SizePolicy::Expanding, SizePolicy::Fixed);
}

int XyChart::addSeries(const std::string& name, Scale scale, Tint tint)
{
    m_series.push_back(Series { name, scale, tint, {} });
    update();
    return static_cast<int>(m_series.size()) - 1;
}

void XyChart::addPoint(int series, double x, double y)
{
    if (series < 0 || series >= static_cast<int>(m_series.size()))
        return;
    m_series[static_cast<size_t>(series)].points.push_back(Point { x, y });
    update();
}

void XyChart::addMarker(double x, const std::string& label)
{
    m_markers.push_back(Marker { x, label });
    update();
}

void XyChart::clearPoints()
{
    for (Series& s : m_series)
        s.points.clear();
    m_markers.clear();
    m_fitToPoints = false;
    update();
}

XyChart::Data XyChart::data() const
{
    Data out;
    for (const Series& s : m_series)
        out.points.push_back(s.points);
    out.markers = m_markers;
    out.fitToPoints = m_fitToPoints;
    return out;
}

void XyChart::setData(Data data)
{
    data.points.resize(m_series.size());
    for (size_t i = 0; i < m_series.size(); ++i)
        m_series[i].points = std::move(data.points[i]);
    m_markers = std::move(data.markers);
    m_fitToPoints = data.fitToPoints;
    update();
}

void XyChart::setFitToPoints(bool fit)
{
    m_fitToPoints = fit;
    update();
}

double XyChart::xSpan() const
{
    double lastX = 0.0;
    for (const Series& s : m_series)
        for (const Point& p : s.points)
            lastX = std::max(lastX, p.x);
    // A finished run ends at the right edge; a short one still spans a
    // second at the least, and a chart with no points keeps the least span.
    if (m_fitToPoints && lastX > 0.0)
        return std::max(1.0, lastX);
    return std::max(m_minimumSpan, lastX);
}

void XyChart::setMinimumSpan(double seconds)
{
    m_minimumSpan = std::max(1.0, seconds);
    update();
}

void XyChart::setScaleFloor(Scale scale, double floor)
{
    m_floor[scale == Scale::Left ? 0 : 1] = std::max(floor, 1e-6);
    update();
}

void XyChart::setPlaceholder(const std::string& text)
{
    m_placeholder = text;
    update();
}

Size XyChart::sizeHint() const
{
    return Size(480, 260);
}

Size XyChart::minimumSizeHint() const
{
    return Size(240, 160);
}

void XyChart::paintEvent(Painter& painter)
{
    const Theme& t = theme();
    const float w = static_cast<float>(width());
    const float h = static_cast<float>(height());
    const Font caption = Typography::caption();
    const FontMetrics metrics(caption);
    const float lineH = static_cast<float>(Typography::lineHeight(TextStyle::Caption));
    const Color colors[2] = { t.chartWriting, t.chartReading };
    auto colorOf = [&](size_t i) {
        switch (m_series[i].tint) {
        case Tint::Writing: return colors[0];
        case Tint::Reading: return colors[1];
        case Tint::ByPlace: break;
        }
        return colors[std::min<size_t>(i, 1)];
    };

    // Each scale's top: a round figure over its lines' highest point.
    double highest[2] = { 0.0, 0.0 };
    bool used[2] = { false, false };
    bool anyPoint = false;
    for (const Series& s : m_series) {
        const int side = s.scale == Scale::Left ? 0 : 1;
        used[side] = true;
        for (const Point& p : s.points) {
            if (std::isfinite(p.y))
                highest[side] = std::max(highest[side], p.y);
            anyPoint = true;
        }
    }
    double step[2];
    for (int side = 0; side < 2; ++side)
        step[side] = std::max(niceStep(highest[side] * 1.04 / kSteps), niceStep(m_floor[side] / kSteps));

    // Room for the figures at the sides: the widest of each scale's.
    float sideWidth[2] = { 0.0f, 0.0f };
    for (int side = 0; side < 2; ++side) {
        if (!used[side])
            continue;
        for (int k = 0; k <= kSteps; ++k)
            sideWidth[side] = std::max(sideWidth[side], metrics.horizontalAdvanceF(figure(k * step[side], step[side])));
        sideWidth[side] += kLabelGap;
    }

    const float plotTop = lineH + kLegendBelow + std::ceil(lineH / 2.0f);
    const float plotBottom = h - lineH - kTimeGap;
    const RectF plot(sideWidth[0], plotTop, std::max(1.0f, w - sideWidth[0] - sideWidth[1]),
                     std::max(1.0f, plotBottom - plotTop));
    const double span = xSpan();
    auto xAt = [&](double x) { return plot.x + static_cast<float>(x / span) * plot.width; };
    auto yAt = [&](double y, int side) {
        return plot.y + plot.height - static_cast<float>(y / (kSteps * step[side])) * plot.height;
    };

    painter.save();
    painter.setFont(caption);

    // The legend, from the left: a key dot and the name for each line.
    float legendX = 0.0f;
    for (size_t i = 0; i < m_series.size(); ++i) {
        painter.fillCircle(PointF(legendX + kKeyRadius, lineH / 2.0f), kKeyRadius, colorOf(i));
        legendX += 2.0f * kKeyRadius + kKeyGap;
        const float nameWidth = metrics.horizontalAdvanceF(m_series[i].name);
        painter.setPen(t.secondaryForegroundColor);
        painter.drawText(RectF(legendX, 0.0f, nameWidth + 1.0f, lineH), AlignLeft | AlignVCenter,
                         m_series[i].name);
        legendX += nameWidth + kLegendGap;
    }

    // The gridlines, a figure of each scale at either end; the zero line
    // whole, the others dotted.
    for (int k = 0; k <= kSteps; ++k) {
        const float y = std::floor(plot.y + plot.height * static_cast<float>(kSteps - k) / kSteps);
        if (k == 0)
            painter.fillRect(RectF(plot.x, y, plot.width, 1.0f), t.dividerStroke);
        else
            dottedRow(painter, plot.x, plot.x + plot.width, y, t.dividerStroke);
        painter.setPen(t.secondaryForegroundColor);
        if (used[0]) {
            painter.drawText(RectF(0.0f, y - lineH / 2.0f, sideWidth[0] - kLabelGap, lineH),
                             AlignRight | AlignVCenter, figure(k * step[0], step[0]));
        }
        if (used[1]) {
            painter.drawText(RectF(plot.x + plot.width + kLabelGap, y - lineH / 2.0f,
                                   sideWidth[1] - kLabelGap, lineH),
                             AlignLeft | AlignVCenter, figure(k * step[1], step[1]));
        }
    }

    // The time under the plot: round steps, the first figure starting at
    // the left edge, the others centred on their tick, none past the right.
    const double tStep = timeStep(span, plot.width, kTimeRoom);
    painter.setPen(t.secondaryForegroundColor);
    for (double x = 0.0; x <= span + 1e-6; x += tStep) {
        const std::string text = timeText(x);
        const float textWidth = metrics.horizontalAdvanceF(text);
        const float at = xAt(x);
        float left = x == 0.0 ? at : at - textWidth / 2.0f;
        if (left + textWidth > plot.x + plot.width)
            break;
        left = std::max(left, plot.x);
        painter.drawText(RectF(left, plotBottom + kTimeGap, textWidth + 1.0f, lineH), AlignLeft | AlignVCenter,
                         text);
        painter.fillRect(RectF(std::floor(at), plot.y + plot.height, 1.0f, 3.0f), t.dividerStroke);
    }

    // Markers: a dotted line where each began, its name over the plot,
    // left out where it would run into the one before.
    float freeFrom = plot.x;
    for (const Marker& m : m_markers) {
        const float at = std::floor(xAt(m.x));
        if (at > plot.x)
            dottedColumn(painter, at, plot.y, plot.y + plot.height, t.dividerStroke);
        const float textWidth = metrics.horizontalAdvanceF(m.label);
        const float left = at + 4.0f;
        if (left >= freeFrom && left + textWidth <= plot.x + plot.width) {
            painter.setPen(t.tertiaryForegroundColor);
            painter.drawText(RectF(left, plot.y - lineH, textWidth + 1.0f, lineH), AlignLeft | AlignVCenter,
                             m.label);
            freeFrom = left + textWidth + kMarkerRoom;
        }
    }

    // The lines, the last under the first, each cut where a point is not
    // a number; the first faintly filled down to zero.
    painter.save();
    painter.setClipRect(RectF(plot.x, plot.y - kLineWidth, plot.width + kLineWidth, plot.height + 2.0f * kLineWidth));
    for (size_t n = m_series.size(); n-- > 0;) {
        const Series& s = m_series[n];
        const int side = s.scale == Scale::Left ? 0 : 1;
        const Color color = colorOf(n);
        std::vector<PointF> run;
        auto flush = [&] {
            if (run.size() == 1) {
                painter.fillCircle(run.front(), kLineWidth, color);
            } else if (run.size() > 1) {
                if (n == 0)
                    painter.fillAreaBelow(run, plot.y + plot.height, color.withAlpha(kFillTopAlpha), color.withAlpha(0));
                painter.drawPolyline(run, color, kLineWidth);
            }
            run.clear();
        };
        for (const Point& p : s.points) {
            if (!std::isfinite(p.y)) {
                flush();
                continue;
            }
            run.emplace_back(xAt(p.x), yAt(std::max(0.0, p.y), side));
        }
        flush();
    }
    painter.restore();

    if (!anyPoint && !m_placeholder.empty()) {
        painter.setPen(t.tertiaryForegroundColor);
        painter.setFont(Typography::body());
        painter.drawText(plot, AlignHCenter | AlignVCenter, m_placeholder);
    }

    painter.restore();
}

} // namespace nibbler
