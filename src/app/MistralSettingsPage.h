#pragma once

// The Mistral 5 Nano server's settings page: its start options, kept in
// Nibbler's own settings (the server has no settings.json), in the cards
// the Qwen server's settings page has.

#include "server/MistralServer.h"
#include "ui/Widget.h"

#include <map>
#include <string>
#include <vector>

namespace nibbler {

class InfoBar;
class Label;
class PushButton;
class ScrollArea;
class ServerController;
class TextField;
class ToggleSwitch;

// Under the heading, the folders (and the way to change them: the setup
// again), then the cards, each row a setting's name with a line on it and
// its control at the right:
//
//   Network         Port, Local network, API key
//   Configuration   Context, Requests at once
//   Performance     8-bit trunk, 8-bit head, head screen, 8-bit prompt
//                   rows, 4-bit trunk with its groups and side file,
//                   two-term FP4 prompt rows, prompt experts on FP4, FP8
//                   caches, sparse experts, MTP drafts, frequent ids, copy
//                   drafts
//   Cache           Conversation cache, snapshots, snapshot stride, prompt
//                   rows per round
//   -----------------------------------------------------------------
//   [Reset to defaults]                  [Discard changes] [ Save ]
//
// The defaults are the server's fastest measured set (its start script's
// -Best) but for the 4-bit trunk, whose calibrated side file is not
// published. What is typed is checked as it is typed (mistralProblems());
// a row says what is wrong under it, and Save waits until nothing is. A
// row whose option the server's --help does not list is disabled and says
// so; one that only acts with another (the head screen with the 8-bit
// head) is disabled while that one is off. A server that is up goes on
// with what it was started with until it is restarted, which the info bar
// offers. The Qwen server's own parts -- the memory plan, the W4 side
// file, the presets -- have no place here.
class MistralSettingsPage : public Widget
{
public:
    explicit MistralSettingsPage(ServerController* controller, Widget* parent = nullptr);
    ~MistralSettingsPage() override;

    // The form as typed, and as saved.
    const MistralSettings& form() const { return m_form; }
    const MistralSettings& saved() const { return m_saved; }
    // Reads the kept settings again, dropping what was typed.
    void reload();
    bool canSave() const;
    bool save();
    void discard();
    void resetToDefaults();

    // For the tests: a row by its field ("port", "kv8", ...), typed into or
    // switched as the user would, and what it shows.
    void typeInto(const std::string& field, const std::string& text);
    void switchTo(const std::string& field, bool on);
    bool rowEnabled(const std::string& field) const;
    std::string rowLine(const std::string& field) const;
    bool rowInvalid(const std::string& field) const;
    std::string stateText() const;

    // "Change folders": the Mistral server's setup again.
    Signal<> setupRequested;

protected:
    void showEvent() override;

private:
    struct Row;

    void buildRows(Widget* page);
    // After an edit: the problems, the rows' states and the buttons.
    void refresh();
    // The controls from the form, as on a reload.
    void fill();
    Row* row(const std::string& field);
    const Row* row(const std::string& field) const;

    ServerController* m_controller;
    MistralSettings m_form;
    MistralSettings m_saved;
    // Numbers as typed, until they are numbers: the form keeps the last
    // good one.
    std::map<std::string, std::string> m_typed;
    std::vector<Row> m_rows;
    bool m_filling = false;
    bool m_justSaved = false;
    std::string m_error;

    ScrollArea* m_scroll;
    Label* m_folders;
    InfoBar* m_info;
    PushButton* m_reset;
    PushButton* m_discard;
    PushButton* m_save;
};

} // namespace nibbler
