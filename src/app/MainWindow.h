#pragma once

#include "core/Timer.h"
#include "ui/Window.h"
#include "widgets/WindowBackdrop.h"

namespace nibbler {

class TrayIcon;
class WindowTitleBar;

// The application window.
//
// A frameless window whose custom title bar carries the title and the
// window buttons, last, as Windows has them. Below it is the content area,
// empty for now. Windows gives it its resize borders through the native
// hit test, and rounds it and draws its border itself.
//
// Kept here: the geometry and its persistence, the window's surface, the
// background effect, and the shutdown.
//
// With the tray icon (attachTrayIcon(), setTrayMode()), the application
// lives in the notification area: the window starts put away, present()
// brings it up, and closing it puts it away again; only quitApplication()
// ends the application. Without one, closing the window quits.
class MainWindow : public Window
{
public:
    MainWindow();
    ~MainWindow() override;

    // Restores the saved geometry and shows the window. A maximised or
    // fullscreen state is applied once the window is on screen.
    void restoreAndShow();

    // The window as the user asks for it -- from the tray icon, or by
    // starting the application again: shown if it is put away, as it was
    // left, restored if it is minimised, and brought to the front with the
    // focus. The first time, the saved geometry and state are restored.
    void present();

    // Whether closing the window puts it away rather than quitting: while
    // the application has its tray icon.
    void setTrayMode(bool on) { m_trayMode = on; }
    bool trayMode() const { return m_trayMode; }

    // Gives the window a fixed size -- `size`, or less where the screen's
    // work area is smaller -- as a wizard has it: no resize borders, no
    // maximise button and no Snap. A maximised, fullscreen or minimised
    // window is restored to it first, centred where it stood. Put away, it
    // takes the size as it comes up again. While the size is fixed the
    // geometry is not saved, so what the user gave the window before comes
    // back with clearFixedWindowSize(), maximised or fullscreen included.
    void setFixedWindowSize(const Size& size);
    void clearFixedWindowSize();
    bool isSizeFixed() const { return !m_fixedSize.isEmpty(); }

    // Follows `tray`: its Open presents the window, its Quit ends the
    // application, and tray mode is on while the icon is in the
    // notification area. Should the
    // icon be lost -- not added again after Explorer restarted -- a window
    // put away comes up, as nothing of the application could be reached
    // otherwise.
    void attachTrayIcon(TrayIcon* tray);

    // Ends the application, the window put away or not: the tray menu's
    // Quit. The geometry is saved as for a close.
    void quitApplication();

    // The area under the title bar, for what the application shows.
    Widget* content() const { return m_content; }
    // The title bar, for the navigation's pane toggle it carries
    // (WindowTitleBar::paneToggle()).
    WindowTitleBar* titleBar() const { return m_titleBar; }

    // While it has the focus.
    bool showsBackgroundEffect() const override { return isActiveWindow(); }

protected:
    void paintEvent(Painter& painter) override;
    void resizeEvent(const Size& oldSize, const Size& newSize) override;
    bool closeEvent() override;
    void activeChangeEvent(bool active) override;
    void showEvent() override;
    void onThemeChanged() override;

private:
    void scheduleGeometrySave();
    void saveGeometryNow();
    Rect savedGeometry() const;
    void applyPendingWindowState();
    // The fixed size centred on `around`, inside the work area of the
    // screen that holds its centre.
    Rect fixedGeometry(const Rect& around) const;
    // Puts the shown window at its fixed size, unresizable.
    void applyFixedSize();

    WindowTitleBar* m_titleBar;
    Widget* m_content;

    Timer m_geometrySaveTimer;
    Rect m_normalGeometry;
    int m_pendingWindowState = 0;
    // The fixed size (setFixedWindowSize()); empty while the window is
    // resizable. Pending while the window is put away.
    Size m_fixedSize;
    bool m_fixedSizePending = false;
    bool m_ready = false;
    bool m_trayMode = false;
    // Set by quitApplication(), so the close it runs quits even in tray
    // mode.
    bool m_quitting = false;

    // The background effect as last handed to the system and the
    // renderer; see WindowBackdrop::apply().
    WindowBackdrop::Applied m_backdrop;
};

} // namespace nibbler
