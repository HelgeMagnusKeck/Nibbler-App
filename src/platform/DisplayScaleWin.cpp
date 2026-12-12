// Windows' display scaling, followed -- see DisplayScale.h.
#include "DisplayScale.h"

#include "ui/ScreenMap.h"

#include <imgui.h>
#include <imgui_internal.h>
#include <backends/imgui_impl_glfw.h>
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <vector>

namespace nibbler::DisplayScale {

namespace {

GLFWwindow* g_mainWindow = nullptr;
ScreenMap g_map;

// The backend's own handlers, which do the talking to GLFW; the ones
// installed in their place convert on the way through.
ImVec2 (*g_backendGetWindowPos)(ImGuiViewport*) = nullptr;
void (*g_backendSetWindowPos)(ImGuiViewport*, ImVec2) = nullptr;
ImVec2 (*g_backendGetWindowSize)(ImGuiViewport*) = nullptr;
void (*g_backendSetWindowSize)(ImGuiViewport*, ImVec2) = nullptr;
void (*g_backendCreateWindow)(ImGuiViewport*) = nullptr;

GLFWwindow* windowOf(ImGuiViewport* viewport)
{
    return static_cast<GLFWwindow*>(viewport->PlatformHandle);
}

// A length in native pixels, in logical units -- nudged up by as little as
// it takes for (int)(size * scale), truncated, to get every one of those
// pixels back. 2560 / 1.5 times 1.5 comes out at 2559.9998 otherwise, and a
// window sized from it would come out a pixel narrow.
float logicalLength(int native, float scale)
{
    float logical = static_cast<float>(native) / scale;
    while (static_cast<int>(logical * scale) < native)
        logical = std::nextafter(logical, FLT_MAX);
    return logical;
}

// And back, truncated the same way, so that a size read and set again
// leaves the window exactly as large as it was.
int nativeLength(float logical, float scale)
{
    return std::max(1, static_cast<int>(logical * scale));
}

ImVec2 toImVec(const PointF& point)
{
    return ImVec2(point.x, point.y);
}

// ---------------------------------------------------------------------
// The backend's viewport handlers, converting

ImVec2 getWindowPos(ImGuiViewport* viewport)
{
    const ImVec2 native = g_backendGetWindowPos(viewport);
    return toImVec(g_map.toLogical(PointF(native.x, native.y)));
}

void setWindowPos(ImGuiViewport* viewport, ImVec2 pos)
{
    const PointF native = g_map.toNative(PointF(pos.x, pos.y));
    g_backendSetWindowPos(viewport, ImVec2(std::round(native.x), std::round(native.y)));
}

ImVec2 getWindowSize(ImGuiViewport* viewport)
{
    const ImVec2 native = g_backendGetWindowSize(viewport);
    const float scale = scaleOf(windowOf(viewport));
    return ImVec2(logicalLength(static_cast<int>(native.x), scale),
                  logicalLength(static_cast<int>(native.y), scale));
}

void setWindowSize(ImGuiViewport* viewport, ImVec2 size)
{
    const float scale = scaleOf(windowOf(viewport));
    g_backendSetWindowSize(viewport, ImVec2(static_cast<float>(nativeLength(size.x, scale)),
                                            static_cast<float>(nativeLength(size.y, scale))));
}

// Exactly the monitor's scale, never the nudged ratio of two sizes: ImGui
// bakes the glyphs at this density and keys them by it, so a value that
// moved with the window's size would bake the fonts again at every step.
ImVec2 getWindowFramebufferScale(ImGuiViewport* viewport)
{
    const float scale = scaleOf(windowOf(viewport));
    return ImVec2(scale, scale);
}

// The mouse, as GLFW reports it for one window: in that window's native
// pixels. The backend adds the window's native position to make it
// absolute, which is the space ScreenMap converts from; so the position
// is made absolute here, converted, and handed on less that same offset.
void cursorPosCallback(GLFWwindow* window, double x, double y)
{
    int windowX = 0, windowY = 0;
    glfwGetWindowPos(window, &windowX, &windowY);
    const PointF logical = g_map.toLogical(
        PointF(static_cast<float>(x + windowX), static_cast<float>(y + windowY)));
    ImGui_ImplGlfw_CursorPosCallback(window, static_cast<double>(logical.x) - windowX,
                                     static_cast<double>(logical.y) - windowY);
}

// A platform window the backend makes for a viewport of its own -- a popup's
// -- with its own handlers on it, the cursor's among them: that one has to
// convert as the main window's does, or the pointer over the popup would be
// read in native pixels while everything else is in logical units.
void createWindow(ImGuiViewport* viewport)
{
    g_backendCreateWindow(viewport);
    if (GLFWwindow* window = windowOf(viewport))
        glfwSetCursorPosCallback(window, cursorPosCallback);
}

} // namespace

void install(GLFWwindow* mainWindow)
{
    g_mainWindow = mainWindow;
    refreshMonitors();

    ImGuiPlatformIO& platform = ImGui::GetPlatformIO();
    g_backendGetWindowPos = platform.Platform_GetWindowPos;
    g_backendSetWindowPos = platform.Platform_SetWindowPos;
    g_backendGetWindowSize = platform.Platform_GetWindowSize;
    g_backendSetWindowSize = platform.Platform_SetWindowSize;
    platform.Platform_GetWindowPos = getWindowPos;
    platform.Platform_SetWindowPos = setWindowPos;
    platform.Platform_GetWindowSize = getWindowSize;
    platform.Platform_SetWindowSize = setWindowSize;
    platform.Platform_GetWindowFramebufferScale = getWindowFramebufferScale;
    g_backendCreateWindow = platform.Platform_CreateWindow;
    platform.Platform_CreateWindow = createWindow;

    // In place of the backend's callback, which calls it in turn.
    glfwSetCursorPosCallback(mainWindow, cursorPosCallback);
}

void afterBackendNewFrame(unsigned int firstEventId)
{
    if (!g_mainWindow)
        return;
    refreshMonitors();

    // The main viewport. Left as it is while minimised, when GLFW reports
    // a size of nothing.
    ImGuiIO& io = ImGui::GetIO();
    int width = 0, height = 0;
    glfwGetWindowSize(g_mainWindow, &width, &height);
    const float scale = scaleOf(g_mainWindow);
    if (width > 0 && height > 0)
        io.DisplaySize = ImVec2(logicalLength(width, scale), logicalLength(height, scale));
    io.DisplayFramebufferScale = ImVec2(scale, scale);

    // The monitors, made again from the map rather than converted where
    // they stand: the backend keeps last frame's list -- already logical
    // -- whenever GLFW reports none.
    if (!g_map.monitors().empty()) {
        ImVector<ImGuiPlatformMonitor>& monitors = ImGui::GetPlatformIO().Monitors;
        monitors.resize(0);
        for (const ScreenMap::Monitor& monitor : g_map.monitors()) {
            const RectF whole = ScreenMap::logicalRect(monitor);
            const RectF work = ScreenMap::logicalWorkRect(monitor);
            ImGuiPlatformMonitor entry;
            entry.MainPos = ImVec2(whole.x, whole.y);
            entry.MainSize = ImVec2(whole.width, whole.height);
            entry.WorkPos = ImVec2(work.x, work.y);
            entry.WorkSize = ImVec2(work.width, work.height);
            entry.DpiScale = monitor.scale;
            entry.PlatformHandle = const_cast<void*>(monitor.handle);
            monitors.push_back(entry);
        }
    }

    // The backend asks GLFW where the mouse is while one of our windows
    // has the focus and none has the pointer, and queues that position
    // as it got it: absolute, native.
    for (ImGuiInputEvent& event : GImGui->InputEventsQueue) {
        if (event.EventId < firstEventId || event.Type != ImGuiInputEventType_MousePos
            || event.MousePos.PosX == -FLT_MAX)
            continue;
        const PointF logical = g_map.toLogical(PointF(event.MousePos.PosX, event.MousePos.PosY));
        event.MousePos.PosX = logical.x;
        event.MousePos.PosY = logical.y;
    }
}

void refreshMonitors()
{
    int count = 0;
    GLFWmonitor** monitors = glfwGetMonitors(&count);
    std::vector<ScreenMap::Monitor> list;
    list.reserve(static_cast<size_t>(std::max(0, count)));
    for (int i = 0; i < count; ++i) {
        const GLFWvidmode* mode = glfwGetVideoMode(monitors[i]);
        if (!mode || mode->width <= 0 || mode->height <= 0)
            continue;
        int x = 0, y = 0;
        glfwGetMonitorPos(monitors[i], &x, &y);
        ScreenMap::Monitor monitor;
        monitor.native = RectF(static_cast<float>(x), static_cast<float>(y),
                               static_cast<float>(mode->width), static_cast<float>(mode->height));
        int wx = 0, wy = 0, ww = 0, wh = 0;
        glfwGetMonitorWorkarea(monitors[i], &wx, &wy, &ww, &wh);
        monitor.nativeWork = (ww > 0 && wh > 0)
            ? RectF(static_cast<float>(wx), static_cast<float>(wy), static_cast<float>(ww),
                    static_cast<float>(wh))
            : monitor.native;
        float sx = 1.0f, sy = 1.0f;
        glfwGetMonitorContentScale(monitors[i], &sx, &sy);
        monitor.scale = sx;
        monitor.handle = monitors[i];
        list.push_back(monitor);
    }
    g_map.setMonitors(std::move(list));
}

float scaleOf(GLFWwindow* window)
{
    if (!window)
        return 1.0f;
    float x = 1.0f, y = 1.0f;
    glfwGetWindowContentScale(window, &x, &y);
    return x > 0.0f ? x : 1.0f;
}

Point toNative(const Point& logical)
{
    const PointF native = g_map.toNative(PointF(logical));
    return Point(static_cast<int>(std::lround(native.x)), static_cast<int>(std::lround(native.y)));
}

PointF toLogical(const PointF& native)
{
    return g_map.toLogical(native);
}

float scaleAtNative(const PointF& native)
{
    return g_map.scaleAtNative(native);
}

Size toNative(const Size& logical, GLFWwindow* window)
{
    const float scale = scaleOf(window);
    return Size(nativeLength(static_cast<float>(logical.width), scale),
                nativeLength(static_cast<float>(logical.height), scale));
}

} // namespace nibbler::DisplayScale
