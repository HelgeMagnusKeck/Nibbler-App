#include "ThemeManager.h"

#include "Backdrop.h"

#include "core/settings/PersonalizationSettings.h"

#include <algorithm>

static_assert(nibbler::kWindowStyleCount == nibbler::PersonalizationSettings::WindowStyleCount,
              "a scheme for every window style the settings keep, and the other way round");

namespace nibbler {

ThemeManager& ThemeManager::instance()
{
    static ThemeManager manager;
    return manager;
}

ThemeManager::ThemeManager()
    : m_theme(Theme::forStyle(WindowStyle::Dark))
{
}

void ThemeManager::setWindowStyle(WindowStyle style)
{
    if (m_windowStyle == style)
        return;
    m_windowStyle = style;
    rebuild();
}

void ThemeManager::rebuild()
{
    m_theme = Theme::forStyle(m_windowStyle);

    // Over acrylic, the window's colour at its opacity -- painted by the
    // application, as DWM's materials take no tint of their own. Over Mica
    // nothing: Mica is shown as the system draws it.
    m_theme.backgroundEffect = Backdrop::effectFor(m_backgroundEffect);
    if (m_theme.backgroundEffect == PersonalizationSettings::BackgroundEffectAcrylic)
        m_theme.backdropFill = Backdrop::fill(m_theme.windowBackground, m_tintOpacity);
    else if (m_theme.backgroundEffect != PersonalizationSettings::BackgroundEffectNone)
        m_theme.backdropFill = Color::transparent();
    else
        m_theme.backdropFill = Color();

    themeChanged.emit();
}

void ThemeManager::attachSettings(PersonalizationSettings* settings)
{
    if (m_settings == settings)
        return;

    // The connections made below were tracked by this object; re-pointing
    // at another settings object ends them.
    disconnectAll();

    m_settings = settings;
    if (!m_settings) {
        rebuild();
        return;
    }

    const auto resync = [this] { syncFromSettings(); };
    m_settings->windowStyleChanged.connect(this, resync);
    m_settings->backgroundEffectChanged.connect(this, resync);
    m_settings->tintOpacityChanged.connect(this, resync);

    syncFromSettings();
}

void ThemeManager::syncFromSettings()
{
    const int style = std::clamp(m_settings->windowStyle(), 0, kWindowStyleCount - 1);
    m_windowStyle = static_cast<WindowStyle>(style);
    m_backgroundEffect = m_settings->backgroundEffect();
    m_tintOpacity = m_settings->tintOpacity();
    rebuild();
}

} // namespace nibbler
