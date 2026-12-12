#pragma once

#include "core/Geometry.h"
#include "ui/Window.h"

#include <optional>

namespace nibbler {

// What a click on the tray icon does to the flyout: shows it, or puts it
// away where it is up.
//
// A click on the icon while the flyout is up takes the focus from it
// first -- the taskbar is clicked -- and the flyout puts itself away as it
// loses the focus; the click itself arrives a moment later and would show
// it again. So a click that comes within ReopenGuardMs of the flyout going
// that way leaves it put away, as the click meant.
class FlyoutToggle
{
public:
    static constexpr double ReopenGuardMs = 400.0;

    // The flyout put itself away as it lost the focus, at `nowMs`.
    void hiddenByFocusLoss(double nowMs) { m_hiddenAtMs = nowMs; }

    // Whether a click at `nowMs` shows the flyout; where not, it is to be
    // put away, or left so.
    bool clickShows(bool visible, double nowMs) const
    {
        if (visible)
            return false;
        return !m_hiddenAtMs || nowMs - *m_hiddenAtMs > ReopenGuardMs || nowMs < *m_hiddenAtMs;
    }

private:
    std::optional<double> m_hiddenAtMs;
};

// The tray icon's flyout: a small window over the notification area, as
// Windows 11's own (the volume, the network), that shows the server at a
// glance and starts and stops it.
//
// A popup (Window::Kind::Popup): above every other window, with no place
// on the taskbar, rounded and bordered by DWM. It stands over the taskbar
// beside the icon (FlyoutPlacement), and goes away as it loses the focus,
// as flyouts do. Its height is what its content asks for at Width.
class TrayFlyout : public Window
{
public:
    // Logical units across, as Windows 11's flyouts are.
    static constexpr int Width = 360;
    // Between the flyout and the taskbar, and the work area's edges.
    static constexpr int Margin = 12;

    TrayFlyout();
    ~TrayFlyout() override;

    // A click on the tray icon: shows the flyout over the icon, whose place
    // TrayIcon::iconRect() gave -- or, given none, over the pointer -- or
    // puts it away (FlyoutToggle).
    void toggle(const int* iconRect);
    // Shows the flyout over the icon, or brings it forward where it is up.
    void showOver(const int* iconRect);
    // Puts it away.
    void dismiss();
    // Fits the flyout to its content again, over the same icon: its
    // content asks for another height.
    void refit();

    // What the flyout shows; its layout's height is the flyout's.
    Widget* content() const { return m_content; }

    // Its place and size for the icon at `iconRect` -- or the pointer --
    // in logical units: what showOver() puts it at.
    Rect placementFor(const int* iconRect) const;

    // Acrylic behind it, where the system draws it (Windows 11 22H2 and
    // later), as behind Windows' own flyouts.
    bool showsBackgroundEffect() const override { return m_acrylic; }
    void platformWindowShown() override;

protected:
    void paintEvent(Painter& painter) override;
    void activeChangeEvent(bool active) override;

private:
    int contentHeight() const;
    // Puts the system's acrylic behind the platform window, in the
    // theme's light or dark, and has the renderer leave its ground clear.
    void applyBackdrop();

    Widget* m_content;
    bool m_acrylic = false;
    FlyoutToggle m_toggle;
    // The icon it was last shown over, in native pixels; none for the
    // pointer.
    bool m_hasAnchor = false;
    int m_anchor[4] = {};
};

} // namespace nibbler
