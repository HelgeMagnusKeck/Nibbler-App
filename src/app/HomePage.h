#pragma once

// The main window's Home, the first item of its navigation: the server's
// state and the model's load button, and what it is, laid out as Windows
// 11 Settings' Home.

#include "ui/Widget.h"

namespace nibbler {

class InfoBar;
class Label;
class ProgressBar;
class PushButton;
class ScrollArea;
class ServerAppSettings;
class ServerController;
class ToggleSwitch;

// The title, then a hero -- the mark, the state, the load button -- and
// under it the cards, one under the other, each the page's width. A card
// is a header part and rows, 2 apart, the page's ground between them, as
// Settings' Home cards are:
//
//   Home
//   [mark]  Nibbler                                  [ Load the model ]
//           Running · Serving on 127.0.0.1:8085
//   [==========              ]                       while it loads
//   +- Server ---------------------------------------------------------+
//   | Version   0.2.2                              [Check for updates] |
//   | Address   http://127.0.0.1:8085              [Open dashboard]    |
//   | Location  ...                                [Open folder]       |
//   +------------------------------------------------------------------+
//   +- Setup ----------------------------------------------------------+
//   | Load the model whenever Nibbler starts                   Off [o] |
//   | Repair, update or move                   [Run the setup again]   |
//   +------------------------------------------------------------------+
class HomePage : public Widget
{
public:
    HomePage(ServerController* controller, ServerAppSettings* settings, Widget* parent = nullptr);

    // Run the setup again: to repair the installation, update the model or
    // move it.
    Signal<> setupRequested;

protected:
    void showEvent() override;

private:
    void refresh();

    ServerController* m_controller;
    ServerAppSettings* m_settings;

    Widget* m_header;
    ScrollArea* m_scroll;
    Widget* m_page;

    Label* m_status;
    PushButton* m_toggle;
    ProgressBar* m_progress;
    InfoBar* m_info;
    Label* m_version;
    PushButton* m_checkUpdates;
    Label* m_address;
    PushButton* m_dashboard;
    Label* m_location;
    ToggleSwitch* m_loadOnStart;
};

} // namespace nibbler
