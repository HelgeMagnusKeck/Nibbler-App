#pragma once

// The Nemotron Cascade-3 parts of the setup: its server's card for the
// Servers step (the latest release installed, or a folder the user has) and
// its model's card for the Models step (downloaded from Hugging Face, or a
// folder the user has, used where it is). As MistralSetupCards, in
// SetupPage's steps beside the other models' cards.

#include "SideDownload.h"
#include "core/Object.h"
#include "server/CascadeServer.h"
#include "server/ModelInstaller.h"

#include <memory>
#include <string>
#include <vector>

namespace nibbler {

class Card;
class Label;
class ProgressBar;
class PushButton;
class RadioButton;
class RadioGroup;
class ServerController;
class StatusGlyph;
class Widget;
class Window;

// Two cards, each with a done state and a choice:
//
//   Server  done: (v) "Nemotron Cascade-3 server 0.4.14 is installed", its
//           folder, [Change]. To do: (o) Download and install the latest
//           release, or ( ) a server folder the user has, probed with
//           --help on a thread, as the Mistral server's card.
//   Model   done: (v) "Nemotron Cascade-3's model is in place", its folder
//           and size, [Change]. To do: (o) Download the model, or ( ) a
//           folder of files the user has, as the Mistral model's card --
//           a file that differs in a folder of the user's is replaced only
//           by the click on [Replace it]. Under it, [ ] Draft model: its
//           DFlash 2 draft model downloaded too, or used where it is on
//           this PC already, and turned on.
//
// A download asked for while another job runs waits for it and starts by
// itself.
class CascadeSetupCards : public Object
{
public:
    enum class Source { Download, Folder };

    CascadeSetupCards(ServerController* controller, Window* owner);
    ~CascadeSetupCards() override;

    // Builds the two cards as children of the given widgets (added to their
    // layouts by the caller).
    Card* buildServerCard(Widget* parent);
    Card* buildModelCard(Widget* parent);

    // Starts over from the folders kept in the settings, looked at again;
    // without any, from what lies in the application's own for it.
    void reset();
    // The Servers step comes up: the release is looked for, once.
    void enterServers();
    void refresh();

    // Whether each part is through, nothing running for it.
    bool serverReady() const;
    bool modelReady() const;
    // Why not, in one line for the foot of the step; "" when ready.
    std::string serverWaiting() const;
    std::string modelWaiting() const;
    // The folders kept (ServerController::setCascadeFolders()), and the
    // draft model turned on or off as ticked; false with the reason on the
    // model's card. Where both are ready only.
    bool keepFolders();

    // The Server card, as MistralSetupCards'.
    void useServerSource(Source source);
    Source serverSource() const;
    // Takes the folder, as the folder picker does.
    void useServerFolder(const std::string& folder);
    // The release's Install (Cancel while it runs, Look again without one).
    void installServer();
    std::string releaseText() const;
    bool serverChoiceOpen() const;
    void changeServer(bool open);
    std::string serverText() const;
    bool serverOk() const { return !m_serverFolder.empty() && m_probe.ok() && m_probedFolder == m_serverFolder; }
    bool probing() const { return m_probing; }
    // Its model is being unloaded for the update installServer() was asked.
    bool unloading() const { return m_unloading; }

    // The Model card, as MistralSetupCards'.
    Source modelSource() const;
    void useModelFolder(const std::string& folder);
    // The folder the user picked for the download; "" for Nibbler's own.
    void useDownloadFolder(const std::string& folder);
    std::string downloadTarget() const;
    // The button's click: Download, Resume, Check, Replace it, or Cancel
    // while it runs or waits.
    void downloadModel();
    std::string downloadText() const;
    std::string downloadButtonText() const;
    std::string modelText() const;
    bool modelOk() const { return m_model.ok; }
    bool modelChoiceOpen() const;
    void changeModel(bool open);
    bool downloadQueued() const { return m_queued; }

    // The draft model's tick (SideDownloadTick), off to begin with -- on
    // where the kept settings use one that is there. Ticked, the one on
    // this PC is used where it is, or it is downloaded into the server's
    // own folder; the Models step waits for it, and keepFolders() turns it
    // on. Unticked, keepFolders() turns off one that was on. Left out where
    // the server chosen is known not to take one.
    void useDraft(bool on) { m_draft->use(on); }
    bool draftTicked() const { return m_draft->on(); }
    bool draftQueued() const { return m_draft->queued(); }
    bool draftShown() const;
    std::string draftText() const { return m_draft->text(); }
    // The one there is: the kept settings', the application's own, or one
    // beside the model; "" for none.
    std::string draftFolder() const;

    // The error on show in either card; "" for none.
    std::string errorText() const { return m_serverError.empty() ? m_modelError : m_serverError; }

    // Something on show changed: SetupPage's footer follows.
    Signal<> changed;

private:
    void refreshServer();
    void refreshModel();
    void lookForRelease();
    void chooseServerFolder();
    void chooseModelFolder();
    void chooseDownloadFolder();
    void startDownload();
    // Starts the download that waited, where nothing runs now.
    void runQueued();
    bool keepDraft();
    void emitChanged();
    // The button is Replace now: files of its folder were left as they
    // were, and the user has not agreed yet.
    bool offersReplace() const;
    void forgetDiffering();

    ServerController* m_controller;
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
    PushButton* m_serverPick = nullptr;
    StatusGlyph* m_serverFolderGlyph = nullptr;
    Label* m_serverFolderLine = nullptr;
    Label* m_serverErrorLine = nullptr;
    std::string m_serverError;
    // As MistralSetupCards': the user picked a source, and Change open.
    bool m_sourceTouched = false;
    bool m_serverChanging = false;
    // This server's model is being unloaded for its update, which starts
    // once the server has stopped.
    bool m_unloading = false;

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

    std::string m_serverFolder;
    // The last probe's answer, and the folder it was for.
    CascadeCheck::ServerProbe m_probe;
    std::string m_probedFolder;
    bool m_probing = false;
    std::string m_modelFolder;
    MistralCheck::ModelCheck m_model;
    std::string m_modelError;
    std::string m_downloadPicked;
    // As MistralSetupCards': where the last download put the files, those
    // there it left as they were, and those the user agreed to replace.
    std::string m_jobTarget;
    std::vector<std::string> m_differing;
    std::string m_differingFolder;
    std::vector<std::string> m_replaceAgreed;
    std::string m_replaceFolder;

    std::unique_ptr<SideDownloadTick> m_draft;
    // The kept settings' draft model where it is one, and whether they had
    // it on as the setup began: unticked, keepFolders() turns it off.
    std::string m_draftKept;
    bool m_draftWasOn = false;
};

} // namespace nibbler
