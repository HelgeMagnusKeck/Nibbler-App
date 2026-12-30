#pragma once

// A page of settings: its title, an info bar for what became of them, the
// cards with the rows, and at the foot, outside the scrolling, the buttons
// for all of them.

#include "core/Signal.h"
#include "ui/Widget.h"

#include <string>

namespace nibbler {

class InfoBar;
class Label;
class PushButton;
class ScrollArea;
class ServerController;

class FormPage : public Widget
{
public:
    // Something is changed, and all of it can be taken.
    virtual bool canSave() const = 0;
    virtual bool save() = 0;
    virtual void discard() = 0;
    virtual void resetToDefaults() = 0;

    // What the info bar says and offers; empty while it is hidden.
    std::string stateText() const;
    std::string stateAction() const;
    void clickStateAction();

    // The arrow before the title, where the page has one.
    Signal<> back;

protected:
    FormPage(ServerController* controller, const std::string& title, bool withBack, Widget* parent);

    // The column for the cards, emptied and scrolled to its top.
    Widget* newCards();
    void setSubtitle(const std::string& text);
    // The foot and the info bar; `changed`: something differs from what is
    // saved.
    void refreshState(bool changed);
    // Keeps `error` of a save, or that it went through.
    void setSaved(bool ok, const std::string& error);
    void clearSaved();

    ServerController* m_controller;

private:
    Label* m_title;
    Label* m_subtitle;
    ScrollArea* m_scroll;
    InfoBar* m_info;
    PushButton* m_reset;
    PushButton* m_discard;
    PushButton* m_save;
    std::string m_error;
    bool m_justSaved = false;
};

} // namespace nibbler
