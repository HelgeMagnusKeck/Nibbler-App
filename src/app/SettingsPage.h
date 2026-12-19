#pragma once

#include "SettingsForm.h"
#include "ui/Widget.h"

#include <map>
#include <memory>
#include <vector>
#include <string>
#include <utility>

namespace nibbler {

class CardBuilder;
class CardPart;
class ComboBox;
class InfoBar;
class Label;
class PushButton;
class ScrollArea;
class ServerController;
class Slider;
class TextField;
class ToggleSwitch;
class Window;

// The server's settings, as Windows 11's Settings app lays a page out, one
// section at a time -- today one, Model configuration, with its cards
// Configuration, Pictures, Thinking, Compatibility and Performance (the
// network's settings are on Home, in its Server card) -- each the page of
// an item of the window's navigation pane (setSection()): the
// section's name as the title, then its rows, each row a card with the
// setting's name and a line on it at the left and its control at the
// right edge. The Performance card's header has a drop-down of presets
// (SettingsForm::performancePresets()) that sets its switches at once and
// shows Custom for any other mix.
//
//   Network
//   Saved in C:\...\Nibbler\settings.json, read as the server starts.
//   [ info bar: restart now, saved, not saved ]
//   +-------------------------------------------------------------+
//   | Port                                           [ 8085    ]  |
//   | The server answers on http://127.0.0.1:8085.                |
//   +-------------------------------------------------------------+
//   ...
//   -----------------------------------------------------------------
//   [Reset to defaults]                  [Discard changes] [ Save ]
//
// The sections are one form: what is typed in one stays as another is
// shown, and Save, Discard changes and Reset to defaults are for all of
// them; Reset to defaults is the page's only way back to the defaults.
// What is typed is checked as it is typed against what the server takes
// (SettingsForm); a row says what is wrong under it, and Save waits until
// nothing is. Save writes settings.json
// (ServerController::saveSettings()); a server that is up goes on with
// what it was started with until it is restarted, which the info bar
// offers.
//
// A row whose option the installed server does not take, as its --help
// says (ServerController::serverOptions()), is disabled, and says so.
class SettingsPage : public Widget
{
public:
    SettingsPage(ServerController* controller, Window* owner, Widget* parent = nullptr);

    // The sections, in the order the navigation lists them: their names,
    // and the 16 px icon each has there.
    int sectionCount() const { return static_cast<int>(m_groups.size()); }
    std::string sectionTitle(int index) const;
    std::string sectionIcon(int index) const;
    // The section shown, its rows scrolled to the top.
    int section() const { return m_section; }
    void setSection(int index);

    // The settings as saved, what was typed and not saved thrown away.
    void reload();

    // What the page holds now.
    const SettingsForm& form() const { return m_form; }
    // Saves what the page holds, where it is all valid; false where it is
    // not, or where the file could not be written.
    bool save();
    // Every field to its default; saved with Save.
    void resetToDefaults();
    // Back to what is saved.
    void discardChanges();

    // ---- for the tests ----
    TextField* textField(SettingsField field) const;
    // The row's switch: the on/off rows', and the 8-bit prompt path's.
    ToggleSwitch* toggleSwitch(SettingsField field) const;
    // The context length's slider, and what its readout says.
    Slider* slider(SettingsField field) const;
    std::string sliderReadout(SettingsField field) const;
    // The row's part of its card, and its message under the control.
    CardPart* row(SettingsField field) const;
    // The card under a header ("Configuration", "Performance"): the header
    // its first part, the rows after it; nullptr for none.
    Widget* card(const std::string& title) const;
    std::string rowMessage(SettingsField field) const;
    PushButton* saveButton() const { return m_save; }
    PushButton* discardButton() const { return m_discard; }
    PushButton* resetAllButton() const { return m_resetAll; }
    ComboBox* presetBox() const { return m_preset; }
    InfoBar* infoBar() const { return m_info; }
    ScrollArea* scrollArea() const { return m_scroll; }

protected:
    void showEvent() override;

private:
    struct Row {
        CardPart* card = nullptr;
        Label* message = nullptr;
        TextField* text = nullptr;
        ToggleSwitch* toggle = nullptr;
        Slider* slider = nullptr;
        Label* readout = nullptr;
    };

    // A section: its rows' column, its name and its icon in the
    // navigation.
    struct Group {
        Widget* column = nullptr;
        std::string title;
        std::string icon;
    };

    Widget* group(Widget* content, const char* title, const char* icon);
    // A card in `section`, as the Home page's are (CardBuilder): `title`
    // on a header part of its own where given, the rows added to it as its
    // parts. Returns the card, which addRow() and the like take.
    // `open`: whether a titled card starts open.
    Widget* card(Widget* section, const char* title, const std::vector<Widget*>& trailing = {},
                 bool open = true);
    Row& addRow(Widget* group, SettingsField field, const char* name, const char* note,
                Widget* control);
    TextField* addTextRow(Widget* group, SettingsField field, const char* name, const char* note,
                          int width, const std::string& placeholder = {});
    ToggleSwitch* addSwitchRow(Widget* group, SettingsField field, const char* name,
                               const char* note);
    // The context length: a slider of fixed steps, the value beside it.
    void addContextRow(Widget* group);
    // The context length in the form onto its slider and readout.
    void showContext();
    // The requests at once: a slider of 1 to 32, the number beside it.
    void addSlotsRow(Widget* group);
    void showSlots();
    // The row's text box, its edits going into the form.
    void connectText(Row& row, TextField* text, SettingsField field);

    // Puts `form` into the controls, saying nothing.
    void showForm();
    // A control changed `m_form`: the rows' messages, the buttons.
    void formChanged();
    // What the server takes and what is switched off: which rows are on.
    void refreshRows();
    void refreshInfo();
    void browseW4File();
    bool fileExists(const std::string& path) const;

    ServerController* m_controller;
    Window* m_owner;
    // What is saved, and what the page holds.
    SettingsForm m_saved;
    SettingsForm m_form;
    // Set while the controls are being filled from the form, when their
    // signals are not the user's.
    bool m_loading = false;
    // The last save's outcome, for the info bar until the next edit.
    bool m_justSaved = false;
    std::string m_saveError;

    std::map<SettingsField, Row> m_rows;
    std::vector<Group> m_groups;
    // Every card's builder, by its card; its title where it has one.
    std::vector<std::unique_ptr<CardBuilder>> m_builders;
    std::map<Widget*, CardBuilder*> m_builderOf;
    std::vector<std::pair<std::string, Widget*>> m_titled;
    int m_section = -1;
    Widget* m_header = nullptr;
    Label* m_title = nullptr;
    Widget* m_footer = nullptr;
    Label* m_where = nullptr;
    InfoBar* m_info = nullptr;
    ScrollArea* m_scroll = nullptr;
    Widget* m_content = nullptr;
    PushButton* m_save = nullptr;
    PushButton* m_discard = nullptr;
    PushButton* m_resetAll = nullptr;
    PushButton* m_browse = nullptr;
    // The Performance card's presets.
    ComboBox* m_preset = nullptr;
    Label* m_portNote = nullptr;
};

} // namespace nibbler
