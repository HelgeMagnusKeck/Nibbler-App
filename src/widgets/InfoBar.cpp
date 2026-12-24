#include "InfoBar.h"

#include "ControlPainter.h"
#include "Label.h"
#include "PushButton.h"
#include "StatusGlyph.h"
#include "theme/PlatformStyle.h"
#include "theme/ThemeManager.h"
#include "theme/Typography.h"
#include "ui/Font.h"

#include <algorithm>

namespace nibbler {

namespace {

// WinUI's InfoBar: 16 px of padding at the sides, the mark 16 px down and
// 14 px before the text, the text 14 px from the top and the bottom, the
// message 12 px after a title on its line, the action 16 px after the
// text and 8 px down -- in the middle of a single line's 48 px.
constexpr int kPadding = 16;
constexpr int kMarkSize = 16;
constexpr int kMarkTop = 16;
constexpr int kMarkGap = 14;
constexpr int kTextTop = 14;
constexpr int kTextBottom = 14;
constexpr int kTitleMessageGap = 12;
constexpr int kActionGap = 16;
constexpr int kActionTop = 8;
constexpr int kMinimumHeight = 48;
// As a Label asks: the text's width on one line, sixty characters' at
// most; and as narrow as ten ems.
constexpr int kTextHintEms = 30;
constexpr int kTextMinimumEms = 10;

StatusGlyph::Kind markFor(InfoBar::Severity severity)
{
    switch (severity) {
    case InfoBar::Severity::Informational: return StatusGlyph::Kind::Info;
    case InfoBar::Severity::Success:       return StatusGlyph::Kind::Success;
    case InfoBar::Severity::Warning:       return StatusGlyph::Kind::Warning;
    case InfoBar::Severity::Error:         return StatusGlyph::Kind::Error;
    }
    return StatusGlyph::Kind::Info;
}

} // namespace

InfoBar::InfoBar(Widget* parent)
    : InfoBar(Severity::Informational, std::string(), std::string(), parent)
{
}

InfoBar::InfoBar(Severity severity, const std::string& title, const std::string& message,
                 Widget* parent)
    : ThemedWidget(parent)
    , m_severity(severity)
    , m_title(title)
    , m_message(message)
    , m_action(new PushButton(this))
{
    setSizePolicy(SizePolicy::Preferred, SizePolicy::Preferred);
    m_action->hide();
    m_action->clicked.connect(this, [this] { actionClicked.emit(); });
}

void InfoBar::setSeverity(Severity severity)
{
    if (m_severity == severity)
        return;
    m_severity = severity;
    update();
}

void InfoBar::setTitle(const std::string& title)
{
    if (m_title == title)
        return;
    m_title = title;
    contentChanged();
}

void InfoBar::setMessage(const std::string& message)
{
    if (m_message == message)
        return;
    m_message = message;
    contentChanged();
}

void InfoBar::setAction(const std::string& text)
{
    if (m_actionText == text)
        return;
    m_actionText = text;
    m_action->setText(text);
    m_action->setVisible(!text.empty());
    placeAction();
    contentChanged();
}

void InfoBar::setCentered(bool centered)
{
    if (m_centered == centered)
        return;
    m_centered = centered;
    placeAction();
    update();
}

int InfoBar::contentTop(const Arrangement& a) const
{
    return m_centered ? std::max(0, (height() - a.height) / 2) : 0;
}

void InfoBar::contentChanged()
{
    // Centred, the button moves with the content's height.
    if (m_centered)
        placeAction();
    updateGeometry();
    update();
}

void InfoBar::resizeEvent(const Size& oldSize, const Size& newSize)
{
    placeAction();
    ThemedWidget::resizeEvent(oldSize, newSize);
}

void InfoBar::placeAction()
{
    if (m_action->isHidden())
        return;
    const Arrangement a = arrange(width());
    m_action->setGeometry(a.action.translated(0, contentTop(a)));
}

InfoBar::Arrangement InfoBar::arrange(int width) const
{
    Arrangement a;
    a.textLeft = kPadding + kMarkSize + kMarkGap;
    int textRight = width - kPadding;
    if (!m_actionText.empty()) {
        const Size button = m_action->sizeHint();
        a.action = Rect(width - kPadding - button.width, kActionTop, button.width, button.height);
        textRight = a.action.x - kActionGap;
    }
    a.textWidth = std::max(0, textRight - a.textLeft);

    const FontMetrics titleMetrics(Typography::bodyStrong());
    const FontMetrics messageMetrics(Typography::body());
    const int titleWidth = titleMetrics.horizontalAdvance(m_title);
    const int messageWidth = messageMetrics.horizontalAdvance(m_message);

    int lines = 0;
    if (!m_title.empty() && !m_message.empty()
        && titleWidth + kTitleMessageGap + messageWidth <= a.textWidth) {
        a.oneLine = true;
        a.title = m_title;
        a.messageLines = { m_message };
        lines = 1;
    } else {
        if (!m_title.empty()) {
            a.title = titleMetrics.elidedText(m_title, a.textWidth);
            ++lines;
        }
        if (!m_message.empty()) {
            a.messageLines = wrapText(m_message, a.textWidth, messageMetrics);
            lines += static_cast<int>(a.messageLines.size());
        }
    }
    const int lineHeight = Typography::lineHeight(TextStyle::Body);
    a.height = std::max(kMinimumHeight, kTextTop + lines * lineHeight + kTextBottom);
    return a;
}

int InfoBar::heightForWidth(int width) const
{
    return arrange(width).height;
}

Size InfoBar::sizeHint() const
{
    const int titleWidth = FontMetrics(Typography::bodyStrong()).horizontalAdvance(m_title);
    const int messageWidth = FontMetrics(Typography::body()).horizontalAdvance(m_message);
    int text = titleWidth + messageWidth;
    if (!m_title.empty() && !m_message.empty())
        text += kTitleMessageGap;
    text = std::min(text, Typography::body().pixelSize * kTextHintEms);
    int width = kPadding + kMarkSize + kMarkGap + text + kPadding;
    if (!m_actionText.empty())
        width += kActionGap + m_action->sizeHint().width;
    return Size(width, heightForWidth(this->width()));
}

Size InfoBar::minimumSizeHint() const
{
    int width = kPadding + kMarkSize + kMarkGap + Typography::body().pixelSize * kTextMinimumEms
              + kPadding;
    if (!m_actionText.empty())
        width += kActionGap + m_action->sizeHint().width;
    return Size(std::min(width, sizeHint().width), heightForWidth(this->width()));
}

void InfoBar::paintEvent(Painter& painter)
{
    const Theme& t = theme();
    const Color ground = m_severity == Severity::Success ? t.successBackground
                       : m_severity == Severity::Warning ? t.cautionBackground
                       : m_severity == Severity::Error   ? t.criticalBackground
                                                         : t.attentionBackground;
    ControlPainter::paintBox(painter, RectF(rect()),
                             static_cast<float>(controlStyle().controlCornerRadius), ground,
                             t.cardStroke);

    const Arrangement a = arrange(width());
    const int top = contentTop(a);
    StatusGlyph::paintMark(painter,
                           RectF(static_cast<float>(kPadding), static_cast<float>(top + kMarkTop),
                                 static_cast<float>(kMarkSize), static_cast<float>(kMarkSize)),
                           markFor(m_severity));

    const float lineHeight = static_cast<float>(Typography::lineHeight(TextStyle::Body));
    const float left = static_cast<float>(a.textLeft);
    const float room = static_cast<float>(a.textWidth);
    float y = static_cast<float>(top + kTextTop);

    painter.save();
    painter.setPen(t.primaryForegroundColor);
    float messageLeft = left;
    if (!a.title.empty()) {
        painter.setFont(Typography::bodyStrong());
        painter.drawText(RectF(left, y, room, lineHeight), AlignLeft | AlignVCenter, a.title);
        if (a.oneLine)
            messageLeft += FontMetrics(Typography::bodyStrong()).horizontalAdvance(a.title)
                         + kTitleMessageGap;
        else
            y += lineHeight;
    }
    painter.setFont(Typography::body());
    for (const std::string& line : a.messageLines) {
        painter.drawText(RectF(messageLeft, y, room - (messageLeft - left), lineHeight),
                         AlignLeft | AlignVCenter, line);
        y += lineHeight;
    }
    painter.restore();
}

} // namespace nibbler
