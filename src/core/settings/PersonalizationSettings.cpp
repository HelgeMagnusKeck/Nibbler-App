#include "PersonalizationSettings.h"

#include <algorithm>

namespace nibbler {

void PersonalizationSettings::setWindowStyle(int value)
{
    // Anything out of range, from a database edited by hand, is Dark.
    if (value < 0 || value >= WindowStyleCount)
        value = DefaultWindowStyle;
    if (m_windowStyle == value)
        return;
    m_windowStyle = value;
    windowStyleChanged.emit();
    settingChanged.emit("Settings/Personalization/windowStyle", value);
}

void PersonalizationSettings::setBackgroundEffect(int value)
{
    if (value < 0 || value >= BackgroundEffectCount)
        value = DefaultBackgroundEffect;
    if (m_backgroundEffect == value)
        return;
    m_backgroundEffect = value;
    backgroundEffectChanged.emit();
    settingChanged.emit(kBackgroundEffectKey, value);
}

void PersonalizationSettings::setTintOpacity(int percent)
{
    percent = std::clamp(percent, 0, 100);
    if (m_tintOpacity == percent)
        return;
    m_tintOpacity = percent;
    tintOpacityChanged.emit();
    settingChanged.emit("Settings/Personalization/tintOpacity", percent);
}

void PersonalizationSettings::resetToDefaults()
{
    setWindowStyle(DefaultWindowStyle);
    setBackgroundEffect(DefaultBackgroundEffect);
    setTintOpacity(DefaultTintOpacity);
}

} // namespace nibbler
