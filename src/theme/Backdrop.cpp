#include "Backdrop.h"

#include "core/settings/PersonalizationSettings.h"

#include <algorithm>
#include <cmath>

#ifdef _WIN32
#include <windows.h>
#endif

namespace nibbler::Backdrop {

namespace {
using P = PersonalizationSettings;

#ifndef _WIN32
// None on Linux: X11 composites no material behind a window, and the
// window is drawn on the flat background instead.
bool systemBackdrops()
{
    return false;
}
#else
// Whether DWM draws system backdrops behind a window: Windows 11 22H2
// (build 22621) and later. Asked of ntdll, which reports the build as it
// is rather than as the application's manifest lets it see.
bool systemBackdrops()
{
    static const bool available = [] {
        using GetVersion = LONG(WINAPI*)(OSVERSIONINFOW*);
        const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
        const auto get = ntdll ? reinterpret_cast<GetVersion>(
                                     reinterpret_cast<void*>(GetProcAddress(ntdll, "RtlGetVersion")))
                               : nullptr;
        OSVERSIONINFOW version {};
        version.dwOSVersionInfoSize = sizeof(version);
        return get && get(&version) == 0 && version.dwBuildNumber >= 22621;
    }();
    return available;
}
#endif

uint8_t channel(double value)
{
    return static_cast<uint8_t>(std::clamp(std::lround(value), 0L, 255L));
}
} // namespace

int effectFor(int stored)
{
    return systemBackdrops()
            && (stored == P::BackgroundEffectMica || stored == P::BackgroundEffectAcrylic)
        ? stored
        : P::BackgroundEffectNone;
}

std::vector<int> offeredEffects()
{
    if (!systemBackdrops())
        return { P::BackgroundEffectNone };
    return { P::BackgroundEffectNone, P::BackgroundEffectMica, P::BackgroundEffectAcrylic };
}

Color fill(const Color& tint, int tintOpacity)
{
    const double alpha = std::clamp(tintOpacity, 0, 100) / 100.0;
    if (alpha <= 0.0)
        return Color::transparent();
    return Color(tint.r, tint.g, tint.b, channel(alpha * 255.0));
}

Color premultiplied(const Color& color)
{
    const double a = color.a / 255.0;
    return Color(channel(color.r * a), channel(color.g * a), channel(color.b * a), color.a);
}

} // namespace nibbler::Backdrop
