#pragma once

// The renderer the application draws with, under one name.
//
// Direct3D 11 is the only one on Windows: it is what DWM composes natively.
// On Linux it is OpenGL (GlRenderer.h), with the same functions. Call sites
// use nibbler::Renderer and never name the backend, so that nothing outside
// platform/ depends on which graphics API draws the frames.
#ifdef _WIN32
#include "D3D11Renderer.h"

namespace nibbler {
namespace Renderer = D3D11Renderer;
}
#else
#include "GlRenderer.h"

namespace nibbler {
namespace Renderer = GlRenderer;
}
#endif
