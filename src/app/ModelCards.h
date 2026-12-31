#pragma once

// The models as cards, one under the other: those of an earlier
// installation to take over, those the server has, and those that are not
// there yet, of the installed kernels and of the list of kernels. The
// Models page shows them, and the setup's Models step without what needs a
// running server.
//
//   +- The big model  Loaded ---------------------- [Options] [Unload] --+
//   | Needs 45.1 GB of GPU memory and 1.2 GB of RAM                      |
//   | Default model            it answers requests that name none        |
//   | Folder                   D:\Models\...              [Open folder]  |
//   | Files                    All there                       [Check]   |
//   | Drafter                  drafts ahead, 0.7 GB         [Download]   |
//   | Kernel                   Version 1.1.0 is available     [Update]   |
//   | Remove                   Its files stay, or go too      [Remove]   |
//   +--------------------------------------------------------------------+
//   +- Another model  Not here yet ------------------------- [Download] -+
//   | what it is; its licence; its optional parts; where it goes         |
//   +--------------------------------------------------------------------+

#include "ServerController.h"
#include "ui/Widget.h"

#include <map>
#include <set>
#include <string>
#include <vector>

namespace nibbler {

class CardBuilder;
class CardPart;
class CheckBox;
class Label;
class PushButton;
class Window;

class ModelCards : public Widget
{
public:
    // `owner`, the dialogs' window, may be null (the tests). `setup`: for
    // the setup's step.
    ModelCards(ServerController* controller, Window* owner, bool setup, Widget* parent = nullptr);
    ~ModelCards() override;

    // A model's Options were asked for.
    Signal<std::string> optionsRequested;

    // What the cards' buttons do; the tests call them too.
    // Takes the folder the user picked for a kernel's model (""  for the
    // installation's own).
    void useFolder(const std::string& kernel, const std::string& picked);
    void choosePart(const std::string& kernel, const std::string& part, bool on);
    void download(const std::string& kernel);
    void useAsItIs(const std::string& kernel);
    void replaceFiles();
    // With a card's Remove open: whether its files go as well.
    void setRemoveFiles(bool on);

    // What the cards show, for the tests: the lines of the card of a model
    // or, for one not there, of a kernel; empty where there is no card.
    std::string cardText(const std::string& name) const;
    // The card's buttons on show and enabled, by their text.
    bool hasButton(const std::string& name, const std::string& text) const;
    bool click(const std::string& name, const std::string& text);
    void setOpen(const std::string& name, bool open);

private:
    // What is chosen for a model that is not there yet.
    struct Offer {
        std::string folder;
        std::set<std::string> parts;
        bool touched = false;
    };
    struct Row {
        CardPart* part = nullptr;
        Label* line = nullptr;
    };
    struct CardView {
        std::string name;      // of the model, or of the kernel
        std::string kernel;
        bool offer = false;
        CardPart* head = nullptr;
        Label* status = nullptr;
        std::map<std::string, Row> rows;
        std::map<std::string, PushButton*> buttons;
        CheckBox* removeFiles = nullptr;
        Widget* card = nullptr;
    };

    // Everything that decides which cards and rows there are.
    std::string outline() const;
    void update();
    void rebuild();
    void refresh();
    void buildEarlier(Widget* cards);
    void buildModel(Widget* cards, const ModelEntry& entry);
    void buildOffer(Widget* cards, const ModelCard& card);
    void buildParts(CardBuilder& card, CardView& view, const ModelEntry& entry, const ModelCard& its);
    // Where the list of kernels is being read, or could not be.
    void buildList(Widget* cards);
    // Where the list has been read and nothing in it is for this PC.
    void buildNone(Widget* cards);
    bool noneForThisPc() const;
    static void addRow(CardBuilder& card, CardView& view, const std::string& key, const char* title, Widget* control);
    void addJobRow(CardBuilder& card, CardView& view);
    void addKernelRow(CardBuilder& card, CardView& view);
    void addRemoveRows(CardBuilder& card, CardView& view);
    void refreshModel(CardView& view);
    void refreshOffer(CardView& view);
    void refreshKernel(CardView& view);
    void refreshRemove(CardView& view, bool inUse);
    // The kernel's state for a card's header; empty where all is well.
    std::string kernelHint(const std::string& kernel) const;
    ServerController::Removal removalOf(const CardView& view) const;
    void remove(const std::string& name);
    // The job's progress, failure or question in a card's Job row.
    void refreshJob(CardView& view, bool its);

    PushButton* button(CardView& view, Widget* parent, const std::string& key, const std::string& text,
                       std::function<void()> does);
    ServerController::ModelRequest requestFor(const std::string& kernel) const;
    // The files the model uses, and, with `wanted`, that part in the place
    // of the one its option names now.
    ServerController::ModelRequest requestFor(const ModelEntry& entry, const std::string& wanted = {}) const;
    void start(ServerController::ModelRequest request);
    std::vector<ModelPart> partsOf(const ModelCard& card) const;
    const CardView* view(const std::string& name) const;
    // What of a request's files is there, looked up once until something
    // changes: the cards are brought up to date every second.
    const ModelInstaller::Status& filesOf(const std::string& card, const ServerController::ModelRequest& request);
    const ModelInstaller::Status& filesOf(const ModelEntry& entry);

    ServerController* m_controller;
    Window* m_owner;
    bool m_setup;
    std::string m_outline;
    bool m_rebuildPosted = false;
    std::vector<CardView> m_views;
    std::map<std::string, Offer> m_offers;
    // The cards the user opened or closed.
    std::map<std::string, bool> m_open;
    std::map<std::string, ModelInstaller::Status> m_files;
    // The card whose Remove waits for a second click, whether its files go
    // too, and how much they are.
    std::string m_remove;
    // The one that is being removed.
    std::string m_removing;
    bool m_removeFiles = false;
    int64_t m_removeBytes = 0;
    // What went wrong last with a card, by its name.
    std::map<std::string, std::string> m_errors;
    // The last job, once it is through and left files that differ.
    ServerController::ModelRequest m_lastRequest;
    std::vector<std::string> m_differing;
};

} // namespace nibbler
