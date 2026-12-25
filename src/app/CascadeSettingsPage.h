#pragma once

// The Nemotron Cascade-3 server's page: its two folders, picked here and
// used where they are, what its settings take of the memory, and its start
// options, in the cards the other servers' pages have.

#include "MemoryPreview.h"
#include "SideDownload.h"
#include "server/CascadeServer.h"
#include "ui/Widget.h"

#include <map>
#include <memory>
#include <string>
#include <vector>

namespace nibbler {

class InfoBar;
class Label;
class MemoryBar;
class PushButton;
class ScrollArea;
class ServerController;
class TextField;
class ToggleSwitch;
class Window;

// As the other servers' settings pages, on the navigation's Model item while
// this server is the active one, and from Home's Models card before that:
//
//   Model
//   [!] a problem, a restart due, the switch to this model
//   +- Folders -------------------------------------------------------+
//   | Server folder   ...                                    [Browse] |
//   | Model folder    ...                                    [Browse] |
//   | Model files     Hugging Face                   [Open web page] |
//   +- Memory                                     Fits / After Save --+
//   | the verdict, and the bars of the GPU's memory and the RAM       |
//   +- Configuration -------------------------------------------------+
//   | Context length                             256K ------------[o] |
//   | Requests at once                              1 [o]------------ |
//   | Snapshots and their stride, Conversations in RAM, Thinking      |
//   | loop, Answer room, Unknown tool calls as text, Model name       |
//   +- Performance ---------------------------------------------------+
//   | Drafts from the text, Wide copy rounds, Draft model             |
//   | Draft model folder  ...            Licence [Download] [Browse]  |
//   | 8-bit attention cache, Prompt rows per pass, Keep the GPU awake |
//   +-----------------------------------------------------------------+
//   [Reset to defaults]                       [Discard changes] [Save]
//
// A folder picked for the server or the model is checked and kept at once
// (no Save), and refused with the reason where it is not what it should be;
// the draft model's is a setting as the rows beside it. It can be downloaded
// (SideDownloadButton) into the server's own folder, or one that is on this
// PC already used where it is: either way the folder is in the form then and
// the draft model on, for Save. The network is on Home, as the other
// servers' is.
//
// The Memory card shows the server's own plan (--plan) of the form, as the
// Mistral server's page does, also while another model is the active one:
// as after the switch to this one. A server that lists no --plan (0.4.12
// and before, which has no figures) gets one line instead of the bars. A
// row whose option the server does not list is greyed and says so; the
// requests at once, which no server before had, are left out.
class CascadeSettingsPage : public Widget
{
public:
    // `owner`, the folder dialogs' window, may be null (tests).
    CascadeSettingsPage(ServerController* controller, Window* owner, Widget* parent = nullptr);
    ~CascadeSettingsPage() override;

    // A folder picked for the server: its program is asked what it is on a
    // thread, and the folder kept if it is this server.
    void useServerFolder(const std::string& folder);
    // A folder picked for the model.
    void useModelFolder(const std::string& folder);
    // A folder picked for the draft model: into the form, turned on.
    void useDrafterFolder(const std::string& folder);

    // For the tests: what is typed, switched and shown, a row by its field
    // ("ctx", "copyDrafts", ...).
    CascadeSettings form() const { return m_form; }
    // The sliders ("ctx", "slots"), to a step as by a drag.
    void moveSlider(const std::string& field, int index);
    int sliderValue(const std::string& field) const;
    std::string sliderReadout(const std::string& field) const;
    void typeInto(const std::string& field, const std::string& text);
    void switchTo(const std::string& field, bool on);
    bool canSave() const;
    bool save();
    void discard();
    void resetToDefaults();
    std::string serverLine() const;
    std::string modelLine() const;
    std::string rowLine(const std::string& field) const;
    bool rowEnabled(const std::string& field) const;
    bool rowShown(const std::string& field) const;
    std::string stateText() const;
    std::string stateAction() const;
    void clickStateAction();
    bool browseEnabled() const;
    // The draft model's download.
    SideDownloadButton& draftButton() const { return *m_draft; }

    // The Memory card: on show, its header's state, its verdict or the one
    // line it has instead, its bars (0 the GPU's memory, 1 the RAM's; none
    // without figures), the line under a row on what that takes, and the
    // one under the context where less of it fits.
    bool memoryShown() const;
    std::string memoryStatus() const;
    std::string memoryText() const;
    std::string memoryNote() const;
    MemoryBar* memoryBar(int index) const;
    std::string memoryCost(const std::string& field) const;
    std::string contextFit() const;
    MemoryPreview& memoryPreview() { return m_preview; }

protected:
    void showEvent() override;

private:
    struct Row;

    void buildRows(Widget* cards);
    void buildMemory(Widget* cards);
    Row* row(const std::string& field);
    const Row* row(const std::string& field) const;
    void reload();
    void fill();
    void showSlider(Row& r);
    void edited();
    void refresh();
    void refreshRows();
    void refreshDraft();
    // The draft model that is on this PC already, for the form; "" for none.
    std::string draftThere() const;
    // The folder row's line where nothing is wrong with it.
    std::string draftLine() const;
    // Asks for the plans of the form and of what is kept, while the page is
    // on show; then shows what is there of them.
    void requestMemory();
    void refreshMemory();
    void showMemoryLine(const std::string& line);
    // The model folder's checkpoint, as last looked at.
    const MistralCheck::ModelCheck& model() const;
    // What is wrong with the form's draft model folder; "" for nothing.
    const std::string& drafterProblem();
    // Nothing typed that a reload would lose.
    bool untouched() const;

    ServerController* m_controller;
    Window* m_owner;
    ScrollArea* m_scroll = nullptr;
    InfoBar* m_info = nullptr;
    Label* m_serverLine = nullptr;
    Label* m_modelLine = nullptr;
    PushButton* m_serverBrowse = nullptr;
    PushButton* m_modelBrowse = nullptr;
    std::vector<Row> m_rows;
    PushButton* m_reset = nullptr;
    PushButton* m_discard = nullptr;
    PushButton* m_save = nullptr;

    MemoryPreview m_preview;
    Widget* m_memoryCard = nullptr;
    Label* m_memoryStatus = nullptr;
    Label* m_memoryVerdict = nullptr;
    Label* m_memoryDetail = nullptr;
    Label* m_memoryNote = nullptr;
    Widget* m_barsPart = nullptr;
    MemoryBar* m_bars[2] = { nullptr, nullptr };
    Label* m_contextFit = nullptr;

    // The kept model folder as last checked, while another server is the
    // active one: read again as the page is shown or the folder changes,
    // not at each refresh.
    std::string m_checkedFolder;
    MistralCheck::ModelCheck m_check;
    std::string m_drafterChecked;
    std::string m_drafterProblem;
    std::unique_ptr<SideDownloadButton> m_draft;

    // What the server takes, whichever server is the active one.
    ServerOptions m_options;
    CascadeSettings m_saved;
    CascadeSettings m_form;
    // Numbers as typed, until they are numbers.
    std::map<std::string, std::string> m_typed;
    // The folder picked here that is being probed; "" for none.
    std::string m_asked;
    std::string m_serverError;
    std::string m_modelError;
    std::string m_error;
    bool m_filling = false;
    bool m_justSaved = false;
};

} // namespace nibbler
