#pragma once

#include "server/MistralServer.h"
#include "server/ModelInstaller.h"
#include "ui/Widget.h"

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace nibbler {

class Card;
class CascadeSetupCards;
class CheckBox;
class InfoBar;
class Label;
class MistralSetupCards;
class ProgressBar;
class ProgressRing;
class PushButton;
class RadioButton;
class RadioGroup;
class ScrollArea;
class ServerAppSettings;
class ServerController;
class StatusGlyph;
class StepIndicator;
class Window;

// The setup, as a wizard in the main window: five steps, each with a
// heading and a line under it, Back and Next at the foot -- and, where
// Next waits, a line beside it that says what for. One wizard for the
// three servers, Qwen's, Mistral 5 Nano's and Nemotron Cascade-3's: each
// step carries a card (or a group of cards) for every model ticked, and is
// through once each of them is. Two models' cards fit the window; with all
// three the step scrolls.
//
//   0. Choose models -- Qwen4-35B-A3B, Mistral 5 Nano and Nemotron
//                  Cascade-3, a card each with a line on what it is; those
//                  installed ticked to begin with and marked so, Qwen where
//                  nothing is. At least one. A build with one server
//                  (ServerKinds::kSeveral) has no choice to make: its setup
//                  begins with the next step.
//                  The Qwen part works on ServerController::installation(),
//                  which follows the active model: Next makes Qwen the
//                  active model for the setup's length where it is ticked
//                  (Cancel puts the one before back).
//   1. This PC  -- what the server needs, checked (PcCheck): Windows on
//                  Arm (on x64 the laptop's own rows, the processor among
//                  them), the NVIDIA GPU and its driver, the memory, the
//                  GPU's share of it and what that leaves Windows, the
//                  disk. Next once nothing fails; a warning -- a setting
//                  to change before the model loads -- lets the user on.
//                  With Mistral 5 Nano or Nemotron Cascade-3 ticked, a
//                  line on what each needs besides; with the latter alone,
//                  the check is of what it needs (PcCheck::cascadeLimits()).
//   2. Servers  -- Qwen: where it goes, and the server's program from its
//                  latest release on GitHub, downloaded and installed with
//                  a bar. Mistral 5 Nano and Nemotron Cascade-3: a card each
//                  (MistralSetupCards, CascadeSetupCards), the release or a
//                  server folder the user has.
//   3. Models   -- Mistral 5 Nano and Nemotron Cascade-3: a card each,
//                  downloaded or a folder. Qwen:
//                  the model's files, downloaded from Hugging Face with a
//                  bar -- to Nibbler's own folder, or to one the user
//                  picks -- or a folder of files the user already has:
//                  used where they are (the model folder; the server is
//                  started to read them there), checked file by file and
//                  the rest downloaded into it, or, where the user asks
//                  for it, copied into Nibbler's folder. A file of the
//                  model folder that is not this version's is left as it
//                  is: an info bar names it, and its Replace -- the user's
//                  word -- has Nibbler's version put in its place. The
//                  step says where the model's files are, and "Change"
//                  opens the choice again for a model in place.
//                  Where the server's models.json offers a choice of
//                  checkpoint, that choice comes first; picking the one
//                  not installed is a switch, and Next waits for it (or
//                  for the installed one to be picked again). A model
//                  that is loaded is unloaded for the job: Windows does
//                  not let a running server's files be replaced.
//                  In the files' card, the dense W4 side file, on unless the
//                  user turns it off (settings.json w4, saved at the
//                  click): off, it is neither downloaded nor needed, and
//                  a file there stays; on again, the step offers its
//                  download.
//                  One download at a time: the second one asked for waits
//                  for the first and starts by itself.
//                  Next keeps what is through (the Mistral and Cascade
//                  servers' folders; the setup marked done), so that a stop
//                  at Done keeps it.
//   4. Done     -- where Nibbler lives now, with several models there the
//                  active model (the one that starts; one runs at a time),
//                  whether the model fits this PC's memory as it is (the
//                  server's dry run, where it has one; the PC check's word
//                  otherwise; for an older one of the other two, what they
//                  take), and whether to load it. On a PC with 64 GB the
//                  setup saves the Qwen server's settings for it as soon as
//                  the server is installed (unless the user has settings of
//                  their own), and this step says so.
//
// The jobs run in ServerController; this page shows them and follows
// them. A step that is done already -- the server installed, the model in
// place -- says so and lets the user on. Cancel, where there is an
// installation to go back to, keeps what is done.
class SetupPage : public Widget
{
public:
    enum Step { ChooseStep, PcStep, ServerStep, ModelStep, DoneStep, StepCount };
    // Where it starts, and Back ends.
    static constexpr Step kFirstStep = ServerKinds::kSeveral ? ChooseStep : PcStep;

    SetupPage(ServerController* controller, ServerAppSettings* settings, Window* owner,
              Widget* parent = nullptr);
    ~SetupPage() override;

    // Starts over at the first step, the models installed ticked (Qwen
    // where none is).
    void restart();
    // Starts over at the first step with these ticked: Home's "Add" ticks
    // Mistral 5 Nano or Nemotron Cascade-3.
    void restart(bool qwen, bool mistral, bool cascade);
    // Home's "Update to <version>", of the active server: the Server step,
    // and the update started at once. A loaded model is unloaded first (Windows does not let a
    // running server's files be replaced) and loaded again afterwards;
    // `serverUpdated` says when it is through.
    void updateServer();
    // Home's and the settings' way to the side file while it is off: the
    // Model step, where it is turned on and downloaded.
    void showSideFile();
    Step currentStep() const { return m_step; }
    // Shows `step` as Next and Back do, whatever the steps before it say:
    // for the tests.
    void showStep(Step step);
    // Takes `folder` as the folder of model files the user picked in the
    // Model step ("Choose folder"), and looks through it.
    void useModelFolder(const std::string& folder);
    // Takes `folder` as the folder the user picked for the model's
    // download ("Change" beside where it goes): the files go to the model
    // folder in it (ServerController::modelFolderFor). "": Nibbler's own
    // folder again.
    void useDownloadFolder(const std::string& folder);

    // The Choose step's ticks, as clicks on its cards make them. A server
    // this build has not has no card: never ticked, its box null.
    void tick(ServerKind kind, bool on);
    bool ticked(ServerKind kind) const;
    CheckBox* choiceBox(ServerKind kind) const;
    bool withQwen() const { return ticked(ServerKind::Qwen); }
    bool withMistral() const { return ticked(ServerKind::Mistral); }
    bool withCascade() const { return ticked(ServerKind::Cascade); }
    // The Mistral 5 Nano and the Nemotron Cascade-3 server's and model's
    // cards.
    MistralSetupCards* mistral() const { return m_mistral.get(); }
    CascadeSetupCards* cascade() const { return m_cascade.get(); }
    // The steps' names, as the indicator shows them now.
    const std::vector<std::string>& stepNames() const;
    // The Done step's choice of active model, where several are there:
    // the server that starts with Nibbler and on Load
    // (ServerController::kind()).
    void setActiveModel(ServerKind kind);
    ServerKind activeModel() const;
    bool activeModelShown() const;
    // Whether Next and Back can be clicked now, and the clicks: for the
    // tests, as the footer's buttons.
    bool canGoOn() const;
    void clickNext() { next(); }
    void clickBack() { back(); }
    // Why Next waits, as the line beside it says; "" where it does not.
    std::string waitingText() const;
    // Cancel: where there is an installation to go back to, and nothing
    // runs. What is through is kept.
    bool canCancel() const;
    void clickCancel() { cancel(); }
    // The height at which nothing of the step scrolls.
    int heightForWidth(int width) const override;
    // The Done step's "Load the model now".
    CheckBox* loadNowBox() const { return m_loadNow; }

    // Finish: the setup is through. `loadNow`: the model is to be loaded.
    Signal<bool> finished;
    // The update updateServer() began is installed. `reload`: the model was
    // loaded before it and is to be loaded again.
    Signal<bool> serverUpdated;
    // The Models step's Next kept what is through: the setup is marked
    // done, so that a stop from here on keeps it.
    Signal<> progressKept;
    // Cancel: back to Home, what is through kept.
    Signal<> cancelled;

protected:
    void resizeEvent(const Size& oldSize, const Size& newSize) override;

private:
    struct CheckRow {
        Widget* row = nullptr;
        StatusGlyph* glyph = nullptr;
        Label* name = nullptr;
        Label* value = nullptr;
        Label* fix = nullptr;
    };

    void buildChooseStep(Widget* page);
    void buildPcStep(Widget* page);
    void buildServerStep(Widget* page);
    void buildModelStep(Widget* page);
    void buildDoneStep(Widget* page);

    void next();
    void back();
    void cancel();
    // The Models step's Next: the servers' folders kept, the setup marked
    // done. False where the folders could not be kept.
    bool keepProgress();
    // Finish: the active model made the one that runs, the setup done.
    void finish();
    // More than one model ticked; the first of them, in the order shown.
    bool severalTicked() const;
    ServerKind firstTicked() const;
    // Set up already, as far as can be told; how many models are, or are
    // ticked: the Done step's choices.
    bool there(ServerKind kind) const;
    int activeChoices() const;
    // The Qwen model's job that waited for another one: started once no
    // job runs.
    void runQueuedModelJob();
    // The Qwen server's and model's own jobs (the controller runs the
    // other servers' with the same installers).
    bool qwenServerInstalling() const;
    bool qwenModelRunning() const;
    // The Qwen part works on the controller's installation: true where it
    // is the Qwen server's (the Choose step's Next makes it so).
    bool qwenInstallation() const;
    // Qwen's server and model there, as far as can be told.
    bool qwenThere() const;
    // The step's title and line for what is ticked.
    void applyStepText();
    // Brings the step on show, and the footer, up to date.
    void refresh();
    void refreshChoose();
    void refreshPc();
    void refreshServer();
    void refreshModel();
    void refreshDone();
    // Builds the checkpoint choice's options anew where the manifest's
    // choices have changed, and brings their text and choice up to date.
    void refreshCheckpoints();
    // The side file's choice: shown where the manifest has one, ticked as
    // settings.json says, and what it means said under it.
    // Into the card that shows: the model in place, the choice or the job.
    void placeSideFile(Card* card);
    void refreshSideFile(bool running);
    // The checkpoint the Model step works on: the one picked, else the
    // installation's; "" where the manifest offers no choice.
    std::string selectedCheckpoint() const;
    void refreshFooter();
    // On a PC with 64 GB (the PC check says so), once the server is
    // installed and has said which options it takes: the server's
    // settings for 64 GB (ServerMemory::sixtyFourGb) saved, those it
    // takes, where the saved settings are not the user's own. True where
    // they were saved now.
    bool applySixtyFourGb();
    // The Done step's line on those settings: used, the options missing
    // where the server is older, or the user's own kept; with the open
    // issue. "" for other PCs. Sets m_sixtyFourGbCaution.
    std::string sixtyFourGbLine();

    void changeInstallFolder();
    void chooseModelFolder();
    void chooseDownloadFolder();
    void startModelJob();
    // The info bar's Replace: the files it names agreed to be replaced,
    // and the job started again.
    void replaceDiffering();
    // Forgets the files that differ and the agreement to replace them: a
    // new choice of folder, or a fresh start.
    void forgetDiffering();
    // Installs the release on offer, the model unloaded first where it is
    // loaded.
    void startServerJob();
    // A server's installation ended: back to Home where the update came
    // from there and went well.
    void endServerJob(bool ok);
    // Checks this PC for what is ticked: Nemotron Cascade-3 alone needs far
    // less than the others.
    void checkPc();
    bool cascadeOnly() const { return withCascade() && !withQwen() && !withMistral(); }
    // The Done step's memory check, by the server of `kind`.
    void checkMemory(ServerKind kind);
    CheckRow& checkRow(size_t index);

    // Where the download on offer puts the checkpoint's files: the folder
    // the user picked for it; unpicked, the model folder a download was
    // begun in, so that it goes on there; else Nibbler's own folder ("").
    std::string downloadFolder() const;
    // What a place holds of a checkpoint's files, looked up once and kept
    // until the installation changes: the step is brought up to date far
    // more often than the disk changes.
    struct Destination {
        bool known = false;
        std::string checkpoint;
        std::string folder;
        ModelInstaller::Status status;
        // A *.safetensors there that rules the folder out.
        std::string foreign;
    };
    const Destination& destinationFor(const std::string& checkpoint, const std::string& folder);

    ServerController* m_controller;
    ServerAppSettings* m_settings;
    Window* m_owner;
    Step m_step = ChooseStep;
    std::unique_ptr<MistralSetupCards> m_mistral;
    std::unique_ptr<CascadeSetupCards> m_cascade;

    StepIndicator* m_steps;
    Label* m_title;
    Label* m_subtitle;
    // The steps' pages, one of them on show, in an area that scrolls where
    // the page is taller than the window has room for.
    ScrollArea* m_stepArea;
    Widget* m_stepContent;
    Widget* m_pages[StepCount] = {};
    PushButton* m_cancel;
    PushButton* m_aside;
    // Why Next waits, beside it.
    Label* m_waiting;
    PushButton* m_back;
    PushButton* m_next;

    // Choose models.
    struct Choice {
        Card* card = nullptr;
        CheckBox* box = nullptr;
        Label* badge = nullptr;
        // What it is, and the words for it while it is not there.
        Label* line = nullptr;
        const char* text = "";
        const char* thereText = "";
    };
    Choice m_qwenChoice;
    Choice m_mistralChoice;
    Choice m_cascadeChoice;
    Label* m_choiceNote;
    // The active model as the setup began, put back by Cancel; and whether
    // there was an installation to go back to.
    ServerKind m_kindAtStart = ServerKind::Qwen;
    bool m_cancelable = false;

    // This PC.
    Card* m_checkCard;
    Widget* m_checkList;
    std::vector<CheckRow> m_checkRows;
    Widget* m_checking;
    InfoBar* m_pcInfo;
    Widget* m_pcNote;
    Label* m_pcNoteText;

    // Servers and Models: each model's group under its name, where several
    // are ticked, with room between them, so each button reads as its own
    // model's.
    Label* m_qwenServerHeading;
    Widget* m_qwenServer;
    // Whether the Qwen model was in place when the setup made another
    // model the one looked at (unset: not looked at in this run).
    std::optional<bool> m_qwenSeenReady;
    Widget* m_mistralServerGap;
    Label* m_mistralServerHeading;
    Card* m_mistralServerCard;
    Label* m_qwenModelHeading;
    Widget* m_qwenModel;
    Widget* m_mistralModelGap;
    Label* m_mistralModelHeading;
    Card* m_mistralModelCard;
    Widget* m_cascadeServerGap;
    Label* m_cascadeServerHeading;
    Card* m_cascadeServerCard;
    Widget* m_cascadeModelGap;
    Label* m_cascadeModelHeading;
    Card* m_cascadeModelCard;

    // Server.
    Label* m_folder;
    PushButton* m_changeFolder;
    StatusGlyph* m_serverGlyph;
    Label* m_serverTitle;
    Label* m_serverDetail;
    PushButton* m_serverAction;
    ProgressBar* m_serverProgress;
    Label* m_serverProgressText;
    InfoBar* m_serverInfo;
    std::string m_serverError;
    bool m_serverCancelled = false;
    // The model is being unloaded for the server's update, which starts
    // once the server has stopped.
    bool m_serverJobAfterUnload = false;
    // The update came from Home (updateServer): when it is through, back
    // there; `m_reloadAfterUpdate`: with the model loaded again.
    bool m_updateFromHome = false;
    bool m_reloadAfterUpdate = false;

    // Model: the choice of checkpoint, where the manifest offers one.
    struct CheckpointRow {
        std::string id;
        Widget* box = nullptr;
        RadioButton* button = nullptr;
        Label* badge = nullptr;
        Label* detail = nullptr;
        Label* size = nullptr;
    };
    Card* m_checkpointCard;
    Widget* m_checkpointList;
    std::unique_ptr<RadioGroup> m_checkpoint;
    std::vector<CheckpointRow> m_checkpointRows;
    Label* m_switchNote;
    // The checkpoint the user picked; "" follows the installation's.
    std::string m_checkpointId;
    // Set while the page itself moves the choice, which is no pick.
    bool m_syncingCheckpoint = false;

    // Model: the files.
    Card* m_modelDoneCard;
    Label* m_modelDoneDetail;
    // Opens the choice of where the files are again, for a model in place.
    PushButton* m_modelDoneChange;
    Card* m_modelChoice;
    std::unique_ptr<RadioGroup> m_source;
    RadioButton* m_download;
    RadioButton* m_useFolder;
    // What each choice says is on show for the one taken only: the step
    // has no room for both.
    Widget* m_downloadBody;
    Widget* m_folderBody;
    Label* m_downloadDetail;
    // Where the download goes, and the buttons to pick a folder for it
    // and to go back to Nibbler's own.
    Widget* m_downloadToRow;
    Label* m_downloadTo;
    PushButton* m_downloadChange;
    PushButton* m_downloadOwn;
    // What the folder choice is for, until a folder is chosen: the line
    // about what it holds then says it, in less room.
    Label* m_folderHint;
    Widget* m_folderRow;
    PushButton* m_chooseFolder;
    Label* m_modelFolder;
    Widget* m_scanRow;
    Label* m_scanResult;
    // Unticked, the folder's files are used where they are; ticked, they
    // are copied into Nibbler's folder (linked, on the same drive).
    CheckBox* m_copyInto;
    Card* m_modelProgressCard;
    Label* m_modelPhase;
    ProgressBar* m_modelProgress;
    Label* m_modelDetail;
    Label* m_modelFile;
    PushButton* m_modelAction;
    // Closes the choice "Change" opened, nothing changed.
    PushButton* m_modelKeep;
    // Beside the button: what its click does first where the model is
    // loaded. A line there rather than an info bar, which the step at its
    // fullest has no room for in the setup's window.
    Label* m_modelActionNote;
    InfoBar* m_modelInfo;
    // Model: the dense W4 side file, used or left out: the last row of the
    // card that shows, as Mistral's 4-bit trunk is.
    Widget* m_sideFileRow;
    CheckBox* m_sideFileBox;
    Label* m_sideFileDetail;
    // Set while the page itself ticks the box, which is no click.
    bool m_syncingSideFile = false;
    // Why the choice could not be saved; cleared by the next one.
    std::string m_sideFileError;
    std::string m_sourceFolder;
    // What the folder chosen holds, once it has been looked through.
    std::optional<ModelInstaller::SourceScan> m_scan;
    // The choice of where the files are is open for the model in place
    // ("Change"): until it is carried out or closed, Next waits.
    bool m_changing = false;
    // The folder picked for the download, as picked; "" for Nibbler's own
    // folder picked again; nothing while the user has picked none.
    std::optional<std::string> m_downloadPicked;
    Destination m_destination;
    std::string m_modelError;
    bool m_modelCancelled = false;
    // Where the job under way, or the last one, puts the checkpoint's
    // files: "" for Nibbler's own folder.
    std::string m_jobTarget;
    // The files of a model folder the last job left as they were, since
    // they are not this version's (ModelInstallResult::differing), with
    // that folder and how many other files failed: the step names them
    // and offers to replace them.
    std::vector<std::string> m_differing;
    std::string m_differingFolder;
    int m_otherFailures = 0;
    // The files the user agreed to have replaced (Replace), and in which
    // folder: every job into that folder replaces them, until the choice
    // of folder changes -- a replacement stopped part way goes on without
    // asking again.
    std::vector<std::string> m_replaceAgreed;
    std::string m_replaceFolder;
    // The info bar shows those files, and its button is Replace.
    bool m_infoReplaces = false;
    // The model is being unloaded for the job the user asked for, which
    // starts once the server has stopped.
    bool m_modelJobAfterUnload = false;
    // The job asked for while another model's download runs: it starts
    // once that is through.
    bool m_modelJobQueued = false;

    // Done.
    Card* m_memoryCard;
    StatusGlyph* m_memoryGlyph;
    Label* m_memoryTitle;
    Label* m_memoryDetail;
    PushButton* m_memoryAgain;
    // A PC with 64 GB: what became of the settings for it.
    Label* m_sixtyFourGb;
    bool m_sixtyFourGbCaution = false;
    std::string m_sixtyFourGbError;
    CheckBox* m_loadNow;
    CheckBox* m_loadOnStart;
    // What the Done step's card says, and the active model where several
    // are there; whether the user picked it (else it follows what
    // is ticked).
    Label* m_readyDetail;
    Card* m_activeCard;
    std::unique_ptr<RadioGroup> m_active;
    bool m_activePicked = false;
    bool m_syncingActive = false;
    // The plan's verdict last shown, so a plan that says no unticks "Load
    // the model now" once, not at every refresh.
    int m_memoryVerdict = 0;
};

} // namespace nibbler
