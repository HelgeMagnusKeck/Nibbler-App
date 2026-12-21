#pragma once

#include "server/ModelInstaller.h"
#include "ui/Widget.h"

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace nibbler {

class Card;
class CheckBox;
class InfoBar;
class Label;
class ProgressBar;
class ProgressRing;
class PushButton;
class RadioButton;
class RadioGroup;
class ServerAppSettings;
class ServerController;
class StatusGlyph;
class StepIndicator;
class Window;

// The setup, as a wizard in the main window: four steps, each with a
// heading and a line under it, Back and Next at the foot.
//
//   1. This PC  -- what the server needs, checked (PcCheck): Windows on
//                  Arm, the NVIDIA GPU and its driver, the memory, the
//                  GPU's share of it and what that leaves Windows, the
//                  disk. Next once nothing fails; a warning -- a setting
//                  to change before the model loads -- lets the user on.
//   2. Server   -- where it goes, and the server's program from its latest
//                  release on GitHub, downloaded and installed with a bar.
//   3. Model    -- the model's files, downloaded from Hugging Face with a
//                  bar -- to Nibbler's own folder, or to one the user
//                  picks -- or a folder of files the user already has:
//                  used where they are (the model folder; the server is
//                  started to read them there), checked file by file and
//                  the rest downloaded into it, or, where the user asks
//                  for it, copied into Nibbler's folder. The step says
//                  where the model's files are, and "Change" opens the
//                  choice again for a model in place.
//                  Where the server's models.json offers a choice of
//                  checkpoint, that choice comes first; picking the one
//                  not installed is a switch, and Next waits for it (or
//                  for the installed one to be picked again). A model
//                  that is loaded is unloaded for the job: Windows does
//                  not let a running server's files be replaced.
//                  Under the files, the dense W4 side file, on unless the
//                  user turns it off (settings.json w4, saved at the
//                  click): off, it is neither downloaded nor needed, and
//                  a file there stays; on again, the step offers its
//                  download.
//   4. Done     -- where Nibbler lives now, whether the model fits this
//                  PC's memory as it is (the server's dry run, where it
//                  has one; the PC check's word otherwise), and whether to
//                  load it. On a PC with 64 GB the setup saves the
//                  server's settings for it as soon as the server is
//                  installed (unless the user has settings of their own),
//                  and this step says so.
//
// The jobs run in ServerController; this page shows them and follows
// them. A step that is done already -- the server installed, the model in
// place -- says so and lets the user on.
class SetupPage : public Widget
{
public:
    enum Step { PcStep, ServerStep, ModelStep, DoneStep, StepCount };

    SetupPage(ServerController* controller, ServerAppSettings* settings, Window* owner,
              Widget* parent = nullptr);
    ~SetupPage() override;

    // Starts over at the first step.
    void restart();
    // Home's "Update to <version>": the Server step, and the update started
    // at once. A loaded model is unloaded first (Windows does not let a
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

    // Finish: the setup is through. `loadNow`: the model is to be loaded.
    Signal<bool> finished;
    // The update updateServer() began is installed. `reload`: the model was
    // loaded before it and is to be loaded again.
    Signal<bool> serverUpdated;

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

    void buildPcStep(Widget* page);
    void buildServerStep(Widget* page);
    void buildModelStep(Widget* page);
    void buildDoneStep(Widget* page);

    void next();
    void back();
    // Brings the step on show, and the footer, up to date.
    void refresh();
    void refreshPc();
    void refreshServer();
    void refreshModel();
    void refreshDone();
    // Builds the checkpoint choice's options anew where the manifest's
    // choices have changed, and brings their text and choice up to date.
    void refreshCheckpoints();
    // The side file's choice: shown where the manifest has one, ticked as
    // settings.json says, and what it means said under it.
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
    // Installs the release on offer, the model unloaded first where it is
    // loaded.
    void startServerJob();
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
    Step m_step = PcStep;

    StepIndicator* m_steps;
    Label* m_title;
    Label* m_subtitle;
    Widget* m_pages[StepCount] = {};
    PushButton* m_aside;
    PushButton* m_back;
    PushButton* m_next;

    // This PC.
    Card* m_checkCard;
    Widget* m_checkList;
    std::vector<CheckRow> m_checkRows;
    Widget* m_checking;
    InfoBar* m_pcInfo;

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
    // Model: the dense W4 side file, used or left out: a row of its own
    // under the cards, as the Done step's choices are -- the step at its
    // fullest has no room for another card.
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
    // The model is being unloaded for the job the user asked for, which
    // starts once the server has stopped.
    bool m_modelJobAfterUnload = false;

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
    // The plan's verdict last shown, so a plan that says no unticks "Load
    // the model now" once, not at every refresh.
    int m_memoryVerdict = 0;
};

} // namespace nibbler
