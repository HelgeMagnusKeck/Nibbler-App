#pragma once

#include "core/Geometry.h"

#include <string>
#include <vector>

struct GLFWwindow;

namespace nibbler {

class Widget;
class Window;

// A screen, for window placement: its whole area and the part windows
// may take.
struct Screen {
    Rect geometry;
    Rect availableGeometry;
    float devicePixelRatio = 1.0f;
    bool primary = false;
};

// The process's one application object: owns the GLFW window the main
// viewport lives in, the ImGui context and the frame loop, and knows the
// windows drawn: the main window, and the popups beside it (Window::Kind).
//
// The loop wakes for input, for a MainThread post, for the next timer
// deadline and for any widget's update(); between those it
// waits, so an idle application draws nothing -- and a wake that brings
// nothing to show draws nothing either.
class Application
{
public:
    // Creates the GLFW window for the main viewport -- frameless, the
    // application drawing its own title bar -- and the ImGui context.
    // `title` names the OS window; the main window widget attaches itself
    // (Window's constructor calls setMainWindow()).
    Application(const std::string& title, const Size& initialSize);
    ~Application();
    Application(const Application&) = delete;
    Application& operator=(const Application&) = delete;

    static Application& instance();
    static Application* instanceOrNull();

    void setMainWindow(Window* window);
    Window* mainWindow() const { return m_mainWindow; }

    // The popups, which register themselves as they are made and go as
    // they are destroyed.
    void addPopup(Window* window);
    void removePopup(Window* window);
    const std::vector<Window*>& popups() const { return m_popups; }
    // Whether the pointer is over a popup on show: its presses are the
    // popup's, never the main window's beneath it.
    bool pointerOverPopup() const;
    // The popup whose platform window `viewport` is; null for none.
    Window* popupFor(const void* viewport) const;
    GLFWwindow* glfwWindow() const { return m_glfwWindow; }

    // Runs the loop until quit(); returns the exit code.
    int exec();
    void quit(int code = 0);
    // Whether quit() has been called: the loop ends at its next turn.
    bool isQuitting() const { return m_quit; }
    // Builds and presents one frame, without pumping the event queue.
    //
    // Called on its own while Windows is holding the loop: a move or a
    // resize runs Windows' own modal loop, so glfwWaitEvents does not
    // return until the mouse is let go and, without this, nothing is drawn
    // for the length of it. The resize callbacks, and the timer the
    // hit-test filter runs through a move (NativeWindowWin.cpp), call it
    // throughout, and a frame drawn from there follows the pointer.
    void renderFrame();
    void requestFrame() { m_framesRequested = 3; }
    // A repaint, which wants the frame that shows it and no more: the one
    // about to be built, or -- asked for once this turn's window has been
    // painted -- the next. What Widget::update() asks for; requestFrame()'s
    // three are for what takes frames to settle, as a platform window that
    // is placed, read back and styled a frame apart.
    void requestRepaint();

    // ---- screens ----
    std::vector<Screen> screens() const;
    Screen primaryScreen() const;
    Screen screenAt(const Point& screenPos) const;

    // ---- lifetime ----
    void widgetDestroyed(Widget* widget);
    void widgetHidden(Widget* widget);

    // Wall-clock milliseconds since start.
    double nowMs() const;
    // The time of the current frame.
    double frameTimeMs() const { return m_frameTimeMs; }

    static constexpr double kUnseenFrameIntervalMs = 100.0;

private:
    // One turn of the loop, blocking until something needs a frame when
    // `wait` is set.
    void processFrame(bool wait);
    void beginFrame();
    void endFrame();
    // Whether anything wants a frame built: one asked for, input the frame
    // is to take, the platform window moved, resized or asked to close by
    // the system.
    bool frameWanted() const;
    // Milliseconds before the frames asked for may be built: 0, unless the
    // last one reached no screen -- the window minimised, the session
    // locked. Nothing waits on a present then, so nothing paces the loop,
    // and frames asked for one after another would be built as fast as the
    // processor goes: they are held to a few a second instead, while the
    // timers keep their time and input is taken at once. On another virtual
    // desktop as well, where the compositor goes on taking frames up at the
    // display's rate, and shows none of them.
    double frameHoldMs() const;

    static Application* s_instance;

    GLFWwindow* m_glfwWindow = nullptr;
    Window* m_mainWindow = nullptr;
    std::vector<Window*> m_popups;
    int m_framesRequested = 3;
    int m_exitCode = 0;
    bool m_quit = false;
    // Whether a frame is open between beginFrame() and endFrame().
    bool m_inFrame = false;
    // While ImGui brings the platform windows up to date; see endFrame().
    bool m_updatingPlatformWindows = false;
    // Set by processFrame() for a turn it waited for: renderFrame() then
    // builds no frame unless something wants one (frameWanted()).
    bool m_buildOnlyIfWanted = false;
    // Whether this turn's window has been painted; see requestRepaint().
    bool m_windowPainted = false;
    // Whether the frame last built reached no screen, and when it began;
    // see frameHoldMs().
    bool m_lastFrameUnseen = false;
    double m_lastFrameStartMs = 0;
    double m_frameTimeMs = 0;
};

} // namespace nibbler
