#pragma once

#include <cstdint>
#include <string>

struct GLFWwindow;
struct ImDrawData;
struct ImDrawList;
struct ImDrawCmd;

// The Direct3D 11 renderer, and everything in the application that has to
// know a graphics API exists.
//
// Direct3D is what DWM composes natively, so the application draws through it
// directly, with no translation layer: ImGui's DX11 backend for the draw
// lists. Nothing else in the application touches the API. The widgets fill
// ImGui draw lists, which are independent of the renderer, and the only other
// thing that needs one is the icon cache, which turns rasterised SVGs into
// textures through createTexture below. Call sites go through Renderer.h and
// never name this namespace.
//
// Every window -- the main one and each one ImGui makes for a viewport -- is a
// flip-model swap chain presented through DirectComposition. A swap chain made
// for the window itself would be flip model too, but DWM takes it as opaque
// whatever its alpha; one made for composition carries premultiplied alpha,
// which is what the material behind the windows (Mica, acrylic) shows through.
// Where DirectComposition cannot be had, the window gets a swap chain of its
// own, opaque.
namespace nibbler::D3D11Renderer {

// Makes the device -- on the GPU Windows prefers for this executable -- and
// the main window's swap chain, and starts the ImGui backend. The window
// must have been created with no client API. False when there is no
// Direct3D 11 device at all, not even the software one: the caller's cue to
// give up rather than to carry on with nothing to draw into.
bool initialize(GLFWwindow* window);
void shutdown();

// Called once per frame before anything is drawn. Starts the backend's frame,
// and lets go of the textures destroyTexture() was handed before it: the draw
// lists that could name them have all been drawn by now.
void beginFrame(GLFWwindow* window);

// Draws the main window's frame and queues it for the next vertical blank.
// The secondary windows are ImGui::RenderPlatformWindowsDefault's business:
// it asks the backend for each of them in turn, and they are presented
// without waiting.
void renderMainWindow(ImDrawData* drawData);

// Called once every window has presented, and what paces the loop to the
// display: the main window's frame-latency object, two frames deep, so the
// next frame is built while the last is on its way, and the next vertical
// blank of the monitor the window is on, so the next frame starts just after
// one, as a blocking swap would have it. Not after a frame that presented
// nothing.
void finishFrame();

// Whether the frame last drawn reached a screen: a window's frame -- the main
// window's or another's -- went to the compositor, the window not minimised,
// not occluded (DXGI_STATUS_OCCLUDED: the session locked, the display off)
// and not on another virtual desktop, cloaked by the shell
// (NativeWindow::isCloakedByShell()) -- the application's own cloak, which
// the main window comes up in, counts for nothing. A window other windows
// cover is presented all the same: DWM does not say. When no frame reaches a
// screen, nothing paces the loop either; see Application::frameHoldMs() for
// what waits on this.
bool presentedLastFrame();

// A window -- by its platform handle, its HWND -- cleared to nothing rather
// than to opaque black, so that what lies behind it -- the system's material
// under the background effect -- shows wherever nothing is drawn. The main
// window's own clear, or a secondary window's.
void setTransparentBackground(void* platformHandle, bool transparent);

// Subpixel text, as Windows draws its own: the glyphs carry one coverage per
// colour channel (FontManager), and text is blended channel by channel over
// what lies under it, through a pixel shader of its own with dual-source
// blending, which every feature level here has. True once initialize() has
// built it, with ClearType on in the system's settings.
bool subpixelTextAvailable();

// Draw-list callbacks (ImDrawCallback) around a run of text whose font
// carries subpixel glyphs, until ImDrawCallback_ResetRenderState: blended
// channel by channel -- over an opaque ground, which subpixel text needs --
// or as plain greyscale, from the same glyphs, where it would not be right:
// over the background effect, turned or scaled. See Painter::drawText().
void subpixelText(const ImDrawList* list, const ImDrawCmd* command);
void greyText(const ImDrawList* list, const ImDrawCmd* command);

// An RGBA8 texture for the icon cache. The identifier is what ImGui calls an
// ImTextureID -- for this backend, the shader resource view it binds, which
// holds the texture. Zero when the texture could not be made.
// destroyTexture() lets it go at the next beginFrame(), never during a frame:
// a draw list may still name it. With no renderer it goes at once.
uint64_t createTexture(const unsigned char* rgba, int width, int height);
void destroyTexture(uint64_t texture);

// The GPU as DXGI names it. Empty before initialize().
std::string deviceName();

} // namespace nibbler::D3D11Renderer
