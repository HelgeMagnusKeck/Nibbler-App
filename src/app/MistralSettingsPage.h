#pragma once

// The Mistral 5 Nano server's settings page: its start options, kept in
// Nibbler's own settings (the server has no settings.json), in the cards
// the Qwen server's settings page has.

#include "MemoryPreview.h"
#include "SideDownload.h"
#include "server/MistralServer.h"
#include "ui/Widget.h"

#include <map>
#include <memory>
#include <string>
#include <vector>

namespace nibbler {

class ExpanderHeader;
class InfoBar;
class Label;
class MemoryBar;
class PushButton;
class ScrollArea;
class ServerController;
class TextField;
class ToggleSwitch;

// Under the heading, the folders (changed through Home's setup), then the
// cards, in the Qwen server's page's order, each row a setting's name with
// a line on it and its control at the right:
//
//   Memory          (below)
//   Configuration   Context length, Requests at once: sliders, as on the
//                   Qwen server's page (the context's steps 8K to 2M);
//                   exact context, conversation cache, snapshots
//   Thinking        Thinking loop, answer room
//   Pictures        Pictures, from links, from private addresses, largest
//                   picture, picture cache
//   Compatibility   Model name, unknown tool calls as text, build info
//   Performance     8-bit trunk, 8-bit head, head screen, 8-bit prompt
//                   rows, 4-bit trunk with its groups, blocks left out
//                   and side file (with its download beside the field:
//                   refreshTrunk4()), two-term FP4 prompt rows, prompt
//                   experts on FP4, FP8 caches, sparse experts and their
//                   2-bit scales, MTP drafts, frequent ids, copy drafts,
//                   wide copy rounds, drafts from earlier requests,
//                   snapshot stride, prompt rows per pass and per round
//                   (as the Qwen page has its follow-up and prompt-chunk
//                   switches there); last Ultra mode, with a switch for
//                   each of its parts (kMistralUltraParts) under it, which its
//                   row opens and closes, as the Qwen page has Ultra mode
//
// Every option of the server's --help but its tests' (--fake..., --plan),
// those the setup's folders give (--models) and the network's (the port,
// the local network, the API key, host names and web pages): those are on
// Home's Server card, as the Qwen server's are, and a save here keeps them
// as they are kept.
//   -----------------------------------------------------------------
//   [Reset to defaults]                  [Discard changes] [ Save ]
//
// The defaults are the server's fastest measured set (its start script's
// -Best) but for the 4-bit trunk, a little less exact, which the user
// turns on. What is typed is checked as it is typed (mistralProblems());
// a row says what is wrong under it, and Save waits until nothing is. A
// row whose option the server's --help does not list is disabled and says
// so; one that only acts with another (the head screen with the 8-bit
// head) is disabled while that one is off. A server that is up goes on
// with what it was started with until it is restarted, which the info bar
// offers -- its only button; it also says why a save failed, and "Saved"
// after a save with no server running, and is hidden otherwise. The Qwen
// server's own parts -- the W4 side file, the presets, the settings for
// 64 GB -- have no place here.
//
// Above Configuration, the first card, the Memory card, where the server's --help lists
// --plan and its dry run answers with the parts (servers before that say
// "no memory plan": no card then): the bars of what a start with the form
// takes, as on the Qwen server's page, the verdict, and "After Save: ..."
// in its header while the form differs from what is kept. The plans run in
// the background (MemoryPreview) with the server's own command line. The
// context, the requests at once, the snapshots, pictures and the MTP
// drafts say under their lines what their part of the plan takes; the
// context also what a request gets where the plan has room for less than
// is asked (the server takes what fits).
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

    // For the tests: a row by its field ("ctx", "kv8", ...), typed into or
    // switched as the user would, and what it shows.
    void typeInto(const std::string& field, const std::string& text);
    void switchTo(const std::string& field, bool on);
    // The context's and the requests' sliders ("ctx", "slots"): moved to a
    // step as by a drag, where the thumb stands, and the value beside it.
    void moveSlider(const std::string& field, int index);
    int sliderValue(const std::string& field) const;
    std::string sliderReadout(const std::string& field) const;
    bool hasRow(const std::string& field) const;
    // Shown in its card where that is open: Ultra mode's parts only while
    // its row is. The row as the header that opens and closes others, where
    // it is one ("ultra"). And the card's corners it rounds (RoundCorners).
    bool rowShown(const std::string& field) const;
    ExpanderHeader* rowHeader(const std::string& field) const;
    int rowCorners(const std::string& field) const;
    bool rowEnabled(const std::string& field) const;
    std::string rowLine(const std::string& field) const;
    bool rowInvalid(const std::string& field) const;
    // The info bar: its title and message ("" while it is hidden), and its
    // button ("" for none), which it clicks.
    std::string stateText() const;
    std::string stateAction() const;
    void clickStateAction();

    // The Memory card, for the tests: shown or not, its header's state
    // ("Fits", "After Save: +1.0 GB GPU"), its verdict, its bars (0 the
    // GPU's memory, 1 the pinned memory's) and the line under a row on
    // what its part takes ("" where it shows none).
    bool memoryShown() const;
    std::string memoryStatus() const;
    std::string memoryVerdict() const;
    MemoryBar* memoryBar(int index) const;
    std::string memoryCost(const std::string& field) const;
    MemoryPreview& memoryPreview() { return m_preview; }
    // The line under the context where the plan of the form gives a request
    // less than is asked for ("With these settings: 217,088 tokens per
    // request. ..."); "" where all of it fits or no plan says.
    std::string contextFit() const;

    // The button beside the 4-bit side file's field, for the tests: what
    // it says, whether it can be clicked, the click, and the line under the
    // row while the file downloads (or why it did not). See refreshTrunk4().
    std::string trunk4ButtonText() const { return m_trunk4->text(); }
    bool trunk4ButtonEnabled() const { return m_trunk4->enabled(); }
    void clickTrunk4Button() { m_trunk4->click(); }
    std::string trunk4Status() const { return m_trunk4->status(); }
    bool trunk4ProgressShown() const { return m_trunk4->progressShown(); }

protected:
    void showEvent() override;

private:
    struct Row;

    void buildRows(Widget* page);
    // After an edit: the problems, the rows' states and the buttons.
    void refresh();
    // The controls from the form, as on a reload.
    void fill();
    // A slider and its readout from the form.
    void showSlider(Row& r);
    // The folder the switch "Keep conversations across restarts" saves to:
    // the form's, else the one saved, else the default one.
    std::string kvDiskFolder() const;
    Row* row(const std::string& field);
    const Row* row(const std::string& field) const;
    // The Memory card, in `cards`.
    void addMemoryCard(Widget* cards);
    // Whether the server is asked for plans: the Mistral server's, with
    // its model there, taking --plan, no job running.
    bool plansMemory() const;
    // Asks the plans for the form as it is (where the page is on show).
    void requestMemory();
    // The plans onto the card and the rows.
    void refreshMemory();
    // The 4-bit side file's button, beside its field (SideDownloadButton),
    // the App's download of it into the Mistral server's own folder. Once
    // it is in, the field is filled with its path, to be saved as every
    // field is (Save). "Use downloaded" where the file is there and the
    // field names another: it only fills the field. "Downloaded" where the
    // field names the side file -- the App's, or any file whose SHA-256 is
    // its own ("Checking" while that is hashed). Clickable only while the
    // row is (the 4-bit trunk on) and no other job runs.
    void refreshTrunk4();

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

    // ---- the Memory card ----
    MemoryPreview m_preview;
    Widget* m_memoryCard = nullptr;
    Label* m_memoryStatus = nullptr;
    Label* m_memoryVerdict = nullptr;
    Label* m_memoryDetail = nullptr;
    Label* m_memoryNote = nullptr;
    MemoryBar* m_bars[2] = { nullptr, nullptr };
    // Under the context: what a request gets where less fits.
    Label* m_contextFit = nullptr;

    std::unique_ptr<SideDownloadButton> m_trunk4;
};

} // namespace nibbler
