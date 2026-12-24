// The tray flyout's speed chart: two series as lines on one plot, their
// figures in its top corners (SpeedChart.h).

#include "SpeedChart.h"

#include "Sparkline.h"
#include "theme/PlatformStyle.h"
#include "theme/ThemeManager.h"
#include "theme/Typography.h"
#include "ui/Font.h"
#include "ui/Painter.h"

#include <algorithm>
#include <cmath>

namespace nibbler {

namespace {

constexpr float kLineWidth = 2.0f;
// The fill under a line: this alpha at the line, none at the bottom.
constexpr int kFillTopAlpha = 0x48;
// The dot before a name, and its gap to it.
constexpr float kKeyRadius = 3.5f;
constexpr float kKeyGap = 6.0f;
// Between the name's line and the figure's capitals.
constexpr float kNameGap = 2.0f;
// The dotted rules: a dot this long, then a gap.
constexpr float kRuleDot = 2.0f;
constexpr float kRuleGap = 4.0f;

// The height of a font's capitals, as Readout measures it.
float capHeight(const Font& font)
{
    const FontMetrics metrics(font);
    const float center = metrics.capCenter();
    return center > 0.0f ? 2.0f * (metrics.renderAscent() - center)
                         : 0.7f * static_cast<float>(font.pixelSize);
}

// The figures' font: Title, or Subtitle where both figures and their units
// would not fit the width side by side.
Font figureFont(const std::string& left, const std::string& right, const std::string& unit,
                int width)
{
    const QuickSettingsStyle style = quickSettingsStyle();
    const FontMetrics unitMetrics(Typography::body());
    const int unitWidth = unit.empty() ? 0 : unitMetrics.horizontalAdvance(unit) + style.unitGap;
    for (const Font& font : { Typography::title(), Typography::subtitle() }) {
        const FontMetrics metrics(font);
        const int need = metrics.horizontalAdvance(left) + metrics.horizontalAdvance(right)
            + 2 * unitWidth + style.readoutGap;
        if (need <= width)
            return font;
    }
    return Typography::subtitle();
}

void dottedRule(Painter& painter, float x0, float x1, float y, const Color& color)
{
    for (float x = x0; x < x1; x += kRuleDot + kRuleGap)
        painter.fillRect(RectF(x, y, std::min(kRuleDot, x1 - x), 1.0f), color);
}

// A run of points (x rising) as a smooth curve through them: a monotone
// cubic (Steffen's tangents), which never rises above its highest point
// nor dips under its lowest between two of them, and lies flat at every
// peak -- so a one-sample spike is a round hump, not a mitred needle that
// shoots past its point.
std::vector<PointF> smoothRun(const std::vector<PointF>& run)
{
    const size_t n = run.size();
    if (n < 3)
        return run;
    std::vector<float> slope(n - 1);
    for (size_t i = 0; i + 1 < n; ++i) {
        const float dx = run[i + 1].x - run[i].x;
        slope[i] = dx > 0.0f ? (run[i + 1].y - run[i].y) / dx : 0.0f;
    }
    std::vector<float> tangent(n);
    tangent[0] = slope[0];
    tangent[n - 1] = slope[n - 2];
    for (size_t i = 1; i + 1 < n; ++i) {
        const float s0 = slope[i - 1];
        const float s1 = slope[i];
        if (s0 * s1 <= 0.0f) {
            tangent[i] = 0.0f;
            continue;
        }
        const float h0 = run[i].x - run[i - 1].x;
        const float h1 = run[i + 1].x - run[i].x;
        const float p = (s0 * h1 + s1 * h0) / (h0 + h1);
        const float sign = s0 > 0.0f ? 1.0f : -1.0f;
        tangent[i] = 2.0f * sign * std::min({ std::abs(s0), std::abs(s1), 0.5f * std::abs(p) });
    }

    // About a point every 1.5 px along x: finer than the eye can tell.
    std::vector<PointF> curve;
    curve.reserve(n * 4);
    curve.push_back(run[0]);
    for (size_t i = 0; i + 1 < n; ++i) {
        const PointF a = run[i];
        const PointF b = run[i + 1];
        const float h = b.x - a.x;
        const int steps = std::max(2, static_cast<int>(std::ceil(h / 1.5f)));
        for (int k = 1; k <= steps; ++k) {
            const float t = static_cast<float>(k) / static_cast<float>(steps);
            const float t2 = t * t;
            const float t3 = t2 * t;
            const float y = (2.0f * t3 - 3.0f * t2 + 1.0f) * a.y + (t3 - 2.0f * t2 + t) * h * tangent[i]
                + (-2.0f * t3 + 3.0f * t2) * b.y + (t3 - t2) * h * tangent[i + 1];
            curve.emplace_back(a.x + t * h, y);
        }
    }
    return curve;
}

} // namespace

SpeedChart::SpeedChart(Widget* parent)
    : ThemedWidget(parent)
{
    setSizePolicy(SizePolicy::Expanding, SizePolicy::Fixed);
}

void SpeedChart::setCaptions(const std::string& left, const std::string& right)
{
    m_left.caption = left;
    m_right.caption = right;
    update();
}

void SpeedChart::setTitle(const std::string& title)
{
    m_title = title;
    update();
}

void SpeedChart::setSubtitle(const std::string& subtitle)
{
    if (subtitle == m_subtitle)
        return;
    m_subtitle = subtitle;
    update();
}

void SpeedChart::setValues(const std::string& left, const std::string& right)
{
    if (left == m_left.value && right == m_right.value)
        return;
    m_left.value = left;
    m_right.value = right;
    update();
}

void SpeedChart::setUnit(const std::string& unit)
{
    m_unit = unit;
    update();
}

void SpeedChart::setSamples(std::vector<std::optional<double>> left,
                            std::vector<std::optional<double>> right)
{
    m_left.samples = std::move(left);
    m_right.samples = std::move(right);
    update();
}

void SpeedChart::setFloor(double floor)
{
    m_floor = floor;
    update();
}

void SpeedChart::setCapacity(int capacity)
{
    m_capacity = std::max(0, capacity);
    update();
}

void SpeedChart::setInsets(int left, int top, int right)
{
    m_insetLeft = std::max(0, left);
    m_insetTop = std::max(0, top);
    m_insetRight = std::max(0, right);
    updateGeometry();
    update();
}

void SpeedChart::setChartHeight(int height)
{
    m_chartHeight = std::max(0, height);
    updateGeometry();
    update();
}

float SpeedChart::baseline() const
{
    // The top inset, the names' line, the gap, and a capital of the larger
    // figure font, so nothing under it moves when the figures take the
    // smaller one.
    return static_cast<float>(m_insetTop + Typography::lineHeight(TextStyle::Caption)) + kNameGap
        + capHeight(Typography::title());
}

RectF SpeedChart::ruleBand() const
{
    // Under the figures by the chart's gap, to the bottom edge; between
    // the side insets, as the texts are.
    const QuickSettingsStyle style = quickSettingsStyle();
    const float top = std::ceil(baseline()) + static_cast<float>(style.chartGap);
    return RectF(static_cast<float>(m_insetLeft), top,
                 static_cast<float>(width() - m_insetLeft - m_insetRight),
                 static_cast<float>(m_chartHeight > 0 ? m_chartHeight : style.chartHeight));
}

Rect SpeedChart::plotRect() const
{
    const int top = static_cast<int>(std::floor(ruleBand().y));
    return Rect(0, top, width(), std::max(0, height() - top));
}

Rect SpeedChart::plotCoverRect() const
{
    const Rect plot = plotRect();
    const int gap = quickSettingsStyle().chartGap;
    return Rect(m_insetLeft, plot.y, std::max(0, width() - m_insetLeft - m_insetRight),
                std::max(0, plot.height - gap));
}

void SpeedChart::placePlotWidget()
{
    if (m_plotWidget)
        m_plotWidget->setGeometry(plotRect());
    if (m_plotCover)
        m_plotCover->setGeometry(plotCoverRect());
}

void SpeedChart::showPlotWidget()
{
    if (m_plotWidget)
        m_plotWidget->setVisible(m_plotWidgetShown && !plotCoverShown());
}

void SpeedChart::setPlotWidget(Widget* widget)
{
    if (m_plotWidget == widget)
        return;
    if (m_plotWidget)
        m_plotWidget->hide();
    m_plotWidget = widget;
    if (m_plotWidget) {
        m_plotWidget->setParent(this);
        showPlotWidget();
        placePlotWidget();
    }
    update();
}

void SpeedChart::setPlotWidgetShown(bool shown)
{
    if (shown == m_plotWidgetShown)
        return;
    m_plotWidgetShown = shown;
    placePlotWidget();
    showPlotWidget();
    update();
}

void SpeedChart::setPlotCover(Widget* widget)
{
    if (m_plotCover == widget)
        return;
    if (m_plotCover)
        m_plotCover->hide();
    m_plotCover = widget;
    if (m_plotCover) {
        m_plotCover->setParent(this);
        m_plotCover->setVisible(m_plotCoverShown);
    }
    placePlotWidget();
    showPlotWidget();
    update();
}

void SpeedChart::setPlotCoverShown(bool shown)
{
    if (shown == m_plotCoverShown)
        return;
    m_plotCoverShown = shown;
    if (m_plotCover) {
        placePlotWidget();
        m_plotCover->setVisible(shown);
    }
    showPlotWidget();
    if (plotCoverShown()) {
        // No hand left over the plot, and no click half made on it.
        m_plotPressed = false;
        setCursor(CursorShape::Arrow);
    }
    update();
}

void SpeedChart::setPlotClickable(bool clickable)
{
    m_plotClickable = clickable;
    m_plotPressed = false;
    // Moves with no button down, for the hand over the plot alone.
    setMouseTracking(clickable);
    if (!clickable)
        setCursor(CursorShape::Arrow);
}

void SpeedChart::resizeEvent(const Size& oldSize, const Size& newSize)
{
    ThemedWidget::resizeEvent(oldSize, newSize);
    placePlotWidget();
}

void SpeedChart::mouseMoveEvent(MouseEvent& e)
{
    if (m_plotClickable)
        setCursor(plotRect().contains(e.pos) && !plotCoverShown() ? CursorShape::PointingHand
                                                                  : CursorShape::Arrow);
    ThemedWidget::mouseMoveEvent(e);
}

void SpeedChart::mousePressEvent(MouseEvent& e)
{
    if (!m_plotClickable || plotCoverShown() || e.button != MouseButton::Left
        || !plotRect().contains(e.pos)) {
        ThemedWidget::mousePressEvent(e);
        return;
    }
    m_plotPressed = true;
}

void SpeedChart::mouseReleaseEvent(MouseEvent& e)
{
    if (e.button != MouseButton::Left || !m_plotPressed) {
        ThemedWidget::mouseReleaseEvent(e);
        return;
    }
    m_plotPressed = false;
    if (m_plotClickable && plotRect().contains(e.pos))
        plotClicked.emit();
}

Size SpeedChart::sizeHint() const
{
    const QuickSettingsStyle style = quickSettingsStyle();
    const RectF band = ruleBand();
    return Size(style.flyoutWidth - 2 * style.padding + m_insetLeft + m_insetRight,
                static_cast<int>(std::ceil(band.y + band.height)));
}

Size SpeedChart::minimumSizeHint() const
{
    return Size(160 + m_insetLeft + m_insetRight, sizeHint().height);
}

void SpeedChart::paintEvent(Painter& painter)
{
    const Theme& t = theme();
    const QuickSettingsStyle style = quickSettingsStyle();
    const float w = static_cast<float>(width());
    const float h = static_cast<float>(height());
    const float textLeft = static_cast<float>(m_insetLeft);
    const float textRight = w - static_cast<float>(m_insetRight);
    const Color colors[2] = { t.chartWriting, t.chartReading };
    const Series* series[2] = { &m_left, &m_right };

    painter.save();

    // Where the lines go: from edge to edge, the scale's top on the band's
    // top rule, under the figures (the middle of the 1 px rule), a zero on
    // the bottom edge, on the line under it.
    const RectF band = ruleBand();
    const float scaleTop = std::floor(band.y) + 0.5f;
    const RectF area(0.0f, scaleTop, w, h - kLineWidth / 2.0f - scaleTop);

    // Another drawing in the plot's place, or a cover over it: neither
    // rules nor lines.
    const bool lines = !(m_plotWidget && m_plotWidgetShown) && !plotCoverShown();

    // Furthest back, the dotted rules: at the scale's top and its middle.
    if (lines) {
        dottedRule(painter, band.x, band.x + band.width, std::floor(area.y), t.dividerStroke);
        dottedRule(painter, band.x, band.x + band.width, std::floor(area.y + area.height / 2.0f),
                   t.dividerStroke);
    }

    // The lines, the right corner's under the left's.
    for (int i = lines ? 1 : -1; i >= 0; --i) {
        const Color& color = colors[i];
        for (const std::vector<PointF>& run : sparklineRuns(series[i]->samples, m_floor, area, m_capacity)) {
            if (run.size() == 1) {
                painter.fillCircle(run.front(), kLineWidth, color);
                continue;
            }
            const std::vector<PointF> curve = smoothRun(run);
            painter.fillAreaBelow(curve, h, color.withAlpha(kFillTopAlpha), color.withAlpha(0));
            painter.drawPolyline(curve, color, kLineWidth);
        }
    }

    // Over the lines, the texts, within the insets. The top line: the
    // names, each after a key dot, at the sides, and the title centred.
    // Under it the figures with their unit on the figure's baseline -- at
    // the left from the left inset, at the right ending on the right one.
    const Font caption = Typography::caption();
    const FontMetrics captionMetrics(caption);
    const float nameTop = static_cast<float>(m_insetTop);
    const float nameHeight = static_cast<float>(Typography::lineHeight(TextStyle::Caption));
    const Font figure =
        figureFont(m_left.value, m_right.value, m_unit, static_cast<int>(textRight - textLeft));
    const FontMetrics figureMetrics(figure);
    const Font unitFont = Typography::body();
    const FontMetrics unitMetrics(unitFont);
    const float unitWidth = m_unit.empty() ? 0.0f : unitMetrics.horizontalAdvanceF(m_unit);
    const float unitGap = m_unit.empty() ? 0.0f : static_cast<float>(style.unitGap);
    const float base = baseline();
    if (!m_title.empty()) {
        painter.setFont(caption);
        painter.setPen(t.secondaryForegroundColor);
        painter.drawText(RectF(textLeft, nameTop, textRight - textLeft, nameHeight),
                         AlignHCenter | AlignVCenter, m_title);
    }
    float blockEdge[2] = { textLeft, textRight };
    for (int i = 0; i < 2; ++i) {
        const Series& s = *series[i];
        const bool right = i == 1;
        const float nameWidth = captionMetrics.horizontalAdvanceF(s.caption);
        const float keyWidth = 2.0f * kKeyRadius + kKeyGap;
        const float nameLeft = right ? textRight - nameWidth : textLeft + keyWidth;
        const float keyCenter = right ? textRight - nameWidth - kKeyGap - kKeyRadius : textLeft + kKeyRadius;
        painter.fillCircle(PointF(keyCenter, nameTop + nameHeight / 2.0f), kKeyRadius, colors[i]);
        painter.setFont(caption);
        painter.setPen(t.secondaryForegroundColor);
        painter.drawText(RectF(nameLeft, nameTop, nameWidth + 1.0f, nameHeight), AlignLeft | AlignVCenter,
                         s.caption);

        const float valueWidth = figureMetrics.horizontalAdvanceF(s.value);
        const float blockLeft = right ? textRight - (valueWidth + unitGap + unitWidth) : textLeft;
        blockEdge[i] = right ? blockLeft : blockLeft + valueWidth + unitGap + unitWidth;
        painter.setFont(figure);
        painter.setPen(t.primaryForegroundColor);
        painter.drawText(RectF(blockLeft, base - figureMetrics.renderAscent(), valueWidth + 1.0f,
                               figureMetrics.renderHeight()),
                         AlignLeft | AlignTop, s.value);
        if (unitWidth > 0.0f) {
            painter.setFont(unitFont);
            painter.setPen(t.secondaryForegroundColor);
            painter.drawText(RectF(blockLeft + valueWidth + unitGap, base - unitMetrics.renderAscent(),
                                   unitWidth + 1.0f, unitMetrics.renderHeight()),
                             AlignLeft | AlignTop, m_unit);
        }
    }

    // The subtitle under the title, centred like it, kept a name's gap
    // clear of the figures on either side.
    if (!m_subtitle.empty()) {
        const float gap = 2.0f * static_cast<float>(style.unitGap);
        const float half = std::min(w / 2.0f - (blockEdge[0] + gap), (blockEdge[1] - gap) - w / 2.0f);
        if (half > 0.0f) {
            const std::string text = captionMetrics.elidedText(m_subtitle, static_cast<int>(2.0f * half));
            painter.setFont(caption);
            painter.setPen(t.secondaryForegroundColor);
            painter.drawText(RectF(w / 2.0f - half, nameTop + nameHeight + kNameGap, 2.0f * half, nameHeight),
                             AlignHCenter | AlignVCenter, text);
        }
    }

    painter.restore();
}

} // namespace nibbler
