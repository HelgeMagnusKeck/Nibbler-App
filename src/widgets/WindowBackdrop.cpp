#include "WindowBackdrop.h"

#include "core/settings/PersonalizationSettings.h"
#include "platform/NativeWindow.h"
#include "platform/Renderer.h"
#include "theme/ThemeManager.h"
#include "ui/Widget.h"
#include "ui/Window.h"

namespace nibbler::WindowBackdrop {

namespace {
constexpr int kNone = PersonalizationSettings::BackgroundEffectNone;
} // namespace

bool behind(const Widget* widget)
{
    if (!widget || theme().backgroundEffect == kNone)
        return false;
    // When is the window's to say. While it does not, the page is opaque
    // again, covering the material, which stays where it is.
    const Window* window = widget->window();
    return window && window->showsBackgroundEffect();
}

Color pageColor(const Widget* widget)
{
    return behind(widget) ? Color::transparent() : theme().windowBackground;
}

void apply(Window* window, Applied& applied)
{
    void* handle = window ? window->platformHandleRaw() : nullptr;
    if (!handle)
        return;
    if (handle != applied.handle)
        applied = Applied { handle, kNone, false };
    const int effect = theme().backgroundEffect;
    const bool dark = !isLightStyle(ThemeManager::instance().windowStyle());
    // Nothing asked of the system while there is no effect and was none.
    if (effect == applied.effect && (effect == kNone || dark == applied.dark))
        return;
    applied.effect = effect;
    applied.dark = dark;
    NativeWindow::setBackgroundEffect(window, effect, dark);
    Renderer::setTransparentBackground(handle, effect != kNone);
}

} // namespace nibbler::WindowBackdrop
