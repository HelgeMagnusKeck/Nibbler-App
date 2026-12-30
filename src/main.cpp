// Native code for Windows and Linux on ARM64 and x64 only, as
// CMakeLists.txt also insists; ARM64EC is neither.
#if !((defined(_WIN32) && (defined(_M_ARM64) || (defined(_M_X64) && !defined(_M_ARM64EC))))                        \
      || (defined(__linux__) && (defined(__aarch64__) || defined(__x86_64__))))
#error "Nibbler is built for Windows and Linux on ARM64 and x64 only."
#endif

#include "app/MainWindow.h"
#include "app/NibblerApp.h"
#include "app/Services.h"
#include "core/MainThread.h"
#include "core/settings/SettingsManager.h"
#include "core/utils/SingleInstanceGuard.h"
#include "platform/TrayIcon.h"
#include "theme/ThemeManager.h"
#include "ui/Application.h"

namespace {

// The size the OS window is created with. It is created hidden and
// MainWindow::restoreAndShow() applies the saved geometry before it is
// shown, so this is never seen.
constexpr nibbler::Size kInitialSize(nibbler::UiInterfaceSettings::DefaultWindowWidth,
                                   nibbler::UiInterfaceSettings::DefaultWindowHeight);

} // namespace

// Entry point.
//
// The order is not incidental:
//
//   * The single-instance guard runs before anything expensive, so a
//     second launch asks the first to come forward and exits without
//     touching the settings database -- or opening an OS window.
//   * Services::initialize() brings up the logger and the settings. It
//     runs before the Application so the window system's start-up lines
//     reach the log.
//   * The Application exists before any widget: the Window registers with
//     it in its constructor.
//   * The theme is attached before the first widget exists, so nothing is
//     built with the wrong scheme and then restyled.
//   * The application lives in the notification area: it starts as its
//     tray icon alone, a click on the icon shows its flyout and a double
//     click the window (MainWindow::present()). The first start says so in
//     a notification, once, and opens the window on the setup
//     (NibblerApp). Where the taskbar takes no icon -- Explorer not
//     running -- it starts as its window, as nothing of it could be
//     reached otherwise.
//   * The server the application started is stopped as it ends
//     (NibblerApp::shutdown()), after the event loop and before the
//     window and the settings go.
int main()
{
    nibbler::MainThread::adopt();

    nibbler::SingleInstanceGuard singleInstance("Nibbler-SingleInstance");
    if (!singleInstance.tryAcquire())
        return 0;

    nibbler::Services& services = nibbler::Services::instance();
    services.setSingleInstanceGuard(&singleInstance);
    services.initialize();

    int code = 0;
    {
        nibbler::Application app("Nibbler", kInitialSize);

        nibbler::ThemeManager::instance().attachSettings(services.settings()->personalization());

        nibbler::MainWindow window;

        nibbler::TrayIcon tray("Nibbler");
        window.attachTrayIcon(&tray);
        nibbler::NibblerApp nibblerApp(&window, &tray, services.settings()->server(),
                                       services.settings()->uiInterface());
        if (!tray.available()) {
            window.restoreAndShow();
        } else {
            nibbler::UiInterfaceSettings* ui = services.settings()->uiInterface();
            if (!ui->trayNoticeShown()) {
#ifdef _WIN32
                // Windows 11 keeps a new icon under the arrow beside the
                // clock, where a first start could look like nothing at all.
                if (tray.notify("Nibbler is in the notification area",
                                "Click its icon to load or unload the model, double-click it to "
                                "open Nibbler. Windows may keep the icon under the arrow beside "
                                "the clock."))
                    ui->setTrayNoticeShown(true);
#else
                // GNOME shows the icon at the right of the top bar, where
                // a start with no window could look like nothing at all.
                if (tray.notify("Nibbler is in the top bar",
                                "Click its icon to load or unload the model; its menu opens "
                                "Nibbler."))
                    ui->setTrayNoticeShown(true);
#endif
            }
        }
        nibblerApp.start();

        code = app.exec();
        nibblerApp.shutdown();
    }

    services.shutdown();
    return code;
}
