#include "Readout.h"

#include "Sparkline.h"
#include "theme/PlatformStyle.h"
#include "theme/ThemeManager.h"
#include "ui/Font.h"
#include "ui/Painter.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace nibbler {

namespace {

// The height of a capital in `font`, off the face's own 'H' (capCenter()
// is the middle of one, under the ascent line); seven tenths of the size
// where the face has none to measure.
float capHeight(const Font& font)
{
    const FontMetrics metrics(font);
    const float center = metrics.capCenter();
    return center > 0.0f ? 2.0f * (metrics.renderAscent() - center)
                         : 0.7f * static_cast<float>(font.pixelSize);
}

} // namespace

Readout::Readout(Widget* parent)
    : ThemedWidget(parent)
    , m_sparkline(new Sparkline(this))
{
    setSizePolicy(SizePolicy::Expanding, SizePolicy::Fixed);
    setAttributeTransparentForMouse(true);
}

Readout::~Readout() = default;

void Readout::setCaption(const std::string& caption)
{
    if (m_caption == caption)
        return;
    m_caption = caption;
    update();
}

void Readout::setValue(const std::string& value)
{
    if (m_value == value)
        return;
    m_value = value;
    update();
}

void Readout::setUnit(const std::string& unit)
{
    if (m_unit == unit)
        return;
    m_unit = unit;
    update();
}

void Readout::setSamples(std::vector<std::optional<double>> samples)
{
    m_sparkline->setSamples(std::move(samples));
}

void Readout::setFloor(double floor)
{
    m_sparkline->setFloor(floor);
}

int Readout::availableWidth() const
{
    return width() > 0 ? width() : sizeHint().width;
}

TextStyle Readout::figureStyle() const
{
    const QuickSettingsStyle style = quickSettingsStyle();
    const int room = availableWidth();
    const int unit = m_unit.empty()
        ? 0
        : FontMetrics(Typography::body()).horizontalAdvance(m_unit) + style.unitGap;
    for (const TextStyle candidate : { TextStyle::TitleLarge, TextStyle::Title }) {
        if (FontMetrics(Typography::font(candidate)).horizontalAdvance(m_value) + unit <= room)
            return candidate;
    }
    return TextStyle::Subtitle;
}

float Readout::baseline() const
{
    // The name's line, the gap, and a capital of the largest figure: the
    // figure's capitals and digits start the gap under the name whatever
    // the size it takes.
    const QuickSettingsStyle style = quickSettingsStyle();
    return static_cast<float>(Typography::lineHeight(TextStyle::Body) + style.captionGap)
        + capHeight(Typography::titleLarge());
}

Rect Readout::graphRect() const
{
    const QuickSettingsStyle style = quickSettingsStyle();
    const int top = static_cast<int>(std::ceil(baseline())) + style.graphGap;
    return Rect(0, top, width(), style.graphHeight);
}

Size Readout::sizeHint() const
{
    // Half the flyout's content, two to a row.
    const QuickSettingsStyle style = quickSettingsStyle();
    const int width = (style.flyoutWidth - 2 * style.padding - style.readoutGap) / 2;
    const int top = static_cast<int>(std::ceil(baseline())) + style.graphGap;
    return Size(width, top + style.graphHeight);
}

Size Readout::minimumSizeHint() const
{
    return Size(96, sizeHint().height);
}

void Readout::resizeEvent(const Size& oldSize, const Size& newSize)
{
    ThemedWidget::resizeEvent(oldSize, newSize);
    m_sparkline->setGeometry(graphRect());
}

void Readout::paintEvent(Painter& painter)
{
    const Theme& t = theme();
    const QuickSettingsStyle style = quickSettingsStyle();
    const float w = static_cast<float>(width());
    const Font body = Typography::body();
    const FontMetrics bodyMetrics(body);

    painter.save();

    // The name.
    painter.setFont(body);
    painter.setPen(t.secondaryForegroundColor);
    painter.drawText(RectF(0.0f, 0.0f, w, static_cast<float>(Typography::lineHeight(TextStyle::Body))),
                     AlignLeft | AlignVCenter, bodyMetrics.elidedText(m_caption, width()));

    // The figure, and its unit on the same baseline.
    const float base = baseline();
    const Font figure = Typography::font(figureStyle());
    const FontMetrics figureMetrics(figure);
    const int unitWidth = m_unit.empty() ? 0 : bodyMetrics.horizontalAdvance(m_unit);
    const int room = std::max(0, width() - (unitWidth > 0 ? unitWidth + style.unitGap : 0));
    const std::string text = figureMetrics.elidedText(m_value, room);
    const float textWidth = figureMetrics.horizontalAdvanceF(text);
    painter.setFont(figure);
    painter.setPen(t.primaryForegroundColor);
    painter.drawText(RectF(0.0f, base - figureMetrics.renderAscent(), textWidth + 1.0f,
                           figureMetrics.renderHeight()),
                     AlignLeft | AlignTop, text);
    if (unitWidth > 0) {
        painter.setFont(body);
        painter.setPen(t.secondaryForegroundColor);
        painter.drawText(RectF(textWidth + static_cast<float>(style.unitGap),
                               base - bodyMetrics.renderAscent(), static_cast<float>(unitWidth) + 1.0f,
                               bodyMetrics.renderHeight()),
                         AlignLeft | AlignTop, m_unit);
    }

    // The graph's baseline, a hairline under the sparkline, so an idle
    // graph still shows where it stands.
    const Rect graph = graphRect();
    painter.fillRect(RectF(0.0f, static_cast<float>(graph.y + graph.height - 1), w, 1.0f),
                     t.dividerStroke);

    painter.restore();
}

} // namespace nibbler
