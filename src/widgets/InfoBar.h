#pragma once

#include "ThemedWidget.h"
#include "core/Signal.h"

#include <string>
#include <vector>

namespace nibbler {

class PushButton;

// A message on the page, as WinUI 3's InfoBar shows one: a severity's mark
// (StatusGlyph::paintMark()) 16 px in at the top left, the title in Body
// Strong and the message in Body after it -- on one line where both fit,
// the message wrapping below the title where they do not -- on the
// severity's background inside a 1 px card edge with 4 px corners.
//
// An action button stands at the right when it has text (setAction());
// its click comes out as actionClicked. Unlike WinUI's, the bar has no
// close button: what shows it hides it.
//
// It has height for width: a layout gives it the height its message takes
// at the width it gets, 48 px at least. Given more, it keeps its content at
// the top, or in the middle where it is centred (setCentered()).
class InfoBar : public ThemedWidget
{
public:
    enum class Severity { Informational, Success, Warning, Error };

    explicit InfoBar(Widget* parent = nullptr);
    InfoBar(Severity severity, const std::string& title, const std::string& message,
            Widget* parent = nullptr);

    Severity severity() const { return m_severity; }
    void setSeverity(Severity severity);

    const std::string& title() const { return m_title; }
    void setTitle(const std::string& title);

    const std::string& message() const { return m_message; }
    void setMessage(const std::string& message);

    // The action button's text; empty hides the button.
    const std::string& action() const { return m_actionText; }
    void setAction(const std::string& text);
    // The button itself, to change its kind or icon.
    PushButton* actionButton() const { return m_action; }

    // The mark, the text and the button in the middle of a bar taller than
    // they need -- the tray flyout's, laid over its graph -- rather than
    // along its top.
    bool isCentered() const { return m_centered; }
    void setCentered(bool centered);

    Size sizeHint() const override;
    Size minimumSizeHint() const override;
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int width) const override;

    // The action button was clicked.
    Signal<> actionClicked;

protected:
    void paintEvent(Painter& painter) override;
    void resizeEvent(const Size& oldSize, const Size& newSize) override;

private:
    // Where everything goes at a width.
    struct Arrangement {
        int textLeft = 0;
        int textWidth = 0;
        // Title and message on one line.
        bool oneLine = false;
        std::string title;
        std::vector<std::string> messageLines;
        Rect action;
        int height = 0;
    };
    Arrangement arrange(int width) const;
    // How far down the content starts: 0, or half the room it leaves where
    // centred.
    int contentTop(const Arrangement& a) const;
    void contentChanged();
    void placeAction();

    Severity m_severity = Severity::Informational;
    std::string m_title;
    std::string m_message;
    std::string m_actionText;
    PushButton* m_action;
    bool m_centered = false;
};

} // namespace nibbler
