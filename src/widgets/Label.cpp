#include "Label.h"

#include "core/utils/StringUtils.h"
#include "theme/ThemeManager.h"
#include "ui/Font.h"

#include <algorithm>

namespace nibbler {

namespace {

constexpr char kEllipsis[] = "\xE2\x80\xA6";

// A wrapping label asks for no more than this many ems across -- some
// sixty characters, a comfortable measure for a paragraph. Its layout
// gives it the width it has anyway; this is only what it asks for.
constexpr int kWrapHintEms = 30;
// Nor does it insist on more than this, however long its longest word:
// wrapText() breaks a word that does not fit.
constexpr int kWrapMinimumEms = 10;

// The text's lines as written, a trailing carriage return taken off each.
std::vector<std::string> paragraphsOf(const std::string& text)
{
    std::vector<std::string> paragraphs = split(text, '\n');
    for (std::string& paragraph : paragraphs) {
        if (!paragraph.empty() && paragraph.back() == '\r')
            paragraph.pop_back();
    }
    return paragraphs;
}

} // namespace

std::vector<std::string> wrapText(const std::string& text, float width,
                                  const std::function<float(std::string_view)>& measure)
{
    const std::vector<std::string> paragraphs = paragraphsOf(text);
    if (width <= 0.0f)
        return paragraphs;

    std::vector<std::string> lines;
    for (const std::string& paragraph : paragraphs) {
        std::string line;
        for (const std::string& word : split(paragraph, ' ')) {
            if (word.empty())
                continue;
            // On the line so far, if it fits there.
            if (!line.empty()) {
                std::string candidate = line + ' ' + word;
                if (measure(candidate) <= width) {
                    line = std::move(candidate);
                    continue;
                }
                lines.push_back(std::move(line));
                line.clear();
            }
            if (measure(word) <= width) {
                line = word;
                continue;
            }
            // Longer than a line: broken where the line runs out, the rest
            // left on a line of its own for the next word to join.
            for (const std::string& character : utf8Characters(word)) {
                if (!line.empty() && measure(line + character) > width) {
                    lines.push_back(std::move(line));
                    line.clear();
                }
                line += character;
            }
        }
        lines.push_back(std::move(line));
    }
    return lines;
}

std::vector<std::string> wrapText(const std::string& text, int width, const FontMetrics& metrics)
{
    return wrapText(text, static_cast<float>(width), [&metrics](std::string_view run) {
        return metrics.horizontalAdvanceF(std::string(run));
    });
}

Label::Label(Widget* parent)
    : ThemedWidget(parent)
{
}

Label::Label(const std::string& text, Widget* parent)
    : ThemedWidget(parent)
    , m_text(text)
{
}

Label::Label(const std::string& text, TextStyle style, Widget* parent)
    : ThemedWidget(parent)
    , m_text(text)
    , m_style(style)
{
}

void Label::setText(const std::string& text)
{
    if (m_text == text)
        return;
    m_text = text;
    textChanged();
}

void Label::setTextStyle(TextStyle style)
{
    if (m_style == style)
        return;
    m_style = style;
    textChanged();
}

void Label::setTextRole(TextRole role)
{
    if (m_role == role)
        return;
    m_role = role;
    update();
}

void Label::setAlignment(int alignment)
{
    if (m_alignment == alignment)
        return;
    m_alignment = alignment;
    update();
}

void Label::setWordWrap(bool wrap)
{
    if (m_wordWrap == wrap)
        return;
    m_wordWrap = wrap;
    textChanged();
}

void Label::textChanged()
{
    for (Wrapped& wrapped : m_wrapped)
        wrapped = Wrapped();
    updateGeometry();
    update();
}

int Label::lineHeight() const
{
    return Typography::lineHeight(m_style);
}

const std::vector<std::string>& Label::wrappedAt(int width) const
{
    const FontMetrics metrics(Typography::font(m_style));
    for (const Wrapped& wrapped : m_wrapped) {
        if (wrapped.width == width && wrapped.measuredSize == metrics.imSize())
            return wrapped.lines;
    }
    Wrapped& slot = m_wrapped[m_wrappedNext];
    m_wrappedNext = (m_wrappedNext + 1) % 2;
    slot.width = width;
    slot.measuredSize = metrics.imSize();
    slot.lines = wrapText(m_text, width, metrics);
    return slot.lines;
}

std::vector<std::string> Label::visibleLines() const
{
    if (m_wordWrap)
        return wrappedAt(width());
    const FontMetrics metrics(Typography::font(m_style));
    std::vector<std::string> lines = paragraphsOf(m_text);
    for (std::string& line : lines)
        line = metrics.elidedText(line, width());
    return lines;
}

Size Label::sizeHint() const
{
    const Font font = Typography::font(m_style);
    const FontMetrics metrics(font);
    const std::vector<std::string> paragraphs = paragraphsOf(m_text);
    int natural = 0;
    for (const std::string& paragraph : paragraphs)
        natural = std::max(natural, metrics.horizontalAdvance(paragraph));
    if (!m_wordWrap)
        return Size(natural, lineHeight() * static_cast<int>(paragraphs.size()));
    return Size(std::min(natural, font.pixelSize * kWrapHintEms), heightForWidth(width()));
}

Size Label::minimumSizeHint() const
{
    const Font font = Typography::font(m_style);
    const FontMetrics metrics(font);
    const std::vector<std::string> paragraphs = paragraphsOf(m_text);
    int natural = 0;
    int widestWord = 0;
    for (const std::string& paragraph : paragraphs) {
        natural = std::max(natural, metrics.horizontalAdvance(paragraph));
        for (const std::string& word : split(paragraph, ' '))
            widestWord = std::max(widestWord, metrics.horizontalAdvance(word));
    }
    if (!m_wordWrap) {
        // As narrow as an ellipsis, which is what it elides to.
        return Size(std::min(natural, metrics.horizontalAdvance(kEllipsis)),
                    lineHeight() * static_cast<int>(paragraphs.size()));
    }
    return Size(std::min({ natural, widestWord, font.pixelSize * kWrapMinimumEms }),
                heightForWidth(width()));
}

bool Label::hasHeightForWidth() const
{
    return m_wordWrap;
}

int Label::heightForWidth(int width) const
{
    if (!m_wordWrap)
        return -1;
    return lineHeight() * static_cast<int>(wrappedAt(width).size());
}

void Label::paintEvent(Painter& painter)
{
    const std::vector<std::string> lines = visibleLines();
    const int pitch = lineHeight();
    const int block = pitch * static_cast<int>(lines.size());

    // The block of lines in the rectangle, on a whole pixel.
    int y = 0;
    if (m_alignment & AlignBottom)
        y = height() - block;
    else if (m_alignment & AlignVCenter)
        y = (height() - block) / 2;
    const int across = m_alignment & (AlignLeft | AlignRight | AlignHCenter);

    const Theme& t = theme();
    painter.save();
    painter.setFont(Typography::font(m_style));
    painter.setPen(isEnabled() ? t.textColor(m_role) : t.disabledForegroundColor);
    for (const std::string& line : lines) {
        painter.drawText(RectF(0.0f, static_cast<float>(y), static_cast<float>(width()),
                               static_cast<float>(pitch)),
                         (across ? across : AlignLeft) | AlignVCenter, line);
        y += pitch;
    }
    painter.restore();
}

} // namespace nibbler
