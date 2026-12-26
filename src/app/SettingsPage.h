#pragma once

#include "MemoryPreview.h"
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
class ExpanderHeader;
class InfoBar;
class Label;
class MemoryBar;
class PushButton;
class ScrollArea;
class ServerController;
class Slider;
class TextField;
class ToggleSwitch;
class Window;

// The server's settings, as Windows 11's Settings app lays a page out: the
// page of the window's navigation item Model (kTitle), with its cards
// Memory, Configuration, Thinking, Pictures, Compatibility and Performance
// (the network's settings are on Home, in its Server card), each row a
// part of its card with the setting's name and a line on it at the left
// and its control at the right edge. Configuration's last part is the W4
// side file's, a header that opens and closes as Home's Network part does
// (closed at first): under it the side file's switch, its state and its
// path, and the prompt options that act only with it (greyed, their
// values kept, while it is off or not there). The Performance card's
// header has a drop-down of presets (SettingsForm::performancePresets())
// that sets its switches at once and shows Custom for any other mix.
//
//   Model
//   Saved in C:\...\Nibbler\settings.json, read as the server starts.
//   [ info bar: restart now, saved, not saved ]
//   +-------------------------------------------------------------+
//   | Configuration                                          ^    |
//   | Context length                           64K [====o====]    |
//   | ...                                                         |
//   | W4 side file                                           v    |
//   | The 4-bit side file and the prompt options that need it     |
//   +-------------------------------------------------------------+
//   ...
//   -----------------------------------------------------------------
//   [Reset to defaults]                  [Discard changes] [ Save ]
//
// The page is one form: Save, Discard changes and Reset to defaults are
// for all of its cards; Reset to defaults is the page's only way back to
// the defaults.
// What is typed is checked as it is typed against what the server takes
// (SettingsForm); a row says what is wrong under it, and Save waits until
// nothing is. Save writes settings.json
// (ServerController::saveSettings()); a server that is up goes on with
// what it was started with until it is restarted, which the info bar
// offers.
//
// A row whose option the installed server does not take, as its --help
// says (ServerController::serverOptions()), is disabled, and says so.
//
// Above the rows, the Memory card: what a start with the settings would
// take of this PC's memory, from the installed server's dry run
// (`nibbler --plan`, servers from 0.4.3) -- a bar of the GPU's memory and
// one of the pinned memory the GPU maps (one bar on unified memory) and
// the verdict. A change in the form asks the dry run
// again in the background (MemoryPreview) and shows the bars as they would
// be after Save, with the difference from the settings saved, as soon as
// a plan comes -- while a slider is still being dragged. The card has the
// Mistral server's page's parts: its header's state, the verdict with its
// lines, the bars. Once the open card's bars have scrolled out of sight,
// smaller copies of them stay under the page's heading, so a setting far
// down the page shows what it does as it changes; a closed card shows
// none. A row whose part the plan names (the
// context, the cache, the resume points, the tables, pictures, ...) says
// under its note what that part takes, from the same plan.
class SettingsPage : public Widget
{
public:
    // The page's name, its title and its item in the navigation, and the
    // 16 px icon it has there.
    static constexpr const char* kTitle = "Model";
    static constexpr const char* kIcon = ":/nibbler/icons/model.svg";

    SettingsPage(ServerController* controller, Window* owner, Widget* parent = nullptr);

    // The W4 side file's part opened -- and the Configuration card it is
    // in -- and scrolled to the top of the rows: where "Show the W4 file"
    // and Home's "Open the W4 settings" lead (w4FileRequested).
    void showW4File();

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
    // Takes `folder` as the folder the user picked for the W4 file (Browse,
    // "Choose the folder that holds the W4 side file"): the side file in
    // it (SideFileCheck::inFolder) becomes the W4 file, its full path, as
    // the server's --w4-file takes it. Where the folder has none, the field
    // stays as it was and the row says why until the next edit.
    void useW4Folder(const std::string& folder);
    // Where Browse opens its dialog: the W4 file's folder (the W4 file
    // itself where it is a folder), else the models folder's w4, else the
    // models folder; nothing is made.
    std::string w4StartFolder() const;

    // ---- for the tests ----
    TextField* textField(SettingsField field) const;
    // The row's drop-down: the n-gram table's bits.
    ComboBox* comboBox(SettingsField field) const;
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
    // The note of the conversations kept across a restart, which names
    // their folder.
    std::string kvDiskNote() const;
    PushButton* saveButton() const { return m_save; }
    PushButton* discardButton() const { return m_discard; }
    PushButton* resetAllButton() const { return m_resetAll; }
    ComboBox* presetBox() const { return m_preset; }
    // The settings for 64 GB machines: the row's Apply, and what it says
    // under it.
    PushButton* apply64GbButton() const { return m_apply64Gb; }
    std::string apply64GbMessage() const;
    InfoBar* infoBar() const { return m_info; }
    ScrollArea* scrollArea() const { return m_scroll; }
    // The Memory card: its header's state, verdict, detail and note; its
    // bars (0 the GPU's or the one of unified
    // memory, 1 the pinned memory's), shown or not.
    Widget* memoryCard() const { return m_memoryCardWidget; }
    ExpanderHeader* memoryCardHeader() const { return m_memoryHeader; }
    std::string memoryStatus() const;
    // The bars kept under the page's heading as the rows scroll: shown or
    // not, their line ("Memory · After Save: +0.3 GB GPU") and the bars
    // (as memoryBar()).
    bool memoryStripShown() const;
    std::string memoryStripLine() const;
    MemoryBar* memoryStripBar(int index) const;
    std::string memoryVerdict() const;
    std::string memoryDetail() const;
    std::string memoryNote() const;
    MemoryBar* memoryBar(int index) const;
    // The line under a setting on what its part of the plan takes ("Takes
    // 8.0 GB of GPU memory"), from the form's plan; "" where it shows none.
    std::string memoryCost(SettingsField field) const;
    MemoryPreview& memoryPreview() { return m_preview; }
    // Plans from `runner` instead of the installed server's dry run: it is
    // given the settings and the arguments after them the real one would
    // be (the stand-ins of plans made with the model loaded among them).
    void setPlanRunner(MemoryPreview::Runner runner);
    // The W4 side file's part: its header, in the Configuration card.
    ExpanderHeader* w4Header() const { return m_w4Head; }
    // Its line on the file's state ("Side file off: ...", "Side file not
    // downloaded: ...", "In place ..."), and whether its Open the setup
    // button shows.
    std::string sideFileState() const;
    bool sideFileSetupShown() const;
    // The Performance card's note while the side file is off: shown or
    // not, and its header's line ("Side file off: slower writing and
    // reading", "" otherwise).
    bool sideFileOffShown() const;
    // Its note while the W4 file typed is there but not the side file
    // ("Wrong W4 file: slower writing and reading" in its header then).
    bool w4FileWrongShown() const;
    std::string performanceStatus() const;

    // "Open the setup" beside the side file's state or in the Performance
    // card's note: the setup's Model step, where the side file is turned
    // on and downloaded.
    Signal<> sideFileRequested;
    // "Show the W4 file" in the Performance card's note on a wrong W4 file:
    // the W4 side file's part, which the window shows (showW4File()).
    Signal<> w4FileRequested;

protected:
    void showEvent() override;

private:
    struct Row {
        CardPart* card = nullptr;
        Label* message = nullptr;
        TextField* text = nullptr;
        ToggleSwitch* toggle = nullptr;
        ComboBox* choice = nullptr;
        Slider* slider = nullptr;
        Label* readout = nullptr;
        // What its part of the plan takes, under its note (refreshMemory()).
        Label* cost = nullptr;
    };

    // A card in `section`, as the Home page's are (CardBuilder): `title`
    // on a header part of its own where given, the rows added to it as its
    // parts. Returns the card, which addRow() and the like take.
    // `open`: whether a titled card starts open.
    Widget* card(Widget* section, const char* title, const std::vector<Widget*>& trailing = {},
                 bool open = true);
    // `opens`: the row opens and closes those added after it, closed at
    // first; its control works either way.
    Row& addRow(Widget* group, SettingsField field, const char* name, const char* note,
                Widget* control, bool opens = false);
    // A row's part of its card, the control at its right edge; its note
    // and its message line (hidden) handed back where asked for.
    CardPart* addPart(Widget* group, const char* name, const char* note, Widget* control,
                      Label** noteOut, Label** messageOut, Label** costOut = nullptr, bool opens = false);
    TextField* addTextRow(Widget* group, SettingsField field, const char* name, const char* note,
                          int width, const std::string& placeholder = {});
    ToggleSwitch* addSwitchRow(Widget* group, SettingsField field, const char* name,
                               const char* note, bool opens = false);
    // The context length: a slider of fixed steps, the value beside it.
    void addContextRow(Widget* group);
    // The context length in the form onto its slider and readout.
    void showContext();
    // The requests at once: a slider of 1 to 32, the number beside it.
    void addSlotsRow(Widget* group);
    void showSlots();
    // The bits the n-gram table is kept in: a drop-down of the server's.
    void addNgramBitsRow(Widget* group);
    void showNgramBits();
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
    // The W4 file's check: the side file models.json lists, on the disk.
    SideFileCheck w4Check() const;
    // Whether the side file is there for the server to read: the W4 file
    // typed, where it names the side file (or a folder that holds it),
    // else the models folder's, as the setup's check found it
    // (ModelInstaller::Status: there with the right size) -- also where
    // the W4 file names nothing, which the server is then not given. True
    // where the server's models.json lists none, which leaves nothing to
    // say. False for a W4 file that is there but not the side file
    // (w4FileWrong()).
    bool sideFilePresent() const;
    // The W4 file typed is there but is not the side file: what the check
    // says of it (SideFileCheck::Result::wrong()); "" otherwise.
    std::string w4FileWrong() const;
    // What keeps the options that need the side file from acting: the
    // form turns it off, the W4 file is a wrong one, or it is not there.
    // "" where nothing does.
    std::string sideFileBlock() const;
    // The Memory card, at the top of `section`.
    void addMemoryCard(Widget* section);
    // Asks the plans for the form as it is (where the page is on show).
    void requestMemory();
    // The plans onto the card and the bars under the heading.
    void refreshMemory();
    // The bars under the heading shown where the card's are out of sight.
    void updateMemoryStrip();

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
    // Every card's builder, by its card; its title where it has one.
    std::vector<std::unique_ptr<CardBuilder>> m_builders;
    std::map<Widget*, CardBuilder*> m_builderOf;
    std::vector<std::pair<std::string, Widget*>> m_titled;
    // The opening headers of the cards with trailing widgets, and the line
    // in each.
    std::map<Widget*, ExpanderHeader*> m_headerOf;
    std::map<Widget*, Label*> m_statusOf;
    // The Performance card, and its parts on the side file: off, and a
    // wrong W4 file.
    Widget* m_speedCard = nullptr;
    CardPart* m_sideFilePart = nullptr;
    CardPart* m_w4WrongPart = nullptr;
    // Why the folder Browse picked last gave no side file, on the W4
    // file's row until the next edit.
    std::string m_w4PickMessage;
    // The side file's part: its header, the line on its state, and the
    // button to the setup beside it.
    ExpanderHeader* m_w4Head = nullptr;
    Label* m_sideFileState = nullptr;
    PushButton* m_sideFileSetup = nullptr;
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
    // The note of the conversations kept across a restart, which names
    // their folder.
    Label* m_kvDiskNote = nullptr;
    // The settings for 64 GB machines.
    PushButton* m_apply64Gb = nullptr;
    Label* m_apply64GbMessage = nullptr;

    // ---- the Memory card ----
    MemoryPreview m_preview;
    MemoryPreview::Runner m_planRunner;
    // Whether the last request was made with the model loaded, and the
    // automatic cache's size and resume points of the last plan made with
    // nothing loaded (0: not known), passed to plans made while it is.
    bool m_planLoaded = false;
    double m_unloadedKvGib = 0;
    int m_unloadedSnapshots = 0;
    // The pool a grown cache takes with the settings those resume points
    // were chosen for (ServerMemory::grownSnapshots()): in servers after
    // 0.4.6 it follows the requests at once and snapStride, so the number
    // stands in only for settings that give the same pool; for others the
    // page estimates it.
    int m_unloadedTarget = 0;
    bool m_kvPassed = false;
    // The process of the running server the installed one counted as
    // stopped (a plan said so, MemoryPlan::runningCounted; -1 where it
    // named no process), 0 for none: plans made while the model is loaded
    // need none of the stand-ins above. Learned anew for each server
    // process and program.
    int m_countedPid = 0;
    Widget* m_memoryCardWidget = nullptr;
    ExpanderHeader* m_memoryHeader = nullptr;
    Label* m_memoryStatus = nullptr;
    // The bars under the heading, and whether the card's have bars to show.
    Widget* m_memoryStrip = nullptr;
    Label* m_stripLine = nullptr;
    MemoryBar* m_stripBars[2] = { nullptr, nullptr };
    bool m_barsShown = false;
    Label* m_memoryVerdict = nullptr;
    Label* m_memoryDetail = nullptr;
    CardPart* m_barsPart = nullptr;
    MemoryBar* m_bars[2] = { nullptr, nullptr };
    Label* m_memoryNote = nullptr;
};

} // namespace nibbler
