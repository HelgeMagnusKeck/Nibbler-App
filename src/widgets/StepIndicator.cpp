#include "StepIndicator.h"

#include "icons/IconEngine.h"
#include "theme/ThemeManager.h"
#include "theme/Typography.h"
#include "ui/Font.h"

#include <algorithm>
#include <string>
#include <utility>

namespace nibbler {

namespace {

constexpr int kCircle = 24;
// From the circle to its name, and the room a name keeps from the next.
constexpr int kNameGap = 8;
constexpr int kNameMargin = 8;
// Between a circle and the line that joins it to the next.
constexpr int kLineGap = 4;
// A step's least share of the width: its circle and a little room.
constexpr int kLeastColumn = kCircle + 8;

// The number in a circle: Caption's size, semibold, to hold its own in it.
Font numberFont()
{
    return Font(Typography::caption().pixelSize, Font::Weight::DemiBold);
}

int nameLineHeight()
{
    return std::max(Typography::lineHeight(TextStyle::Caption),
                    Typography::lineHeight(TextStyle::BodyStrong));
}

} // namespace

StepIndicator::StepIndicator(Widget* parent)
    : StepIndicator(std::vector<std::string>(), parent)
{
}

StepIndicator::StepIndicator(std::vector<std::string> steps, Widget* parent)
    : ThemedWidget(parent)
{
    setSizePolicy(SizePolicy::Expanding, SizePolicy::Fixed);
    setSteps(std::move(steps));
}

void StepIndicator::setSteps(std::vector<std::string> steps)
{
    m_steps = std::move(steps);
    m_current = m_steps.empty() ? -1 : std::clamp(m_current, 0, count() - 1);
    updateGeometry();
    update();
}

void StepIndicator::setCurrentIndex(int index)
{
    const int clamped = m_steps.empty() ? -1 : std::clamp(index, 0, count() - 1);
    if (m_current == clamped)
        return;
    m_current = clamped;
    update();
}

StepIndicator::StepState StepIndicator::stateOf(int index) const
{
    if (index < 0 || index >= count() || index > m_current)
        return StepState::Upcoming;
    return index == m_current ? StepState::Current : StepState::Done;
}

Size StepIndicator::sizeHint() const
{
    // Wide enough for every name in the current step's style, the widest.
    const FontMetrics metrics(Typography::bodyStrong());
    int column = kLeastColumn;
    for (const std::string& step : m_steps)
        column = std::max(column, metrics.horizontalAdvance(step) + 2 * kNameMargin);
    return Size(column * count(), kCircle + kNameGap + nameLineHeight());
}

Size StepIndicator::minimumSizeHint() const
{
    return Size(kLeastColumn * count(), kCircle + kNameGap + nameLineHeight());
}

void StepIndicator::paintEvent(Painter& painter)
{
    if (m_steps.empty())
        return;
    const Theme& t = theme();
    const float column = static_cast<float>(width()) / count();
    const float radius = kCircle / 2.0f;
    const float centreY = radius;
    const auto centreX = [column](int i) { return std::floor(column * (i + 0.5f)); };

    // The lines first, between the circles; on a whole pixel row by the
    // circles' middle.
    for (int i = 0; i + 1 < count(); ++i) {
        const float from = centreX(i) + radius + kLineGap;
        const float to = centreX(i + 1) - radius - kLineGap;
        if (to <= from)
            continue;
        const Color color = i < m_current ? t.accentFill : t.controlStrongStroke;
        painter.fillRect(RectF(from, centreY - 1.0f, to - from, 1.0f), color);
    }

    const Font number = numberFont();
    const int nameTop = kCircle + kNameGap;
    const int nameHeight = nameLineHeight();
    painter.save();
    for (int i = 0; i < count(); ++i) {
        const StepState state = stateOf(i);
        const PointF centre(centreX(i), centreY);
        const RectF circle(centre.x - radius, 0.0f, static_cast<float>(kCircle),
                           static_cast<float>(kCircle));
        const std::string label = std::to_string(i + 1);
        switch (state) {
        case StepState::Done:
            painter.fillCircle(centre, radius, t.accentFill);
            IconEngine::paint(painter,
                              Rect(static_cast<int>(circle.x), 0, kCircle, kCircle),
                              IconSpec::svgIcon(":/nibbler/icons/check.svg", 16),
                              t.textOnAccentColor);
            break;
        case StepState::Current:
            painter.fillCircle(centre, radius, t.accentFill);
            painter.setFont(number);
            painter.setPen(t.textOnAccentColor);
            painter.drawText(circle, AlignHCenter | AlignVCenter, label);
            break;
        case StepState::Upcoming:
            painter.drawCircle(centre, radius - 0.5f, t.controlStrongStroke, 1.0f);
            painter.setFont(number);
            painter.setPen(t.secondaryForegroundColor);
            painter.drawText(circle, AlignHCenter | AlignVCenter, label);
            break;
        }

        const bool current = state == StepState::Current;
        const Font font = current ? Typography::bodyStrong() : Typography::caption();
        const int room = std::max(0, static_cast<int>(column) - 2 * kNameMargin);
        const RectF name(centre.x - column / 2.0f, static_cast<float>(nameTop), column,
                         static_cast<float>(nameHeight));
        painter.setFont(font);
        painter.setPen(current ? t.primaryForegroundColor : t.secondaryForegroundColor);
        painter.drawText(name, AlignHCenter | AlignVCenter,
                         FontMetrics(font).elidedText(m_steps[i], room));
    }
    painter.restore();
}

} // namespace nibbler
