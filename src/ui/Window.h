#pragma once

#include "Widget.h"
#include "core/Signal.h"

#include <string>
#include <vector>

struct ImGuiViewport;

namespace nibbler {

// Sees every mouse event of a window before the widgets do. The resize
// handler of a frameless window is one: it takes the presses near the
// edges and shows the resize cursor.
class WindowInputFilter
{
public:
    virtual ~WindowInputFilter() = default;
    // Return true to swallow the event. `pos` is in window coordinates.
    virtual bool filterPress(const Point& pos, const Point& globalPos, MouseButton button, double timestampMs) = 0;
    virtual bool filterDoubleClick(const Point& pos, MouseButton button) = 0;
    virtual bool filterMove(const Point& pos, const Point& globalPos, int buttons) = 0;
    virtual bool filterRelease(const Point& pos, MouseButton button) = 0;
    // The cursor for `pos`, or false to leave it to the widgets.
    virtual bool cursorAt(const Point& pos, CursorShape* shape) = 0;
};

// A window of the application: the root of a widget tree, hosted on an
// ImGui window.
//
// The main window fills ImGui's main viewport -- the GLFW window the
// application created (Application::glfwWindow()). There is one; it
// registers itself with the application as it is made.
//
// A popup -- the tray icon's flyout -- is a window of its own beside it:
// an ImGui window placed outside the main viewport, which ImGui gives a
// platform window of its own (a viewport), made as it is shown and gone
// when it is hidden. It stands over every other window, has no place on
// the taskbar and no frame, and is placed and sized by the application
// alone: setScreenGeometry() is where it goes. It comes up cloaked as the
// main window does, and hears the mouse only over itself.
//
// Each frame the window reads ImGui's input state for its viewport,
// turns it into the mouse events the widgets take, re-runs the layout if
// anything changed, and paints the tree into the viewport's draw list.
class Window : public Widget
{
public:
    enum class Kind { Main, Popup };

    explicit Window(Kind kind = Kind::Main);
    ~Window() override;

    Kind kind() const { return m_kind; }
    bool isPopup() const { return m_kind == Kind::Popup; }

    // ---- placement, in screen coordinates ----
    Point screenPos() const { return m_screenPos; }
    void setScreenPos(const Point& pos);
    void setScreenGeometry(const Rect& rect);
    Rect screenGeometry() const { return Rect(m_screenPos, size()); }
    // Resizes the OS window.
    void resizeWindow(int w, int h);
    void setMinimumWindowSize(int w, int h);

    // ---- lifecycle ----
    // Shows the window; a hidden window has no OS window.
    void showWindow();
    void hideWindow();
    // Hides the window. Returns false if closeEvent() vetoed.
    bool close();
    bool isWindowVisible() const { return m_shown; }
    // Brings the window to the front and gives it focus.
    void activateWindow();
    // Called by Application once a frame has been presented. The window is
    // shown cloaked -- see NativeWindow::setCloaked -- and this uncloaks it
    // once frames are on it, so it never shows the empty white the system
    // puts up first.
    void framePresented();
    // Whether the OS window has the focus: what the window's look goes by,
    // drawn greyed while it has not. Read at the start of each frame.
    bool isActiveWindow() const { return m_active; }
    // Whether the background effect, where the theme has one, shows behind
    // this window now: what it shows as page is then left for the effect
    // to show through (WindowBackdrop), and covered again while not. None
    // does, unless it says so -- and when, which is a matter of focus.
    virtual bool showsBackgroundEffect() const { return false; }
    // A popup's platform window has just been made and is about to be
    // shown, before any frame is drawn into it: the moment to give it what
    // the system draws for it. Called by the application.
    virtual void platformWindowShown() {}
    // Whether a popup's platform window takes the focus as it is shown or
    // clicked; a drop-down's list does not, so the window it belongs to
    // stays active (ImGui would otherwise focus it on a click, and the
    // main window's loss of focus put the list away before the click
    // counted).
    virtual bool takesFocus() const { return true; }

    Signal<bool> activeChanged;
    Signal<> windowMoved;
    Signal<> windowResized;

    // ---- mouse state ----
    Widget* mouseGrab() const { return m_mouseGrab; }
    void setMouseGrab(Widget* widget) { m_mouseGrab = widget; }

    // The filter that sees the mouse first; not owned. Null for none.
    void setInputFilter(WindowInputFilter* filter) { m_inputFilter = filter; }
    WindowInputFilter* inputFilter() const { return m_inputFilter; }

    // The OS window handle: GLFWwindow*. A popup has none while it is
    // hidden, nor in the frame it is first shown in: ImGui makes its
    // platform window at the end of that frame.
    void* platformHandle() const;
    // The HWND.
    void* platformHandleRaw() const;

    // Whether the pointer was over this window when it last painted.
    bool pointerOver() const { return m_shown && m_pointerOver; }

    // For the application: whether `viewport` is this popup's -- one ImGui
    // is about to show, which is cloaked until frames are on it.
    bool ownsViewport(const ImGuiViewport* viewport) const
    {
        return isPopup() && m_viewport && m_viewport == viewport;
    }

    // Called by the application each frame.
    // Dispatches the window's input for the turn, before it paints, so
    // that a handler is never inside an ImGui window left open while it
    // runs.
    void frameInput();
    void frame();
    // Drops every reference to `widget` before it is deleted.
    void forgetWidget(Widget* widget);
    // Drops the hover, press and grab of `widget` and of everything under
    // it, which has just been hidden.
    void forgetHidden(Widget* widget);

    // Asks ImGui to read this window's position back from the platform
    // on its next frame. Called by the application once the platform
    // windows have been updated -- ImGui clears the request there, so
    // setting it any earlier in the frame would be setting it for
    // nothing. See the call in frame() for why a resize needs it.
    void flushPlatformPositionRefresh();

protected:
    // Return false to keep the window open.
    virtual bool closeEvent() { return true; }
    virtual void activeChangeEvent(bool active) { (void)active; }

private:
    void processInput();
    void updateHover(const Point& mouse, bool inside);
    Widget* targetForPress(const Point& mouse) const;
    void setActive(bool active);
    void applyCursor(const Point& mouse, bool inside);
    void paint();
    // Hands the minimum to the platform window, so the system stops a drag
    // at it rather than the application catching up afterwards.
    void applyWindowSizeLimits();

    // Popup: takes the focus asked for once ImGui has made its platform
    // window.
    void focusPopup();

    Kind m_kind = Kind::Main;
    // The viewport the window has painted into -- ImGui's main viewport,
    // or a popup's own -- once it has: input starts on the turn after the
    // first paint. A popup's goes when it is hidden, and ImGui destroys it.
    ImGuiViewport* m_viewport = nullptr;
    Point m_screenPos;
    Size m_minimumWindowSize { 1, 1 };
    // The scale the limits were given to the platform at -- native pixels
    // per logical unit (platform/DisplayScale.h).
    float m_limitsScale = 1.0f;
    std::string m_imguiName;
    Widget* m_mouseGrab = nullptr;
    Widget* m_hoverWidget = nullptr;
    Widget* m_pressWidget = nullptr;
    std::vector<Widget*> m_hoverChain;
    WindowInputFilter* m_inputFilter = nullptr;

    // Whether the window took a new size this frame, and so may have a
    // new top-left that nothing has reported.
    bool m_platformPositionStale = false;

    // The platform window the size limits were last handed to: none until
    // ImGui has a handle for it.
    void* m_styledHandle = nullptr;
    bool m_shown = false;
    bool m_active = false;
    // Whether ImGui found the pointer over this window when it last
    // painted. Read by the input pass, which runs before any window is
    // open and so cannot ask ImGui itself.
    bool m_pointerOver = false;
    // Frames still to be presented before the cloaked window is shown for
    // real; 0 once it is. See framePresented().
    int m_revealFramesLeft = 0;
    bool m_activateRequested = false;
    bool m_firstFrame = true;
    bool m_filterOwnsPress = false;
    int m_pressButtons = 0;
    Point m_lastMouse;
    bool m_hadMouse = false;

    friend class Application;
};

} // namespace nibbler
