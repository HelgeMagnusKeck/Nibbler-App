// Cards of parts on the card's fill, as Settings draws them
// (CardBuilder.h).

#include "CardBuilder.h"

#include "PageKit.h"
#include "icons/IconEngine.h"
#include "icons/IconSpec.h"
#include "theme/PlatformStyle.h"
#include "theme/ThemeManager.h"
#include "ui/Painter.h"
#include "widgets/Label.h"

#include <algorithm>
#include <cmath>

namespace nibbler {

namespace {

// Between the parts of a card, where the page's ground shows.
constexpr int kPartGap = 2;
// The progress ground's accent, over the card's fill: about 18 %, light
// enough that the text on it reads as on any part.
constexpr int kProgressAlpha = 0x2E;

} // namespace

CardPart::CardPart(Widget* parent)
    : ThemedWidget(parent)
{
}

void CardPart::setCorners(int corners)
{
    m_corners = corners;
    update();
}

void CardPart::setProgress(double progress)
{
    progress = progress < 0 ? -1.0 : std::min(progress, 1.0);
    // A change of a pixel's width or more: anything less draws the same.
    if (progress >= 0 && m_progress >= 0 && std::abs(progress - m_progress) * width() < 1.0)
        return;
    if (progress == m_progress)
        return;
    m_progress = progress;
    update();
}

void CardPart::paintEvent(Painter& painter)
{
    const float radius = static_cast<float>(controlStyle().overlayCornerRadius);
    const auto fill = [&](const RectF& area, const Color& color, int corners) {
        if (corners == 0)
            painter.fillRect(area, color);
        else
            painter.fillRoundedRect(area, radius, color, corners);
    };
    fill(RectF(rect()), theme().cardBackground, m_corners);
    if (m_progress <= 0)
        return;
    // Rounded where the part is: at the left, and at the right once full.
    const float across = static_cast<float>(width()) * static_cast<float>(m_progress);
    const bool full = m_progress >= 1.0;
    const int corners = m_corners & (full ? RoundAll : (RoundTopLeft | RoundBottomLeft));
    fill(RectF(0.0f, 0.0f, across, static_cast<float>(height())), theme().accentFill.withAlpha(kProgressAlpha),
         corners);
}

ExpanderHeader::ExpanderHeader(int edge, Widget* parent)
    : CardPart(parent)
    , m_edge(edge)
{
}

void ExpanderHeader::setOpen(bool open)
{
    if (m_open == open)
        return;
    m_open = open;
    for (Widget* part : m_body)
        part->setVisible(open);
    setCorners(open && !m_body.empty() ? RoundTop : RoundAll);
    update();
}

void ExpanderHeader::addBody(Widget* part)
{
    m_body.push_back(part);
    part->setVisible(m_open);
}

void ExpanderHeader::addControl(Widget* control)
{
    m_controls.push_back(control);
}

bool ExpanderHeader::overControl(const Point& pos) const
{
    for (const Widget* control : m_controls)
        if (!control->isHidden() && control->geometry().contains(pos))
            return true;
    return false;
}

void ExpanderHeader::paintEvent(Painter& painter)
{
    CardPart::paintEvent(painter);
    const Theme& t = theme();
    const bool enabled = isEnabled();
    // Lit as a subtle button is, over the card's fill.
    if (enabled && (m_hovered || m_pressed)) {
        const Color& fill = m_pressed ? t.subtleFillPressed : t.subtleFillHover;
        if (corners() == 0)
            painter.fillRect(RectF(rect()), fill);
        else
            painter.fillRoundedRect(RectF(rect()), static_cast<float>(controlStyle().overlayCornerRadius), fill,
                                    corners());
    }
    // The chevron in the 32 px square at the right of its room.
    const IconSpec chevron = IconSpec::svgIcon(m_open ? ":/nibbler/icons/chevron-up.svg"
                                                      : ":/nibbler/icons/chevron-down.svg",
                                               controlStyle().controlIconSize);
    const int square = 32;
    const int x = width() - m_edge - square + (square - chevron.size) / 2;
    IconEngine::paint(painter, Rect(x, (height() - chevron.size) / 2, chevron.size, chevron.size), chevron,
                      enabled ? t.primaryForegroundColor : t.disabledForegroundColor);
}

void ExpanderHeader::enterEvent(const Point& pos)
{
    m_hovered = true;
    update();
    CardPart::enterEvent(pos);
}

void ExpanderHeader::leaveEvent()
{
    m_hovered = false;
    m_pressed = false;
    update();
    CardPart::leaveEvent();
}

void ExpanderHeader::mousePressEvent(MouseEvent& e)
{
    // A control's press comes here only when it is disabled: it does not
    // open or close the card.
    if (e.button != MouseButton::Left || overControl(e.pos)) {
        CardPart::mousePressEvent(e);
        return;
    }
    m_pressed = true;
    update();
}

void ExpanderHeader::mouseReleaseEvent(MouseEvent& e)
{
    if (e.button != MouseButton::Left || !m_pressed) {
        CardPart::mouseReleaseEvent(e);
        return;
    }
    m_pressed = false;
    update();
    // Only a release inside the header counts.
    if (rect().contains(e.pos)) {
        setOpen(!m_open);
        toggled.emit(m_open);
    }
}

CardBuilder::CardBuilder(Widget* parent)
    : m_card(PageKit::column(parent, kPartGap))
{
}

CardPart* CardBuilder::place(CardPart* part, bool row, const Margins& margins, int minHeight)
{
    Layout* layout = row ? static_cast<Layout*>(new HBoxLayout(part)) : static_cast<Layout*>(new VBoxLayout(part));
    layout->setContentsMargins(margins.left, margins.top, margins.right, margins.bottom);
    layout->setSpacing(12);
    part->setMinimumSize(0, minHeight);
    m_card->layout()->addWidget(part);
    if (m_expander)
        m_expander->addBody(part);
    m_parts.push_back(part);
    return part;
}

CardPart* CardBuilder::add(bool row, const Margins& margins, int minHeight)
{
    return place(new CardPart(m_card), row, margins, minHeight);
}

ExpanderHeader* CardBuilder::expander(const Margins& margins)
{
    auto* header = new ExpanderHeader(margins.right, m_card);
    place(header, true,
          Margins { margins.left, margins.top, margins.right + ExpanderHeader::kChevronRoom, margins.bottom }, 0);
    m_expander = header;
    return header;
}

void CardBuilder::header(const char* title)
{
    CardPart* part = add(false, Margins { kSide, kHeaderPad, kSide, kHeaderPad }, 0);
    part->layout()->addWidget(PageKit::label(part, title, TextStyle::Subtitle));
}

Label* CardBuilder::valueRow(const char* name)
{
    CardPart* part = add(true, Margins { kSide, 0, kSide, 0 }, kRowHeight);
    part->layout()->addWidget(PageKit::label(part, name, TextStyle::Body), 1, AlignVCenter);
    Label* value = PageKit::label(part, "", TextStyle::Body, TextRole::Secondary);
    part->layout()->addWidget(value, 0, AlignVCenter);
    return value;
}

Label* CardBuilder::detailRow(const char* name, Widget* control, bool wrap)
{
    // The control as far in from the right edge as it stands from the top
    // and the bottom in a row of the least height.
    const int edge = control ? (kTallRowHeight - controlStyle().controlHeight) / 2 : kSide;
    CardPart* part = add(true, Margins { kSide, 10, edge, 10 }, kTallRowHeight);
    Widget* texts = PageKit::column(part, 2);
    texts->layout()->addWidget(PageKit::label(texts, name, TextStyle::Body));
    Label* line = PageKit::label(texts, "", TextStyle::Caption, TextRole::Secondary, wrap);
    texts->layout()->addWidget(line);
    part->layout()->addWidget(texts, 1, AlignVCenter);
    if (control) {
        control->setParent(part);
        part->layout()->addWidget(control, 0, AlignVCenter);
    }
    return line;
}

Widget* CardBuilder::finish()
{
    for (size_t i = 0; i < m_parts.size(); ++i) {
        int corners = 0;
        if (i == 0)
            corners |= RoundTop;
        if (i + 1 == m_parts.size())
            corners |= RoundBottom;
        m_parts[i]->setCorners(corners);
    }
    return m_card;
}

} // namespace nibbler
