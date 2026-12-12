#pragma once

#include "ThemedWidget.h"
#include "core/Signal.h"
#include "core/Timer.h"

#include <string>
#include <vector>

namespace nibbler {

class PushButton;

// A text box as WinUI 3 draws one (TextBox, PasswordBox): one line of
// text in the Body style on a 32 px control -- the control fill inside a
// 1 px edge whose foot is the strong stroke, 4 px corners, the text 10 px
// in -- the fill turning the input's own while it is typed in, with the
// accent along its foot. A placeholder stands in it while it is empty.
//
// The editing is ImGui's own text input, laid into the box as it paints:
// the caret and its blinking, the selection, the clipboard, undo, the
// keys. A click in the box, or setFocus(), gives it the keyboard; a click
// elsewhere, Enter, Escape -- which puts the text back as it was -- or Tab
// takes it away again; Tab and Shift+Tab hand it to the next and the
// previous text box on the page.
//
// A password box (setPassword()) shows stars, and a button at its right
// end -- the eye -- that shows the text itself until it is clicked again.
//
// setInvalid() marks the text as one the page cannot take: the foot in
// the critical colour. What is wrong is the page's to say.
//
// What the user does comes out after the frame it was done in, never from
// inside the paint: textEdited with each change, editingFinished as the
// box gives up the keyboard. setText() says nothing.
class TextField : public ThemedWidget
{
public:
    explicit TextField(Widget* parent = nullptr);
    ~TextField() override;

    const std::string& text() const { return m_text; }
    void setText(const std::string& text);

    const std::string& placeholder() const { return m_placeholder; }
    void setPlaceholder(const std::string& placeholder);

    bool isPassword() const { return m_password; }
    void setPassword(bool password);
    // A password shown as itself.
    bool isRevealed() const { return m_revealed; }
    void setRevealed(bool revealed);
    // The eye. For the tests.
    PushButton* revealButton() const { return m_reveal; }

    // The longest text it takes, in bytes of UTF-8: 256 unless set.
    int maxLength() const { return m_maxLength; }
    void setMaxLength(int bytes);

    bool isInvalid() const { return m_invalid; }
    void setInvalid(bool invalid);

    // Whether it has the keyboard: being typed in.
    bool hasFocus() const { return m_active; }
    // Gives it the keyboard from the frame after next, the text selected
    // where `selectAll` says so -- the caret where it was otherwise.
    void setFocus(bool selectAll = true);
    // Takes the keyboard away.
    void clearFocus();

    bool isHovered() const { return isEnabled() && m_hovered; }

    Size sizeHint() const override;
    Size minimumSizeHint() const override;

    // The user changed the text: the text now.
    Signal<std::string> textEdited;
    // The box gave up the keyboard.
    Signal<> editingFinished;
    // It took the keyboard (true) or gave it up (false).
    Signal<bool> focusChanged;

protected:
    void paintEvent(Painter& painter) override;
    void enterEvent(const Point& pos) override;
    void leaveEvent() override;
    void mousePressEvent(MouseEvent& e) override;
    void mouseReleaseEvent(MouseEvent& e) override;
    void enabledChangeEvent() override;
    void hideEvent() override;
    void resizeEvent(const Size& oldSize, const Size& newSize) override;

private:
    // Where the text goes, in this widget's coordinates: right up to the
    // eye where there is one.
    RectF textArea() const;
    // Whether ImGui is building a frame into `painter`'s list, which is
    // what the text input needs to be laid in.
    static bool inFrame(const Painter& painter);
    // Lays ImGui's text input into the box; false where it cannot be.
    bool paintInput(Painter& painter, const RectF& area);
    // The text as it stands, drawn: outside a frame, and while disabled.
    void paintText(Painter& painter, const RectF& area);
    void setActive(bool active);
    // ImGui's input lets go of the keyboard, and forgets what it held.
    void releaseInput();
    // Tab: the next text box on the page, or the one before.
    void focusNeighbour(int step);
    void placeReveal();
    // The text as the buffer ImGui edits holds it.
    void fillBuffer();

    std::string m_text;
    std::string m_placeholder;
    // What ImGui edits: the text, nul-terminated, in room for maxLength().
    std::vector<char> m_buffer;
    int m_maxLength = 256;
    bool m_password = false;
    bool m_revealed = false;
    bool m_invalid = false;
    bool m_hovered = false;
    bool m_active = false;
    // setFocus() asked, and how; done as the next frame paints the box.
    bool m_focusRequested = false;
    bool m_focusSelectAll = true;
    // setText() changed the text under an edit in progress.
    bool m_reloadRequested = false;
    // ImGui's name for the text input, once a frame has laid it in.
    unsigned int m_id = 0;
    PushButton* m_reveal = nullptr;
    // Wakes a frame as the caret blinks.
    Timer m_blink;
};

} // namespace nibbler
