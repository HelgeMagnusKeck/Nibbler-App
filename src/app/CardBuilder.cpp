// Cards of parts on the card's fill, as Settings draws them
// (CardBuilder.h).

#include "CardBuilder.h"

#include "PageKit.h"
#include "icons/IconEngine.h"
#include "icons/IconSpec.h"
#include "theme/PlatformStyle.h"
#include "theme/ThemeManager.h"
#include "theme/Typography.h"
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
    arrange();
}

void ExpanderHeader::addBody(CardPart* part)
{
    m_body.push_back(part);
    part->setVisible(m_open);
}

void ExpanderHeader::setPartShown(CardPart* part, bool shown)
{
    const auto at = std::find(m_left.begin(), m_left.end(), part);
    if ((at == m_left.end()) == shown)
        return;
    if (shown)
        m_left.erase(at);
    else
        m_left.push_back(part);
    arrange();
}

void ExpanderHeader::arrange()
{
    CardPart* last = nullptr;
    for (CardPart* part : m_body) {
        const bool shown = m_open && std::find(m_left.begin(), m_left.end(), part) == m_left.end();
        part->setVisible(shown);
        part->setCorners(0);
        if (shown)
            last = part;
    }
    if (last)
        last->setCorners(RoundBottom);
    setCorners(last ? RoundTop : RoundAll);
    update();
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

CardBuilder::Header CardBuilder::header(const char* title, const std::vector<Widget*>& trailing,
                                        bool withStatus)
{
    // The title's line and its padding are the least height; a taller
    // trailing widget takes the padding's room first, so a button beside
    // the title leaves the header as tall as a title-only one.
    const int line = Typography::lineHeight(TextStyle::Subtitle);
    int tallest = line;
    for (const Widget* widget : trailing)
        tallest = std::max(tallest, widget->sizeHint().height);
    const int pad = std::max(0, kHeaderPad - (tallest - line + 1) / 2);
    Header out;
    out.part = add(true, Margins { kSide, pad, kSide, pad }, line + 2 * kHeaderPad);
    Layout* layout = out.part->layout();
    out.title = PageKit::label(out.part, title, TextStyle::Subtitle);
    // The title whole, whatever the width: the state gives way first.
    out.title->setMinimumSize(out.title->sizeHint().width, 0);
    layout->addWidget(out.title, 0, AlignVCenter);
    if (withStatus) {
        // Unwrapped: one line, elided to the room it is given. On the
        // title's baseline, as the benchmark headers' figures are: at the
        // bottom of a box 2 px short of the title's line, Body's text sits
        // on Subtitle's baseline. Both are centred in the header, so the
        // box is 4 px short: 2 off its top, 2 off its bottom.
        out.status = PageKit::label(out.part, "", TextStyle::Body, TextRole::Secondary);
        out.status->setAlignment(AlignLeft | AlignBottom);
        out.status->setFixedHeight(std::max(Typography::lineHeight(TextStyle::Body), line - 4));
        layout->addWidget(out.status, 1, AlignVCenter);
    } else {
        layout->addWidget(PageKit::stretch(out.part), 1);
    }
    for (Widget* widget : trailing) {
        widget->setParent(out.part);
        layout->addWidget(widget, 0, AlignVCenter);
    }
    return out;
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
