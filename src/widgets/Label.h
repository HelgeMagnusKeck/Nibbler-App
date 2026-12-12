#pragma once

#include "ThemedWidget.h"
#include "theme/Theme.h"
#include "theme/Typography.h"

#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace nibbler {

class FontMetrics;

// `text` broken into the lines it takes at `width`: at the spaces between
// words -- a run of spaces counting as one -- with a word longer than a
// line broken where the line runs out, a character at least to a line. A
// line break in the text always breaks. An empty text is one empty line,
// as is every empty paragraph; at no width at all, every paragraph is one
// line, there being nothing to wrap to.
//
// `measure` gives the advance of a run of text. With a font's metrics, the
// lines are those a label draws; the measure is the parameter so the
// breaking can be tested apart from any font.
std::vector<std::string> wrapText(const std::string& text, float width,
                                  const std::function<float(std::string_view)>& measure);
std::vector<std::string> wrapText(const std::string& text, int width, const FontMetrics& metrics);

// A run of text, as WinUI's TextBlock: in one of the type ramp's styles
// (TextStyle) and in the colour of its role (TextRole), aligned in its
// rectangle by the Align flags, AlignLeft | AlignVCenter unless told
// otherwise. Lines are stacked at the style's line height
// (Typography::lineHeight()).
//
// Unwrapped, each line of the text is one line on the screen, and one too
// long for the label's width is cut short with an ellipsis. With
// setWordWrap(true) it wraps instead (wrapText()) and has height for
// width: a layout gives it the height its lines take at the width it gets.
// A wrapping label asks for the width of its text on one line, but no more
// than about sixty characters', and takes whatever width it is given.
//
// Disabled, it is drawn in the disabled text colour whatever its role.
class Label : public ThemedWidget
{
public:
    explicit Label(Widget* parent = nullptr);
    explicit Label(const std::string& text, Widget* parent = nullptr);
    Label(const std::string& text, TextStyle style, Widget* parent = nullptr);

    const std::string& text() const { return m_text; }
    void setText(const std::string& text);

    TextStyle textStyle() const { return m_style; }
    void setTextStyle(TextStyle style);

    TextRole textRole() const { return m_role; }
    void setTextRole(TextRole role);

    // Align flags: where the lines go across, and where the block of them
    // goes up and down.
    int alignment() const { return m_alignment; }
    void setAlignment(int alignment);

    bool wordWrap() const { return m_wordWrap; }
    void setWordWrap(bool wrap);

    // The lines as they are drawn at the label's width: wrapped, or each
    // line of the text elided to fit.
    std::vector<std::string> visibleLines() const;

    Size sizeHint() const override;
    Size minimumSizeHint() const override;
    bool hasHeightForWidth() const override;
    int heightForWidth(int width) const override;

protected:
    void paintEvent(Painter& painter) override;

private:
    // The text wrapped at `width`, kept for the widths last asked about:
    // the layout asks at the width it is about to give, and the paint at
    // the one it gave.
    const std::vector<std::string>& wrappedAt(int width) const;
    void textChanged();
    int lineHeight() const;

    std::string m_text;
    TextStyle m_style = TextStyle::Body;
    TextRole m_role = TextRole::Primary;
    int m_alignment = AlignLeft | AlignVCenter;
    bool m_wordWrap = false;

    // The wrapping at two widths, with the size the font was measured at:
    // that follows the display's density (FontManager::imSize()), and a
    // window moved to another display measures its text again.
    struct Wrapped {
        int width = -1;
        float measuredSize = 0;
        std::vector<std::string> lines;
    };
    mutable Wrapped m_wrapped[2];
    mutable int m_wrappedNext = 0;
};

} // namespace nibbler
