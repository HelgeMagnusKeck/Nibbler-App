#pragma once

#include "ui/Widget.h"

#include <memory>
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
//                  disk. Next once nothing fails.
//   2. Server   -- where it goes, and the server's program from its latest
//                  release on GitHub, downloaded and installed with a bar.
//   3. Model    -- the model's files, downloaded from Hugging Face with a
//                  bar, or taken from a folder of files the user already
//                  has, checked file by file and the rest downloaded.
//                  Where the server's models.json offers a choice of
//                  checkpoint, that choice comes first.
//   4. Done     -- where Nibbler lives now, and whether to load the model.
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
    Step currentStep() const { return m_step; }
    // Shows `step` as Next and Back do, whatever the steps before it say:
    // for the tests.
    void showStep(Step step);

    // Finish: the setup is through. `loadNow`: the model is to be loaded.
    Signal<bool> finished;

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
    // Builds the checkpoint choice's options anew where the manifest's
    // choices have changed, and brings their text and choice up to date.
    void refreshCheckpoints();
    // The checkpoint the Model step works on: the one picked, else the
    // installation's; "" where the manifest offers no choice.
    std::string selectedCheckpoint() const;
    void refreshFooter();

    void changeInstallFolder();
    void chooseModelFolder();
    void startModelJob();
    CheckRow& checkRow(size_t index);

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
    Card* m_modelChoice;
    std::unique_ptr<RadioGroup> m_source;
    RadioButton* m_download;
    RadioButton* m_useFolder;
    Label* m_downloadDetail;
    Widget* m_folderRow;
    PushButton* m_chooseFolder;
    Label* m_modelFolder;
    Label* m_scanResult;
    Card* m_modelProgressCard;
    Label* m_modelPhase;
    ProgressBar* m_modelProgress;
    Label* m_modelDetail;
    Label* m_modelFile;
    PushButton* m_modelAction;
    InfoBar* m_modelInfo;
    std::string m_sourceFolder;
    std::string m_modelError;
    bool m_modelCancelled = false;

    // Done.
    CheckBox* m_loadNow;
    CheckBox* m_loadOnStart;
};

} // namespace nibbler
