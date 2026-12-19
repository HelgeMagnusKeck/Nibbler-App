#include "IconEngine.h"

#include "core/logging/LogCategories.h"
#include "core/utils/Resources.h"
#ifdef _WIN32
#include "platform/NativeAppIconWin.h"
#else
#include "platform/NativeAppIconLinux.h"
#endif
#include "platform/Renderer.h"

#define NANOSVG_IMPLEMENTATION
#define NANOSVGRAST_IMPLEMENTATION
// Vendored as it ships; its one signed/unsigned comparison is not ours
// (clang-cl), nor, at MSVC's /W4, its narrowing, shadowing and unreachable
// code (cl).
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wsign-compare"
#elif defined(__GNUC__)
// GCC on Linux, at -Wall -Wextra: the same comparison, and its unused
// parameters and fall-throughs, and at -O3 a transform it reads as unset.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wimplicit-fallthrough"
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#pragma GCC diagnostic ignored "-Wmaybe-uninitialized"
#else
#pragma warning(push)
#pragma warning(disable : 4244 4456 4702)
#endif
#include <nanosvg.h>
#include <nanosvgrast.h>
#if defined(__clang__)
#pragma clang diagnostic pop
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#else
#pragma warning(pop)
#endif

#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace nibbler::IconEngine {

namespace {

// An image as RGBA pixels.
struct Pixels {
    int width = 0;
    int height = 0;
    std::vector<unsigned char> rgba;
};

struct CacheKey {
    std::string source;
    int size;
    int dprTimes100;

    bool operator<(const CacheKey& o) const
    {
        return std::tie(source, size, dprTimes100)
             < std::tie(o.source, o.size, o.dprTimes100);
    }
};

std::map<CacheKey, Texture>& cache()
{
    static std::map<CacheKey, Texture> instance;
    return instance;
}

Pixels renderSvg(const std::string& path, int size, float dpr)
{
    Pixels out;
    const std::string_view data = Resources::data(path);
    if (data.empty()) {
        logWarning(lcAssets) << loggablePath(path) << "is not a readable SVG";
        return out;
    }

    // nsvgParse writes into its input.
    std::string copy(data);
    NSVGimage* image = nsvgParse(copy.data(), "px", 96.0f);
    if (!image || image->width <= 0 || image->height <= 0) {
        logWarning(lcAssets) << loggablePath(path) << "is not a readable SVG";
        if (image)
            nsvgDelete(image);
        return out;
    }

    const int pixelSize = std::max(1, static_cast<int>(std::lround(size * dpr)));
    out.width = pixelSize;
    out.height = pixelSize;
    out.rgba.assign(static_cast<size_t>(pixelSize) * pixelSize * 4, 0);

    // Fit the artwork inside the square without distorting it: artwork
    // that is not square keeps its proportions and is centred.
    const float scale = std::min(pixelSize / image->width, pixelSize / image->height);
    const float tx = (pixelSize - image->width * scale) / 2.0f;
    const float ty = (pixelSize - image->height * scale) / 2.0f;

    NSVGrasterizer* rast = nsvgCreateRasterizer();
    nsvgRasterize(rast, image, tx, ty, scale, out.rgba.data(), pixelSize, pixelSize, pixelSize * 4);
    nsvgDeleteRasterizer(rast);
    nsvgDelete(image);

    // The tint is applied at draw time: keep the alpha, make the colour
    // white so the vertex colour multiplies to the tint.
    for (size_t i = 0; i < out.rgba.size(); i += 4) {
        out.rgba[i] = 255;
        out.rgba[i + 1] = 255;
        out.rgba[i + 2] = 255;
    }
    return out;
}

Texture upload(const Pixels& pixels, int logicalSize)
{
    Texture texture;
    if (pixels.rgba.empty())
        return texture;
    texture.id = Renderer::createTexture(pixels.rgba.data(), pixels.width, pixels.height);
    if (!texture.id)
        return texture;
    texture.pixelWidth = pixels.width;
    texture.pixelHeight = pixels.height;
    texture.width = static_cast<float>(logicalSize);
    texture.height = static_cast<float>(logicalSize);
    return texture;
}

// Keyed by logical size and the pixel size it was rasterised at, so a
// second display density gets its own texture rather than the first one's.
using AppIconKey = std::pair<int, int>;
std::map<AppIconKey, Texture>& appIconCache()
{
    static std::map<AppIconKey, Texture> instance;
    return instance;
}

// The texture for `spec` at `dpr`. Null for an empty spec or unreadable
// artwork. Cached; the same reference comes back next time.
const Texture& texture(const IconSpec& spec, float dpr)
{
    static const Texture empty;
    if (spec.isEmpty() || spec.size <= 0)
        return empty;

    const CacheKey key { spec.svg, spec.size, static_cast<int>(std::lround(dpr * 100)) };
    const auto it = cache().find(key);
    if (it != cache().end())
        return it->second;

    // Null results are cached too, so a broken path is not re-parsed on
    // every paint.
    const Texture made = upload(renderSvg(spec.svg, spec.size, dpr), spec.size);
    return cache().emplace(key, made).first->second;
}

} // namespace

void paint(Painter& painter, const Rect& rect, const IconSpec& spec, const Color& color)
{
    const Texture& tex = texture(spec, painter.devicePixelRatio());
    if (tex.isNull())
        return;

    // The real centre of the box, not the integer one: on an even-sided
    // box that names the pixel before the middle and puts the icon out of
    // line with anything positioned by real arithmetic.
    const PointF centre = RectF(rect).center();
    const RectF target(centre.x - tex.width / 2.0f, centre.y - tex.height / 2.0f,
                       tex.width, tex.height);
    painter.drawTexture(target, tex, color);
}

const Texture& applicationIcon(int logicalSize, float devicePixelRatio)
{
    static const Texture empty;
    if (logicalSize <= 0)
        return empty;

    const int pixelSize = std::max(1, static_cast<int>(std::lround(logicalSize * devicePixelRatio)));
    const AppIconKey key { logicalSize, pixelSize };
    const auto it = appIconCache().find(key);
    if (it != appIconCache().end())
        return it->second;

    // The executable's icon at this size: the .ico's small images are each
    // drawn for their size, the grid on whole pixels, which the large one
    // scaled down would blur.
#ifdef _WIN32
    NibblerWin::IconPixels own = NibblerWin::applicationIcon(pixelSize);
#else
    // No icon resource in a Linux executable: the mark drawn for the size.
    NibblerLinux::IconPixels own = NibblerLinux::applicationIcon(pixelSize);
#endif
    Pixels pixels;
    pixels.width = own.width;
    pixels.height = own.height;
    pixels.rgba = std::move(own.rgba);
    if (pixels.rgba.empty())
        logWarning(lcAssets) << "the executable carries no application icon";

    // A failure is cached as well, so a missing icon is not asked for
    // again on every paint.
    const Texture made = upload(pixels, logicalSize);
    return appIconCache().emplace(key, made).first->second;
}

void clearCache()
{
    for (const auto& [key, texture] : cache()) {
        if (texture.id)
            Renderer::destroyTexture(texture.id);
    }
    cache().clear();
    for (const auto& [key, texture] : appIconCache()) {
        if (texture.id)
            Renderer::destroyTexture(texture.id);
    }
    appIconCache().clear();
}

} // namespace nibbler::IconEngine
