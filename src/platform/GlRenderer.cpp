// The OpenGL renderer for Linux -- see GlRenderer.h.
#include "GlRenderer.h"

#include "core/logging/LogCategories.h"

#include <imgui.h>
#include <backends/imgui_impl_opengl3.h>
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
// OpenGL 1.1 alone is called here -- the clear, the viewport and the icon
// textures -- which libGL exports itself; the backend loads the rest.
#include <GL/gl.h>

#include <vector>

namespace nibbler::GlRenderer {

namespace {

GLFWwindow* g_window = nullptr;
// Whether a frame went to a window on show since beginFrame().
bool g_reachedScreen = false;
std::string g_deviceName;
// Textures handed to destroyTexture(), deleted at the next beginFrame():
// the frame drawn last may have named them.
std::vector<GLuint> g_retired;
// The backend's own handler for a popup's frame, which the one below calls.
void (*g_backendRenderWindow)(ImGuiViewport*, void*) = nullptr;

// What the backend's shaders are written against: GLSL 1.30, which every
// context from OpenGL 3.0 on compiles, the compatibility context GLFW
// asks for by default included.
const char* const kGlslVersion = "#version 130";

// Only when it is not current already: a switch may flush the pipeline,
// and with the main window alone on show the context never changes.
void makeCurrent(GLFWwindow* window)
{
    if (glfwGetCurrentContext() != window)
        glfwMakeContextCurrent(window);
}

// A popup's frame, its context current: drawn by the backend, and counted
// as having reached a screen.
void renderWindow(ImGuiViewport* viewport, void* argument)
{
    g_reachedScreen = true;
    if (g_backendRenderWindow)
        g_backendRenderWindow(viewport, argument);
}

} // namespace

bool initialize(GLFWwindow* window)
{
    if (!window)
        return false;
    glfwMakeContextCurrent(window);
    if (!glfwGetCurrentContext()) {
        logCritical(lcApp) << "the main window has no OpenGL context";
        return false;
    }
    // The main window alone waits for the vertical blank: the popups are
    // swapped after it in the same frame, and each waiting too would cost a
    // frame per window open.
    glfwSwapInterval(1);
    if (!ImGui_ImplOpenGL3_Init(kGlslVersion)) {
        logCritical(lcApp) << "the OpenGL backend would not start";
        return false;
    }
    g_window = window;
    ImGuiPlatformIO& platform = ImGui::GetPlatformIO();
    g_backendRenderWindow = platform.Renderer_RenderWindow;
    if (g_backendRenderWindow)
        platform.Renderer_RenderWindow = renderWindow;

    const char* renderer = reinterpret_cast<const char*>(glGetString(GL_RENDERER));
    const char* version = reinterpret_cast<const char*>(glGetString(GL_VERSION));
    g_deviceName = renderer ? renderer : "";
    logInfo(lcApp) << "renderer: OpenGL" << (version ? version : "?") << "on"
                   << (renderer ? renderer : "?");
    return true;
}

void shutdown()
{
    if (!g_window)
        return;
    makeCurrent(g_window);
    if (!g_retired.empty())
        glDeleteTextures(static_cast<GLsizei>(g_retired.size()), g_retired.data());
    g_retired.clear();
    ImGui_ImplOpenGL3_Shutdown();
    g_window = nullptr;
    g_backendRenderWindow = nullptr;
    g_deviceName.clear();
}

void beginFrame(GLFWwindow* window)
{
    if (!g_window)
        return;
    makeCurrent(window ? window : g_window);
    if (!g_retired.empty()) {
        glDeleteTextures(static_cast<GLsizei>(g_retired.size()), g_retired.data());
        g_retired.clear();
    }
    g_reachedScreen = false;
    ImGui_ImplOpenGL3_NewFrame();
}

void renderMainWindow(ImDrawData* drawData)
{
    if (!g_window || !drawData)
        return;
    // Minimised, a window is on no screen and its swaps are shown nowhere.
    if (glfwGetWindowAttrib(g_window, GLFW_ICONIFIED))
        return;
    makeCurrent(g_window);
    int width = 0, height = 0;
    glfwGetFramebufferSize(g_window, &width, &height);
    if (width <= 0 || height <= 0)
        return;
    glViewport(0, 0, width, height);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    ImGui_ImplOpenGL3_RenderDrawData(drawData);
    glfwSwapBuffers(g_window);
    g_reachedScreen = true;
}

void finishFrame()
{
}

bool presentedLastFrame()
{
    return g_reachedScreen;
}

void setTransparentBackground(void* platformHandle, bool transparent)
{
    (void)platformHandle;
    (void)transparent;
}

bool subpixelTextAvailable()
{
    return false;
}

void subpixelText(const ImDrawList* list, const ImDrawCmd* command)
{
    (void)list;
    (void)command;
}

void greyText(const ImDrawList* list, const ImDrawCmd* command)
{
    (void)list;
    (void)command;
}

uint64_t createTexture(const unsigned char* rgba, int width, int height)
{
    if (!g_window || !rgba || width <= 0 || height <= 0)
        return 0;
    // The icon cache uploads between frames as well as in one, where a
    // popup's context may still be current; the textures are shared.
    makeCurrent(g_window);
    GLuint texture = 0;
    glGenTextures(1, &texture);
    if (!texture)
        return 0;
    GLint previous = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &previous);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    // An icon is drawn alone, not from an atlas: its edge must not sample
    // the border colour. GL_CLAMP_TO_EDGE is OpenGL 1.2's, by its number.
    constexpr GLint kClampToEdge = 0x812F;
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, kClampToEdge);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, kClampToEdge);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(previous));
    return static_cast<uint64_t>(texture);
}

void destroyTexture(uint64_t texture)
{
    if (!texture)
        return;
    if (!g_window)
        return; // the context, and every texture in it, went with shutdown()
    g_retired.push_back(static_cast<GLuint>(texture));
}

std::string deviceName()
{
    return g_deviceName;
}

} // namespace nibbler::GlRenderer
