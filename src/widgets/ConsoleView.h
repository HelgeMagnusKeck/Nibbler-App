#pragma once

// A console: monospaced text that runs in at the bottom and scrolls, for
// output that streams -- a log, a model's answer as it is written.

#include "ThemedWidget.h"
#include "theme/Color.h"

#include <deque>
#include <string>
#include <vector>

namespace nibbler {

// Text appended piece by piece, in a few colours, wrapped at the widget's
// width, on a dark ground with rounded corners. It follows what comes in
// while it shows the end; the wheel scrolls back, and the end again takes
// it back to following. The oldest lines go past kMaxLines.
class ConsoleView : public ThemedWidget
{
public:
    // How a piece is shown: the colours of text, quieter text, the
    // accent, success and an error.
    enum class Tone { Normal, Quiet, Accent, Success, Error };

    explicit ConsoleView(Widget* parent = nullptr);

    void append(const std::string& text, Tone tone = Tone::Normal);
    void clear();

    Size sizeHint() const override;
    Size minimumSizeHint() const override;

    static constexpr size_t kMaxLines = 5000;

protected:
    void paintEvent(Painter& painter) override;
    void resizeEvent(const Size& oldSize, const Size& newSize) override;
    void wheelEvent(WheelEvent& e) override;

private:
    // A line as it came, in pieces of one tone each.
    struct Run {
        Tone tone;
        std::string text;
    };
    struct Line {
        std::vector<Run> runs;
        // The rows it wraps into at the width last laid out.
        int rows = 1;
    };

    // Characters a row holds, and the room a row takes.
    int columns() const;
    int rowHeight() const;
    int rowsOf(const Line& line) const;
    void rewrap();
    int visibleRows() const;
    int totalRows() const { return m_totalRows; }
    Color colorOf(Tone tone) const;

    std::deque<Line> m_lines;
    int m_totalRows = 0;
    // Rows scrolled up from the end; 0 follows.
    int m_back = 0;
};

} // namespace nibbler
