#include "TrayFlyout.h"

#include "FlyoutPlacement.h"
#include "core/settings/PersonalizationSettings.h"
#include "platform/DisplayScale.h"
#include "platform/NativeWindow.h"
#include "platform/Renderer.h"
#include "theme/Backdrop.h"
#include "theme/ThemeManager.h"
#include "ui/Application.h"
#include "ui/Layout.h"
#include "ui/Painter.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <algorithm>
#include <cmath>

namespace nibbler {

namespace {

// The least the flyout is high, before its content has said.
constexpr int kMinimumHeight = 120;

RectF toRectF(const RECT& r)
{
    return RectF(static_cast<float>(r.left), static_cast<float>(r.top),
                 static_cast<float>(r.right - r.left), static_cast<float>(r.bottom - r.top));
}

} // namespace

TrayFlyout::TrayFlyout()
    : Window(Kind::Popup)
    , m_content(new Widget(this))
{
    auto* layout = new VBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(m_content, 1);
    ThemeManager::instance().themeChanged.connect(this, [this] {
        // Light or dark: the material's own tint follows.
        if (isWindowVisible())
            applyBackdrop();
        update();
    });
}

void TrayFlyout::platformWindowShown()
{
    // A popup has a platform window only while it is shown, a new one each
    // time.
    applyBackdrop();
}

void TrayFlyout::applyBackdrop()
{
    void* handle = platformHandleRaw();
    if (!handle)
        return;
    const int effect = Backdrop::effectFor(PersonalizationSettings::BackgroundEffectAcrylic);
    m_acrylic = effect != PersonalizationSettings::BackgroundEffectNone;
    if (m_acrylic)
        NativeWindow::enablePopupBackdrop(this);
    NativeWindow::setBackgroundEffect(this, effect,
                                      !isLightStyle(ThemeManager::instance().windowStyle()));
    Renderer::setTransparentBackground(handle, m_acrylic);
    update();
}

TrayFlyout::~TrayFlyout() = default;

void TrayFlyout::toggle(const int* iconRect)
{
    const double now = Application::instance().nowMs();
    if (m_toggle.clickShows(isWindowVisible(), now))
        showOver(iconRect);
    else
        dismiss();
}

void TrayFlyout::showOver(const int* iconRect)
{
    m_hasAnchor = iconRect != nullptr;
    if (iconRect)
        std::copy(iconRect, iconRect + 4, m_anchor);
    setScreenGeometry(placementFor(iconRect));
    if (!isWindowVisible())
        showWindow();
    activateWindow();
}

void TrayFlyout::dismiss()
{
    if (isWindowVisible())
        hideWindow();
}

void TrayFlyout::refit()
{
    if (!isWindowVisible())
        return;
    const Rect place = placementFor(m_hasAnchor ? m_anchor : nullptr);
    if (place != screenGeometry())
        setScreenGeometry(place);
}

int TrayFlyout::contentHeight() const
{
    // The height the content takes at the flyout's width: its labels
    // wrap.
    const Layout* own = layout();
    const int height = own && own->hasHeightForWidth() ? own->heightForWidth(Width)
                                                       : effectiveSizeHint().height;
    return std::max(kMinimumHeight, height);
}

Rect TrayFlyout::placementFor(const int* iconRect) const
{
    // Everything in the physical pixels Windows reports the icon and the
    // monitors in -- this process is per-monitor aware -- then the corner
    // found turned into logical units.
    RECT anchor = {};
    if (iconRect) {
        anchor = { iconRect[0], iconRect[1], iconRect[2], iconRect[3] };
    } else {
        POINT pointer = {};
        GetCursorPos(&pointer);
        anchor = { pointer.x, pointer.y, pointer.x + 1, pointer.y + 1 };
    }

    MONITORINFO info = {};
    info.cbSize = sizeof(info);
    HMONITOR monitor = MonitorFromRect(&anchor, MONITOR_DEFAULTTONEAREST);
    if (!monitor || !GetMonitorInfoW(monitor, &info)) {
        info.rcMonitor = { 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN) };
        info.rcWork = info.rcMonitor;
    }

    const RectF anchorRect = toRectF(anchor);
    const float scale = DisplayScale::scaleAtNative(anchorRect.center());
    const Size logical(Width, contentHeight());
    const float nativeWidth = std::ceil(static_cast<float>(logical.width) * scale);
    const float nativeHeight = std::ceil(static_cast<float>(logical.height) * scale);
    const PointF corner = FlyoutPlacement::place(anchorRect, toRectF(info.rcMonitor),
                                                 toRectF(info.rcWork), nativeWidth, nativeHeight,
                                                 std::round(static_cast<float>(Margin) * scale));
    const PointF logicalCorner = DisplayScale::toLogical(corner);
    return Rect(Point(static_cast<int>(std::lround(logicalCorner.x)),
                      static_cast<int>(std::lround(logicalCorner.y))),
                logical);
}

void TrayFlyout::paintEvent(Painter& painter)
{
    // Over acrylic its tint, which brings DWM's material to the shell's
    // flyouts' look (Theme::flyoutAcrylicTint); without, the solid colour
    // the material stands on. Square either way: DWM rounds the window and
    // draws its border and shadow (NativeWindow::initPopup()).
    painter.fillRect(RectF(rect()), m_acrylic ? theme().flyoutAcrylicTint : theme().flyoutBackground);
}

void TrayFlyout::activeChangeEvent(bool active)
{
    // As Windows' own flyouts: a click anywhere else puts it away.
    if (!active && isWindowVisible()) {
        m_toggle.hiddenByFocusLoss(Application::instance().nowMs());
        hideWindow();
    }
}

} // namespace nibbler
