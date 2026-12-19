#include "Window.h"

#include "Application.h"
#include "Font.h"
#include "core/Timer.h"
#include "platform/DisplayScale.h"
#include "platform/NativeWindow.h"

#include <imgui.h>
#include <imgui_internal.h>
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#ifndef _WIN32
#define GLFW_EXPOSE_NATIVE_X11
#include <GLFW/glfw3native.h>
#undef Status
#undef None
#undef Bool
#undef CursorShape
#endif

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>

namespace nibbler {

namespace {

// The window comes up cloaked and is uncloaked after this many
// frames have been presented in it (Window::framePresented). Two rather
// than one: the compositor may not yet have taken up the first frame when
// told to show the window, and by the second it has a frame to show. At
// the vertical blank's pace that is some 30 ms more of a window not yet
// seen.
constexpr int kRevealFrames = 2;
// The most the reveal waits once the first frame is up, should the second
// not come.
constexpr int kRevealTimeoutMs = 250;

// The frames a change to the platform window takes -- placed, read back,
// a new one styled, each a frame after the last -- rather than a repaint's
// one (Application::requestRepaint()).
void requestPlatformFrames()
{
    if (Application* app = Application::instanceOrNull())
        app->requestFrame();
}

int currentButtons()
{
    int buttons = 0;
    if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) buttons |= static_cast<int>(MouseButton::Left);
    if (ImGui::IsMouseDown(ImGuiMouseButton_Right)) buttons |= static_cast<int>(MouseButton::Right);
    if (ImGui::IsMouseDown(ImGuiMouseButton_Middle)) buttons |= static_cast<int>(MouseButton::Middle);
    return buttons;
}

ImGuiMouseCursor imguiCursor(CursorShape shape)
{
    switch (shape) {
    case CursorShape::Arrow: return ImGuiMouseCursor_Arrow;
    case CursorShape::PointingHand: return ImGuiMouseCursor_Hand;
    case CursorShape::SizeVer: return ImGuiMouseCursor_ResizeNS;
    case CursorShape::SizeHor: return ImGuiMouseCursor_ResizeEW;
    case CursorShape::SizeFDiag: return ImGuiMouseCursor_ResizeNWSE;
    case CursorShape::SizeBDiag: return ImGuiMouseCursor_ResizeNESW;
    case CursorShape::IBeam: return ImGuiMouseCursor_TextInput;
    }
    return ImGuiMouseCursor_Arrow;
}

} // namespace

Window::Window(Kind kind)
    : Widget(nullptr)
    , m_kind(kind)
{
    setIsWindow(true);
    setWindow(this);
    // Hidden until shown.
    Widget::setVisible(false);
    char name[64];
    std::snprintf(name, sizeof(name), "##nibbler_window_%p", static_cast<void*>(this));
    m_imguiName = name;
    // The window the system's close request goes to and the frames
    // uncloak. Set here rather than left to the caller: without it the
    // close button of the system does nothing and the window stays
    // cloaked. A popup is one of the windows the frame goes through
    // besides it.
    if (Application* app = Application::instanceOrNull()) {
        if (isPopup())
            app->addPopup(this);
        else
            app->setMainWindow(this);
    }
}

Window::~Window()
{
    Application* app = Application::instanceOrNull();
    if (!app)
        return;
    if (isPopup())
        app->removePopup(this);
    else if (app->mainWindow() == this)
        app->setMainWindow(nullptr);
}

// ---------------------------------------------------------------------
// Placement
// ---------------------------------------------------------------------

void Window::setScreenPos(const Point& pos)
{
    if (m_screenPos == pos && !m_firstFrame)
        return;
    m_screenPos = pos;
    // A popup is placed by its ImGui window, every frame (frame()).
    if (!isPopup() && Application::instanceOrNull()) {
        const Point native = DisplayScale::toNative(pos);
        glfwSetWindowPos(Application::instance().glfwWindow(), native.x, native.y);
    }
    requestPlatformFrames();
}

void Window::setScreenGeometry(const Rect& rect)
{
    setScreenPos(rect.topLeft());
    resizeWindow(rect.width, rect.height);
}

void Window::resizeWindow(int w, int h)
{
    w = std::max(w, m_minimumWindowSize.width);
    h = std::max(h, m_minimumWindowSize.height);
    if (size() == Size(w, h) && !m_firstFrame)
        return;
    Widget::resize(w, h);
    if (!isPopup() && Application::instanceOrNull()) {
        GLFWwindow* main = Application::instance().glfwWindow();
        const Size native = DisplayScale::toNative(Size(w, h), main);
        glfwSetWindowSize(main, native.width, native.height);
    }
    requestPlatformFrames();
}

void Window::setMinimumWindowSize(int w, int h)
{
    m_minimumWindowSize = Size(std::max(1, w), std::max(1, h));
    setMinimumSize(w, h);
    applyWindowSizeLimits();
}

void Window::flushPlatformPositionRefresh()
{
    if (!m_platformPositionStale)
        return;
    m_platformPositionStale = false;
    if (m_viewport)
        m_viewport->PlatformRequestMove = true;
}

void Window::applyWindowSizeLimits()
{
    // A popup is never resized by the user: no limits to hand over.
    if (isPopup())
        return;
    auto* handle = static_cast<GLFWwindow*>(platformHandle());
    if (!handle)
        return;
    // In the window's own pixels, which is what GLFW takes. The scale is
    // kept, so that frame() can take them again once the window is on a
    // monitor at another one.
    m_limitsScale = DisplayScale::scaleOf(handle);
    const auto native = [this](int length) {
        return static_cast<int>(std::lround(length * m_limitsScale));
    };
    glfwSetWindowSizeLimits(handle, native(m_minimumWindowSize.width),
                            native(m_minimumWindowSize.height), GLFW_DONT_CARE, GLFW_DONT_CARE);
}

// ---------------------------------------------------------------------
// Lifecycle
// ---------------------------------------------------------------------

void Window::showWindow()
{
    if (m_shown)
        return;
    m_shown = true;
    Widget::setVisible(true);
    if (isPopup()) {
        // ImGui makes and shows its platform window at the end of the next
        // frame, where the application cloaks it on the way
        // (Application's show hook); framePresented() uncloaks it.
        m_revealFramesLeft = kRevealFrames;
    } else if (Application::instanceOrNull()) {
        // Cloaked until frames are on it; see framePresented().
        NativeWindow::setCloaked(this, true);
        m_revealFramesLeft = kRevealFrames;
        glfwShowWindow(Application::instance().glfwWindow());
    }
    requestPlatformFrames();
}

void Window::framePresented()
{
    if (m_revealFramesLeft <= 0)
        return;
    // A popup's frames count from the one that reached its platform
    // window, made at the end of the frame it was first painted in.
    if (isPopup() && !platformHandleRaw())
        return;
    // Insurance against a window left unseen should the next frame not
    // come: armed once the first has been presented, so what it uncloaks
    // has a frame on it.
    if (m_revealFramesLeft == kRevealFrames) {
        Timer::singleShot(kRevealTimeoutMs, this, [this] {
            if (m_revealFramesLeft <= 0)
                return;
            m_revealFramesLeft = 0;
            NativeWindow::setCloaked(this, false);
        });
    }
    if (--m_revealFramesLeft == 0) {
        NativeWindow::setCloaked(this, false);
        return;
    }
    // The next one now rather than whenever something asks for it.
    Application::instance().requestFrame();
}

void Window::hideWindow()
{
    if (!m_shown)
        return;
    // A focus still waited for goes with it: it is asked for again as it
    // shows, where it is to have it.
    m_activateRequested = false;
    m_shown = false;
    Widget::setVisible(false);
    // Hover and press state is meaningless once the window is gone.
    for (Widget* w : m_hoverChain)
        w->dispatchLeave();
    m_hoverChain.clear();
    m_hoverWidget = nullptr;
    m_pressWidget = nullptr;
    m_mouseGrab = nullptr;
    m_hadMouse = false;
    m_pointerOver = false;
    m_revealFramesLeft = 0;
    setActive(false);
    if (isPopup()) {
        // Left out of the next frame, the ImGui window gives up its
        // viewport, and ImGui destroys the platform window with it.
        m_viewport = nullptr;
        m_styledHandle = nullptr;
        if (Application* app = Application::instanceOrNull())
            app->requestFrame();
        return;
    }
    if (Application* app = Application::instanceOrNull()) {
        glfwHideWindow(app->glfwWindow());
        app->requestFrame();
    }
}

bool Window::close()
{
    if (!m_shown)
        return true;
    if (!closeEvent())
        return false;
    hideWindow();
    return true;
}

void Window::activateWindow()
{
    m_activateRequested = true;
    requestPlatformFrames();
}

void* Window::platformHandle() const
{
    if (isPopup())
        return m_viewport ? m_viewport->PlatformHandle : nullptr;
    return Application::instanceOrNull() ? Application::instance().glfwWindow() : nullptr;
}

void* Window::platformHandleRaw() const
{
#ifndef _WIN32
    // ImGui's GLFW backend names no X11 window for a viewport; the X11
    // window's id, which is what the platform code on Linux takes.
    void* glfw = platformHandle();
    if (!glfw || !ImGui::GetCurrentContext())
        return nullptr;
    if (!isPopup() && !ImGui::GetMainViewport()->PlatformHandle)
        return nullptr;
    return reinterpret_cast<void*>(static_cast<uintptr_t>(glfwGetX11Window(static_cast<GLFWwindow*>(glfw))));
#else
    if (isPopup())
        return m_viewport && m_viewport->PlatformHandle ? m_viewport->PlatformHandleRaw : nullptr;
    // None before the backend has given the main viewport its window:
    // without an ImGui context, or before the GLFW backend is started.
    if (!ImGui::GetCurrentContext())
        return nullptr;
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    if (!viewport || !viewport->PlatformHandle)
        return nullptr;
    return viewport->PlatformHandleRaw;
#endif
}

void Window::forgetWidget(Widget* widget)
{
    if (m_mouseGrab == widget) m_mouseGrab = nullptr;
    if (m_hoverWidget == widget) m_hoverWidget = nullptr;
    if (m_pressWidget == widget) m_pressWidget = nullptr;
    m_hoverChain.erase(std::remove(m_hoverChain.begin(), m_hoverChain.end(), widget), m_hoverChain.end());
}

void Window::forgetHidden(Widget* widget)
{
    // A hidden widget loses hover and the press it was tracking, and so
    // does every child under it.
    const auto under = [widget](const Widget* w) {
        for (; w; w = w->parentWidget())
            if (w == widget)
                return true;
        return false;
    };
    if (under(m_hoverWidget)) {
        for (auto it = m_hoverChain.rbegin(); it != m_hoverChain.rend(); ++it)
            if (under(*it))
                (*it)->dispatchLeave();
        m_hoverChain.erase(std::remove_if(m_hoverChain.begin(), m_hoverChain.end(), under),
                           m_hoverChain.end());
        m_hoverWidget = nullptr;
    }
    if (under(m_pressWidget))
        m_pressWidget = nullptr;
    if (under(m_mouseGrab))
        m_mouseGrab = nullptr;
}

// ---------------------------------------------------------------------
// The frame
// ---------------------------------------------------------------------

void Window::frameInput()
{
    // Nothing has painted yet, so there is no viewport to read the
    // pointer against; input starts on the turn after the first paint.
    if (!m_shown || !m_viewport)
        return;

    // Activation follows the OS window's focus.
    auto* handle = static_cast<GLFWwindow*>(platformHandle());
    setActive(handle && glfwGetWindowAttrib(handle, GLFW_FOCUSED) != 0);
    // A popup may put itself away as it loses the focus.
    if (!m_shown || !m_viewport)
        return;

    processInput();
}

void Window::setActive(bool active)
{
    if (active == m_active)
        return;
    m_active = active;
    activeChangeEvent(active);
    activeChanged.emit(active);
}

void Window::frame()
{
    if (!m_shown)
        return;

    if (isPopup()) {
        // Where the application puts it, every frame: ImGui moves its
        // platform window after it. Outside the main viewport -- and kept
        // from merging into it (ConfigViewportsNoAutoMerge) -- the ImGui
        // window has a viewport of its own: over every other window,
        // without a frame and without a taskbar button.
        ImGui::SetNextWindowPos(ImVec2(static_cast<float>(m_screenPos.x),
                                       static_cast<float>(m_screenPos.y)));
        ImGui::SetNextWindowSize(ImVec2(static_cast<float>(width()), static_cast<float>(height())));
        ImGuiWindowClass type;
        type.ViewportFlagsOverrideSet = ImGuiViewportFlags_TopMost | ImGuiViewportFlags_NoTaskBarIcon
                                      | ImGuiViewportFlags_NoDecoration
                                      | ImGuiViewportFlags_NoAutoMerge;
        if (!takesFocus())
            type.ViewportFlagsOverrideSet |= ImGuiViewportFlags_NoFocusOnAppearing
                                           | ImGuiViewportFlags_NoFocusOnClick;
        ImGui::SetNextWindowClass(&type);
    } else {
        // Over the whole of the main viewport, which is the platform window.
        ImGuiViewport* viewport = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(viewport->Pos);
        ImGui::SetNextWindowSize(viewport->Size);
        ImGui::SetNextWindowViewport(viewport->ID);
    }
    const ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize
        | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar
        | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBackground
        | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoNav
        | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNavFocus;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, ImVec2(1, 1));
    ImGui::Begin(m_imguiName.c_str(), nullptr, flags);
    ImGui::PopStyleVar(4);

    m_viewport = ImGui::GetWindowViewport();

    void* ready = platformHandleRaw();
    if (ready && ready != m_styledHandle) {
        m_styledHandle = ready;
        applyWindowSizeLimits();
    }
    // Moved to a monitor at another scale, the window keeps its logical
    // size and its limits have to follow it into the new pixels.
    if (auto* handle = static_cast<GLFWwindow*>(platformHandle());
        handle && DisplayScale::scaleOf(handle) != m_limitsScale)
        applyWindowSizeLimits();

    if (isPopup()) {
        // Placed and sized by the application, which already knows where.
        if (m_activateRequested)
            focusPopup();
        m_pointerOver = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem
                                               | ImGuiHoveredFlags_AllowWhenBlockedByPopup);
        relayoutIfNeeded();
        paint();
        ImGui::End();
        m_firstFrame = false;
        return;
    }

    // Where the OS put the window.
    const ImVec2 pos = ImGui::GetWindowPos();
    const ImVec2 sz = ImGui::GetWindowSize();
    const Point newPos(static_cast<int>(pos.x), static_cast<int>(pos.y));
    // Rounded up: at a fractional display scale (125 %, 150 % ...) a
    // window's logical size is rarely whole, and laid out a fraction
    // short its last column of pixels would go unpainted.
    const Size newSize(static_cast<int>(std::ceil(sz.x - 0.01f)),
                       static_cast<int>(std::ceil(sz.y - 0.01f)));
    if (newPos != m_screenPos) {
        m_screenPos = newPos;
        windowMoved.emit();
    }
    if (newSize != size() && newSize.width > 0 && newSize.height > 0) {
        Widget::resize(newSize.width, newSize.height);
        // A new size may come with a new top-left -- the top or the left
        // border dragged -- and ImGui reads a viewport's position back from
        // the platform only when a move is posted for it. Without one it
        // would go on believing the top-left is where it was, and
        // everything that maps a screen position into this window would
        // stay out by what was dragged, for good. A new size is reason
        // enough to ask it to look again; the asking itself waits until
        // the platform windows have been updated, which is where ImGui
        // clears such requests.
        m_platformPositionStale = true;
        windowResized.emit();
    }

    // Kept until the window has had its first frame: asked for before
    // then, the focus goes nowhere.
    if (m_activateRequested && !m_firstFrame) {
        if (GLFWwindow* handle = static_cast<GLFWwindow*>(platformHandle())) {
            ImGui::SetWindowFocus();
            glfwFocusWindow(handle);
            m_activateRequested = false;
        } else {
            requestPlatformFrames();
        }
    }

    // What the input pass of the next turn reads in place of asking
    // ImGui, which it cannot do with no window open.
    m_pointerOver = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem
                                           | ImGuiHoveredFlags_AllowWhenBlockedByPopup);

    relayoutIfNeeded();

    paint();

    ImGui::End();
    m_firstFrame = false;
}

void Window::focusPopup()
{
    // Not before ImGui has made the platform window, at the end of the
    // frame the popup was first painted in.
    auto* handle = static_cast<GLFWwindow*>(platformHandle());
    if (!handle) {
        requestPlatformFrames();
        return;
    }
    ImGui::SetWindowFocus();
    // Brought to the top and given the foreground: a popup opened from the
    // tray icon is one the user has just asked for, which Windows lets the
    // application bring forward.
    glfwFocusWindow(handle);
    m_activateRequested = false;
}

void Window::paint()
{
    ImDrawList* list = ImGui::GetWindowDrawList();
    // Where the window really is rather than the whole units m_screenPos
    // keeps: at a fractional display scale its corner can fall between
    // two, and drawn from the rounded one everything sits up to a pixel
    // off its window.
    const ImVec2 at = ImGui::GetWindowPos();
    const float density = m_viewport ? m_viewport->FramebufferScale.x : 1.0f;
    const PointF origin(at.x, at.y);
    const RectF clip(origin.x, origin.y, static_cast<float>(width()), static_cast<float>(height()));
    // Cut to that, and not to what Begin() cuts it to: its rectangle with
    // the far edges floored to whole units, which with the corner between
    // two lost the last row and column.
    list->PushClipRect(ImVec2(clip.x, clip.y), ImVec2(clip.right(), clip.bottom()), false);
    {
        Painter painter(list, origin, clip);
        painter.setDevicePixelRatio(density);
        // The glyphs this window's text is drawn from are baked at the
        // resolution it is shown at -- see FontManager::setPixelDensity.
        FontManager::instance().setPixelDensity(density);
        render(painter);
    }
    list->PopClipRect();
}

Widget* Window::targetForPress(const Point& mouse) const
{
    if (m_mouseGrab)
        return m_mouseGrab;
    return childAt(mouse);
}

void Window::processInput()
{
    const ImGuiIO& io = ImGui::GetIO();

    const bool mouseValid = ImGui::IsMousePosValid();
    const Point global(static_cast<int>(io.MousePos.x), static_cast<int>(io.MousePos.y));
    const Point mouse = global - m_screenPos;
    const bool hovered = mouseValid && m_pointerOver;

    // ---- presses ----
    const struct { ImGuiMouseButton im; MouseButton button; } buttons[] = {
        { ImGuiMouseButton_Left, MouseButton::Left },
        { ImGuiMouseButton_Right, MouseButton::Right },
        { ImGuiMouseButton_Middle, MouseButton::Middle },
    };

    // A popup takes the presses over itself. The main window takes every
    // other press ImGui hears of -- not asked of the pointer, which by the
    // frame that hears of the press may already be past the edge a drag
    // began on -- but none over a popup, which stands over it.
    const bool pressesHere =
        isPopup() ? m_pointerOver : !Application::instance().pointerOverPopup();
    for (const auto& b : buttons) {
        if (!ImGui::IsMouseClicked(b.im) || !mouseValid || !pressesHere)
            continue;

        Widget* target = targetForPress(mouse);
        MouseEvent e;
        e.globalPos = global;
        e.pos = target ? target->mapFromGlobal(global) : mouse;
        e.button = b.button;
        e.buttons = currentButtons();

        if (m_inputFilter && !m_mouseGrab) {
            const bool dbl = ImGui::IsMouseDoubleClicked(b.im);
            if (dbl ? m_inputFilter->filterDoubleClick(mouse, b.button)
                    : m_inputFilter->filterPress(mouse, global, b.button,
                                                 Application::instance().frameTimeMs())) {
                m_filterOwnsPress = true;
                continue;
            }
        }

        if (!target)
            continue;

        // A press into the window settles its focus itself: one still
        // asked for is dropped.
        m_activateRequested = false;

        m_pressWidget = target;
        m_pressButtons |= static_cast<int>(b.button);
        if (ImGui::IsMouseDoubleClicked(b.im))
            target->dispatchMouseDoubleClick(e);
        else
            target->dispatchMousePress(e);
    }

    // ---- releases ----
    for (const auto& b : buttons) {
        if (!ImGui::IsMouseReleased(b.im))
            continue;
        if (m_filterOwnsPress && m_inputFilter) {
            m_inputFilter->filterRelease(mouse, b.button);
            m_filterOwnsPress = false;
            continue;
        }
        if (!(m_pressButtons & static_cast<int>(b.button)) && !m_mouseGrab)
            continue;
        m_pressButtons &= ~static_cast<int>(b.button);
        Widget* target = m_mouseGrab ? m_mouseGrab : m_pressWidget;
        if (!target)
            continue;
        MouseEvent e;
        e.globalPos = global;
        e.pos = target->mapFromGlobal(global);
        e.button = b.button;
        e.buttons = currentButtons();
        target->dispatchMouseRelease(e);
        if (m_pressButtons == 0)
            m_pressWidget = nullptr;
    }

    // ---- moves ----
    const bool moved = mouseValid && (!m_hadMouse || mouse != m_lastMouse);
    if (mouseValid) {
        m_lastMouse = mouse;
        m_hadMouse = true;
    }
    Widget* dragTarget = m_mouseGrab ? m_mouseGrab : (m_pressButtons ? m_pressWidget : nullptr);
    if (m_inputFilter && moved && (m_filterOwnsPress || (!dragTarget && hovered))) {
        if (m_inputFilter->filterMove(mouse, global, currentButtons()))
            dragTarget = nullptr;
    }
    if (m_filterOwnsPress) {
        // The filter is running a drag; the widgets hear nothing.
    } else if (dragTarget) {
        if (moved) {
            MouseEvent e;
            e.globalPos = global;
            e.pos = dragTarget->mapFromGlobal(global);
            e.buttons = currentButtons();
            dragTarget->dispatchMouseMove(e);
        }
    } else {
        updateHover(mouse, hovered);
        if (moved && m_hoverWidget && hovered) {
            // Plain moves reach widgets that asked for them, up the chain.
            for (Widget* w = m_hoverWidget; w; w = w->parentWidget()) {
                if (w->hasMouseTracking()) {
                    MouseEvent e;
                    e.globalPos = global;
                    e.pos = w->mapFromGlobal(global);
                    e.buttons = 0;
                    w->dispatchMouseMove(e);
                    break;
                }
                if (w->isWindow())
                    break;
            }
        }
    }

    // ---- the wheel ----
    // To what is under the pointer, which passes it up to what scrolls.
    if ((io.MouseWheel != 0.0f || io.MouseWheelH != 0.0f) && hovered && !m_filterOwnsPress) {
        if (Widget* target = m_mouseGrab ? m_mouseGrab : childAt(mouse)) {
            WheelEvent e;
            e.pos = target->mapFromGlobal(global);
            e.deltaY = io.MouseWheel;
            e.deltaX = io.MouseWheelH;
            target->dispatchWheel(e);
        }
    }

    // ---- cursor ----
    if (hovered || dragTarget)
        applyCursor(mouse, hovered);
}

void Window::updateHover(const Point& mouse, bool inside)
{
    Widget* target = inside ? childAt(mouse) : nullptr;
    if (target == m_hoverWidget)
        return;

    std::vector<Widget*> chain;
    for (Widget* w = target; w; w = w->parentWidget()) {
        chain.push_back(w);
        if (w->isWindow())
            break;
    }
    std::reverse(chain.begin(), chain.end());

    // Leave the old ones that are not in the new chain, deepest first;
    // enter the new ones that were not in the old, outermost first.
    for (auto it = m_hoverChain.rbegin(); it != m_hoverChain.rend(); ++it) {
        if (std::find(chain.begin(), chain.end(), *it) == chain.end())
            (*it)->dispatchLeave();
    }
    for (Widget* w : chain) {
        if (std::find(m_hoverChain.begin(), m_hoverChain.end(), w) == m_hoverChain.end())
            w->dispatchEnter(w->mapFromGlobal(mouse + m_screenPos));
    }
    m_hoverChain = chain;
    m_hoverWidget = target;
}

void Window::applyCursor(const Point& mouse, bool inside)
{
    CursorShape shape = CursorShape::Arrow;
    CursorShape filtered = CursorShape::Arrow;
    if (m_inputFilter && (m_filterOwnsPress || (!m_mouseGrab && !m_pressButtons))
               && m_inputFilter->cursorAt(mouse, &filtered)) {
        shape = filtered;
    } else {
        Widget* w = m_mouseGrab ? m_mouseGrab : (m_pressButtons ? m_pressWidget : m_hoverWidget);
        for (; w; w = w->parentWidget()) {
            if (w->hasCursor()) {
                shape = w->cursor();
                // The hand says a click does something: not over what is
                // disabled.
                if (shape == CursorShape::PointingHand && !w->isEnabled())
                    shape = CursorShape::Arrow;
                break;
            }
            if (w->isWindow())
                break;
        }
    }
    if (inside || m_mouseGrab || m_pressButtons || m_filterOwnsPress)
        ImGui::SetMouseCursor(imguiCursor(shape));
}

} // namespace nibbler
