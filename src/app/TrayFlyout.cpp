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

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#define GLFW_EXPOSE_NATIVE_X11
#include <GLFW/glfw3native.h>
#undef Status
#undef None
#undef Bool
#undef CursorShape
#endif

#include <algorithm>
#include <cmath>

namespace nibbler {

namespace {

// The least the flyout is high, before its content has said.
constexpr int kMinimumHeight = 120;

#ifdef _WIN32
RectF toRectF(const RECT& r)
{
    return RectF(static_cast<float>(r.left), static_cast<float>(r.top),
                 static_cast<float>(r.right - r.left), static_cast<float>(r.bottom - r.top));
}
#else
// Where the pointer is on the desktop, in native pixels; (0, 0) where X11
// does not say.
PointF pointerPosition()
{
    Display* display = glfwGetPlatform() == GLFW_PLATFORM_X11 ? glfwGetX11Display() : nullptr;
    if (!display)
        return PointF(0, 0);
    ::Window root = 0, child = 0;
    int rootX = 0, rootY = 0, x = 0, y = 0;
    unsigned int mask = 0;
    if (!XQueryPointer(display, DefaultRootWindow(display), &root, &child, &rootX, &rootY, &x, &y,
                       &mask))
        return PointF(0, 0);
    return PointF(static_cast<float>(rootX), static_cast<float>(rootY));
}
#endif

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

#ifndef _WIN32
Rect TrayFlyout::placementFor(const int* iconRect) const
{
    // As on Windows, in the native pixels of the desktop: the point the
    // panel reported the click at (StatusNotifierItem's Activate), or the
    // pointer, on the monitor it is on -- the flyout at the panel's edge
    // nearest to it (FlyoutPlacement), GNOME's top bar as Windows' taskbar.
    RectF anchorRect;
    if (iconRect) {
        anchorRect = RectF(static_cast<float>(iconRect[0]), static_cast<float>(iconRect[1]),
                           static_cast<float>(std::max(1, iconRect[2] - iconRect[0])),
                           static_cast<float>(std::max(1, iconRect[3] - iconRect[1])));
    } else {
        const PointF pointer = pointerPosition();
        anchorRect = RectF(pointer.x, pointer.y, 1, 1);
    }

    RectF monitorRect(0, 0, 1920, 1080);
    RectF workRect = monitorRect;
    int count = 0;
    GLFWmonitor** monitors = glfwGetMonitors(&count);
    float nearest = -1;
    for (int i = 0; i < count; ++i) {
        const GLFWvidmode* mode = glfwGetVideoMode(monitors[i]);
        if (!mode)
            continue;
        int x = 0, y = 0;
        glfwGetMonitorPos(monitors[i], &x, &y);
        const RectF whole(static_cast<float>(x), static_cast<float>(y), static_cast<float>(mode->width),
                          static_cast<float>(mode->height));
        const PointF c = anchorRect.center();
        const float dx = std::max({ whole.x - c.x, 0.0f, c.x - whole.right() });
        const float dy = std::max({ whole.y - c.y, 0.0f, c.y - whole.bottom() });
        const float distance = dx * dx + dy * dy;
        if (nearest >= 0 && distance >= nearest)
            continue;
        nearest = distance;
        monitorRect = whole;
        int wx = 0, wy = 0, ww = 0, wh = 0;
        glfwGetMonitorWorkarea(monitors[i], &wx, &wy, &ww, &wh);
        workRect = ww > 0 && wh > 0 ? RectF(static_cast<float>(wx), static_cast<float>(wy),
                                            static_cast<float>(ww), static_cast<float>(wh))
                                    : whole;
    }

    const float scale = DisplayScale::scaleAtNative(anchorRect.center());
    const Size logical(Width, contentHeight());
    const float nativeWidth = std::ceil(static_cast<float>(logical.width) * scale);
    const float nativeHeight = std::ceil(static_cast<float>(logical.height) * scale);
    const PointF corner = FlyoutPlacement::place(anchorRect, monitorRect, workRect, nativeWidth,
                                                 nativeHeight,
                                                 std::round(static_cast<float>(Margin) * scale));
    const PointF logicalCorner = DisplayScale::toLogical(corner);
    return Rect(Point(static_cast<int>(std::lround(logicalCorner.x)),
                      static_cast<int>(std::lround(logicalCorner.y))),
                logical);
}
#else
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
#endif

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
