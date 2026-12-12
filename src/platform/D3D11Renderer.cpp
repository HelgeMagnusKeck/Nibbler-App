#include "D3D11Renderer.h"

#include "NativeWindowWin.h"
#include "core/logging/LogCategories.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <dcomp.h>
#include <dxgi1_3.h>
#include <wrl/client.h>

#include <imgui.h>
#include <backends/imgui_impl_dx11.h>

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3native.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <memory>
#include <unordered_set>
#include <vector>

namespace nibbler {
namespace D3D11Renderer {

namespace {

using Microsoft::WRL::ComPtr;

// The most finishFrame() waits for the compositor. A window DWM is not
// composing -- hidden, or not yet shown -- never has its frame taken up, and
// the loop must not hang on it; a frame that takes this long to be taken up is
// not being paced to anything.
constexpr DWORD kFrameWaitMs = 100;

// How many of the main window's frames may be queued for the screen; see
// createSurface().
constexpr UINT kFrameLatency = 2;

// The swap chains' format: what DirectComposition takes with premultiplied
// alpha, in the order DWM keeps its own surfaces.
constexpr DXGI_FORMAT kSwapFormat = DXGI_FORMAT_B8G8R8A8_UNORM;

// One window's way to the screen: a swap chain and, where DirectComposition is
// there, the visual that shows it in the window.
struct Surface
{
    HWND hwnd = nullptr;
    ComPtr<IDXGISwapChain1> swapChain;
    ComPtr<ID3D11RenderTargetView> target;
    ComPtr<IDCompositionTarget> compositionTarget;
    ComPtr<IDCompositionVisual> visual;
    // The main window's frame-latency object; see finishFrame().
    HANDLE frameLatency = nullptr;
    UINT flags = 0;
    int width = 0;
    int height = 0;
    // Drawn this frame and not presented yet: a secondary window's.
    bool presentDue = false;
};

GLFWwindow* g_window = nullptr;
ComPtr<ID3D11Device> g_device;
ComPtr<ID3D11DeviceContext> g_context;
ComPtr<IDXGIFactory2> g_factory;
// Null where DirectComposition could not be had: every window then presents
// to itself, opaque.
ComPtr<IDCompositionDevice> g_composition;
D3D_FEATURE_LEVEL g_featureLevel = D3D_FEATURE_LEVEL_11_0;
Surface g_main;
// Whether the main window's frame went to the compositor this frame, for
// finishFrame() to wait on; and whether the last wait gave up, its signal
// still to come.
bool g_mainPresented = false;
bool g_waitOwed = false;
// Whether a window's frame went to the compositor this frame, the main
// window's or another's: see presentedLastFrame(). Cleared by beginFrame().
bool g_reachedScreen = false;
bool g_reportedPresentFailure = false;
bool g_reportedResizeFailure = false;
// The windows, by platform handle, that let what lies behind them show; see
// setTransparentBackground(). One whose window was destroyed may linger.
std::unordered_set<void*> g_transparent;
// The textures destroyTexture() was handed, held until the next beginFrame().
std::vector<ComPtr<IUnknown>> g_retired;
std::string g_deviceName;

// ---------------------------------------------------------------------
// Subpixel text
// ---------------------------------------------------------------------
//
// A pixel shader behind the backend's own vertex shader: the glyphs' coverage
// per colour channel as the second output of dual-source blending, or the
// greyscale one -- their alpha -- in all three.
// The vertex stage, the texture and the sampler stay the backend's; its pixel
// shader and blend state come back with the reset that ends the run.
ComPtr<ID3D11PixelShader> g_subpixelShader;
ComPtr<ID3D11PixelShader> g_greyShader;
ComPtr<ID3D11BlendState> g_textBlend;
bool g_bgr = false;
bool g_subpixelAvailable = false;

// The backend's pixel input, member for member, so that its vertex shader
// feeds this one.
const char* const kTextPixelShader = R"HLSL(
struct PS_INPUT
{
    float4 pos : SV_POSITION;
    float4 col : COLOR0;
    float2 uv  : TEXCOORD0;
};
struct PS_OUTPUT
{
    float4 color    : SV_Target0;
    float4 coverage : SV_Target1;
};
sampler sampler0 : register(s0);
Texture2D texture0 : register(t0);
PS_OUTPUT main(PS_INPUT input)
{
    float4 glyph = texture0.Sample(sampler0, input.uv);
#if SUBPIXEL && BGR
    float3 coverage = glyph.bgr;
#elif SUBPIXEL
    float3 coverage = glyph.rgb;
#else
    float3 coverage = glyph.aaa;
#endif
    float alpha = glyph.a * input.col.a;
    PS_OUTPUT o;
    o.color = float4(input.col.rgb, alpha);
    o.coverage = float4(coverage * input.col.a, alpha);
    return o;
}
)HLSL";

std::string hexOf(HRESULT hr)
{
    char text[16] = {};
    std::snprintf(text, sizeof(text), "0x%08lX", static_cast<unsigned long>(hr));
    return text;
}

std::string utf8Of(const wchar_t* text)
{
    if (!text || !*text)
        return {};
    const int length = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
    if (length <= 1)
        return {};
    std::string out(static_cast<size_t>(length - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text, -1, out.data(), length, nullptr, nullptr);
    return out;
}

// NIBBLER_D3D11_DEBUG=1 asks for the debug layer, which Windows has only with
// its Graphics Tools feature installed.
bool debugLayerWanted()
{
    wchar_t value[8] = {};
    const DWORD length = GetEnvironmentVariableW(L"NIBBLER_D3D11_DEBUG", value, 8);
    return length > 0 && length < 8 && value[0] != L'0';
}

// The system's ClearType setting, and the order of the panel's subpixels.
bool systemWantsClearType()
{
    BOOL smoothing = FALSE;
    UINT type = 0;
    if (!SystemParametersInfoW(SPI_GETFONTSMOOTHING, 0, &smoothing, 0) || !smoothing)
        return false;
    if (!SystemParametersInfoW(SPI_GETFONTSMOOTHINGTYPE, 0, &type, 0)
        || type != FE_FONTSMOOTHINGCLEARTYPE)
        return false;
    UINT orientation = FE_FONTSMOOTHINGORIENTATIONRGB;
    if (SystemParametersInfoW(SPI_GETFONTSMOOTHINGORIENTATION, 0, &orientation, 0))
        g_bgr = orientation == FE_FONTSMOOTHINGORIENTATIONBGR;
    return true;
}

ComPtr<ID3D11PixelShader> compilePixelShader(const char* source, const D3D_SHADER_MACRO* macros)
{
    ComPtr<ID3DBlob> code;
    ComPtr<ID3DBlob> errors;
    const HRESULT hr = D3DCompile(source, std::strlen(source), "text", macros, nullptr, "main",
                                  "ps_4_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &errors);
    if (FAILED(hr)) {
        logWarning(lcApp) << "subpixel text: shader did not compile:"
                          << (errors ? static_cast<const char*>(errors->GetBufferPointer())
                                     : hexOf(hr).c_str());
        return nullptr;
    }
    ComPtr<ID3D11PixelShader> shader;
    if (FAILED(g_device->CreatePixelShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr,
                                           &shader)))
        return nullptr;
    return shader;
}

void buildTextShaders()
{
    if (!systemWantsClearType())
        return;
    const D3D_SHADER_MACRO subpixel[] = { { "SUBPIXEL", "1" },
                                          { "BGR", g_bgr ? "1" : "0" },
                                          { nullptr, nullptr } };
    const D3D_SHADER_MACRO grey[] = { { "SUBPIXEL", "0" }, { "BGR", "0" }, { nullptr, nullptr } };
    g_subpixelShader = compilePixelShader(kTextPixelShader, subpixel);
    g_greyShader = compilePixelShader(kTextPixelShader, grey);

    // Colour by the second output's coverage, channel by channel; alpha as
    // the backend blends it.
    D3D11_BLEND_DESC desc = {};
    D3D11_RENDER_TARGET_BLEND_DESC& target = desc.RenderTarget[0];
    target.BlendEnable = TRUE;
    target.SrcBlend = D3D11_BLEND_SRC1_COLOR;
    target.DestBlend = D3D11_BLEND_INV_SRC1_COLOR;
    target.BlendOp = D3D11_BLEND_OP_ADD;
    target.SrcBlendAlpha = D3D11_BLEND_ONE;
    target.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
    target.BlendOpAlpha = D3D11_BLEND_OP_ADD;
    target.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    g_device->CreateBlendState(&desc, &g_textBlend);

    g_subpixelAvailable = g_subpixelShader && g_greyShader && g_textBlend;
    if (g_subpixelAvailable)
        logInfo(lcApp) << "subpixel text:" << (g_bgr ? "BGR" : "RGB");
}

void useTextShader(bool subpixel)
{
    if (!g_subpixelAvailable || !g_context)
        return;
    g_context->PSSetShader(subpixel ? g_subpixelShader.Get() : g_greyShader.Get(), nullptr, 0);
    g_context->OMSetBlendState(g_textBlend.Get(), nullptr, 0xffffffff);
}

// ---------------------------------------------------------------------
// The device
// ---------------------------------------------------------------------

bool createDevice()
{
    // BGRA, for DirectComposition and the swap chains' format.
    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
    const bool debug = debugLayerWanted();
    if (debug)
        flags |= D3D11_CREATE_DEVICE_DEBUG;
    // 10_0 is the least with dual-source blending, which the subpixel text
    // takes.
    const D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1,
                                         D3D_FEATURE_LEVEL_10_0 };
    const auto make = [&](D3D_DRIVER_TYPE type, UINT withFlags) {
        // No adapter named: DXGI's first, which is the one Windows prefers
        // for this executable (Settings > System > Display > Graphics).
        return D3D11CreateDevice(nullptr, type, nullptr, withFlags, levels,
                                 static_cast<UINT>(std::size(levels)), D3D11_SDK_VERSION,
                                 &g_device, &g_featureLevel, &g_context);
    };
    HRESULT hr = make(D3D_DRIVER_TYPE_HARDWARE, flags);
    if (FAILED(hr) && debug) {
        logWarning(lcApp) << "Direct3D: no debug layer (Graphics Tools not installed?); without";
        flags &= ~static_cast<UINT>(D3D11_CREATE_DEVICE_DEBUG);
        hr = make(D3D_DRIVER_TYPE_HARDWARE, flags);
    }
    if (FAILED(hr)) {
        logWarning(lcApp) << "Direct3D: no hardware device" << hexOf(hr)
                          << "; drawing in software (WARP)";
        hr = make(D3D_DRIVER_TYPE_WARP, flags);
    }
    if (FAILED(hr)) {
        logCritical(lcApp) << "Direct3D: no device at all" << hexOf(hr);
        return false;
    }

    ComPtr<IDXGIDevice> dxgiDevice;
    ComPtr<IDXGIAdapter> adapter;
    if (FAILED(g_device.As(&dxgiDevice)) || FAILED(dxgiDevice->GetAdapter(&adapter))
        || FAILED(adapter->GetParent(IID_PPV_ARGS(&g_factory)))) {
        logCritical(lcApp) << "Direct3D: the device has no DXGI factory 1.2";
        return false;
    }
    DXGI_ADAPTER_DESC desc = {};
    if (SUCCEEDED(adapter->GetDesc(&desc)))
        g_deviceName = utf8Of(desc.Description);

    hr = DCompositionCreateDevice(dxgiDevice.Get(), IID_PPV_ARGS(&g_composition));
    if (FAILED(hr)) {
        g_composition.Reset();
        logWarning(lcApp) << "Direct3D: no DirectComposition" << hexOf(hr)
                          << "; the windows are opaque, with no material behind them";
    }
    return true;
}

// ---------------------------------------------------------------------
// Surfaces
// ---------------------------------------------------------------------

bool createTargetView(Surface& surface)
{
    ComPtr<ID3D11Texture2D> buffer;
    if (FAILED(surface.swapChain->GetBuffer(0, IID_PPV_ARGS(&buffer))))
        return false;
    return SUCCEEDED(g_device->CreateRenderTargetView(buffer.Get(), nullptr, &surface.target));
}

// The swap chain as DirectComposition's content, in a visual over the window.
bool compose(Surface& surface, const DXGI_SWAP_CHAIN_DESC1& desc)
{
    ComPtr<IDXGISwapChain1> chain;
    ComPtr<IDCompositionTarget> target;
    ComPtr<IDCompositionVisual> visual;
    if (FAILED(g_factory->CreateSwapChainForComposition(g_device.Get(), &desc, nullptr, &chain))
        || FAILED(g_composition->CreateTargetForHwnd(surface.hwnd, TRUE, &target))
        || FAILED(g_composition->CreateVisual(&visual)) || FAILED(visual->SetContent(chain.Get()))
        || FAILED(target->SetRoot(visual.Get())) || FAILED(g_composition->Commit()))
        return false;
    surface.swapChain = chain;
    surface.compositionTarget = target;
    surface.visual = visual;
    return true;
}

// The swap chain for the window itself: flip model, opaque.
bool presentToWindow(Surface& surface, DXGI_SWAP_CHAIN_DESC1 desc)
{
    desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
    for (const DXGI_SWAP_EFFECT effect :
         { DXGI_SWAP_EFFECT_FLIP_DISCARD, DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL }) {
        desc.SwapEffect = effect;
        if (SUCCEEDED(g_factory->CreateSwapChainForHwnd(g_device.Get(), surface.hwnd, &desc,
                                                        nullptr, nullptr, &surface.swapChain))) {
            // Alt+Enter is not ours to give to DXGI's own fullscreen.
            g_factory->MakeWindowAssociation(surface.hwnd,
                                             DXGI_MWA_NO_ALT_ENTER | DXGI_MWA_NO_WINDOW_CHANGES);
            return true;
        }
    }
    return false;
}

// `paced` for the main window: its frame-latency object is what finishFrame()
// waits on.
bool createSurface(Surface& surface, HWND hwnd, int width, int height, bool paced)
{
    surface.hwnd = hwnd;
    DXGI_SWAP_CHAIN_DESC1 desc = {};
    desc.Width = static_cast<UINT>(std::max(width, 1));
    desc.Height = static_cast<UINT>(std::max(height, 1));
    desc.Format = kSwapFormat;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = 2;
    desc.Scaling = DXGI_SCALING_STRETCH;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    desc.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
    desc.Flags = paced ? DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT : 0u;
    if (!(g_composition && compose(surface, desc)) && !presentToWindow(surface, desc))
        return false;
    surface.flags = desc.Flags;
    surface.width = static_cast<int>(desc.Width);
    surface.height = static_cast<int>(desc.Height);

    if (paced) {
        ComPtr<IDXGISwapChain2> chain;
        if (SUCCEEDED(surface.swapChain.As(&chain))) {
            // Two: the frame just presented may still be on its way to the
            // screen while the next one is built. With one, the loop built a
            // frame only once the last was on show, which takes DWM a blank
            // of its own besides: a 240 Hz loop fell to 60-120.
            chain->SetMaximumFrameLatency(kFrameLatency);
            surface.frameLatency = chain->GetFrameLatencyWaitableObject();
            // The first frame's turn, taken now: from here on, each wait is
            // for the frame presented before the one just presented.
            if (surface.frameLatency)
                WaitForSingleObject(surface.frameLatency, kFrameWaitMs);
        }
    }
    return createTargetView(surface);
}

bool resizeSurface(Surface& surface, int width, int height)
{
    if (!surface.swapChain)
        return false;
    if (width == surface.width && height == surface.height)
        return surface.target != nullptr;
    // Nothing may hold on to the buffers being replaced, the context's own
    // binding included.
    g_context->OMSetRenderTargets(0, nullptr, nullptr);
    surface.target.Reset();
    g_context->Flush();
    const HRESULT hr = surface.swapChain->ResizeBuffers(0, static_cast<UINT>(width),
                                                        static_cast<UINT>(height),
                                                        DXGI_FORMAT_UNKNOWN, surface.flags);
    if (FAILED(hr)) {
        if (!g_reportedResizeFailure) {
            g_reportedResizeFailure = true;
            logWarning(lcApp) << "Direct3D: a swap chain would not resize to" << width << "x"
                              << height << hexOf(hr);
        }
        // Tried again at the next frame.
        surface.width = surface.height = 0;
        return false;
    }
    surface.width = width;
    surface.height = height;
    return createTargetView(surface);
}

void releaseSurface(Surface& surface)
{
    if (g_context)
        g_context->OMSetRenderTargets(0, nullptr, nullptr);
    if (surface.frameLatency)
        CloseHandle(surface.frameLatency);
    if (surface.compositionTarget) {
        surface.compositionTarget->SetRoot(nullptr);
        if (g_composition)
            g_composition->Commit();
    }
    surface = Surface();
}

void clientSize(HWND hwnd, int& width, int& height)
{
    RECT rect = {};
    if (!hwnd || !GetClientRect(hwnd, &rect)) {
        width = height = 0;
        return;
    }
    width = static_cast<int>(rect.right - rect.left);
    height = static_cast<int>(rect.bottom - rect.top);
}

// The display the window is on, for its vertical blank. Looked up again when
// the window moves to another monitor, through a factory of its own: the
// device's lists the outputs as they were when it was made, and on a hybrid
// laptop the panel hangs off the other GPU's adapter, so every adapter is
// searched. A monitor none of them has is searched for again after a while:
// one part way through a change of the display configuration may not be
// listed yet.
ComPtr<IDXGIOutput> g_vblankOutput;
HMONITOR g_vblankMonitor = nullptr;
std::chrono::steady_clock::time_point g_vblankSearchAgainAt;
constexpr auto kVBlankSearchAgain = std::chrono::seconds(2);

IDXGIOutput* outputOf(HWND hwnd)
{
    HMONITOR monitor = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    const auto now = std::chrono::steady_clock::now();
    if (monitor == g_vblankMonitor && (g_vblankOutput || now < g_vblankSearchAgainAt))
        return g_vblankOutput.Get();
    g_vblankMonitor = monitor;
    g_vblankOutput.Reset();
    g_vblankSearchAgainAt = now + kVBlankSearchAgain;
    ComPtr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))))
        return nullptr;
    ComPtr<IDXGIAdapter1> adapter;
    for (UINT a = 0; factory->EnumAdapters1(a, &adapter) != DXGI_ERROR_NOT_FOUND; ++a) {
        ComPtr<IDXGIOutput> output;
        for (UINT o = 0; adapter->EnumOutputs(o, &output) != DXGI_ERROR_NOT_FOUND; ++o) {
            DXGI_OUTPUT_DESC desc = {};
            if (SUCCEEDED(output->GetDesc(&desc)) && desc.Monitor == monitor) {
                g_vblankOutput = output;
                return g_vblankOutput.Get();
            }
        }
    }
    return nullptr;
}

// A wait for the next blank that returns at once, frame after frame, has no
// blank behind it: the output gone stale under a change of the display
// configuration -- after an RDP session, say -- or the desktop occluded.
// Shorter than this it counts as at once; this many in a row and the output
// is looked up anew. A single one is a frame that ended just short of a
// blank.
constexpr double kInstantVBlankMs = 0.25;
constexpr int kInstantVBlanksToForget = 8;
int g_instantVBlanks = 0;

// The next blank of the main window's monitor. Where there is none to wait
// for, the loop runs on until the frame-latency queue is full, which then
// paces it (finishFrame()).
void waitForVBlank()
{
    IDXGIOutput* output = outputOf(g_main.hwnd);
    if (!output)
        return;
    const auto start = std::chrono::steady_clock::now();
    const HRESULT hr = output->WaitForVBlank();
    const double waitedMs =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    if (SUCCEEDED(hr) && waitedMs >= kInstantVBlankMs) {
        g_instantVBlanks = 0;
        return;
    }
    if (FAILED(hr) || ++g_instantVBlanks >= kInstantVBlanksToForget) {
        g_vblankOutput.Reset();
        g_vblankMonitor = nullptr;
        g_instantVBlanks = 0;
    }
}

bool isTransparent(void* platformHandle)
{
    return platformHandle && g_transparent.count(platformHandle) > 0;
}

void drawInto(Surface& surface, ImDrawData* drawData, bool clear, bool transparent)
{
    ID3D11RenderTargetView* target = surface.target.Get();
    g_context->OMSetRenderTargets(1, &target, nullptr);
    if (clear) {
        // Opaque black; nothing under the background effect, which shows
        // through what is not drawn.
        const float color[4] = { 0.0f, 0.0f, 0.0f, transparent ? 0.0f : 1.0f };
        g_context->ClearRenderTargetView(target, color);
    }
    ImGui_ImplDX11_RenderDrawData(drawData);
}

HRESULT present(Surface& surface, UINT syncInterval)
{
    const HRESULT hr = surface.swapChain->Present(syncInterval, 0);
    if (FAILED(hr) && !g_reportedPresentFailure) {
        g_reportedPresentFailure = true;
        if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET)
            logCritical(lcApp) << "Direct3D: the device was lost"
                               << hexOf(g_device->GetDeviceRemovedReason())
                               << "; nothing more is drawn until the application restarts";
        else
            logWarning(lcApp) << "Direct3D: present failed" << hexOf(hr);
    }
    return hr;
}

// ---------------------------------------------------------------------
// The secondary windows: ImGui's renderer handlers, in place of the
// backend's, which make a bitblt-model swap chain for the window itself.
// ---------------------------------------------------------------------

void createWindow(ImGuiViewport* viewport)
{
    HWND hwnd = static_cast<HWND>(viewport->PlatformHandleRaw);
    if (!hwnd && viewport->PlatformHandle)
        hwnd = glfwGetWin32Window(static_cast<GLFWwindow*>(viewport->PlatformHandle));
    auto surface = std::make_unique<Surface>();
    int width = 0;
    int height = 0;
    clientSize(hwnd, width, height);
    if (!hwnd || !createSurface(*surface, hwnd, width, height, false)) {
        logWarning(lcApp) << "Direct3D: no swap chain for a secondary window";
        viewport->RendererUserData = nullptr;
        return;
    }
    // ImGui's to hand back to destroyWindow().
    viewport->RendererUserData = surface.release();
}

void destroyWindow(ImGuiViewport* viewport)
{
    // The main viewport has none: its surface is g_main.
    if (auto* surface = static_cast<Surface*>(viewport->RendererUserData)) {
        releaseSurface(*surface);
        delete surface;
    }
    viewport->RendererUserData = nullptr;
}

// At the size the window's client area has now, read here rather than told:
// the platform side converts sizes on the way (DisplayScale), and the pixels
// are what the swap chain wants.
void renderWindow(ImGuiViewport* viewport, void* /*argument*/)
{
    auto* surface = static_cast<Surface*>(viewport->RendererUserData);
    if (!surface)
        return;
    int width = 0;
    int height = 0;
    clientSize(surface->hwnd, width, height);
    if (width <= 0 || height <= 0 || !resizeSurface(*surface, width, height))
        return;
    drawInto(*surface, viewport->DrawData,
             !(viewport->Flags & ImGuiViewportFlags_NoRendererClear),
             isTransparent(viewport->PlatformHandleRaw));
    surface->presentDue = true;
}

// Without waiting for a vertical blank: every secondary window presents in
// turn within one frame, and only the main window paces the loop.
void swapBuffers(ImGuiViewport* viewport, void* /*argument*/)
{
    auto* surface = static_cast<Surface*>(viewport->RendererUserData);
    if (!surface || !surface->presentDue)
        return;
    surface->presentDue = false;
    if (present(*surface, 0) == S_OK && !NativeWindow::isCloakedByShell(surface->hwnd))
        g_reachedScreen = true;
}

// "Direct3D 11", with the feature level where it is below 11_0.
std::string apiName()
{
    switch (g_featureLevel) {
    case D3D_FEATURE_LEVEL_10_1: return "Direct3D 11 (10_1)";
    case D3D_FEATURE_LEVEL_10_0: return "Direct3D 11 (10_0)";
    default:                     return "Direct3D 11";
    }
}

} // namespace

bool initialize(GLFWwindow* window)
{
    if (!window)
        return false;
    g_window = window;
    if (!createDevice()) {
        shutdown();
        return false;
    }
    if (!ImGui_ImplDX11_Init(g_device.Get(), g_context.Get())) {
        logCritical(lcApp) << "the Direct3D 11 backend would not start";
        shutdown();
        return false;
    }
    ImGuiPlatformIO& platformIo = ImGui::GetPlatformIO();
    platformIo.Renderer_CreateWindow = createWindow;
    platformIo.Renderer_DestroyWindow = destroyWindow;
    // The size is read from the window as each frame is drawn.
    platformIo.Renderer_SetWindowSize = nullptr;
    platformIo.Renderer_RenderWindow = renderWindow;
    platformIo.Renderer_SwapBuffers = swapBuffers;

    int width = 0;
    int height = 0;
    glfwGetFramebufferSize(window, &width, &height);
    if (!createSurface(g_main, glfwGetWin32Window(window), width, height, true)) {
        logCritical(lcApp) << "Direct3D: no swap chain for the main window";
        shutdown();
        return false;
    }

    buildTextShaders();

    logInfo(lcApp) << "renderer:" << apiName() << "on" << g_deviceName
                   << (g_composition ? "through DirectComposition" : "presenting to the windows");
    return true;
}

void shutdown()
{
    g_retired.clear();
    // Every secondary window's surface goes with the backend, through
    // destroyWindow().
    if (g_device && ImGui::GetCurrentContext() && ImGui::GetIO().BackendRendererUserData)
        ImGui_ImplDX11_Shutdown();
    releaseSurface(g_main);
    g_subpixelShader.Reset();
    g_greyShader.Reset();
    g_textBlend.Reset();
    g_subpixelAvailable = false;
    g_composition.Reset();
    if (g_context) {
        g_context->ClearState();
        g_context->Flush();
    }
    g_context.Reset();
    g_factory.Reset();
    g_device.Reset();
    g_window = nullptr;
    g_vblankOutput.Reset();
    g_vblankMonitor = nullptr;
    g_vblankSearchAgainAt = {};
    g_instantVBlanks = 0;
    g_transparent.clear();
    g_mainPresented = false;
    g_waitOwed = false;
    g_deviceName.clear();
}

void beginFrame(GLFWwindow* /*window*/)
{
    if (!g_device)
        return;
    // Every draw list that could name these has been drawn: the last frame's
    // at its end, and one dropped part way through is never drawn at all.
    g_retired.clear();
    g_reachedScreen = false;
    ImGui_ImplDX11_NewFrame();
}

void renderMainWindow(ImDrawData* drawData)
{
    if (!g_device || !drawData || !g_main.swapChain)
        return;
    int width = 0;
    int height = 0;
    glfwGetFramebufferSize(g_window, &width, &height);
    // A minimised window has nothing to draw into, whatever its size says:
    // drawn without a frame, the window is all client area, so minimised
    // it is the caption Windows shrinks it to -- 199 x 34 at 125 % -- and
    // a frame presented there is taken up at once and never shown, the
    // loop paced by nothing.
    if (glfwGetWindowAttrib(g_window, GLFW_ICONIFIED) || width <= 0 || height <= 0
        || !resizeSurface(g_main, width, height))
        return;
    drawInto(g_main, drawData, true, isTransparent(g_main.hwnd));
    // DXGI_STATUS_OCCLUDED is a success too: the window is not being shown,
    // and the compositor takes nothing up to wait for.
    g_mainPresented = present(g_main, 1) == S_OK;
    // On another virtual desktop the shell cloaks the window, and the
    // compositor takes its frames up all the same -- they pace the loop as
    // ever (finishFrame()) -- but shows none of them.
    if (g_mainPresented && !NativeWindow::isCloakedByShell(g_main.hwnd))
        g_reachedScreen = true;
}

void finishFrame()
{
    if (!g_mainPresented || !g_main.frameLatency)
        return;
    g_mainPresented = false;
    // Not alertable: an APC run in the wait would end it early, its frame's
    // signal still to come. A wait that gave up left one to come too; taken
    // first if it has, so the queue is counted right again.
    if (g_waitOwed && WaitForSingleObject(g_main.frameLatency, 0) == WAIT_OBJECT_0)
        g_waitOwed = false;
    // Room in the queue -- the frame before last is on show already: the
    // next frame starts on the next vertical blank all the same, as after a
    // blocking swap, rather than whenever this one ended, at an uneven
    // distance from the blank. The frame's turn is taken by then, blank or
    // none: waiting on the queue again for the same frame would leave it one
    // frame short for good.
    if (WaitForSingleObject(g_main.frameLatency, 0) == WAIT_OBJECT_0) {
        waitForVBlank();
        return;
    }
    // The queue is full: its signal comes as the compositor takes a frame
    // up. One that does not come -- the window not composed, cloaked or on
    // another virtual desktop -- is not waited for past kFrameWaitMs.
    if (WaitForSingleObject(g_main.frameLatency, kFrameWaitMs) == WAIT_TIMEOUT)
        g_waitOwed = true;
}

bool presentedLastFrame()
{
    return g_reachedScreen;
}

void setTransparentBackground(void* platformHandle, bool transparent)
{
    if (!platformHandle)
        return;
    if (transparent)
        g_transparent.insert(platformHandle);
    else
        g_transparent.erase(platformHandle);
}

bool subpixelTextAvailable()
{
    return g_subpixelAvailable;
}

void subpixelText(const ImDrawList* /*list*/, const ImDrawCmd* /*command*/)
{
    useTextShader(true);
}

void greyText(const ImDrawList* /*list*/, const ImDrawCmd* /*command*/)
{
    useTextShader(false);
}

uint64_t createTexture(const unsigned char* rgba, int width, int height)
{
    if (!g_device || !rgba || width <= 0 || height <= 0)
        return 0;
    D3D11_TEXTURE2D_DESC desc = {};
    desc.Width = static_cast<UINT>(width);
    desc.Height = static_cast<UINT>(height);
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_IMMUTABLE;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    const D3D11_SUBRESOURCE_DATA pixels = { rgba, static_cast<UINT>(width) * 4, 0 };
    ComPtr<ID3D11Texture2D> texture;
    ComPtr<ID3D11ShaderResourceView> view;
    if (FAILED(g_device->CreateTexture2D(&desc, &pixels, &texture))
        || FAILED(g_device->CreateShaderResourceView(texture.Get(), nullptr, &view)))
        return 0;
    // The view holds the texture; its one reference is the icon cache's now.
    return reinterpret_cast<uint64_t>(view.Detach());
}

void destroyTexture(uint64_t texture)
{
    if (!texture)
        return;
    // Takes over the reference createTexture() handed out.
    ComPtr<IUnknown> held;
    held.Attach(reinterpret_cast<IUnknown*>(static_cast<uintptr_t>(texture)));
    // No renderer, no frame to wait for: released here, with `held`.
    if (g_device)
        g_retired.push_back(std::move(held));
}

std::string deviceName()
{
    return g_deviceName;
}

} // namespace D3D11Renderer
} // namespace nibbler
