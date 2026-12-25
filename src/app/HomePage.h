#pragma once

// The main window's Home, the first item of its navigation: the server's
// state and the model's load button, what the application is -- its
// version, its update, where it lives -- and what the server is, laid out
// as Windows 11 Settings' Home.

#include "SettingsForm.h"
#include "server/MistralServer.h"
#include "ui/Widget.h"

#include <array>

namespace nibbler {

class AppUpdater;
class CardPart;
class ExpanderHeader;
class InfoBar;
class Label;
class PushButton;
class ScrollArea;
class ServerAppSettings;
class ServerController;
struct ServerStatus;
class TextField;
class ToggleSwitch;
class UiInterfaceSettings;

// The title, then what needs doing (an info bar, while something does),
// and the cards, one under the other, each the page's width. A card is a
// header part and rows, 2 apart, the page's ground between them, as
// Settings' Home cards are. The Server card's header carries the server's
// state and the load button, and fills from the left as the model loads:
//
//   Home
//   [!] Something went wrong  The server stopped.        [Try again]
//   +- App ------------------------------------------------------------+
//   | Version   0.1.0 (arm64), built ... from ...      [Release notes] |
//   | Updates   Nibbler is up to date.             [Check for updates] |
//   |           [Update] once a newer version is out, [Cancel] while   |
//   |           it downloads                                           |
//   | Check for updates when Nibbler starts                     On [o] |
//   | Location  C:\Program Files\Nibbler                 [Open folder] |
//   | Settings and logs  ...\AppData\Roaming\Nibbler     [Open folder] |
//   | Source code  github.com/...                     [Open on GitHub] |
//   | Licence   MIT ...         [Licence] [Notices]  where they are    |
//   +------------------------------------------------------------------+
//   +------------------------------------------------------------------+
//   | Server  Running · Serving on 127.0.0.1:8085  [Unload the model] |
//   +------------------------------------------------------------------+
//   | Version   0.3.1                              [Check for updates] |
//   | Address   http://127.0.0.1:8085              [Open dashboard]    |
//   | Conversation cache  312 of 400 requests resumed (78 %) · ...     |
//   |           (while the server runs and reports it)                 |
//   | Side file off: slower writing and reading      [Open the setup]  |
//   |           (while settings.json turns the W4 side file off)       |
//   | Wrong W4 file: slower writing and reading [Open the W4 settings] |
//   |           (while its W4 file is there but not the side file)     |
//   | Location  ...                                [Open folder]       |
//   | Network                                                      [v] |
//   |   Port, Local network, API key, Allowed host names, Trusted web  |
//   |   pages                        [Restart now] [Discard] [Save]    |
//   +------------------------------------------------------------------+
//   +- Models ---------------------------------------------------------+
//   | Active model Qwen4-35B-A3B           [Switch to Mistral 5 Nano] |
//   |           (a switch for each other one that is there)            |
//   | Mistral 5 Nano  its folder, or what it is          [Add] [Remove] |
//   | Nemotron Cascade-3  the same              [Add, Settings] [Remove] |
//   +------------------------------------------------------------------+
//   +- Setup ----------------------------------------------------------+
//   | Load the model whenever Nibbler starts                   Off [o] |
//   | Repair, update or move                   [Run the setup again]   |
//   +------------------------------------------------------------------+
//
// With the Mistral 5 Nano server the one that runs, the Server card shows
// its version, address and folder, as the Nemotron Cascade-3 one's does,
// and the update where its program is in Nibbler's own folder for it (one in
// a folder of the user's is the user's to update); the Qwen server's own
// rows -- the side file and the W4 file -- are left out. The
// Network part is the active server's: the Qwen server's settings.json, or
// the other servers' options in Nibbler's own settings (their settings
// pages have no network rows), with their own checks (a port of their own)
// and options greyed where the server's --help does not list them.
class HomePage : public Widget
{
public:
    // `updater`, the application's own update, and `ui`, where the
    // setting to check for one at start is kept: either may be null (no
    // update rows, no setting).
    HomePage(ServerController* controller, ServerAppSettings* settings, AppUpdater* updater,
             UiInterfaceSettings* ui, Widget* parent = nullptr);

    // Run the setup again: to repair the installation, update the model or
    // move it.
    Signal<> setupRequested;
    // "Update to <version>": the server's new release, installed now.
    Signal<> serverUpdateRequested;
    // "Open the setup" beside the note that the side file is off: the
    // setup's Model step, where it is turned on and downloaded.
    Signal<> sideFileRequested;
    // "Open the W4 settings" beside the note that settings.json's W4 file
    // is not the side file: the Model page's W4 side file part.
    Signal<> w4FileRequested;
    // "Add" beside Mistral 5 Nano: its setup, beside the Qwen server.
    Signal<> addMistralRequested;
    // "Add" beside Nemotron Cascade-3, or "Repair" where what Nibbler
    // installed of it is not all there: its setup.
    Signal<> addCascadeRequested;
    // "Settings" beside it, or the user's folders to be put right: its page.
    Signal<> cascadeRequested;

protected:
    void showEvent() override;

private:
    void refresh();
    void refresh(const ServerStatus& status);
    void refreshCache();
    void refreshApp();
    // The Models card: which runs, the switches, the Mistral and Cascade
    // servers added or not.
    void refreshModels();
    // The Cascade server set up, or one of its folders at least.
    bool cascadeKept() const;
    // Something of it is missing in folders of the user's own, not in the
    // application's.
    bool cascadeFoldersGone() const;
    // The Server card's Network part: the active server's network keys,
    // saved from here (the settings pages leave them as they are kept).
    void buildNetwork(class CardBuilder& card);
    void reloadNetwork();
    void networkChanged();
    void saveNetwork();
    // What is wrong with a network row as typed, "" if nothing.
    std::string networkProblem(SettingsField field) const;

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
    // Server: the header's part (its fill the load's progress), the state
    // in it and the load button.
    CardPart* m_serverHeader;
    Label* m_status;
    PushButton* m_toggle;
    Label* m_version;
    PushButton* m_checkUpdates;
    Label* m_address;
    PushButton* m_dashboard;
    // The conversation cache's counters, while the server runs and reports
    // them (servers after 0.4.6); the row is left out otherwise.
    Label* m_cache = nullptr;
    CardPart* m_cachePart = nullptr;
    // While the side file is off (ServerController::sideFileOff()): what
    // that costs, and the way to the setup that turns it on.
    Label* m_sideFile = nullptr;
    CardPart* m_sideFilePart = nullptr;
    // While settings.json's W4 file is there but is not the side file
    // (Installation::w4FileWrong()): as slow, and the way to its row.
    Label* m_w4Wrong = nullptr;
    CardPart* m_w4WrongPart = nullptr;
    Label* m_location;
    ToggleSwitch* m_loadOnStart;
    // Models: none of it where the build has one server alone.
    Label* m_running = nullptr;
    // One for each kind, in ServerKinds::kAll's order.
    std::array<PushButton*, ServerKinds::kAll.size()> m_switches {};
    Label* m_mistralLine = nullptr;
    PushButton* m_mistralAdd = nullptr;
    PushButton* m_mistralRemove = nullptr;
    std::string m_modelsError;
    Label* m_cascadeLine = nullptr;
    PushButton* m_cascadeOpen = nullptr;
    PushButton* m_cascadeRemove = nullptr;
    std::string m_cascadeError;
    // Network: what is saved, what is typed; the rows' controls and the
    // lines under their names (a problem replaces a line's note).
    SettingsForm m_netSaved;
    SettingsForm m_netForm;
    // Whose they are.
    ServerKind m_netKind = ServerKind::Qwen;
    ExpanderHeader* m_netHead = nullptr;
    TextField* m_port = nullptr;
    ToggleSwitch* m_lan = nullptr;
    TextField* m_apiKey = nullptr;
    TextField* m_hosts = nullptr;
    TextField* m_origins = nullptr;
    Label* m_portLine = nullptr;
    Label* m_lanLine = nullptr;
    Label* m_keyLine = nullptr;
    Label* m_hostsLine = nullptr;
    Label* m_originsLine = nullptr;
    Label* m_netState = nullptr;
    PushButton* m_netRestart = nullptr;
    PushButton* m_netDiscard = nullptr;
    PushButton* m_netSave = nullptr;
    bool m_netLoading = false;
    std::string m_netError;
    bool m_netJustSaved = false;
};

} // namespace nibbler
