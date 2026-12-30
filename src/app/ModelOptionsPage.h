#pragma once

// The options of one model, built from what its kernel says it takes: no
// option is known here by its name but the context and the slots, which
// come first and have sliders.
//
//   [Back] Options
//   The big model
//   [!] what became of the last save
//   +- Memory                                               Fits    --+
//   | the verdict, and the bars of the GPU's memory and the system's  |
//   +- Model ---------------------------------------------------------+
//   | Name, Folder                                                    |
//   +- Conversations -------------------------------------------------+
//   | Context length, Requests at once                                |
//   +- More options --------------------------------------------------+
//   | a switch, a list or a field for each                            |
//   +- Options that change the replies ---------------------- closed -+
//   | ...                                                             |
//   +- Ultra mode ------------------------------------ (on) - closed -+
//   | a section the kernel makes: a flag's switch, and under it the   |
//   | options that do nothing without it                              |
//   +-----------------------------------------------------------------+
//   [Reset to defaults]                       [Discard changes] [Save]
//
// Where the kernel decides, the control says "Automatic" (a slider at its
// left end) and what that is with the options as they are, once the
// memory's plan tells.

#include "FormPage.h"
#include "MemoryPreview.h"
#include "server/Kernels.h"
#include "server/ServerSettings.h"

#include <map>
#include <string>
#include <vector>

namespace nibbler {

class CardPart;
class ComboBox;
class ExpanderHeader;
class MemoryBar;
class Slider;
class TextField;
class ToggleSwitch;
class Window;

class ModelOptionsPage : public FormPage
{
public:
    // `owner`, the dialogs' window, may be null (the tests).
    ModelOptionsPage(ServerController* controller, Window* owner, Widget* parent = nullptr);
    ~ModelOptionsPage() override;

    // Shows the options of a model of the settings.
    void setModel(const std::string& name);
    const std::string& model() const { return m_name; }

    bool canSave() const override;
    bool save() override;
    void discard() override;
    void resetToDefaults() override;

    // An option by its key, or "name", "dir", "keepLoaded" and
    // "unloadAfterS": its value as text, ""
    // where the kernel's default holds; set as by its control.
    std::string value(const std::string& key) const;
    void setValue(const std::string& key, const std::string& value);
    std::string problem(const std::string& key) const;
    // For the tests: a row's line, and whether the group of those that
    // change replies is open.
    std::string rowLine(const std::string& key) const;
    bool hasRow(const std::string& key) const;
    bool outputGroupOpen() const;
    // Whether a row takes clicks: one of a section does while that is on.
    bool rowEnabled(const std::string& key) const;
    // The section of a flag; null where it has none.
    ExpanderHeader* section(const std::string& key) const;
    // What an option's control says where the kernel decides.
    std::string automaticText(const std::string& key) const;
    void setMemoryFacts(const MemoryFacts& facts);
    std::string memoryText() const;
    MemoryPreview& memoryPreview() { return m_preview; }

    // An option's name for people ("Snap stride"), and its help as a
    // sentence with its default, the options of `kernel` it names by their
    // flags ("load-ms") called by their titles.
    static std::string titleOf(const KernelOption& option);
    static std::string helpOf(const KernelOption& option, const Kernel& kernel);
    // A kernel's text with the options it names by their flags
    // ("--load-ms", "load-ms") called by their titles.
    static std::string withTitles(const std::string& text, const Kernel& kernel);

protected:
    void showEvent() override;

private:
    struct Row {
        std::string key = {};
        // Null for what the server keeps of every model.
        const KernelOption* option = nullptr;
        std::string note = {};
        TextField* box = nullptr;
        ToggleSwitch* toggle = nullptr;
        ComboBox* combo = nullptr;
        // The combo's values, as the settings have them.
        std::vector<std::string> values = {};
        Slider* slider = nullptr;
        Label* readout = nullptr;
        Label* line = nullptr;
        // In a section: its part, and the section's flag by its key.
        CardPart* part = nullptr;
        std::string section = {};
        // What it says where the kernel decides; empty: it always has a value.
        std::string automatic = {};
    };

    void rebuild();
    void buildMemory(Widget* cards);
    void addRow(class CardBuilder& card, Row row, Widget* control, const std::string& title);
    void addOption(class CardBuilder& card, const KernelOption& option);
    void addSection(Widget* cards, const KernelOption& flag);
    void fill(Row& row);
    void refresh();
    void refreshMemory();
    void refreshAutomatic();
    Row* row(const std::string& key);
    const Row* row(const std::string& key) const { return const_cast<ModelOptionsPage*>(this)->row(key); }
    bool changed() const { return m_form != m_saved || !problem("unloadAfterS").empty(); }

    Window* m_owner;
    std::string m_name;
    Kernel m_kernel;
    ModelEntry m_saved;
    ModelEntry m_form;
    // The seconds until an idle model is unloaded, as typed.
    std::string m_unload;
    std::vector<Row> m_rows;
    bool m_filling = false;

    MemoryFacts m_facts;
    bool m_factsSet = false;
    MemoryPreview m_preview;
    Label* m_memoryStatus = nullptr;
    Label* m_memoryVerdict = nullptr;
    Label* m_memoryDetail = nullptr;
    CardPart* m_barsPart = nullptr;
    MemoryBar* m_bars[2] = { nullptr, nullptr };
    ExpanderHeader* m_outputHead = nullptr;
    std::map<std::string, ExpanderHeader*> m_sections;
};

} // namespace nibbler
