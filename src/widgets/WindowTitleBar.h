#pragma once

#include "ThemedWidget.h"
#include "theme/PlatformStyle.h"
#include "ui/Layout.h"

#include <string>

namespace nibbler {

class Button;
class Window;

// The custom title bar for a frameless window, as Windows 11 has it
// (TitleBarStyle): 32 px, the title at the left in the Caption style, and
// 46 x 32 minimise, maximise and close buttons at the right, close red
// under the pointer. No application icon: the taskbar and Alt+Tab show
// that.
//
//   [=] Nibbler                                   [ - ][ □ ][ x ]
//
// Before the title, where the window has a navigation pane, the pane's
// toggle -- the hamburger -- as WinUI's TitleBar carries it: a caption
// button with the navigation's 20 px glyph. Hidden until shown
// (paneToggle()); the title follows it.
//
// Dragging: the native hit test owns the caption, so the bar reports its
// regions to it through isDragArea(), maximizeButtonRect(),
// windowButtonsRect() and paneToggleRect(). A press that reaches the bar
// itself in its drag region hands the move to Windows' own move loop; the
// buttons, the pane toggle among them, are not part of it.
class WindowTitleBar : public ThemedWidget
{
public:
    // `window` is the top-level window this bar controls. Not owned.
    explicit WindowTitleBar(Window* window, Widget* parent = nullptr);
    ~WindowTitleBar() override;

    // The window's title bar, or nullptr if it has none. The Windows hit
    // test reaches the bar through this.
    static WindowTitleBar* forWindow(const Window* window);

    void setTitle(const std::string& title);
    const std::string& title() const { return m_title; }

    // The title bar's height (TitleBarStyle::height).
    int titleBarHeight() const { return m_style.height; }

    // Whether the bar offers to maximise the window: the maximise button,
    // and a double click on the bar. On by default; a window of a fixed
    // size turns it off.
    void setMaximizable(bool maximizable);
    bool isMaximizable() const { return m_maximizable; }

    // Whether `position`, in this widget's coordinates, is somewhere the
    // window can be dragged by. Both the press handled here and the
    // Windows hit test ask this, so they cannot disagree.
    bool isDragArea(const Point& position) const;
    // Where the maximise button is; empty when it is not shown.
    Rect maximizeButtonRect() const;
    // Round the window buttons the bar draws; empty when none is shown.
    Rect windowButtonsRect() const;
    // The navigation pane's toggle at the bar's left, hidden until shown:
    // whatever owns the pane shows it while the pane is on show and acts
    // on its clicks (NavigationView::setPaneToggle()).
    Button* paneToggle() const { return m_paneToggle; }
    // Where the pane toggle is; empty when it is not shown.
    Rect paneToggleRect() const;
    // Where the title is drawn; empty without one.
    Rect titleRect() const { return titlePlacement().rect; }
    // Windows' Snap Layouts keep the pointer over the maximise button for
    // themselves, so the hit test lights the button through this.
    void setMaximizeButtonHovered(bool hovered);

    Size sizeHint() const override;
    Size minimumSizeHint() const override;

protected:
    void paintEvent(Painter& painter) override;
    void mouseDoubleClickEvent(MouseEvent& e) override;
    void mousePressEvent(MouseEvent& e) override;
    void mouseMoveEvent(MouseEvent& e) override;
    void mouseReleaseEvent(MouseEvent& e) override;
    void onThemeChanged() override;

private:
    // Where the title is drawn, in this widget's coordinates, and the text
    // drawn there -- elided where the room runs out, kept clear of the
    // window buttons.
    struct TitlePlacement {
        Rect rect;
        std::string text;
    };
    TitlePlacement titlePlacement() const;
    // The area the window can be dragged by, in this widget's coordinates.
    Rect dragRegion() const;

    void applyForegroundColors();
    void toggleMaximized();

    Window* m_window;
    HBoxLayout* m_layout;
    Button* m_paneToggle;
    Button* m_minimizeButton;
    Button* m_maximizeButton;
    Button* m_closeButton;
    Widget* m_dragRegion;

    TitleBarStyle m_style;

    bool m_maximizable = true;
    bool m_dragArmed = false;
    Point m_pressPosition;

    std::string m_title;
};

} // namespace nibbler
