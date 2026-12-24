#pragma once

// The Mistral 5 Nano parts of the setup: its server's card for the
// Servers step (the latest release installed, or a folder the user has)
// and its model's card for the Models step (downloaded from Hugging Face,
// or a folder the user has, used where it is). SetupPage puts them in its
// steps beside the Qwen server's cards; kept apart here so that the
// Mistral code can be taken out again.

#include "core/Object.h"
#include "server/MistralServer.h"
#include "server/ModelInstaller.h"

#include <memory>
#include <string>
#include <vector>

namespace nibbler {

class Card;
class CheckBox;
class Label;
class ProgressBar;
class PushButton;
class RadioButton;
class RadioGroup;
class ServerAppSettings;
class ServerController;
class StatusGlyph;
class Widget;
class Window;

// Two cards in the setup's style, each with a done state and a choice:
//
//   Server  done: (v) "Mistral 5 Nano server 0.4.8 is installed", its
//           folder, [Change]. To do: (o) Download and install the latest
//           release -- what it is and where it goes, [Install] -- or ( ) a
//           server folder the user has, probed with --help on a thread.
//           Without a public release the first says so and the second is
//           taken.
//   Model   done: (v) "Mistral 5 Nano's model is in place", its folder and
//           size, [Change]. To do: (o) Download the model -- its
//           size, its licence, where it goes, [Download] -- or ( ) a folder
//           of files the user has, used where it is, never copied. A
//           download into a folder of the user's leaves a file there that
//           is not the checkpoint's as it is, names it, and turns its
//           button into [Replace it]: only that click replaces it.
//           Under it, [ ] 4-bit trunk: the calibrated side file of the
//           4-bit trunk downloaded too, and the trunk turned on with it.
//
// The download where it can be had is the choice to begin with; the folder
// is the other way. A download asked for while another job runs (the Qwen
// model's) waits for it and starts by itself (runQueued()).
class MistralSetupCards : public Object
{
public:
    enum class Source { Download, Folder };

    MistralSetupCards(ServerController* controller, ServerAppSettings* settings, Window* owner);
    ~MistralSetupCards() override;

    // Builds the two cards as children of `serverParent` and `modelParent`
    // (added to their layouts by the caller).
    Card* buildServerCard(Widget* serverParent);
    Card* buildModelCard(Widget* modelParent);

    // Starts over from the folders kept in the settings, looked at again.
    void reset();
    // The Servers step comes up: the release is looked for, once.
    void enterServers();
    void refresh();

    // Whether each part is through: the server's folder probed as the
    // Mistral server, the model's files there; nothing running for it.
    bool serverReady() const;
    bool modelReady() const;
    // Why not, in one line for the foot of the step; "" when ready.
    std::string serverWaiting() const;
    std::string modelWaiting() const;
    // A job of its own runs (an install, a download, a probe).
    bool busy() const;
    // The folders kept and the port made the Mistral server's own; false
    // with `error` saying why. Where both are ready only.
    bool keepFolders(std::string* error);

    // The Server card.
    void useServerSource(Source source);
    Source serverSource() const;
    // Takes the folder, as the folder picker does: probed.
    void useServerFolder(const std::string& folder);
    // The release's Install (Cancel while it runs).
    void installServer();
    std::string releaseText() const;
    std::string serverText() const;
    bool serverOk() const { return !m_serverFolder.empty() && m_probe.ok() && m_probedFolder == m_serverFolder; }
    bool probing() const { return m_probing; }
    // The choice of where the server comes from is on show (nothing there
    // yet, or opened again with Change).
    bool serverChoiceOpen() const;
    // Change, and "Keep it as it is", as their clicks.
    void changeServer(bool open);

    // The Model card.
    void useModelSource(Source source);
    Source modelSource() const;
    // Takes the folder of files the user has, as the picker does.
    void useModelFolder(const std::string& folder);
    // Takes the folder the user picked for the download ("Change"): the
    // files go to a folder in it (ServerController::mistralModelFolderFor);
    // "" for Nibbler's own.
    void useDownloadFolder(const std::string& folder);
    std::string downloadTarget() const;
    // The download's Download (Cancel while it runs, or while it waits;
    // Replace where files of its folder differ from the checkpoint's: the
    // user's word to replace them).
    void downloadModel();
    std::string downloadText() const;
    // The download's button as it reads now: "Download", "Resume",
    // "Check", "Cancel", "Replace it".
    std::string downloadButtonText() const;
    std::string modelText() const;
    bool modelOk() const { return m_model.ok; }
    bool modelChoiceOpen() const;
    void changeModel(bool open);
    // Waiting for another job to end before it starts.
    bool downloadQueued() const { return m_queued; }
    // Starts the download that waited (the model's, then the side file's),
    // where nothing runs now.
    void runQueued();

    // The 4-bit trunk's tick, off to begin with -- on where the kept
    // settings use the side file the setup downloads, and it is there.
    // Ticked, the side file is downloaded into the Mistral server's own
    // folder (ServerController::mistralTrunk4File()): at once, or once the
    // job that runs is done, whatever the model's files come from; the
    // Models step waits for it, and keepFolders() turns the 4-bit trunk on
    // with that file. Unticked, a download under way stops (its part kept
    // for the next), and keepFolders() turns off a trunk it had turned on.
    // A download that fails unticks it and says why beside it.
    void useTrunk4(bool on);
    bool trunk4Ticked() const { return m_trunk4; }
    // The side file there and checked, at the cache's word.
    bool trunk4Ok() const;
    bool trunk4Queued() const { return m_trunk4Queued; }
    // The line beside the tick.
    std::string trunk4Text() const;

    // The error on show in either card; "" for none.
    std::string errorText() const;

    // Something on show changed: SetupPage's footer follows.
    Signal<> changed;

private:
    void refreshServer();
    void refreshModel();
    void chooseServerFolder();
    void chooseModelFolder();
    void chooseDownloadFolder();
    void startDownload();
    void startTrunk4();
    // The tick beside the folder's choice while the choice is open, else
    // in its own row under the card's head: the step at its fullest has no
    // room for a row more.
    void placeTrunk4(bool inChoice);
    void refreshTrunk4();
    // Nothing of the side file's keeps the step: not ticked, or in place
    // with no job of it running or waiting.
    bool trunk4Ready() const;
    void emitChanged();
    // Whether the download's button is Replace now: files of its folder
    // were left as they were, and the user has not agreed yet.
    bool offersReplace() const;
    // Forgets those files and the agreement: another folder, or a fresh
    // start.
    void forgetDiffering();

    ServerController* m_controller;
    ServerAppSettings* m_settings;
    Window* m_owner;

    // Server.
    Card* m_serverCard = nullptr;
    Widget* m_serverHead = nullptr;
    StatusGlyph* m_serverGlyph = nullptr;
    Label* m_serverTitle = nullptr;
    Label* m_serverDetail = nullptr;
    PushButton* m_serverChange = nullptr;
    Widget* m_serverChoice = nullptr;
    std::unique_ptr<RadioGroup> m_serverSource;
    RadioButton* m_serverDownload = nullptr;
    RadioButton* m_serverFolderButton = nullptr;
    Widget* m_releaseBody = nullptr;
    Label* m_releaseLine = nullptr;
    PushButton* m_installButton = nullptr;
    ProgressBar* m_installProgress = nullptr;
    Label* m_installText = nullptr;
    Widget* m_serverFolderBody = nullptr;
    PushButton* m_serverFolderPick = nullptr;
    StatusGlyph* m_serverFolderGlyph = nullptr;
    Label* m_serverFolderLine = nullptr;
    Label* m_serverErrorLine = nullptr;
    std::string m_serverError;
    // The user picked a source: a release found missing no longer moves
    // the choice to the folder.
    bool m_sourceTouched = false;
    // Change: the choice open again beside a server that is there.
    bool m_serverChanging = false;

    // Model.
    Card* m_modelCard = nullptr;
    Widget* m_modelHead = nullptr;
    StatusGlyph* m_modelGlyph = nullptr;
    Label* m_modelTitle = nullptr;
    Label* m_modelDetail = nullptr;
    PushButton* m_modelChange = nullptr;
    Widget* m_modelChoice = nullptr;
    std::unique_ptr<RadioGroup> m_modelSource;
    RadioButton* m_modelDownload = nullptr;
    RadioButton* m_modelFolderButton = nullptr;
    Widget* m_downloadBody = nullptr;
    Label* m_downloadLine = nullptr;
    PushButton* m_licenseLink = nullptr;
    Label* m_downloadTo = nullptr;
    PushButton* m_downloadChange = nullptr;
    PushButton* m_downloadButton = nullptr;
    ProgressBar* m_downloadProgress = nullptr;
    Label* m_downloadPhase = nullptr;
    Widget* m_modelFolderBody = nullptr;
    PushButton* m_modelFolderPick = nullptr;
    StatusGlyph* m_modelFolderGlyph = nullptr;
    Label* m_modelFolderLine = nullptr;
    Label* m_modelErrorLine = nullptr;
    bool m_modelChanging = false;
    bool m_queued = false;

    // The 4-bit trunk: its tick and the line beside it, with a bar under
    // them while the side file downloads, in one group that moves between
    // the folder's choice's row and a row of its own (placeTrunk4()).
    Widget* m_folderChoiceRow = nullptr;
    Widget* m_trunk4Foot = nullptr;
    Widget* m_trunk4Group = nullptr;
    CheckBox* m_trunk4Box = nullptr;
    Label* m_trunk4Detail = nullptr;
    ProgressBar* m_trunk4Progress = nullptr;
    bool m_trunk4 = false;
    bool m_trunk4Queued = false;
    // The kept settings had the 4-bit trunk on with the setup's side file
    // as the setup began: unticked, keepFolders() turns it off.
    bool m_trunk4Kept = false;
    bool m_syncingTrunk4 = false;
    // The download's state in words while it runs, and why the last one
    // failed.
    std::string m_trunk4Line;
    std::string m_trunk4Error;

    std::string m_serverFolder;
    std::string m_modelFolder;
    // The folder picked for the download; "" for Nibbler's own.
    std::string m_downloadPicked;
    // The last probe's answer, and the folder it was for.
    MistralCheck::ServerProbe m_probe;
    std::string m_probedFolder;
    bool m_probing = false;
    MistralCheck::ModelCheck m_model;
    std::string m_modelError;
    // Where the download under way, or the last one, puts the files ("":
    // Nibbler's own folder); the files of that folder it left as they
    // were, since they are not the checkpoint's (ModelInstallResult::
    // differing); and those the user agreed to have replaced there (the
    // button's Replace), kept until the folder changes.
    std::string m_jobTarget;
    std::vector<std::string> m_differing;
    std::string m_differingFolder;
    std::vector<std::string> m_replaceAgreed;
    std::string m_replaceFolder;
};

} // namespace nibbler
