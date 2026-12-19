#pragma once

#include <cstdint>
#include <string>

struct GLFWwindow;
struct ImDrawData;
struct ImDrawList;
struct ImDrawCmd;

// The OpenGL renderer: Linux's counterpart of D3D11Renderer, with the same
// functions, which Renderer.h names for the platform it is built for.
//
// ImGui's OpenGL 3 backend draws the lists, and its GLFW backend makes,
// swaps and destroys the popups' windows, each with a context of its own
// that shares the main window's textures and programs. The main window
// swaps at the display's pace (a swap interval of one), which is what
// paces the loop.
//
// What Windows has and this does not: no material behind the windows --
// X11 has no Mica or acrylic, so every window is cleared opaque and
// setTransparentBackground() keeps nothing -- and no subpixel text: the
// glyphs are greyscale, which is how GNOME smooths its own text unless
// asked otherwise.
namespace nibbler::GlRenderer {

// Makes the main window's context current, loads the backend and starts
// it. The window must have been created with an OpenGL context. False
// where it has none or the backend would not start: the caller's cue to
// give up.
bool initialize(GLFWwindow* window);
void shutdown();

// Called once per frame before anything is drawn: the main context current
// again (a popup's was last), and the backend's frame started.
void beginFrame(GLFWwindow* window);

// Draws the main window's frame and swaps it. The popups are
// ImGui::RenderPlatformWindowsDefault's business, through the backends.
void renderMainWindow(ImDrawData* drawData);

// Nothing to wait for here: the main window's swap waited for the vertical
// blank already.
void finishFrame();

// Whether the frame last drawn went to a window on show -- the main one,
// not minimised, or a popup. X11 does not say whether a window is covered.
bool presentedLastFrame();

// Kept for the interface: X11 composites nothing behind the windows here.
void setTransparentBackground(void* platformHandle, bool transparent);

// False: the text is greyscale here (see above), and the two callbacks
// below are never added (Painter::beginText()); they do nothing.
bool subpixelTextAvailable();
void subpixelText(const ImDrawList* list, const ImDrawCmd* command);
void greyText(const ImDrawList* list, const ImDrawCmd* command);

// An RGBA8 texture for the icon cache: its OpenGL name, as ImGui's OpenGL
// backend takes an ImTextureID. Zero when it could not be made.
// destroyTexture() lets it go at the next beginFrame(), never during a
// frame: a draw list may still name it.
uint64_t createTexture(const unsigned char* rgba, int width, int height);
void destroyTexture(uint64_t texture);

// The GPU as OpenGL names it (GL_RENDERER). Empty before initialize().
std::string deviceName();

} // namespace nibbler::GlRenderer
