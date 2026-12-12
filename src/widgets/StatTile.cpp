#include "StatTile.h"

#include "Sparkline.h"
#include "theme/PlatformStyle.h"
#include "theme/ThemeManager.h"
#include "theme/Typography.h"
#include "ui/Font.h"
#include "ui/Layout.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace nibbler {

namespace {

// Between the value and its unit.
constexpr int kUnitGap = 4;

} // namespace

// The caption, and the value with its unit on one baseline under it --
// drawn here rather than as labels, which would each sit their text on a
// line of their own height and leave the two baselines apart.
class StatTile::Header : public ThemedWidget
{
public:
    explicit Header(Widget* parent)
        : ThemedWidget(parent)
    {
        setSizePolicy(SizePolicy::Preferred, SizePolicy::Fixed);
    }

    std::string caption;
    std::string value;
    std::string unit;

    void changed()
    {
        updateGeometry();
        update();
    }

    Size sizeHint() const override
    {
        const int captionWidth = FontMetrics(Typography::caption()).horizontalAdvance(caption);
        int valueWidth = FontMetrics(Typography::subtitle()).horizontalAdvance(value);
        if (!unit.empty())
            valueWidth += kUnitGap + FontMetrics(Typography::caption()).horizontalAdvance(unit);
        return Size(std::max(captionWidth, valueWidth),
                    Typography::lineHeight(TextStyle::Caption)
                        + Typography::lineHeight(TextStyle::Subtitle));
    }

    Size minimumSizeHint() const override { return Size(0, sizeHint().height); }

protected:
    void paintEvent(Painter& painter) override
    {
        const Theme& t = theme();
        const float w = static_cast<float>(width());
        const float captionHeight = static_cast<float>(Typography::lineHeight(TextStyle::Caption));
        const float valueHeight = static_cast<float>(Typography::lineHeight(TextStyle::Subtitle));
        const Font captionFont = Typography::caption();
        const Font valueFont = Typography::subtitle();
        const FontMetrics captionMetrics(captionFont);
        const FontMetrics valueMetrics(valueFont);

        painter.save();
        painter.setFont(captionFont);
        painter.setPen(t.secondaryForegroundColor);
        painter.drawText(RectF(0.0f, 0.0f, w, captionHeight), AlignLeft | AlignVCenter,
                         captionMetrics.elidedText(caption, width()));

        // The unit keeps its room; the value gives way to it.
        const int unitWidth = unit.empty() ? 0 : captionMetrics.horizontalAdvance(unit);
        const int valueRoom = std::max(0, width() - (unit.empty() ? 0 : unitWidth + kUnitGap));
        const std::string shown = valueMetrics.elidedText(value, valueRoom);
        painter.setFont(valueFont);
        painter.setPen(t.primaryForegroundColor);
        painter.drawText(RectF(0.0f, captionHeight, w, valueHeight), AlignLeft | AlignVCenter,
                         shown);

        if (!unit.empty()) {
            // On the value's baseline: the value's text is drawn with its
            // ascent line where AlignVCenter put it, and the unit's ascent
            // line goes as far above that baseline as the unit's ascent.
            const float valueTop = captionHeight + valueHeight / 2.0f - valueMetrics.capCenter();
            const float baseline = valueTop + valueMetrics.renderAscent();
            const float unitTop = baseline - captionMetrics.renderAscent();
            const float x = static_cast<float>(valueMetrics.horizontalAdvance(shown) + kUnitGap);
            painter.setFont(captionFont);
            painter.setPen(t.secondaryForegroundColor);
            painter.drawText(RectF(x, unitTop, w - x, captionMetrics.renderHeight()),
                             AlignLeft | AlignTop, unit);
        }
        painter.restore();
    }
};

StatTile::StatTile(Widget* parent)
    : Card(parent)
    , m_header(new Header(this))
    , m_sparkline(new Sparkline(this))
{
    const ControlStyle style = controlStyle();
    setPadding(style.spacingMedium);
    contentLayout()->setSpacing(style.spacingXSmall);
    m_sparkline->setSizePolicy(SizePolicy::Expanding, SizePolicy::Expanding);
    contentLayout()->addWidget(m_header);
    contentLayout()->addWidget(m_sparkline, 1);
}

StatTile::~StatTile() = default;

const std::string& StatTile::caption() const
{
    return m_header->caption;
}

void StatTile::setCaption(const std::string& caption)
{
    m_header->caption = caption;
    m_header->changed();
}

const std::string& StatTile::value() const
{
    return m_header->value;
}

void StatTile::setValue(const std::string& value)
{
    m_header->value = value;
    m_header->changed();
}

const std::string& StatTile::unit() const
{
    return m_header->unit;
}

void StatTile::setUnit(const std::string& unit)
{
    m_header->unit = unit;
    m_header->changed();
}

void StatTile::setSamples(std::vector<std::optional<double>> samples)
{
    m_sparkline->setSamples(std::move(samples));
}

void StatTile::setFloor(double floor)
{
    m_sparkline->setFloor(floor);
}

} // namespace nibbler
