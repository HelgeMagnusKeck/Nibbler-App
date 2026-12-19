#include "MemoryBar.h"

#include "core/utils/StringUtils.h"
#include "theme/ThemeManager.h"
#include "theme/Typography.h"
#include "ui/Font.h"
#include "ui/Painter.h"
#include "widgets/BoxPainter.h"

#include <algorithm>
#include <cmath>

namespace nibbler {

namespace {

// The bar's height, the room above and below it, the legend's swatch and
// the gaps between its entries.
constexpr int kBarHeight = 10;
constexpr int kBarGap = 6;
constexpr int kCompactBarHeight = 6;
constexpr int kCompactBarGap = 3;
constexpr int kSwatch = 10;
constexpr int kSwatchGap = 6;
constexpr int kEntryGap = 16;
constexpr int kRowGap = 2;

} // namespace

MemoryBar::MemoryBar(Widget* parent)
    : ThemedWidget(parent)
{
    setSizePolicy(SizePolicy::Expanding, SizePolicy::Preferred);
}

void MemoryBar::setModel(const MemoryBarModel& model)
{
    m_model = model;
    updateGeometry();
    update();
}

void MemoryBar::setCompact(bool compact)
{
    if (m_compact == compact)
        return;
    m_compact = compact;
    updateGeometry();
    update();
}

void MemoryBar::setMarker(double bytes)
{
    if (m_marker == bytes)
        return;
    m_marker = bytes;
    update();
}

std::string MemoryBar::figure() const
{
    const double used = m_model.othersBytes + m_model.needBytes();
    const double free = m_model.freeBytes();
    std::string out = format("%.1f of %s", used / MemoryView::kGiB, MemoryView::gb(m_model.capacityBytes).c_str());
    out += free >= 0 ? format(" \xc2\xb7 %s free", MemoryView::gb(free).c_str())
                     : format(" \xc2\xb7 %s too much", MemoryView::gb(-free).c_str());
    return out;
}

std::vector<std::string> MemoryBar::legend() const
{
    std::vector<std::string> out;
    for (const Entry& entry : layoutLegend(100000))
        out.push_back(entry.text);
    return out;
}

Color MemoryBar::colourOf(MemoryColour colour) const
{
    const Theme& t = theme();
    switch (colour) {
    case MemoryColour::First: return t.chartWriting;
    case MemoryColour::Second: return t.chartReading;
    case MemoryColour::Third: return t.secondaryForegroundColor;
    case MemoryColour::Fourth: return t.successColor;
    }
    return t.chartWriting;
}

std::vector<MemoryBar::Entry> MemoryBar::layoutLegend(int width) const
{
    const Theme& t = theme();
    std::vector<Entry> entries;
    for (const MemorySegment& part : m_model.parts)
        entries.push_back({ part.name + " " + MemoryView::gb(part.bytes), colourOf(part.colour) });
    if (m_model.othersBytes >= 0.05 * MemoryView::kGiB)
        entries.push_back({ "Other programs " + MemoryView::gb(m_model.othersBytes),
                            t.controlStrongStroke.withAlpha(140) });
    const FontMetrics metrics(Typography::caption());
    float x = 0;
    int row = 0;
    for (Entry& entry : entries) {
        const float w = static_cast<float>(kSwatch + kSwatchGap + metrics.horizontalAdvance(entry.text));
        if (x > 0 && x + w > width) {
            x = 0;
            ++row;
        }
        entry.x = x;
        entry.row = row;
        x += w + kEntryGap;
    }
    return entries;
}

int MemoryBar::heightForWidth(int width) const
{
    if (m_compact)
        return Typography::lineHeight(TextStyle::Caption) + kCompactBarGap + kCompactBarHeight + 3;
    const std::vector<Entry> entries = layoutLegend(width);
    const int rows = entries.empty() ? 0 : entries.back().row + 1;
    const int caption = Typography::lineHeight(TextStyle::Caption);
    return Typography::lineHeight(TextStyle::Body) + kBarGap + kBarHeight + kBarGap + rows * (caption + kRowGap);
}

Size MemoryBar::sizeHint() const
{
    return Size(400, heightForWidth(400));
}

Size MemoryBar::minimumSizeHint() const
{
    return Size(120, heightForWidth(std::max(120, width())));
}

void MemoryBar::paintEvent(Painter& painter)
{
    const Theme& t = theme();
    const float w = static_cast<float>(width());
    const int captionHeight = Typography::lineHeight(TextStyle::Caption);
    const int lineHeight = m_compact ? captionHeight : Typography::lineHeight(TextStyle::Body);
    const float barHeight = static_cast<float>(m_compact ? kCompactBarHeight : kBarHeight);

    painter.save();
    // The name at the left, the figure at the right.
    painter.setFont(m_compact ? Typography::caption() : Typography::body());
    painter.setPen(t.primaryForegroundColor);
    painter.drawText(RectF(0, 0, w, static_cast<float>(lineHeight)), AlignLeft | AlignVCenter, m_model.title);
    painter.setFont(Typography::caption());
    painter.setPen(m_model.freeBytes() >= 0 ? t.secondaryForegroundColor : t.criticalColor);
    painter.drawText(RectF(0, 0, w, static_cast<float>(lineHeight)), AlignRight | AlignVCenter, figure());

    // The bar: its whole the capacity, or what is asked where that is more.
    const float top = static_cast<float>(lineHeight + (m_compact ? kCompactBarGap : kBarGap));
    const double used = m_model.othersBytes + m_model.needBytes();
    const double whole = std::max({ m_model.capacityBytes, used, 1.0 });
    const auto at = [&](double bytes) { return static_cast<float>(std::clamp(bytes / whole, 0.0, 1.0) * w); };
    const float radius = barHeight / 2.0f;
    BoxPainter::paint(painter, RectF(0, top, w, barHeight), t.controlStrongStroke.withAlpha(48),
                      BoxRadii::uniform(radius));
    painter.save();
    painter.setClipRect(RectF(0, top, std::max(at(used), 1.0f), barHeight));
    // The parts, clipped to a rounded bar by drawing it whole in each
    // part's stretch: the ends round, the joins square.
    double from = 0;
    const auto segment = [&](double bytes, const Color& colour) {
        const float left = at(from);
        const float right = at(from + bytes);
        from += bytes;
        if (right - left < 0.5f)
            return;
        painter.save();
        painter.setClipRect(RectF(left, top, right - left, barHeight));
        BoxPainter::paint(painter, RectF(0, top, at(used), barHeight), colour, BoxRadii::uniform(radius));
        painter.restore();
    };
    segment(m_model.othersBytes, t.controlStrongStroke.withAlpha(140));
    for (const MemorySegment& part : m_model.parts)
        segment(part.bytes, colourOf(part.colour));
    painter.restore();
    // Past the capacity: a line where it ends.
    if (used > m_model.capacityBytes && m_model.capacityBytes > 0)
        painter.fillRect(RectF(at(m_model.capacityBytes) - 1.0f, top - 3.0f, 2.0f, barHeight + 6.0f),
                         t.criticalColor);
    // Where the settings saved end: a tick across the bar.
    if (m_marker >= 0)
        painter.fillRect(RectF(std::clamp(at(m_marker) - 1.0f, 0.0f, w - 2.0f), top - 3.0f, 2.0f, barHeight + 6.0f),
                         t.primaryForegroundColor);

    if (m_compact) {
        painter.restore();
        return;
    }
    // The legend.
    const float legendTop = top + barHeight + kBarGap;
    painter.setFont(Typography::caption());
    for (const Entry& entry : layoutLegend(width())) {
        const float y = legendTop + entry.row * static_cast<float>(captionHeight + kRowGap);
        BoxPainter::paint(painter,
                          RectF(entry.x, y + (captionHeight - kSwatch) / 2.0f, kSwatch, kSwatch), entry.colour,
                          BoxRadii::uniform(2.0f));
        painter.setPen(t.secondaryForegroundColor);
        painter.drawText(RectF(entry.x + kSwatch + kSwatchGap, y, w - entry.x, static_cast<float>(captionHeight)),
                         AlignLeft | AlignVCenter, entry.text);
    }
    painter.restore();
}

} // namespace nibbler
