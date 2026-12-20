#include "Application.h"

#include "Font.h"
#include "Widget.h"
#include "Window.h"
#include "core/MainThread.h"
#include "core/Timer.h"
#include "core/logging/LogCategories.h"

#include <imgui.h>
#include <imgui_internal.h>
#include <backends/imgui_impl_glfw.h>
#include "icons/IconEngine.h"
#include "platform/Renderer.h"
#include "platform/NativeWindow.h"
#ifdef _WIN32
#include "platform/NativeWindowWin.h"
#else
#include "platform/NativeAppIconLinux.h"
#endif
#include "platform/DisplayScale.h"
#include "ui/ScreenMap.h"
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdlib>
#include <utility>
#include <vector>

namespace nibbler {

Application* Application::s_instance = nullptr;

namespace {

// The whole logical units inside a rectangle that, at a fractional scale,
// need not start or end on one -- so a window fitted to a screen's work
// area is never a fraction past its edge.
Rect wholeUnitsWithin(const RectF& rect)
{
    const int left = static_cast<int>(std::ceil(rect.x - 0.001f));
    const int top = static_cast<int>(std::ceil(rect.y - 0.001f));
    const int right = static_cast<int>(std::floor(rect.right() + 0.001f));
    const int bottom = static_cast<int>(std::floor(rect.bottom() + 0.001f));
    return Rect(left, top, std::max(0, right - left), std::max(0, bottom - top));
}

void glfwErrorCallback(int error, const char* description)
{
    logWarning(lcUi) << "GLFW error" << error << ":" << description;
}

// The monitors, read again when one is attached or detached or the main
// window's scale changes: the screens are computed from them. The
// backend's monitor callback stays in the chain: it is what refreshes
// ImGui's own monitor list.
GLFWmonitorfun s_previousMonitorCallback = nullptr;
void monitorCallback(GLFWmonitor* monitor, int event)
{
    if (s_previousMonitorCallback)
        s_previousMonitorCallback(monitor, event);
    DisplayScale::refreshMonitors();
}

void contentScaleCallback(GLFWwindow*, float, float)
{
    DisplayScale::refreshMonitors();
}

// A frame for Windows' asking: GLFW calls this as the window is to paint
// (WM_PAINT) -- part of it uncovered, or a step of a resize run by Windows'
// own modal loop, inside which glfwWaitEvents does not return until the
// mouse is let go and the ordinary turn of the loop cannot draw.
//
// Drawing only, never pumping: this is called from inside GLFW's own
// event handling, and asking it to process events again from there is
// not something it supports.
void windowRefreshCallback(GLFWwindow*)
{
    if (Application* app = Application::instanceOrNull())
        app->renderFrame();
}

// A frame for each step of a resize Windows is running. Its modal loop
// holds glfwWaitEvents until the mouse is let go, but each size step
// reaches here (WM_SIZE), and a frame built now is drawn at the size the
// window has now -- rather than the window resizing around the last frame,
// the widgets at their old sizes, and everything snapping into place on
// release.
void framebufferSizeCallback(GLFWwindow*, int, int)
{
    if (Application* app = Application::instanceOrNull())
        app->renderFrame();
}

// The backend's own way of showing a platform window, which the hook
// below calls on.
void (*s_backendShowWindow)(ImGuiViewport*) = nullptr;

// A popup's platform window, shown by ImGui as it is made -- before any
// frame has been drawn into it, so Windows would composite it white or
// black for a frame. Cloaked first, as the main window comes up
// (Window::framePresented() uncloaks it), and given its look: rounded
// corners and the system's border, as Windows 11 draws its flyouts.
void showWindowHook(ImGuiViewport* viewport)
{
    if (Application* app = Application::instanceOrNull()) {
        if (Window* popup = app->popupFor(viewport)) {
            NativeWindow::setCloaked(popup, true);
            NativeWindow::initPopup(popup);
            popup->platformWindowShown();
        }
    }
    if (s_backendShowWindow)
        s_backendShowWindow(viewport);
}

// The main window, with ImGui's GLFW backend and the renderer started in it;
// null, and nothing of either left, where one of them would not start.
GLFWwindow* openMainWindow(const std::string& title, const Size& size)
{
#ifdef _WIN32
    // No client API: Direct3D draws into a swap chain of its own
    // (D3D11Renderer), and GLFW is left to do nothing but carry the window.
    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
#else
    // The window's class names its desktop entry (nibbler-app.desktop,
    // StartupWMClass), so the dock shows the entry's name and icon for it;
    // the hint holds for the popups GLFW creates after it as well.
    glfwWindowHintString(GLFW_X11_CLASS_NAME, "nibbler-app");
    glfwWindowHintString(GLFW_X11_INSTANCE_NAME, "nibbler-app");
#endif
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    // Frameless: the application draws its own title bar (MainWindow), and
    // NativeWindow keeps it a normal application window to the shell.
    glfwWindowHint(GLFW_DECORATED, GLFW_FALSE);
    glfwWindowHint(GLFW_SCALE_TO_MONITOR, GLFW_TRUE);

    GLFWwindow* window = glfwCreateWindow(size.width, size.height, title.c_str(), nullptr, nullptr);
    if (!window) {
        logWarning(lcApp) << "could not create the main window";
        return nullptr;
    }

#ifdef _WIN32
    // InitForOther: the window carries no GLFW context for the backend to
    // make current and swap.
    ImGui_ImplGlfw_InitForOther(window, true);
#else
    // OpenGL (GlRenderer): the backend makes each popup's window with a
    // context that shares the main window's, and makes it current and swaps
    // it as it draws.
    ImGui_ImplGlfw_InitForOpenGL(window, true);
    // The window's icon, for the dock and the window switcher: no
    // executable carries one here, so the mark is drawn at the sizes they
    // ask for, on its backplate as the launcher's icon has it.
    {
        std::vector<NibblerLinux::IconPixels> icons;
        for (const int size : { 16, 24, 32, 48, 64, 128, 256 })
            icons.push_back(NibblerLinux::applicationIconOnPlate(size));
        std::vector<GLFWimage> images;
        for (NibblerLinux::IconPixels& icon : icons)
            images.push_back(GLFWimage { icon.width, icon.height, icon.rgba.data() });
        glfwSetWindowIcon(window, static_cast<int>(images.size()), images.data());
    }
#endif
    // Logical units from here on: see DisplayScale.h.
    DisplayScale::install(window);
    ImGuiPlatformIO& io = ImGui::GetPlatformIO();
    s_backendShowWindow = io.Platform_ShowWindow;
    io.Platform_ShowWindow = showWindowHook;
    if (Renderer::initialize(window))
        return window;

    // What the renderer put on ImGui's platform interface goes too: the
    // backend's shutdown does not take its window handlers off.
    ImGuiPlatformIO& platformIo = ImGui::GetPlatformIO();
    platformIo.Renderer_CreateWindow = nullptr;
    platformIo.Renderer_DestroyWindow = nullptr;
    platformIo.Renderer_SetWindowSize = nullptr;
    platformIo.Renderer_RenderWindow = nullptr;
    platformIo.Renderer_SwapBuffers = nullptr;
    ImGui_ImplGlfw_Shutdown();
    glfwDestroyWindow(window);
    return nullptr;
}

} // namespace

Application::Application(const std::string& title, const Size& initialSize)
{
    assert(!s_instance);
    s_instance = this;

    glfwSetErrorCallback(glfwErrorCallback);
    if (!glfwInit()) {
        logCritical(lcApp) << "GLFW failed to initialise";
        std::abort();
    }
#ifdef _WIN32
    // The loop's waits are only as fine as the system timer.
    NativeWindow::beginFineTimer();
#endif

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_ViewportsEnable;
    io.ConfigViewportsNoAutoMerge = true;
    io.ConfigViewportsNoTaskBarIcon = true;
    io.ConfigViewportsNoDecoration = true;
    io.ConfigViewportsNoDefaultParent = true;
    io.ConfigInputTrickleEventQueue = true;
    io.MouseDoubleClickTime = 0.4f;
    io.MouseDragThreshold = 4.0f;

    ImGuiStyle& style = ImGui::GetStyle();
    style.WindowPadding = ImVec2(0, 0);
    style.WindowBorderSize = 0.0f;
    style.WindowRounding = 0.0f;
    style.WindowMinSize = ImVec2(1, 1);
    style.AntiAliasedLines = true;
    style.AntiAliasedFill = true;
    style.CircleTessellationMaxError = 0.15f;
    style.CurveTessellationMaxError = 0.5f;

    m_glfwWindow = openMainWindow(title, initialSize);
    if (!m_glfwWindow) {
        logCritical(lcApp) << "no renderer; giving up";
        std::abort();
    }

    // After the backend has installed its callbacks, so its monitor
    // callback is the one chained to.
    s_previousMonitorCallback = glfwSetMonitorCallback(monitorCallback);
    glfwSetWindowContentScaleCallback(m_glfwWindow, contentScaleCallback);
    // The backend leaves these alone, so there is nothing to chain to.
    glfwSetWindowRefreshCallback(m_glfwWindow, windowRefreshCallback);
    glfwSetFramebufferSizeCallback(m_glfwWindow, framebufferSizeCallback);

    FontManager::instance().initialize();

    // Posts from other threads wake the loop.
    MainThread::setWakeHandler([] { glfwPostEmptyEvent(); });
}

Application::~Application()
{
    MainThread::setWakeHandler(nullptr);
    // Before the renderer goes: the cache holds GPU textures made
    // through it, and nothing else ever released them.
    IconEngine::clearCache();
    Renderer::shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    // The faces lived in the context's atlas, and their files were read
    // until it went.
    FontManager::instance().shutdown();
    glfwDestroyWindow(m_glfwWindow);
    glfwTerminate();
#ifdef _WIN32
    NativeWindow::endFineTimer();
#endif
    s_instance = nullptr;
}

Application& Application::instance()
{
    assert(s_instance);
    return *s_instance;
}

Application* Application::instanceOrNull()
{
    return s_instance;
}

void Application::setMainWindow(Window* window)
{
    m_mainWindow = window;
}

void Application::addPopup(Window* window)
{
    if (window && std::find(m_popups.begin(), m_popups.end(), window) == m_popups.end())
        m_popups.push_back(window);
}

void Application::removePopup(Window* window)
{
    m_popups.erase(std::remove(m_popups.begin(), m_popups.end(), window), m_popups.end());
}

bool Application::pointerOverPopup() const
{
    for (const Window* popup : m_popups)
        if (popup->pointerOver())
            return true;
    return false;
}

Window* Application::popupFor(const void* viewport) const
{
    for (Window* popup : m_popups)
        if (popup->ownsViewport(static_cast<const ImGuiViewport*>(viewport)))
            return popup;
    return nullptr;
}

// ---------------------------------------------------------------------
// The loop
// ---------------------------------------------------------------------

double Application::nowMs() const
{
    return glfwGetTime() * 1000.0;
}

int Application::exec()
{
    while (!m_quit && !glfwWindowShouldClose(m_glfwWindow))
        processFrame(true);
    return m_exitCode;
}

void Application::quit(int code)
{
    m_exitCode = code;
    m_quit = true;
    glfwPostEmptyEvent();
}

void Application::processFrame(bool wait)
{
    // Wait for something to do: input, a post, a timer, or a widget that
    // asked for a frame -- the frames due held back while the
    // last one reached no screen (frameHoldMs()).
    const double holdMs = frameHoldMs();
    const bool framesDue = m_framesRequested > 0;
    const bool waited = wait && (!framesDue || holdMs > 0);
    if (waited) {
        double deadline = Timer::nextDeadlineMs();
        // Held: woken when they may be built, or before that for a timer --
        // in whole milliseconds, rounded up as the timers' are: Windows waits
        // in those, and the last fraction of a hold waited for as none spun
        // the loop through it.
        if (framesDue) {
            const double heldMs = std::ceil(holdMs);
            deadline = deadline < 0 ? heldMs : std::min(deadline, heldMs);
        }
        if (deadline < 0) {
            glfwWaitEvents();
        } else if (deadline > 0.5) {
            glfwWaitEventsTimeout(deadline / 1000.0);
        } else {
            glfwPollEvents();
        }
    } else {
        glfwPollEvents();
    }

    if (glfwWindowShouldClose(m_glfwWindow) && m_mainWindow && m_mainWindow->isWindowVisible()) {
        // The OS close button: the main window decides.
        glfwSetWindowShouldClose(m_glfwWindow, GLFW_FALSE);
        if (m_mainWindow->close())
            quit(0);
    }

    // What woke a wait may bring nothing to show; see renderFrame().
    m_buildOnlyIfWanted = waited;
    renderFrame();
}

void Application::requestRepaint()
{
    m_framesRequested = std::max(m_framesRequested, m_windowPainted ? 2 : 1);
}

bool Application::frameWanted() const
{
    // Input, the focus included: every callback the GLFW backend installs
    // queues an event for the frame to take.
    if (GImGui && GImGui->InputEventsQueue.Size > 0)
        return true;
    // The platform window moved, resized or asked to close by the system,
    // which the frame reads back.
    for (const ImGuiViewport* viewport : ImGui::GetPlatformIO().Viewports) {
        if (viewport->PlatformRequestMove || viewport->PlatformRequestResize
            || viewport->PlatformRequestClose)
            return true;
    }
    // Frames asked for, once any hold is over.
    return m_framesRequested > 0 && frameHoldMs() <= 0;
}

double Application::frameHoldMs() const
{
    if (!m_lastFrameUnseen)
        return 0;
    return std::max(0.0, m_lastFrameStartMs + kUnseenFrameIntervalMs - nowMs());
}

void Application::renderFrame()
{
    // Only processFrame() sets it, for the call it makes next.
    const bool onlyIfWanted = std::exchange(m_buildOnlyIfWanted, false);

    // Asked for a frame from inside one -- the window system calling the
    // refresh callback while a frame is being built. The one in flight is
    // about to draw this state anyway.
    if (m_inFrame)
        return;
    // Or from inside ImGui bringing the platform windows up to date: a
    // resize is reported from within the call, and ImGui is part way
    // through it. The next frame draws it.
    if (m_updatingPlatformWindows) {
        requestFrame();
        return;
    }

    m_frameTimeMs = nowMs();
    MainThread::drain();
    Timer::tick();

    // A turn the loop waited for that brought nothing to show -- a timer
    // that changed nothing drawn -- builds no frame: one presented would
    // change nothing.
    // Whatever changes something drawn asks for one (Widget::update()).
    if (onlyIfWanted && !frameWanted())
        return;

    beginFrame();

    // Input before the windows paint: the main window's, then the popups'.
    // A copy of the list, as a handler may make or destroy a popup.
    const std::vector<Window*> popups = m_popups;
    if (m_mainWindow)
        m_mainWindow->frameInput();
    for (Window* popup : popups)
        if (std::find(m_popups.begin(), m_popups.end(), popup) != m_popups.end())
            popup->frameInput();
    // From here on a repaint asked for is the next frame's to show.
    m_windowPainted = true;
    if (m_mainWindow)
        m_mainWindow->frame();
    for (Window* popup : popups)
        if (std::find(m_popups.begin(), m_popups.end(), popup) != m_popups.end())
            popup->frame();

    endFrame();

    // A frame that reached no screen holds the next (frameHoldMs()); the
    // renderer says whether it did.
    m_lastFrameUnseen = !Renderer::presentedLastFrame();
    m_lastFrameStartMs = m_frameTimeMs;

    if (m_framesRequested > 0)
        --m_framesRequested;
    m_windowPainted = false;
    if (Timer::nextDeadlineMs() == 0)
        m_framesRequested = std::max(m_framesRequested, 1);
}

void Application::beginFrame()
{
    m_inFrame = true;

    Renderer::beginFrame(m_glfwWindow);
    const unsigned int firstBackendEvent = GImGui->InputEventsNextEventId;
    ImGui_ImplGlfw_NewFrame();
    DisplayScale::afterBackendNewFrame(firstBackendEvent);

    // GLFW leaves a sleeping display out of its monitor list, so on a
    // locked screen (or a headless machine) the backend hands ImGui an
    // empty one and ImGui asserts. Stand in with the fallback screen the
    // rest of the toolkit already uses; the list is refilled on the next
    // monitor change.
    ImGuiPlatformIO& platform = ImGui::GetPlatformIO();
    if (platform.Monitors.Size == 0) {
        const Screen screen = primaryScreen();
        ImGuiPlatformMonitor monitor;
        monitor.MainPos = ImVec2(static_cast<float>(screen.geometry.x), static_cast<float>(screen.geometry.y));
        monitor.MainSize = ImVec2(static_cast<float>(screen.geometry.width), static_cast<float>(screen.geometry.height));
        monitor.WorkPos = ImVec2(static_cast<float>(screen.availableGeometry.x),
                                 static_cast<float>(screen.availableGeometry.y));
        monitor.WorkSize = ImVec2(static_cast<float>(screen.availableGeometry.width),
                                  static_cast<float>(screen.availableGeometry.height));
        monitor.DpiScale = screen.devicePixelRatio;
        platform.Monitors.push_back(monitor);
    }

    ImGui::NewFrame();

    // The mouse keeps the frames coming for a moment so hover and press
    // states settle. The keyboard drives nothing here.
    const ImGuiIO& io = ImGui::GetIO();
    if (io.MouseDelta.x != 0 || io.MouseDelta.y != 0 || ImGui::IsAnyMouseDown()
        || ImGui::IsMouseReleased(ImGuiMouseButton_Left)
        || ImGui::IsMouseReleased(ImGuiMouseButton_Right))
        m_framesRequested = std::max(m_framesRequested, 2);
}

void Application::endFrame()
{
    m_inFrame = false;

    ImGui::Render();

    // Only a main window on show: one put away -- the application in the
    // tray, a popup open -- would have its frame presented to a window the
    // compositor never takes it up from, and the loop would wait out
    // finishFrame()'s limit for it on every frame the popup draws.
    if (m_mainWindow && m_mainWindow->isWindowVisible()) {
        Renderer::renderMainWindow(ImGui::GetDrawData());
        // The main window is held cloaked until frames are on it.
        m_mainWindow->framePresented();
    }

    m_updatingPlatformWindows = true;
    ImGui::UpdatePlatformWindows();
    ImGui::RenderPlatformWindowsDefault();
    m_updatingPlatformWindows = false;

    // The popups are held cloaked until frames are on them, as the main
    // window is.
    for (Window* popup : m_popups)
        if (popup->isWindowVisible())
            popup->framePresented();

    // With the window presented: the renderer paces the loop by waiting for
    // its frame to be taken up, so the next frame begins just after a
    // vertical blank.
    Renderer::finishFrame();

    // After the update, never before: it is where ImGui clears the
    // requests, so a window that wants its position read back from the
    // platform has to ask now to be heard at the next frame.
    if (m_mainWindow)
        m_mainWindow->flushPlatformPositionRefresh();
}

// ---------------------------------------------------------------------
// Screens
// ---------------------------------------------------------------------

std::vector<Screen> Application::screens() const
{
    std::vector<Screen> out;
    int count = 0;
    GLFWmonitor** monitors = glfwGetMonitors(&count);
    GLFWmonitor* primary = glfwGetPrimaryMonitor();
    for (int i = 0; i < count; ++i) {
        Screen screen;
        int x = 0, y = 0;
        glfwGetMonitorPos(monitors[i], &x, &y);
        const GLFWvidmode* mode = glfwGetVideoMode(monitors[i]);
        int w = mode ? mode->width : 0;
        int h = mode ? mode->height : 0;
        int wx = 0, wy = 0, ww = 0, wh = 0;
        glfwGetMonitorWorkarea(monitors[i], &wx, &wy, &ww, &wh);
        float sx = 1.0f, sy = 1.0f;
        glfwGetMonitorContentScale(monitors[i], &sx, &sy);
        // Logical units, as everything else gets from DisplayScale: the
        // monitor at its own scale from its native corner.
        ScreenMap::Monitor native;
        native.native = RectF(static_cast<float>(x), static_cast<float>(y), static_cast<float>(w),
                              static_cast<float>(h));
        native.nativeWork = ww > 0 && wh > 0
            ? RectF(static_cast<float>(wx), static_cast<float>(wy), static_cast<float>(ww),
                    static_cast<float>(wh))
            : native.native;
        native.scale = sx;
        screen.geometry = wholeUnitsWithin(ScreenMap::logicalRect(native));
        screen.availableGeometry = wholeUnitsWithin(ScreenMap::logicalWorkRect(native));
        screen.devicePixelRatio = sx;
        screen.primary = monitors[i] == primary;
        out.push_back(screen);
    }
    if (out.empty()) {
        Screen screen;
        screen.geometry = Rect(0, 0, 1920, 1080);
        screen.availableGeometry = screen.geometry;
        screen.primary = true;
        out.push_back(screen);
    }
    return out;
}

Screen Application::primaryScreen() const
{
    for (const Screen& s : screens())
        if (s.primary)
            return s;
    return screens().front();
}

Screen Application::screenAt(const Point& screenPos) const
{
    const std::vector<Screen> all = screens();
    for (const Screen& s : all)
        if (s.geometry.contains(screenPos))
            return s;
    // The nearest, by distance to the rectangle.
    const Screen* best = &all.front();
    long long bestDistance = -1;
    for (const Screen& s : all) {
        const int dx = std::max({ s.geometry.x - screenPos.x, 0, screenPos.x - s.geometry.right() });
        const int dy = std::max({ s.geometry.y - screenPos.y, 0, screenPos.y - s.geometry.bottom() });
        const long long d = static_cast<long long>(dx) * dx + static_cast<long long>(dy) * dy;
        if (bestDistance < 0 || d < bestDistance) {
            bestDistance = d;
            best = &s;
        }
    }
    return *best;
}

// ---------------------------------------------------------------------
// Lifetime
// ---------------------------------------------------------------------

void Application::widgetDestroyed(Widget* widget)
{
    if (m_mainWindow)
        m_mainWindow->forgetWidget(widget);
    for (Window* popup : m_popups)
        popup->forgetWidget(widget);
}

void Application::widgetHidden(Widget* widget)
{
    if (m_mainWindow)
        m_mainWindow->forgetHidden(widget);
    for (Window* popup : m_popups)
        popup->forgetHidden(widget);
}

} // namespace nibbler
