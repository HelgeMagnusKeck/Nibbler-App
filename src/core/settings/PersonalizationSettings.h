#pragma once

#include "core/Object.h"
#include "core/Signal.h"
#include "core/Variant.h"

#include <string>

namespace nibbler {

// Persistent look-and-feel settings: the window style (Dark or Light), the
// background effect behind the main window, and how strongly the window's
// colour is laid over an acrylic effect.
//
// Plain state with signals: every setter clamps what it is given, and a
// change announces itself twice -- its own signal for the theme, and
// settingChanged with the key it is stored under for SettingsManager.
class PersonalizationSettings : public Object
{
public:
    // The window styles, matching WindowStyle.
    static constexpr int WindowStyleDark = 0;
    static constexpr int WindowStyleLight = 1;
    static constexpr int WindowStyleCount = 2;
    static constexpr int DefaultWindowStyle = WindowStyleDark;

    // The background effects. Mica by default, as Windows 11's Settings
    // app has it; Mica and acrylic show on Windows 11 22H2 and later
    // (Backdrop::effectFor()), the window's own colour before.
    //
    // Stored under a key of its own (kBackgroundEffectKey) since Mica
    // became the default: the key before held None, the default then,
    // which no one had chosen -- there is nowhere to choose it.
    static constexpr const char* kBackgroundEffectKey = "Settings/Personalization/windowBackdrop";
    static constexpr int BackgroundEffectNone = 0;
    static constexpr int BackgroundEffectMica = 1;
    static constexpr int BackgroundEffectAcrylic = 2;
    static constexpr int BackgroundEffectCount = 3;
    static constexpr int DefaultBackgroundEffect = BackgroundEffectMica;

    // The window's colour over acrylic, in percent.
    static constexpr int DefaultTintOpacity = 75;

    int windowStyle() const { return m_windowStyle; }
    void setWindowStyle(int value);

    int backgroundEffect() const { return m_backgroundEffect; }
    void setBackgroundEffect(int value);

    int tintOpacity() const { return m_tintOpacity; }
    void setTintOpacity(int percent);

    // Puts every setting back to its default.
    void resetToDefaults();

    Signal<> windowStyleChanged;
    Signal<> backgroundEffectChanged;
    Signal<> tintOpacityChanged;
    // Any change: the key it is stored under and the new value.
    Signal<std::string, Variant> settingChanged;

private:
    int m_windowStyle = DefaultWindowStyle;
    int m_backgroundEffect = DefaultBackgroundEffect;
    int m_tintOpacity = DefaultTintOpacity;
};

} // namespace nibbler
