// The frameless windows on Linux: NativeWindow.h through GLFW and X11.
//
// A window without the window manager's frame is still an ordinary
// application window to it -- in the dock, in the overview, snapped to an
// edge -- and the window manager still moves and resizes it, when asked:
// EWMH's _NET_WM_MOVERESIZE hands it a drag that began in the application
// (the title bar's, a press near an edge), which it then runs as it runs
// its own. Under GNOME's Wayland session the application is an X11 client
// of XWayland, and Mutter takes the same request there.
//
// What X11 has no counterpart for is left out: no material behind the
// window (Mica, acrylic), no border or rounded corners drawn by the
// system, and no cloak -- a window shows black for the frame or two before
// its first one is drawn.
#include "NativeWindow.h"

#include "ui/Event.h"
#include "ui/Window.h"

#include <imgui.h>
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#define GLFW_EXPOSE_NATIVE_X11
#include <GLFW/glfw3native.h>
#include <X11/Xatom.h>
#include <X11/Xlib.h>
// Xlib's macros that would clash with the toolkit's own names.
#undef Status
#undef None
#undef Bool
#undef CursorShape

#include <algorithm>
#include <map>
#include <memory>

namespace nibbler::NativeWindow {

namespace {

// EWMH's directions for _NET_WM_MOVERESIZE.
enum MoveResize : long {
    kSizeTopLeft = 0,
    kSizeTop = 1,
    kSizeTopRight = 2,
    kSizeRight = 3,
    kSizeBottomRight = 4,
    kSizeBottom = 5,
    kSizeBottomLeft = 6,
    kSizeLeft = 7,
    kMove = 8,
};

// How far in from an edge a press resizes, in logical units: the width
// of the invisible border Windows 11 gives a window to grab.
constexpr int kResizeBorder = 6;

GLFWwindow* glfwOf(const Window* window)
{
    return window ? static_cast<GLFWwindow*>(window->platformHandle()) : nullptr;
}

::Window xidOf(GLFWwindow* window)
{
    return window && glfwGetPlatform() == GLFW_PLATFORM_X11 ? glfwGetX11Window(window) : 0;
}

Atom atom(Display* display, const char* name)
{
    return XInternAtom(display, name, False);
}

// The press that began a drag the window manager now runs is released to
// it, not to the application: ImGui would go on holding the button, and
// take the next press for none.
void releaseHeldButtons()
{
    if (!ImGui::GetCurrentContext())
        return;
    ImGuiIO& io = ImGui::GetIO();
    for (int button = 0; button < ImGuiMouseButton_COUNT; ++button)
        if (io.MouseDown[button])
            io.AddMouseButtonEvent(button, false);
}

// Asks the window manager to run a move or a resize from where the pointer
// is now, with the left button held.
bool moveResize(GLFWwindow* window, long direction)
{
    const ::Window xid = xidOf(window);
    Display* display = xid ? glfwGetX11Display() : nullptr;
    if (!display)
        return false;
    ::Window root = 0, child = 0;
    int rootX = 0, rootY = 0, x = 0, y = 0;
    unsigned int mask = 0;
    if (!XQueryPointer(display, xid, &root, &child, &rootX, &rootY, &x, &y, &mask))
        return false;
    // The press gave this client an implicit grab of the pointer, which the
    // window manager's own grab would fail against.
    XUngrabPointer(display, CurrentTime);
    XEvent event {};
    event.xclient.type = ClientMessage;
    event.xclient.window = xid;
    event.xclient.message_type = atom(display, "_NET_WM_MOVERESIZE");
    event.xclient.format = 32;
    event.xclient.data.l[0] = rootX;
    event.xclient.data.l[1] = rootY;
    event.xclient.data.l[2] = direction;
    event.xclient.data.l[3] = Button1;
    // From an application, as EWMH asks it to say.
    event.xclient.data.l[4] = 1;
    XSendEvent(display, DefaultRootWindow(display), False,
               SubstructureRedirectMask | SubstructureNotifyMask, &event);
    XFlush(display);
    releaseHeldButtons();
    return true;
}

// Adds or removes up to two _NET_WM_STATE flags of a mapped window, by the
// window manager, as EWMH has it asked.
void changeState(GLFWwindow* window, bool add, const char* first, const char* second = nullptr)
{
    const ::Window xid = xidOf(window);
    Display* display = xid ? glfwGetX11Display() : nullptr;
    if (!display)
        return;
    XEvent event {};
    event.xclient.type = ClientMessage;
    event.xclient.window = xid;
    event.xclient.message_type = atom(display, "_NET_WM_STATE");
    event.xclient.format = 32;
    event.xclient.data.l[0] = add ? 1 : 0;
    event.xclient.data.l[1] = static_cast<long>(atom(display, first));
    event.xclient.data.l[2] = second ? static_cast<long>(atom(display, second)) : 0;
    event.xclient.data.l[3] = 1;
    XSendEvent(display, DefaultRootWindow(display), False,
               SubstructureRedirectMask | SubstructureNotifyMask, &event);
    XFlush(display);
}

// The resize border of a frameless window, which on Windows the hit test
// gives: a press within it near an edge hands the resize to the window
// manager, and the pointer over it shows which edges it drags.
class ResizeBorder : public WindowInputFilter
{
public:
    explicit ResizeBorder(Window* window) : m_window(window) {}

    bool filterPress(const Point& pos, const Point&, MouseButton button, double) override
    {
        if (button != MouseButton::Left)
            return false;
        const Edges edges = edgesAt(pos);
        return edges && startSystemResize(m_window, edges);
    }
    bool filterDoubleClick(const Point&, MouseButton) override { return false; }
    bool filterMove(const Point&, const Point&, int) override { return false; }
    bool filterRelease(const Point&, MouseButton) override { return false; }

    bool cursorAt(const Point& pos, CursorShape* shape) override
    {
        const Edges edges = edgesAt(pos);
        if (!edges)
            return false;
        const bool l = edges & LeftEdge, r = edges & RightEdge, t = edges & TopEdge,
                   b = edges & BottomEdge;
        if ((l && t) || (r && b))
            *shape = CursorShape::SizeFDiag;
        else if ((r && t) || (l && b))
            *shape = CursorShape::SizeBDiag;
        else if (l || r)
            *shape = CursorShape::SizeHor;
        else
            *shape = CursorShape::SizeVer;
        return true;
    }

private:
    Edges edgesAt(const Point& pos) const
    {
        if (!isResizable(m_window) || isMaximized(m_window) || isFullScreen(m_window))
            return NoEdge;
        Edges edges = NoEdge;
        if (pos.x < kResizeBorder)
            edges |= LeftEdge;
        else if (pos.x >= m_window->width() - kResizeBorder)
            edges |= RightEdge;
        if (pos.y < kResizeBorder)
            edges |= TopEdge;
        else if (pos.y >= m_window->height() - kResizeBorder)
            edges |= BottomEdge;
        return edges;
    }

    Window* m_window;
};

std::map<const Window*, std::unique_ptr<ResizeBorder>>& borders()
{
    static std::map<const Window*, std::unique_ptr<ResizeBorder>> all;
    return all;
}

// Whether showFullScreen() put the window in full screen. The window
// manager says it in _NET_WM_STATE, but asking the server each frame for
// what the application itself asked for gains nothing.
std::map<const Window*, bool>& fullScreen()
{
    static std::map<const Window*, bool> all;
    return all;
}

} // namespace

void init(Window* window, bool resizable)
{
    if (!window || window->isPopup())
        return;
    auto& border = borders()[window];
    if (!border)
        border = std::make_unique<ResizeBorder>(window);
    window->setInputFilter(border.get());
    setResizable(window, resizable);
}

void setResizable(Window* window, bool resizable)
{
    if (GLFWwindow* handle = glfwOf(window))
        glfwSetWindowAttrib(handle, GLFW_RESIZABLE, resizable ? GLFW_TRUE : GLFW_FALSE);
}

bool isResizable(const Window* window)
{
    GLFWwindow* handle = glfwOf(window);
    return handle && glfwGetWindowAttrib(handle, GLFW_RESIZABLE);
}

void initPopup(Window* window)
{
    // Before the window is mapped (Application's show hook): kept out of
    // the dock and the pager, and over the other windows, as a flyout is.
    GLFWwindow* handle = glfwOf(window);
    const ::Window xid = xidOf(handle);
    Display* display = xid ? glfwGetX11Display() : nullptr;
    if (!display)
        return;
    const Atom states[] = { atom(display, "_NET_WM_STATE_SKIP_TASKBAR"),
                            atom(display, "_NET_WM_STATE_SKIP_PAGER"),
                            atom(display, "_NET_WM_STATE_ABOVE") };
    XChangeProperty(display, xid, atom(display, "_NET_WM_STATE"), XA_ATOM, 32, PropModeReplace,
                    reinterpret_cast<const unsigned char*>(states), 3);
    XFlush(display);
}

void updateBorder(Window* window)
{
    // No border drawn by the system here.
    (void)window;
}

void setCloaked(Window* window, bool cloaked)
{
    // No cloak on X11.
    (void)window;
    (void)cloaked;
}

void maximizeWithAnimation(Window* window)
{
    if (GLFWwindow* handle = glfwOf(window))
        glfwMaximizeWindow(handle);
}

void restoreWithAnimation(Window* window)
{
    if (GLFWwindow* handle = glfwOf(window))
        glfwRestoreWindow(handle);
}

bool isMaximized(const Window* window)
{
    GLFWwindow* handle = glfwOf(window);
    return handle && glfwGetWindowAttrib(handle, GLFW_MAXIMIZED);
}

bool isFullScreen(const Window* window)
{
    const auto found = fullScreen().find(window);
    return found != fullScreen().end() && found->second;
}

bool isMinimized(const Window* window)
{
    GLFWwindow* handle = glfwOf(window);
    return handle && glfwGetWindowAttrib(handle, GLFW_ICONIFIED);
}

void showFullScreen(Window* window)
{
    GLFWwindow* handle = glfwOf(window);
    if (!handle)
        return;
    // The window manager's full screen, an ordinary window still -- not
    // GLFW's monitor mode, which changes the video mode and grabs the
    // display.
    changeState(handle, true, "_NET_WM_STATE_FULLSCREEN");
    fullScreen()[window] = true;
}

void showNormal(Window* window)
{
    GLFWwindow* handle = glfwOf(window);
    if (!handle)
        return;
    if (glfwGetWindowAttrib(handle, GLFW_ICONIFIED)) {
        glfwRestoreWindow(handle);
        return;
    }
    if (isFullScreen(window)) {
        changeState(handle, false, "_NET_WM_STATE_FULLSCREEN");
        fullScreen()[window] = false;
        return;
    }
    glfwRestoreWindow(handle);
}

void showMinimized(Window* window)
{
    if (GLFWwindow* handle = glfwOf(window))
        glfwIconifyWindow(handle);
}

bool startSystemMove(Window* window)
{
    return moveResize(glfwOf(window), kMove);
}

bool startSystemResize(Window* window, Edges edges)
{
    if (!edges)
        return false;
    const bool l = edges & LeftEdge, r = edges & RightEdge, t = edges & TopEdge,
               b = edges & BottomEdge;
    const long direction = l && t ? kSizeTopLeft
                         : r && t ? kSizeTopRight
                         : l && b ? kSizeBottomLeft
                         : r && b ? kSizeBottomRight
                         : l      ? kSizeLeft
                         : r      ? kSizeRight
                         : t      ? kSizeTop
                                  : kSizeBottom;
    return moveResize(glfwOf(window), direction);
}

void setBackgroundEffect(Window* window, int effect, bool dark)
{
    // No material behind a window on X11 (Backdrop::effectFor() offers
    // none, so this is not asked for anything but none).
    (void)window;
    (void)effect;
    (void)dark;
}

void enablePopupBackdrop(Window* window)
{
    (void)window;
}

} // namespace nibbler::NativeWindow
