#include "MainWindow.h"

#include "Services.h"
#include "WindowGeometry.h"
#include "core/settings/SettingsManager.h"
#include "core/settings/UiInterfaceSettings.h"
#include "core/utils/SingleInstanceGuard.h"
#include "platform/NativeWindow.h"
#include "platform/TrayIcon.h"
#include "theme/ThemeManager.h"
#include "ui/Application.h"
#include "ui/Layout.h"
#include "widgets/WindowTitleBar.h"

#include <algorithm>
#include <utility>
#include <vector>

namespace nibbler {

namespace {

constexpr int kMinimumWidth = 700;
constexpr int kMinimumHeight = 400;
// With no size kept, the size a fresh start has.
constexpr Size kDefaultSize(UiInterfaceSettings::DefaultWindowWidth,
                            UiInterfaceSettings::DefaultWindowHeight);

// Geometry is written back this long after the last move or resize, so a
// drag does not hit the settings database on every frame.
constexpr int kGeometrySaveDelayMs = 500;

std::vector<Rect> screenGeometries()
{
    std::vector<Rect> geometries;
    // Primary first, so it is the fallback WindowGeometry::resolve picks.
    for (const Screen& screen : Application::instance().screens())
        if (screen.primary)
            geometries.push_back(screen.availableGeometry);
    for (const Screen& screen : Application::instance().screens())
        if (!screen.primary)
            geometries.push_back(screen.availableGeometry);
    return geometries;
}

} // namespace

MainWindow::MainWindow()
    : Window()
    , m_titleBar(new WindowTitleBar(this, this))
    , m_content(new Widget(this))
{
    setMinimumWindowSize(kMinimumWidth, kMinimumHeight);
    ThemeManager::instance().themeChanged.connect(this, [this] { onThemeChanged(); });

    // The title bar is Windows 11's own height and look (TitleBarStyle),
    // with no title, at the user's wish: the navigation's hamburger alone
    // at its left. The window's own name stays Nibbler (the taskbar,
    // Alt+Tab).

    // One column: the title bar, then the content.
    auto* layout = new VBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(m_titleBar);
    layout->addWidget(m_content, 1);

    m_geometrySaveTimer.setSingleShot(true);
    m_geometrySaveTimer.setInterval(kGeometrySaveDelayMs);
    m_geometrySaveTimer.timeout.connect(this, [this] { saveGeometryNow(); });

    // A top-level window's position comes from the system rather than
    // from setGeometry(), so a drag arrives here and not as moveEvent().
    windowMoved.connect(this, [this] { scheduleGeometrySave(); });

    // A second instance started asks for the window to come forward, put
    // away in the tray or not.
    if (SingleInstanceGuard* guard = Services::instance().singleInstance())
        guard->activationRequested.connect(this, [this] { present(); });
}

MainWindow::~MainWindow() = default;

// ---------------------------------------------------------------------
// Start-up
// ---------------------------------------------------------------------

Rect MainWindow::savedGeometry() const
{
    const UiInterfaceSettings* ui = settings()->uiInterface();
    return Rect(ui->windowX(), ui->windowY(), ui->windowWidth(), ui->windowHeight());
}

void MainWindow::restoreAndShow()
{
    const Rect geometry = WindowGeometry::resolve(savedGeometry(), kDefaultSize, screenGeometries());
    m_normalGeometry = geometry;

    if (isSizeFixed()) {
        // At the fixed size, where the saved geometry would put the
        // window; the saved state waits until the size is released.
        setScreenGeometry(fixedGeometry(geometry));
        m_fixedSizePending = false;
        m_pendingWindowState = UiInterfaceSettings::WindowStateNormal;
    } else {
        setScreenGeometry(geometry);
        // Maximised and fullscreen wait until the window is on screen.
        m_pendingWindowState = settings()->uiInterface()->windowState();
    }

    showWindow();
}

void MainWindow::present()
{
    if (!isWindowVisible()) {
        // Put away before: shown as it was left, maximised or fullscreen
        // included -- a hidden window keeps its placement and its styles.
        // Never shown yet: from the saved geometry.
        if (m_ready)
            showWindow();
        else
            restoreAndShow();
    }
    // Minimised -- or put away while it was, from its taskbar button, and
    // so shown minimised -- it is restored, to maximised or fullscreen if
    // it stood so. Only then: showNormal() on a maximised or fullscreen
    // window would put it back to its stored windowed geometry.
    if (NativeWindow::isMinimized(this))
        NativeWindow::showNormal(this);
    activateWindow();
}

// ---------------------------------------------------------------------
// Fixed size
// ---------------------------------------------------------------------

void MainWindow::setFixedWindowSize(const Size& size)
{
    if (size.isEmpty()) {
        clearFixedWindowSize();
        return;
    }
    const bool shown = m_ready && isWindowVisible();
    // What the user gave the window, kept for when the size is released.
    if (shown && !isSizeFixed()) {
        m_geometrySaveTimer.stop();
        saveGeometryNow();
    }
    m_fixedSize = size;
    m_titleBar->setMaximizable(false);

    if (shown)
        applyFixedSize();
    else
        // Never shown yet, restoreAndShow() places it; put away, it is
        // placed as it comes up again (showEvent()).
        m_fixedSizePending = m_ready;
}

void MainWindow::clearFixedWindowSize()
{
    if (!isSizeFixed())
        return;
    m_fixedSize = Size();
    m_titleBar->setMaximizable(true);
    if (!m_ready)
        return;

    const bool applied = !std::exchange(m_fixedSizePending, false);
    if (!applied)
        return;

    // Back to the geometry and state saved before the size was fixed: the
    // state once the window is on screen, as at the start.
    NativeWindow::setResizable(this, true);
    const Rect geometry = WindowGeometry::resolve(savedGeometry(), kDefaultSize, screenGeometries());
    setScreenGeometry(geometry);
    m_normalGeometry = geometry;
    m_pendingWindowState = settings()->uiInterface()->windowState();
    if (isWindowVisible())
        applyPendingWindowState();
}

Rect MainWindow::fixedGeometry(const Rect& around) const
{
    const Point centre = around.center();
    const Rect area = Application::instance().screenAt(centre).availableGeometry;
    if (area.isEmpty())
        return Rect(centre.x - m_fixedSize.width / 2, centre.y - m_fixedSize.height / 2,
                    m_fixedSize.width, m_fixedSize.height);

    const int width = std::min(m_fixedSize.width, area.width);
    const int height = std::min(m_fixedSize.height, area.height);
    const int x = std::clamp(centre.x - width / 2, area.x, area.x + area.width - width);
    const int y = std::clamp(centre.y - height / 2, area.y, area.y + area.height - height);
    return Rect(x, y, width, height);
}

void MainWindow::applyFixedSize()
{
    m_fixedSizePending = false;
    // Centred where the window stands -- maximised, fullscreen or
    // minimised, where it would stand windowed.
    const bool windowed = !NativeWindow::isFullScreen(this) && !NativeWindow::isMaximized(this)
                          && !NativeWindow::isMinimized(this);
    const Rect around = windowed ? screenGeometry() : m_normalGeometry;

    // Out of fullscreen -- which goes back to maximised if the window was
    // -- and out of maximised or minimised: the size is a windowed one.
    if (NativeWindow::isFullScreen(this))
        NativeWindow::showNormal(this);
    if (NativeWindow::isMaximized(this) || NativeWindow::isMinimized(this))
        NativeWindow::showNormal(this);
    NativeWindow::setResizable(this, false);
    setScreenGeometry(fixedGeometry(around));
}

void MainWindow::attachTrayIcon(TrayIcon* tray)
{
    setTrayMode(tray->available());
    tray->openRequested.connect(this, [this] { present(); });
    tray->quitRequested.connect(this, [this] { quitApplication(); });
    tray->availabilityChanged.connect(this, [this](bool available) {
        setTrayMode(available);
        if (!available && !isWindowVisible())
            present();
    });
}

void MainWindow::quitApplication()
{
    m_quitting = true;
    if (isWindowVisible()) {
        // The close saves the geometry and quits (closeEvent()).
        close();
        return;
    }
    Application::instance().quit();
}

void MainWindow::showEvent()
{
    Window::showEvent();

    if (m_ready) {
        // Shown again after the size was fixed or released while the
        // window was put away.
        if (m_fixedSizePending)
            applyFixedSize();
        applyPendingWindowState();
        return;
    }
    m_ready = true;

    NativeWindow::init(this, /*resizable=*/!isSizeFixed());
    WindowBackdrop::apply(this, m_backdrop);
    applyPendingWindowState();
}

void MainWindow::applyPendingWindowState()
{
    const int state =
        std::exchange(m_pendingWindowState, UiInterfaceSettings::WindowStateNormal);
    if (state == UiInterfaceSettings::WindowStateMaximized)
        NativeWindow::maximizeWithAnimation(this);
    else if (state == UiInterfaceSettings::WindowStateFullScreen)
        NativeWindow::showFullScreen(this);
}

// ---------------------------------------------------------------------
// Geometry persistence
// ---------------------------------------------------------------------

void MainWindow::scheduleGeometrySave()
{
    if (m_ready && isWindowVisible() && !isSizeFixed())
        m_geometrySaveTimer.start();
}

void MainWindow::saveGeometryNow()
{
    // A fixed size is not the user's: what they gave the window before
    // holds (setFixedWindowSize()).
    if (isSizeFixed())
        return;

    // A minimised window stands nowhere worth keeping, and reads as neither
    // maximised nor fullscreen: what was saved before it went holds.
    if (NativeWindow::isMinimized(this))
        return;

    // Only a windowed geometry is worth remembering.
    const bool maximized = NativeWindow::isMaximized(this);
    const bool fullScreen = NativeWindow::isFullScreen(this);
    if (!maximized && !fullScreen)
        m_normalGeometry = screenGeometry();

    UiInterfaceSettings* ui = settings()->uiInterface();
    ui->setWindowX(m_normalGeometry.x);
    ui->setWindowY(m_normalGeometry.y);
    ui->setWindowWidth(m_normalGeometry.width);
    ui->setWindowHeight(m_normalGeometry.height);
    ui->setWindowState(fullScreen  ? UiInterfaceSettings::WindowStateFullScreen
                       : maximized ? UiInterfaceSettings::WindowStateMaximized
                                   : UiInterfaceSettings::WindowStateNormal);
}

// ---------------------------------------------------------------------
// Events
// ---------------------------------------------------------------------

void MainWindow::paintEvent(Painter& painter)
{
    // The surface under the children. Over the background effect, what
    // lies on the material; not while the window is out of focus, which
    // shows no effect. Square: Windows rounds the window and draws its
    // border itself (NativeWindow::init(), NativeWindow::updateBorder()).
    const Theme& t = theme();
    const Color surface = WindowBackdrop::behind(this) ? t.backdropFill : t.windowBackground;
    painter.fillRect(RectF(rect()), surface);
}

void MainWindow::resizeEvent(const Size& oldSize, const Size& newSize)
{
    Window::resizeEvent(oldSize, newSize);
    // Into fullscreen or out of it is a new size as well, and the DWM
    // border goes and comes back with it.
    if (m_ready)
        NativeWindow::updateBorder(this);
    activateLayout();
    scheduleGeometrySave();
}

void MainWindow::activeChangeEvent(bool)
{
    if (m_ready)
        NativeWindow::updateBorder(this);
    update();
}

void MainWindow::onThemeChanged()
{
    if (m_ready) {
        NativeWindow::updateBorder(this);
        WindowBackdrop::apply(this, m_backdrop);
    }
    update();
}

bool MainWindow::closeEvent()
{
    // Write the geometry synchronously -- the delayed timer would not get
    // a chance to fire, and a window put away moves no more until it is
    // shown again.
    m_geometrySaveTimer.stop();
    saveGeometryNow();

    if (m_trayMode && !m_quitting) {
        // Put away in the tray, the application running on. Vetoed, so
        // the caller does not take the close for the end of it.
        hideWindow();
        return false;
    }

    Application::instance().quit();
    return true;
}

} // namespace nibbler
