#pragma once

#include "ui/Widget.h"

#include <string>

namespace nibbler {

class InfoBar;
class Label;
class ProgressBar;
class PushButton;
class ServerController;
class SpeedChart;
struct ModelInstallProgress;
struct PackageProgress;

// What the tray icon's flyout shows, framed as Windows 11's Quick Settings
// flyout (QuickSettingsStyle): the two speeds as one SpeedChart of two
// lines, their figures in its top corners and the app's name and version
// small between their names -- the lines the whole width and up to the
// top, behind the texts -- the chart standing on a hairline the
// whole width -- the chart's zero, and the line over the footer -- and
// under it, on the same ground, the button that loads and unloads the
// model, a line with the model's state and, while the server answers, its
// address as a link to the dashboard, and the gear that opens Nibbler's
// window on its settings.
//
//   o Writing    Nibbler 0.1.0   o Reading
//   52.3 tok/s               1,234 tok/s
//     ___/\___/\_____/--\___/\___o
//   ------------------------------------   the hairline; the progress bar
//   [>]  Loaded   http://127.0.0.1:8085 [*]   over it, while it loads
//
// Until the setup is through an info bar says so in the speeds' place, and
// leads to it; one that asks for a repair or shows a failure stands over
// them and leads to the window as well.
class FlyoutView : public Widget
{
public:
    FlyoutView(ServerController* controller, Widget* parent = nullptr);

    // The main window asked for: the info bar's button.
    Signal<> openRequested;
    // The main window asked for on the server's settings: the gear.
    Signal<> settingsRequested;
    // The flyout's work is done: an action that leaves it -- the main
    // window opened.
    Signal<> dismissRequested;
    // What it shows has changed, and with it, perhaps, its height.
    Signal<> sizeChanged;

    // The setup is through; until then the flyout leads to it.
    void setSetupDone(bool done);

    // The footer's progress bar, along its top edge. For the tests.
    ProgressBar* progressBar() const;

    // What the footer shows, and the chart of the speeds. For the tests:
    // the footer's tiles and words are painted widgets of this class's own.
    struct FooterShown {
        bool toggle = false;      // play/stop, once there is a model to load
        std::string toggleIcon;   // its glyph's SVG
        int toggleIconSize = 0;
        std::string gearIcon;
        int gearIconSize = 0;
        Size tileSize;            // both tiles: square, as large as each other
        std::string state;        // what the model is doing
        bool address = false;     // the server's address, while it answers
        std::string addressText;
    };
    FooterShown footerShown() const;
    // The gear clicked, as a click inside it would. For the tests.
    void clickGear();
    SpeedChart* speedChart() const { return m_chart; }

private:
    class Footer;
    class FooterText;
    class FooterTile;

    void refresh();
    // Which of the info bar and the chart show, and the room round them.
    void arrange(bool infoShown, bool chartShown);
    void showInstallProgress(const std::string& what, double fraction);

    ServerController* m_controller;
    bool m_setupDone = false;

    Widget* m_upper;
    InfoBar* m_info;
    SpeedChart* m_chart;

    Footer* m_footer;
    FooterTile* m_toggle;
    FooterText* m_state;
    FooterText* m_address;
    FooterTile* m_settings;

    // A setup job's progress, while one runs: what it does, how far.
    std::string m_jobText;
    double m_jobFraction = -1;
};

} // namespace nibbler
