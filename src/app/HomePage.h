#pragma once

// The main window's Home, the first item of its navigation: the model at
// work, the server's state, and what the application is -- its version, its
// update, where it lives -- laid out as Windows 11 Settings' Home.

#include "server/ServerPackageInstaller.h"
#include "ui/Widget.h"

#include <string>
#include <vector>

namespace nibbler {

class AppUpdater;
class CardPart;
class ComboBox;
class InfoBar;
class Label;
class PushButton;
class ScrollArea;
class ServerAppSettings;
class ServerController;
class ToggleSwitch;
class UiInterfaceSettings;

// The title, then what needs doing (an info bar, while something does),
// and the cards, one under the other, each the page's width. The Model
// card's header fills from the left as the model loads, the Server card's
// as an update installs:
//
//   Home
//   [!] Something went wrong  The server stopped.        [Try again]
//   +- App ------------------------------------------------------------+
//   | Version, Updates, Look for updates, Location, Settings and logs, |
//   | Source code, Licence                                             |
//   +------------------------------------------------------------------+
//   +- Model  The big model · Loading · 45% ------------------ [Load] -+
//   | Loaded model                                  [The big model v] |
//   | Conversation cache  312 of 400 requests resumed (78 %) · ...     |
//   | Add models, or set their options                        [Models] |
//   +------------------------------------------------------------------+
//   +- Server  Running -------------------------------------- [Stop] --+
//   | Version   1.0.0                              [Check for updates] |
//   | Address   http://127.0.0.1:8085                 [Open dashboard] |
//   | Log                                                   [Open log] |
//   | Location  ...                                      [Open folder] |
//   +------------------------------------------------------------------+
//   +- Setup ----------------------------------------------------------+
//   | Start the server whenever Nibbler starts                 Off [o] |
//   | Repair or move                             [Run the setup again] |
//   +------------------------------------------------------------------+
class HomePage : public Widget
{
public:
    // `updater`, the application's own update, and `ui`, where the
    // setting to check for one at start is kept: either may be null (no
    // update rows, no setting).
    HomePage(ServerController* controller, ServerAppSettings* settings, AppUpdater* updater,
             UiInterfaceSettings* ui, Widget* parent = nullptr);

    // The setup: to repair the installation or to move it.
    Signal<> setupRequested;
    Signal<> modelsRequested;

    // For the tests.
    InfoBar* notice() const { return m_info; }
    ComboBox* modelChoice() const { return m_choice; }
    PushButton* loadButton() const { return m_load; }
    PushButton* serverButton() const { return m_toggle; }
    PushButton* updateButton() const { return m_update; }
    std::string modelStatus() const;
    std::string modelLine() const;
    std::string versionLine() const;

protected:
    void showEvent() override;

private:
    void refresh();
    void refreshModel();
    // The model the list shows and the button is about.
    std::string chosen() const;
    void refreshApp();

    ServerController* m_controller;
    ServerAppSettings* m_settings;
    AppUpdater* m_updater;
    UiInterfaceSettings* m_ui;

    Widget* m_header;
    ScrollArea* m_scroll;
    Widget* m_page;

    InfoBar* m_info;
    // App.
    PushButton* m_releaseNotes;
    Label* m_appUpdate = nullptr;
    CardPart* m_appUpdatePart = nullptr;
    PushButton* m_appCheck = nullptr;
    PushButton* m_appInstall = nullptr;
    PushButton* m_appCancel = nullptr;
    ToggleSwitch* m_checkOnStart = nullptr;
    // Model.
    CardPart* m_modelHeader;
    Label* m_modelStatus;
    PushButton* m_load;
    ComboBox* m_choice;
    // The choice's models.
    std::vector<std::string> m_names;
    // The one of them chosen here last.
    std::string m_picked;
    Label* m_modelLine;
    Label* m_cache;
    CardPart* m_cachePart;
    // Server.
    CardPart* m_serverHeader;
    Label* m_status;
    PushButton* m_toggle;
    Label* m_version;
    PushButton* m_update;
    Label* m_address;
    PushButton* m_dashboard;
    PushButton* m_log;
    Label* m_location;
    // An update under way, and why the last one failed.
    PackageProgress m_package;
    std::string m_packageError;
    // Setup.
    ToggleSwitch* m_startOnLaunch;
};

} // namespace nibbler
