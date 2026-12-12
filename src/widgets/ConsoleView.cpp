// A console: monospaced text appended as it streams, wrapped, following the
// end unless scrolled back.

#include "ConsoleView.h"

#include "theme/PlatformStyle.h"
#include "theme/ThemeManager.h"
#include "theme/Typography.h"
#include "ui/Event.h"
#include "ui/Font.h"
#include "ui/Painter.h"

#include <algorithm>
#include <cmath>

namespace nibbler {

namespace {

constexpr int kPadding = 12;
// The scroll bar's thumb, at the right edge.
constexpr float kThumbWidth = 3.0f;
// Rows a notch of the wheel scrolls.
constexpr int kWheelRows = 3;

bool continuation(char c)
{
    return (static_cast<unsigned char>(c) & 0xC0) == 0x80;
}

// The code points of UTF-8 text: a cell each in a monospaced face.
int cells(const std::string& text)
{
    int n = 0;
    for (const char c : text)
        if (!continuation(c))
            ++n;
    return n;
}

// The bytes of `count` code points from code point `from` on.
std::string slice(const std::string& text, int from, int count)
{
    size_t begin = 0;
    int cell = 0;
    while (begin < text.size() && cell < from) {
        ++begin;
        while (begin < text.size() && continuation(text[begin]))
            ++begin;
        ++cell;
    }
    size_t end = begin;
    cell = 0;
    while (end < text.size() && cell < count) {
        ++end;
        while (end < text.size() && continuation(text[end]))
            ++end;
        ++cell;
    }
    return text.substr(begin, end - begin);
}

// Tabs as four spaces, and nothing else that would not draw.
std::string printable(const std::string& text)
{
    std::string out;
    out.reserve(text.size());
    for (const char c : text) {
        if (c == '\t')
            out += "    ";
        else if (c == '\r')
            continue;
        else
            out += c;
    }
    return out;
}

float advance()
{
    return FontMetrics(Typography::console()).horizontalAdvanceF("0123456789") / 10.0f;
}

} // namespace

ConsoleView::ConsoleView(Widget* parent)
    : ThemedWidget(parent)
{
    m_lines.push_back(Line {});
    m_totalRows = 1;
}

Size ConsoleView::sizeHint() const
{
    return Size(480, 280);
}

Size ConsoleView::minimumSizeHint() const
{
    return Size(160, 4 * rowHeight() + 2 * kPadding);
}

int ConsoleView::rowHeight() const
{
    return Typography::lineHeight(Typography::console());
}

int ConsoleView::columns() const
{
    const float room = static_cast<float>(width() - 2 * kPadding) - 2.0f * kThumbWidth;
    return std::max(8, static_cast<int>(std::floor(room / advance())));
}

int ConsoleView::rowsOf(const Line& line) const
{
    int length = 0;
    for (const Run& run : line.runs)
        length += cells(run.text);
    const int c = columns();
    return std::max(1, (length + c - 1) / c);
}

int ConsoleView::visibleRows() const
{
    return std::max(1, (height() - 2 * kPadding) / rowHeight());
}

void ConsoleView::rewrap()
{
    m_totalRows = 0;
    for (Line& line : m_lines) {
        line.rows = rowsOf(line);
        m_totalRows += line.rows;
    }
    m_back = std::clamp(m_back, 0, std::max(0, m_totalRows - visibleRows()));
}

void ConsoleView::append(const std::string& raw, Tone tone)
{
    const std::string text = printable(raw);
    if (text.empty())
        return;
    int added = 0;
    size_t start = 0;
    while (true) {
        const size_t end = text.find('\n', start);
        const std::string piece = text.substr(start, end == std::string::npos ? std::string::npos
                                                                                : end - start);
        Line& line = m_lines.back();
        if (!piece.empty()) {
            if (!line.runs.empty() && line.runs.back().tone == tone)
                line.runs.back().text += piece;
            else
                line.runs.push_back(Run { tone, piece });
            const int rows = rowsOf(line);
            added += rows - line.rows;
            m_totalRows += rows - line.rows;
            line.rows = rows;
        }
        if (end == std::string::npos)
            break;
        m_lines.push_back(Line {});
        ++added;
        ++m_totalRows;
        start = end + 1;
    }
    while (m_lines.size() > kMaxLines) {
        m_totalRows -= m_lines.front().rows;
        m_lines.pop_front();
    }
    // Scrolled back, the rows on show stay where they are.
    if (m_back > 0)
        m_back = std::min(m_back + added, std::max(0, m_totalRows - visibleRows()));
    update();
}

void ConsoleView::clear()
{
    m_lines.clear();
    m_lines.push_back(Line {});
    m_totalRows = 1;
    m_back = 0;
    update();
}

Color ConsoleView::colorOf(Tone tone) const
{
    const Theme& t = theme();
    switch (tone) {
    case Tone::Normal: return t.primaryForegroundColor;
    case Tone::Quiet: return t.tertiaryForegroundColor;
    case Tone::Accent: return t.accentTextColor;
    case Tone::Success: return t.successColor;
    case Tone::Error: return t.criticalColor;
    }
    return t.primaryForegroundColor;
}

void ConsoleView::resizeEvent(const Size& oldSize, const Size& newSize)
{
    ThemedWidget::resizeEvent(oldSize, newSize);
    rewrap();
}

void ConsoleView::wheelEvent(WheelEvent& e)
{
    const int most = std::max(0, m_totalRows - visibleRows());
    if (most == 0 || e.deltaY == 0.0f) {
        e.ignore();
        return;
    }
    m_back = std::clamp(m_back + static_cast<int>(std::lround(e.deltaY * kWheelRows)), 0, most);
    e.accept();
    update();
}

void ConsoleView::paintEvent(Painter& painter)
{
    const Theme& t = theme();
    const RectF box(rect());
    painter.fillRoundedRect(box, static_cast<float>(controlStyle().overlayCornerRadius),
                            t.consoleBackground);

    const Font font = Typography::console();
    const float step = advance();
    const int rowH = rowHeight();
    const int c = columns();
    const int shown = visibleRows();
    const RectF inner(static_cast<float>(kPadding), static_cast<float>(kPadding),
                      box.width - 2.0f * kPadding, box.height - 2.0f * kPadding);

    painter.save();
    painter.setClipRect(inner);
    painter.setFont(font);

    // From the last row on show upwards: the end, less what is scrolled
    // back. The text stands at the top while it does not fill the console.
    const int lastRow = m_totalRows - 1 - m_back;
    const int firstRow = std::max(0, lastRow - shown + 1);
    int row = m_totalRows;
    for (auto it = m_lines.rbegin(); it != m_lines.rend() && row > firstRow; ++it) {
        const Line& line = *it;
        row -= line.rows;
        if (row > lastRow)
            continue;
        // Each of the line's rows: the runs' parts that fall into it.
        for (int r = 0; r < line.rows; ++r) {
            const int at = row + r;
            if (at < firstRow || at > lastRow)
                continue;
            const float y = inner.y + static_cast<float>((at - firstRow) * rowH);
            const int from = r * c;
            const int to = from + c;
            int cell = 0;
            for (const Run& run : line.runs) {
                const int length = cells(run.text);
                const int begin = std::max(from, cell);
                const int end = std::min(to, cell + length);
                if (begin < end) {
                    const std::string part = slice(run.text, begin - cell, end - begin);
                    painter.setPen(colorOf(run.tone));
                    painter.drawText(RectF(inner.x + static_cast<float>(begin - from) * step, y,
                                           static_cast<float>(end - begin) * step + step,
                                           static_cast<float>(rowH)),
                                     AlignLeft | AlignVCenter, part);
                }
                cell += length;
                if (cell >= to)
                    break;
            }
        }
    }
    painter.restore();

    // Where the rows on show stand in the whole, when they are not all of it.
    if (m_totalRows > shown) {
        const float track = box.height - 2.0f * kPadding;
        const float thumb = std::max(24.0f, track * static_cast<float>(shown) / static_cast<float>(m_totalRows));
        const float top = static_cast<float>(firstRow) / static_cast<float>(m_totalRows - shown);
        painter.fillRoundedRect(RectF(box.width - kThumbWidth - 4.0f,
                                      static_cast<float>(kPadding) + (track - thumb) * std::min(1.0f, top),
                                      kThumbWidth, thumb),
                                kThumbWidth / 2.0f, t.tertiaryForegroundColor.withAlpha(0x70));
    }
}

} // namespace nibbler
