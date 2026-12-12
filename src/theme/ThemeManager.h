#pragma once

#include "core/Object.h"
#include "Theme.h"

namespace nibbler {

class PersonalizationSettings;

// Owns the colour scheme in force and republishes it when the user changes
// the window style or the background effect.
//
// Widgets read the scheme in force through the free theme() helper below
// and repaint on themeChanged(). There is one instance for the process.
class ThemeManager : public Object
{
public:
    static ThemeManager& instance();

    const Theme& theme() const { return m_theme; }

    WindowStyle windowStyle() const { return m_windowStyle; }
    void setWindowStyle(WindowStyle style);

    // Mirrors PersonalizationSettings into the manager and keeps following
    // it. Null detaches it, keeping what it last read.
    void attachSettings(PersonalizationSettings* settings);

    // Emitted after the scheme has been rebuilt.
    Signal<> themeChanged;

private:
    ThemeManager();

    void rebuild();
    void syncFromSettings();

    Theme m_theme;
    WindowStyle m_windowStyle = WindowStyle::Dark;
    // The background effect as stored, and the opacity of the window's
    // colour over its material, in percent.
    int m_backgroundEffect = 0;
    int m_tintOpacity = 0;

    PersonalizationSettings* m_settings = nullptr;
};

// Terse accessor for the scheme in force.
inline const Theme& theme() { return ThemeManager::instance().theme(); }

} // namespace nibbler
