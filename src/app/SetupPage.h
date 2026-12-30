#pragma once

#include "server/ServerPackageInstaller.h"
#include "ui/Widget.h"

#include <string>
#include <vector>

namespace nibbler {

class Card;
class CheckBox;
class ComboBox;
class InfoBar;
class Label;
class ModelCards;
class ProgressBar;
class PushButton;
class ScrollArea;
class ServerAppSettings;
class ServerController;
class StatusGlyph;
class StepIndicator;
class Window;

// The setup, as a wizard in the main window: four steps, each with a
// heading and a line under it, Back and Next at the foot -- and, where
// Next waits, a line beside it that says what for.
//
//   This PC  what the server needs, checked (PcCheck). Next once nothing
//            fails; a warning lets the user on.
//   Server   where it goes, and its package: the latest release, or a file.
//   Models   the models as cards (ModelCards): taken over from an earlier
//            installation, downloaded, or a folder that has them. Next with
//            one at least.
//   Done     the model that loads first, whether it fits this PC's memory,
//            and whether to load it now.
//
// The jobs run in ServerController; this page shows them and follows them.
// A step that is done already says so and lets the user on. Next on the
// Models step keeps the setup as done, so that a stop there loses nothing.
class SetupPage : public Widget
{
public:
    enum Step { PcStep, ServerStep, ModelStep, DoneStep, StepCount };

    SetupPage(ServerController* controller, ServerAppSettings* settings, Window* owner, Widget* parent = nullptr);

    // Starts over at the first step, and checks the PC.
    void restart();
    Step currentStep() const { return m_step; }
    // Shows `step` whatever the ones before it say: for the tests.
    void showStep(Step step);

    // Takes the folder the user picked for the server.
    void useInstallFolder(const std::string& picked);
    // Installs the package at `file` in place of the release.
    void installFrom(const std::string& file);
    ModelCards* models() const { return m_models; }

    // The footer's buttons, for the tests.
    bool canGoOn() const { return waitingText().empty(); }
    void clickNext() { next(); }
    void clickBack() { back(); }
    // Why Next waits; "" where it does not.
    std::string waitingText() const;
    bool canCancel() const;
    void clickCancel() { cancel(); }
    CheckBox* loadNowBox() const { return m_loadNow; }
    // The server step's title and line, and its info bar.
    std::string serverText() const;
    InfoBar* serverInfo() const { return m_serverInfo; }
    PushButton* serverButton() const { return m_serverAction; }
    std::string memoryText() const;

    // The setup is through. True: the default model is to be loaded.
    Signal<bool> finished;
    // The setup is kept as done from here on.
    Signal<> progressKept;
    // Back to Home, with what is through.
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

    void buildPcStep(Widget* page);
    void buildServerStep(Widget* page);
    void buildModelStep(Widget* page);
    void buildDoneStep(Widget* page);
    void next();
    void back();
    void cancel();
    void refresh();
    void refreshPc();
    void refreshServer();
    void refreshDone();
    CheckRow& checkRow(size_t index);

    ServerController* m_controller;
    ServerAppSettings* m_settings;
    Window* m_owner;
    Step m_step = PcStep;

    StepIndicator* m_steps;
    Label* m_title;
    Label* m_subtitle;
    ScrollArea* m_scroll;
    Widget* m_pages[StepCount] = {};
    PushButton* m_cancel;
    PushButton* m_again;
    Label* m_waiting;
    PushButton* m_back;
    PushButton* m_next;

    // This PC.
    Widget* m_checking;
    Card* m_checkCard;
    Widget* m_checkList;
    std::vector<CheckRow> m_checkRows;
    InfoBar* m_pcInfo;

    // Server.
    Label* m_folder;
    PushButton* m_changeFolder;
    StatusGlyph* m_serverGlyph;
    Label* m_serverTitle;
    Label* m_serverDetail;
    PushButton* m_serverFile;
    PushButton* m_serverAction;
    ProgressBar* m_serverProgress;
    InfoBar* m_serverInfo;
    PackageProgress m_package;
    std::string m_serverError;

    // Models.
    ModelCards* m_models;

    // Done.
    Card* m_firstCard;
    ComboBox* m_first;
    std::vector<std::string> m_firstNames;
    Card* m_memoryCard;
    StatusGlyph* m_memoryGlyph;
    Label* m_memoryTitle;
    Label* m_memoryDetail;
    CheckBox* m_loadNow;
    CheckBox* m_loadOnStart;
};

} // namespace nibbler
