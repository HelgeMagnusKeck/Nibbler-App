#pragma once

// The Models page: every model the server has and every one it could have,
// as cards (ModelCards), under what stands in the way of using them.

#include "ui/Widget.h"

#include <string>

namespace nibbler {

class InfoBar;
class ModelCards;
class ServerController;
class Window;

class ModelsPage : public Widget
{
public:
    // `owner`, the dialogs' window, may be null (the tests).
    ModelsPage(ServerController* controller, Window* owner, Widget* parent = nullptr);

    ModelCards* cards() const { return m_cards; }
    InfoBar* notice() const { return m_info; }

    // A model's options were asked for.
    Signal<std::string> optionsRequested;
    // The setup was: no server is installed.
    Signal<> setupRequested;

protected:
    void showEvent() override;

private:
    void refresh();

    ServerController* m_controller;
    InfoBar* m_info;
    ModelCards* m_cards;
};

} // namespace nibbler
