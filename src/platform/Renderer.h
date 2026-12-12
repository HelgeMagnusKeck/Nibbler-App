#pragma once

// The renderer the application draws with, under one name.
//
// Direct3D 11 is the only one: it is what DWM composes natively. Call sites
// use nibbler::Renderer and never name the backend, so that nothing outside
// platform/ depends on which graphics API draws the frames.
#include "D3D11Renderer.h"

namespace nibbler {
namespace Renderer = D3D11Renderer;
}
