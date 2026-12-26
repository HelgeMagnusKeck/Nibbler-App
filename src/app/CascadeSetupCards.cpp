// The Nemotron Cascade-3 server's and model's cards in the setup: its
// server from its release or a folder, its model from Hugging Face or a
// folder, each checked before it is kept.

#include "CascadeSetupCards.h"

#include "DisplayText.h"
#include "PageKit.h"
#include "ServerController.h"
#include "SetupCardParts.h"
#include "core/Timer.h"
#include "core/utils/Paths.h"
#include "core/utils/StringUtils.h"
#include "platform/FolderDialog.h"
#include "platform/ShellOpen.h"
#include "server/ServerLayout.h"
#include "theme/PlatformStyle.h"
#include "ui/Layout.h"
#include "ui/Window.h"
#include "widgets/Card.h"
#include "widgets/Label.h"
#include "widgets/ProgressBar.h"
#include "widgets/PushButton.h"
#include "widgets/RadioButton.h"
#include "widgets/StatusGlyph.h"

#include <optional>

namespace nibbler {

using namespace SetupCardParts;

namespace {

std::string filesLine(const MistralCheck::ModelCheck& model)
{
    return std::to_string(model.shards) + (model.shards == 1 ? " file, " : " files, ") + gib(model.bytes);
}

} // namespace

CascadeSetupCards::CascadeSetupCards(ServerController* controller, Window* owner)
    : m_controller(controller)
    , m_owner(owner)
    , m_serverSource(std::make_unique<RadioGroup>())
    , m_modelSource(std::make_unique<RadioGroup>())
    , m_draft(std::make_unique<SideDownloadTick>(
          controller, SideDownload::cascadeDraft(controller), "Draft model", "Writes new code faster.", [this] {
              return std::string(draftFolder().empty() ? "" : "It is on this PC already.");
          }))
{
    m_draft->changed.connect(this, [this] { emitChanged(); });
    m_controller->cascadeServerProbed.connect(
        this, [this](const std::string& folder, const CascadeCheck::ServerProbe& probe) {
            if (folder != m_serverFolder)
                return;
            m_probe = probe;
            m_probedFolder = folder;
            m_probing = false;
            // The server is there now: the choice closes.
            if (m_probe.ok())
                m_serverChanging = false;
            emitChanged();
        });
    m_controller->cascadeReleaseChanged.connect(this, [this] {
        // None to install: the folder, unless the user chose otherwise.
        if (m_controller->cascadeReleaseKnown() && !m_controller->cascadeRelease().release && !m_sourceTouched
            && serverSource() == Source::Download)
            m_serverSource->setSelectedIndex(1);
        emitChanged();
    });
    m_controller->cascadeInstallProgress.connect(this, [this](const PackageProgress& progress) {
        if (!m_installProgress)
            return;
        const double fraction = DisplayText::packageFraction(progress);
        m_installProgress->setIndeterminate(fraction < 0);
        if (fraction >= 0)
            m_installProgress->setValue(fraction);
        std::string line = DisplayText::packagePhase(progress);
        const std::string detail = DisplayText::packageDetail(progress);
        if (!detail.empty())
            line += " \xc2\xb7 " + detail;
        m_installText->setText(line);
    });
    m_controller->cascadeInstallFinished.connect(this, [this](const PackageResult& result) {
        m_serverError = result.ok || result.cancelled ? std::string() : result.error;
        // In: the folder it went to, probed as a folder the user picks is.
        if (result.ok) {
            m_serverChanging = false;
            m_sourceTouched = true;
            useServerFolder(m_controller->cascadeRoot());
            m_serverSource->setSelectedIndex(0);
        }
        emitChanged();
    });
    m_controller->cascadeModelProgress.connect(this, [this](const ModelInstallProgress& progress) {
        if (!m_downloadProgress)
            return;
        std::string line = DisplayText::modelPhase(progress);
        const std::string detail = DisplayText::modelDetail(progress);
        if (!detail.empty())
            line += " \xc2\xb7 " + detail;
        m_downloadPhase->setText(line);
        const double fraction = DisplayText::modelFraction(progress);
        m_downloadProgress->setIndeterminate(fraction < 0);
        if (fraction >= 0)
            m_downloadProgress->setValue(fraction);
    });
    m_controller->cascadeModelFinished.connect(this, [this](const ModelInstallResult& result) {
        m_modelError = result.ok || result.cancelled ? std::string() : result.error;
        if (result.ok) {
            // In place: the folder it went to, checked as one the user
            // picks is.
            forgetDiffering();
            m_modelChanging = false;
            useModelFolder(m_controller->cascadeModelFolder());
            return;
        }
        // Files of the folder left as they were: the button offers to
        // replace them. A cancelled job tells nothing new of them.
        if (!result.cancelled) {
            m_differing = result.differing;
            m_differingFolder = m_differing.empty() ? std::string() : m_jobTarget;
        }
        emitChanged();
    });
    // The other jobs: a download that waited for one starts once it ends.
    const auto afterJob = [this] { Timer::singleShot(0, this, [this] { runQueued(); }); };
    m_controller->modelInstallFinished.connect(this, [afterJob](const ModelInstallResult&) { afterJob(); });
    m_controller->serverInstallFinished.connect(this, [afterJob](const PackageResult&) { afterJob(); });
    m_controller->mistralInstallFinished.connect(this, [afterJob](const PackageResult&) { afterJob(); });
    m_controller->mistralModelFinished.connect(this, [afterJob](const ModelInstallResult&) { afterJob(); });
    m_controller->mistralTrunk4Finished.connect(this, [afterJob](const ModelInstallResult&) { afterJob(); });
    m_controller->cascadeInstallFinished.connect(this, [afterJob](const PackageResult&) { afterJob(); });
    // Its own two: the draft model after the model's files, or the other
    // way round.
    m_controller->cascadeModelFinished.connect(this, [afterJob](const ModelInstallResult&) { afterJob(); });
    m_controller->cascadeDraftFinished.connect(this, [afterJob](const ModelInstallResult&) { afterJob(); });
    m_controller->statusChanged.connect(this, [this](const ServerStatus& status) {
        // The update that waited for the model to be unloaded.
        if (m_unloading && status.state != ServerState::Stopping) {
            m_unloading = false;
            if (status.state == ServerState::Stopped) {
                installServer();
                return;
            }
            m_serverError = status.error.empty() ? std::string("The model could not be unloaded.") : status.error;
        }
        emitChanged();
    });
}

CascadeSetupCards::~CascadeSetupCards() = default;

void CascadeSetupCards::emitChanged()
{
    refresh();
    changed.emit();
}

// ---------------------------------------------------------------------
// The cards
// ---------------------------------------------------------------------

Card* CascadeSetupCards::buildServerCard(Widget* parent)
{
    const ControlStyle style = controlStyle();
    const int indent = style.radioButtonSize + style.toggleTextGap;

    auto* card = new Card(parent);
    m_serverCard = card;
    const Head h = head(card);
    m_serverHead = h.row;
    m_serverGlyph = h.glyph;
    m_serverTitle = h.title;
    m_serverDetail = h.detail;
    m_serverChange = h.button;
    card->contentLayout()->addWidget(m_serverHead);

    m_serverChoice = PageKit::column(card, 8);
    m_serverDownload = new RadioButton("Download and install the latest release", m_serverChoice);
    m_serverChoice->layout()->addWidget(m_serverDownload);
    m_releaseBody = PageKit::column(m_serverChoice, 6);
    m_releaseBody->layout()->setContentsMargins(indent, 0, 0, 0);
    Widget* releaseRow = PageKit::row(m_releaseBody, 12);
    m_releaseLine = PageKit::label(releaseRow, "", TextStyle::Caption, TextRole::Secondary, true);
    releaseRow->layout()->addWidget(m_releaseLine, 1, AlignVCenter);
    m_installButton = new PushButton("Install", PushButton::Kind::Accent, releaseRow);
    releaseRow->layout()->addWidget(m_installButton, 0, AlignVCenter);
    m_releaseBody->layout()->addWidget(releaseRow);
    m_installProgress = new ProgressBar(m_releaseBody);
    m_releaseBody->layout()->addWidget(m_installProgress);
    m_installText = PageKit::label(m_releaseBody, "", TextStyle::Caption, TextRole::Secondary);
    m_releaseBody->layout()->addWidget(m_installText);
    m_serverChoice->layout()->addWidget(m_releaseBody);
    m_serverFolderButton = new RadioButton("Use a server folder I already have (the one with nibbler.exe)", m_serverChoice);
    m_serverChoice->layout()->addWidget(m_serverFolderButton);
    const FolderRow folder = folderRow(m_serverChoice, indent);
    m_serverFolderBody = folder.body;
    m_serverPick = folder.pick;
    m_serverFolderGlyph = folder.glyph;
    m_serverFolderLine = folder.line;
    m_serverChoice->layout()->addWidget(folder.body);
    card->contentLayout()->addWidget(m_serverChoice);
    m_serverErrorLine = PageKit::label(card, "", TextStyle::Caption, TextRole::Critical, true);
    card->contentLayout()->addWidget(m_serverErrorLine);

    m_serverSource->addButton(m_serverDownload);
    m_serverSource->addButton(m_serverFolderButton);
    m_serverSource->setSelectedIndex(0);
    m_serverSource->selectionChanged.connect(this, [this](int) {
        m_serverError.clear();
        // The release looked for once it is wanted.
        lookForRelease();
        emitChanged();
    });
    m_serverDownload->clicked.connect(this, [this] { m_sourceTouched = true; });
    m_serverFolderButton->clicked.connect(this, [this] { m_sourceTouched = true; });
    m_installButton->clicked.connect(this, [this] { installServer(); });
    m_serverPick->clicked.connect(this, [this] { chooseServerFolder(); });
    m_serverChange->clicked.connect(this, [this] { changeServer(!m_serverChanging); });
    refreshServer();
    return card;
}

Card* CascadeSetupCards::buildModelCard(Widget* parent)
{
    const ControlStyle style = controlStyle();
    const int indent = style.radioButtonSize + style.toggleTextGap;

    auto* card = new Card(parent);
    m_modelCard = card;
    const Head h = head(card);
    m_modelHead = h.row;
    m_modelGlyph = h.glyph;
    m_modelTitle = h.title;
    m_modelDetail = h.detail;
    m_modelChange = h.button;
    card->contentLayout()->addWidget(m_modelHead);

    m_modelChoice = PageKit::column(card, 8);
    m_modelDownload = new RadioButton("Download the model", m_modelChoice);
    m_modelChoice->layout()->addWidget(m_modelDownload);
    m_downloadBody = PageKit::column(m_modelChoice, 6);
    m_downloadBody->layout()->setContentsMargins(indent, 0, 0, 0);
    Widget* lineRow = PageKit::row(m_downloadBody, 12);
    m_downloadLine = PageKit::label(lineRow, "", TextStyle::Caption, TextRole::Secondary, true);
    lineRow->layout()->addWidget(m_downloadLine, 1, AlignVCenter);
    m_licenseLink = new PushButton("Licence", PushButton::Kind::Hyperlink, lineRow);
    lineRow->layout()->addWidget(m_licenseLink, 0, AlignVCenter);
    m_downloadBody->layout()->addWidget(lineRow);
    Widget* toRow = PageKit::row(m_downloadBody, 8);
    m_downloadTo = PageKit::label(toRow, "", TextStyle::Caption, TextRole::Primary, true);
    toRow->layout()->addWidget(m_downloadTo, 1, AlignVCenter);
    m_downloadChange = new PushButton("Change", PushButton::Kind::Standard, toRow);
    m_downloadChange->setIcon(":/nibbler/icons/folder.svg");
    toRow->layout()->addWidget(m_downloadChange, 0, AlignVCenter);
    m_downloadButton = new PushButton("Download", PushButton::Kind::Accent, toRow);
    toRow->layout()->addWidget(m_downloadButton, 0, AlignVCenter);
    m_downloadBody->layout()->addWidget(toRow);
    m_downloadProgress = new ProgressBar(m_downloadBody);
    m_downloadBody->layout()->addWidget(m_downloadProgress);
    m_downloadPhase = PageKit::label(m_downloadBody, "", TextStyle::Caption, TextRole::Secondary, true);
    m_downloadBody->layout()->addWidget(m_downloadPhase);
    m_modelChoice->layout()->addWidget(m_downloadBody);
    // The folder's choice in a row: the draft model's tick beside it while
    // the choice is open.
    Widget* folderChoice = PageKit::row(m_modelChoice, 32);
    m_modelFolderButton = new RadioButton("Use model files I already have", folderChoice);
    folderChoice->layout()->addWidget(m_modelFolderButton, 0, AlignVCenter);
    m_modelChoice->layout()->addWidget(folderChoice);
    const FolderRow folder = folderRow(m_modelChoice, indent);
    m_modelFolderBody = folder.body;
    m_modelFolderPick = folder.pick;
    m_modelFolderGlyph = folder.glyph;
    m_modelFolderLine = folder.line;
    m_modelChoice->layout()->addWidget(m_modelFolderBody);
    card->contentLayout()->addWidget(m_modelChoice);
    m_draft->build(card, folderChoice);
    m_modelErrorLine = PageKit::label(card, "", TextStyle::Caption, TextRole::Critical, true);
    card->contentLayout()->addWidget(m_modelErrorLine);

    m_modelSource->addButton(m_modelDownload);
    m_modelSource->addButton(m_modelFolderButton);
    m_modelSource->setSelectedIndex(0);
    m_modelSource->selectionChanged.connect(this, [this](int) {
        m_modelError.clear();
        emitChanged();
    });
    m_licenseLink->clicked.connect(this, [] { ShellOpen::openUrl(CascadeModel::kLicenseUrl); });
    m_downloadChange->clicked.connect(this, [this] { chooseDownloadFolder(); });
    m_downloadButton->clicked.connect(this, [this] { downloadModel(); });
    m_modelFolderPick->clicked.connect(this, [this] { chooseModelFolder(); });
    m_modelChange->clicked.connect(this, [this] { changeModel(!m_modelChanging); });
    refreshModel();
    return card;
}

// ---------------------------------------------------------------------
// The state
// ---------------------------------------------------------------------

void CascadeSetupCards::reset()
{
    m_serverError.clear();
    m_sourceTouched = false;
    m_serverChanging = false;
    m_unloading = false;
    m_modelError.clear();
    forgetDiffering();
    m_modelChanging = false;
    m_queued = false;
    m_downloadPicked.clear();
    m_serverFolder.clear();
    m_probe = {};
    m_probedFolder.clear();
    m_probing = false;
    m_modelFolder.clear();
    m_model = {};
    // The folders as kept, looked at again: they may have changed since.
    // None kept, but what an earlier installation left in the folders the
    // downloads go to: that, rather than all of it again. The download to
    // begin with; the server's own release folder counts as the download's.
    std::string server = m_controller->cascadeServerFolder();
    if (m_controller->cascadeLeftHere())
        server = m_controller->cascadeRoot();
    if (!server.empty())
        useServerFolder(server);
    if (server.empty() || ModelFolder::same(server, m_controller->cascadeRoot()))
        m_serverSource->setSelectedIndex(0);
    std::string model = m_controller->cascadeModelFolder();
    if (model.empty() && CascadeCheck::checkModel(m_controller->cascadeOwnModelFolder()).ok)
        model = m_controller->cascadeOwnModelFolder();
    if (!model.empty())
        useModelFolder(model);
    else
        m_modelSource->setSelectedIndex(0);
    const CascadeSettings kept = m_controller->cascadeSettings();
    m_draftKept = CascadeCheck::drafterProblem(kept.drafterDir).empty() ? kept.drafterDir : std::string();
    m_draftWasOn = kept.drafter && !m_draftKept.empty();
    m_draft->reset(m_draftWasOn || m_controller->cascadeDraftInstallRunning());
    refresh();
}

void CascadeSetupCards::enterServers()
{
    lookForRelease();
    refresh();
}

void CascadeSetupCards::lookForRelease()
{
    if (serverSource() == Source::Download && !m_controller->cascadeReleaseKnown()
        && !m_controller->cascadeReleaseFetching())
        m_controller->fetchCascadeRelease();
}

bool CascadeSetupCards::serverReady() const
{
    return serverOk() && !m_probing && !m_unloading && !m_controller->cascadeInstallRunning();
}

bool CascadeSetupCards::modelReady() const
{
    return modelOk() && !m_controller->cascadeModelInstallRunning() && !m_queued
        && (m_draft->ready() || !draftShown());
}

std::string CascadeSetupCards::serverWaiting() const
{
    if (m_controller->cascadeInstallRunning())
        return "Wait for the Nemotron Cascade-3 server to finish installing.";
    if (m_unloading)
        return "Unloading the model for the update.";
    if (m_probing)
        return "Checking the Nemotron Cascade-3 server's folder.";
    if (serverOk())
        return {};
    if (serverSource() == Source::Download) {
        if (m_controller->cascadeReleaseFetching())
            return "Looking for the Nemotron Cascade-3 server's latest release.";
        if (m_controller->cascadeRelease().release)
            return "Install the Nemotron Cascade-3 server, or use a server folder you already have.";
        return "Choose a folder with the Nemotron Cascade-3 server.";
    }
    if (m_serverFolder.empty())
        return "Choose a folder for the Nemotron Cascade-3 server.";
    return "That folder doesn't hold the Nemotron Cascade-3 server: choose another.";
}

std::string CascadeSetupCards::modelWaiting() const
{
    if (m_controller->cascadeModelInstallRunning())
        return "Wait for Nemotron Cascade-3's download to finish.";
    if (m_queued)
        return "Nemotron Cascade-3's download starts once the other one is done.";
    if (!modelOk()) {
        if (modelSource() == Source::Download)
            return "Download Nemotron Cascade-3's model, or use model files you already have.";
        if (m_modelFolder.empty())
            return "Choose the folder with Nemotron Cascade-3's model files.";
        return "That folder doesn't hold Nemotron Cascade-3's model files: choose another.";
    }
    if (m_draft->ready() || !draftShown())
        return {};
    if (m_controller->cascadeDraftInstallRunning())
        return "Wait for the draft model to finish downloading.";
    if (m_draft->queued())
        return "The draft model's download starts once the other one is done.";
    return "Tick Draft model again to download it, or leave it off.";
}

bool CascadeSetupCards::keepFolders()
{
    const std::string& model = m_model.folder.empty() ? m_modelFolder : m_model.folder;
    // Kept already: nothing to do, also while the server runs.
    if (ModelFolder::same(m_serverFolder, m_controller->cascadeServerFolder())
        && ModelFolder::same(model, m_controller->cascadeModelFolder()))
        return keepDraft();
    std::string why;
    if (m_controller->setCascadeFolders(m_serverFolder, model, &why))
        return keepDraft();
    m_modelError = why.empty() ? std::string("The folders could not be kept.") : why;
    emitChanged();
    return false;
}

bool CascadeSetupCards::keepDraft()
{
    if (!draftShown())
        return true;
    CascadeSettings settings = m_controller->cascadeSettings();
    const CascadeSettings before = settings;
    const std::string folder = draftFolder();
    if (draftTicked() && !folder.empty()) {
        settings.drafter = true;
        settings.drafterDir = folder;
    } else if (!draftTicked() && m_draftWasOn) {
        settings.drafter = false;
    }
    std::string why;
    if (settings != before && !m_controller->saveCascadeSettings(settings, &why)) {
        m_modelError = "The draft model could not be saved: " + why;
        emitChanged();
        return false;
    }
    m_draftKept = folder;
    m_draftWasOn = settings.drafter;
    return true;
}

// ---------------------------------------------------------------------
// The server
// ---------------------------------------------------------------------

void CascadeSetupCards::useServerSource(Source source)
{
    m_sourceTouched = true;
    m_serverSource->setSelectedIndex(source == Source::Download ? 0 : 1);
}

CascadeSetupCards::Source CascadeSetupCards::serverSource() const
{
    return m_serverSource->selectedIndex() == 1 ? Source::Folder : Source::Download;
}

bool CascadeSetupCards::serverChoiceOpen() const
{
    if (m_controller->cascadeInstallRunning() || m_serverChanging)
        return true;
    if (serverOk())
        return false;
    // The folder kept, or found in the application's own, being looked at
    // again: said in the head.
    return !(m_probing
             && (ModelFolder::same(m_serverFolder, m_controller->cascadeServerFolder())
                 || (!m_sourceTouched && ModelFolder::same(m_serverFolder, m_controller->cascadeRoot()))));
}

void CascadeSetupCards::changeServer(bool open)
{
    m_serverChanging = open && serverOk();
    m_serverError.clear();
    if (m_serverChanging)
        lookForRelease();
    emitChanged();
}

void CascadeSetupCards::installServer()
{
    if (m_controller->cascadeInstallRunning()) {
        m_controller->cancelServerInstall();
        return;
    }
    m_serverError.clear();
    if (!m_controller->cascadeRelease().release) {
        m_controller->fetchCascadeRelease();
        emitChanged();
        return;
    }
    if (m_controller->installation().isCascade() && m_controller->serverActive()) {
        // Windows does not let a running server's program be replaced:
        // unloaded first, and installed once it has stopped (statusChanged).
        m_unloading = true;
        m_controller->stop();
        emitChanged();
        return;
    }
    if (m_installProgress) {
        m_installProgress->setIndeterminate(true);
        m_installText->setText("Starting");
    }
    if (!m_controller->installCascadeServer())
        m_serverError = "The server can't be installed while another job runs. Try again in a moment.";
    emitChanged();
}

std::string CascadeSetupCards::releaseText() const
{
    return m_releaseLine ? m_releaseLine->text() : std::string();
}

void CascadeSetupCards::useServerFolder(const std::string& folder)
{
    m_serverFolder = ModelFolder::normalized(folder);
    m_serverError.clear();
    m_probing = true;
    m_serverSource->setSelectedIndex(1);
    m_controller->probeCascadeServer(m_serverFolder);
    emitChanged();
}

std::string CascadeSetupCards::serverText() const
{
    return m_serverFolderLine ? m_serverFolderLine->text() : std::string();
}

void CascadeSetupCards::chooseServerFolder()
{
    const std::optional<std::string> picked =
        FolderDialog::pick(m_owner, "Choose the Nemotron Cascade-3 server's folder", m_serverFolder);
    if (picked)
        useServerFolder(*picked);
}

// ---------------------------------------------------------------------
// The model
// ---------------------------------------------------------------------

CascadeSetupCards::Source CascadeSetupCards::modelSource() const
{
    return m_modelSource->selectedIndex() == 1 ? Source::Folder : Source::Download;
}

bool CascadeSetupCards::modelChoiceOpen() const
{
    return m_controller->cascadeModelInstallRunning() || m_queued || m_modelChanging || !modelOk();
}

void CascadeSetupCards::changeModel(bool open)
{
    m_modelChanging = open && modelOk();
    m_modelError.clear();
    forgetDiffering();
    emitChanged();
}

void CascadeSetupCards::useModelFolder(const std::string& folder)
{
    m_modelFolder = ModelFolder::normalized(folder);
    m_modelError.clear();
    forgetDiffering();
    m_modelSource->setSelectedIndex(1);
    // Names and sizes only: quick enough for the click.
    m_model = CascadeCheck::checkModel(m_modelFolder);
    if (m_model.ok)
        m_modelChanging = false;
    emitChanged();
}

void CascadeSetupCards::useDownloadFolder(const std::string& folder)
{
    m_downloadPicked = ModelFolder::normalized(folder);
    forgetDiffering();
    m_modelSource->setSelectedIndex(0);
    emitChanged();
}

void CascadeSetupCards::forgetDiffering()
{
    m_differing.clear();
    m_differingFolder.clear();
    m_replaceAgreed.clear();
    m_replaceFolder.clear();
}

bool CascadeSetupCards::offersReplace() const
{
    const std::string target = downloadTarget();
    return !m_differing.empty() && !target.empty() && ModelFolder::same(target, m_differingFolder)
        && !(ModelFolder::same(target, m_replaceFolder) && m_replaceAgreed == m_differing);
}

std::string CascadeSetupCards::downloadTarget() const
{
    return m_downloadPicked.empty() ? std::string() : m_controller->cascadeModelFolderFor(m_downloadPicked);
}

void CascadeSetupCards::downloadModel()
{
    if (m_controller->cascadeModelInstallRunning()) {
        m_controller->cancelModelInstall();
        return;
    }
    if (m_queued) {
        // Not begun: nothing to undo.
        m_queued = false;
        emitChanged();
        return;
    }
    // The button read Replace: the user's word for those files there, kept
    // for every download into that folder until it changes.
    if (offersReplace()) {
        m_replaceAgreed = m_differing;
        m_replaceFolder = m_differingFolder;
    }
    m_modelError.clear();
    if (m_controller->installing()) {
        m_queued = true;
        emitChanged();
        return;
    }
    startDownload();
}

void CascadeSetupCards::runQueued()
{
    if (!m_queued && !m_draft->queued())
        return;
    // The job that ended may count as running a moment past its signal, or
    // another one that waited came first: looked at again shortly.
    if (m_controller->installing()) {
        Timer::singleShot(100, this, [this] { runQueued(); });
        return;
    }
    // The model's files first; the draft model once they are through.
    if (m_queued) {
        m_queued = false;
        startDownload();
        return;
    }
    m_draft->startQueued();
}

bool CascadeSetupCards::draftShown() const
{
    // Not on x64, where it helps thinking alone and slows rewrites and edits:
    // the settings page has it. Until the server is known, it is taken for one that has it.
    return !Machine::kX64
        && (!serverOk() || !m_probe.options.known || m_probe.options.supports(CascadeFlags::kDrafterDir));
}

std::string CascadeSetupCards::draftFolder() const
{
    if (!m_draftKept.empty())
        return m_draftKept;
    return m_controller->cascadeDraftThere(m_model.folder.empty() ? m_controller->cascadeModelFolder()
                                                                  : m_model.folder);
}

void CascadeSetupCards::startDownload()
{
    if (m_downloadProgress) {
        m_downloadPhase->setText("Looking at the model's files");
        m_downloadProgress->setIndeterminate(true);
    }
    m_jobTarget = downloadTarget();
    const bool agreed = !m_jobTarget.empty() && !m_replaceFolder.empty()
                     && ModelFolder::same(m_jobTarget, m_replaceFolder);
    if (!m_controller->installCascadeModel(m_jobTarget, agreed ? m_replaceAgreed : std::vector<std::string>()))
        m_modelError = "The model's files can't be downloaded while another job runs. Try again in a moment.";
    emitChanged();
}

std::string CascadeSetupCards::downloadText() const
{
    return m_downloadLine ? m_downloadLine->text() : std::string();
}

std::string CascadeSetupCards::downloadButtonText() const
{
    return m_downloadButton ? m_downloadButton->text() : std::string();
}

std::string CascadeSetupCards::modelText() const
{
    return m_modelFolderLine ? m_modelFolderLine->text() : std::string();
}

void CascadeSetupCards::chooseModelFolder()
{
    const std::optional<std::string> picked =
        FolderDialog::pick(m_owner, "Choose the folder with Nemotron Cascade-3's model files", m_modelFolder);
    if (picked)
        useModelFolder(*picked);
}

void CascadeSetupCards::chooseDownloadFolder()
{
    const std::optional<std::string> picked =
        FolderDialog::pick(m_owner, "Choose where Nemotron Cascade-3's model files go", m_downloadPicked);
    if (picked)
        useDownloadFolder(*picked);
}

// ---------------------------------------------------------------------
// What is on show
// ---------------------------------------------------------------------

void CascadeSetupCards::refresh()
{
    if (m_serverCard)
        refreshServer();
    if (m_modelCard)
        refreshModel();
}

void CascadeSetupCards::refreshServer()
{
    if (!m_serverCard)
        return;
    const bool installing = m_controller->cascadeInstallRunning();
    const bool ok = serverOk();
    const bool open = serverChoiceOpen();
    const std::string folder = Paths::toNative(m_serverFolder);

    // The head: the server there (or being looked at again), with Change.
    m_serverHead->setVisible(!open || (ok && !installing));
    m_serverGlyph->setKind(ok ? StatusGlyph::Kind::Success : StatusGlyph::Kind::Pending);
    m_serverTitle->setText(ok ? "Nemotron Cascade-3 server" + (m_probe.version.empty() ? "" : " " + m_probe.version)
                                    + " is installed"
                              : std::string("Checking the Nemotron Cascade-3 server"));
    m_serverDetail->setText(folder);
    m_serverChange->setVisible(ok && !installing);
    m_serverChange->setText(m_serverChanging ? "Keep it as it is" : "Change");
    m_serverChange->setEnabled(!m_probing);

    // The release: what it is and where it goes, or why there is none.
    m_serverChoice->setVisible(open);
    const bool download = serverSource() == Source::Download;
    const bool fetching = m_controller->cascadeReleaseFetching();
    const bool known = m_controller->cascadeReleaseKnown();
    const MistralRelease::Lookup& lookup = m_controller->cascadeRelease();
    m_serverDownload->setEnabled(!installing);
    m_serverFolderButton->setEnabled(!installing);
    m_releaseBody->setVisible(download || (known && !lookup.release));
    m_releaseLine->setTextRole(known && !fetching && !lookup.release ? TextRole::Caution : TextRole::Secondary);
    if (fetching)
        m_releaseLine->setText("Looking for the latest release on GitHub.");
    else if (lookup.release)
        m_releaseLine->setText(format("Version %s (%s) from GitHub, into %s.", lookup.release->version.c_str(),
                                      DisplayText::bytes(lookup.release->zipSize).c_str(),
                                      Paths::toNative(m_controller->cascadeRoot()).c_str()));
    else if (known && lookup.none)
#ifdef _WIN32
        m_releaseLine->setText("No public Nemotron Cascade-3 server release yet: use a server folder you already "
                               "have.");
#else
        // Its releases hold a Windows package only.
        m_releaseLine->setText("The Nemotron Cascade-3 server has no Linux release yet: use a server folder you "
                               "already have.");
#endif
    else if (known)
        m_releaseLine->setText("The latest release couldn't be looked up: " + lookup.error);
    else
        m_releaseLine->setText({});
    const bool install = lookup.release && !installing;
    m_installButton->setText(installing ? "Cancel" : install ? "Install" : "Look again");
    m_installButton->setKind(install ? PushButton::Kind::Accent : PushButton::Kind::Standard);
    m_installButton->setIcon(install ? std::string(":/nibbler/icons/download.svg") : std::string());
    m_installButton->setVisible(!fetching);
    m_installButton->setEnabled(installing || (!m_controller->installing() && !m_unloading));
    m_installProgress->setVisible(installing);
    m_installText->setVisible(installing);

    // The folder.
    m_serverFolderBody->setVisible(!download);
    m_serverPick->setEnabled(!m_probing && !installing);
    m_serverFolderGlyph->setVisible(!m_serverFolder.empty());
    m_serverFolderLine->setTextRole(TextRole::Secondary);
    if (m_serverFolder.empty()) {
        m_serverFolderLine->setText(std::string("No folder chosen: the one with the Nemotron Cascade-3 server's ")
                                    + kServerExeName + ", or the one above its bin folder.");
    } else if (m_probing) {
        m_serverFolderGlyph->setKind(StatusGlyph::Kind::Pending);
        m_serverFolderLine->setText(folder + "\nChecking the folder.");
    } else if (ok) {
        m_serverFolderGlyph->setKind(StatusGlyph::Kind::Success);
        m_serverFolderLine->setText(folder + "\nThe Nemotron Cascade-3 server"
                                    + (m_probe.version.empty() ? "" : " " + m_probe.version) + ".");
    } else {
        m_serverFolderGlyph->setKind(StatusGlyph::Kind::Error);
        m_serverFolderLine->setText(folder + "\n" + m_probe.problem);
        m_serverFolderLine->setTextRole(TextRole::Critical);
    }
    m_serverErrorLine->setText(m_serverError);
    m_serverErrorLine->setVisible(!m_serverError.empty());
}

void CascadeSetupCards::refreshModel()
{
    const bool running = m_controller->cascadeModelInstallRunning();
    const bool idle = !running && !m_queued;
    const bool ok = modelOk();
    const bool open = modelChoiceOpen();

    m_modelHead->setVisible(ok && idle);
    m_modelGlyph->setKind(StatusGlyph::Kind::Success);
    m_modelTitle->setText("Nemotron Cascade-3's model is in place");
    m_modelDetail->setText(ok ? Paths::toNative(m_model.folder) + " \xc2\xb7 " + filesLine(m_model) : std::string());
    m_modelChange->setText(m_modelChanging ? "Keep it as it is" : "Change");

    m_modelChoice->setVisible(open);
    const bool download = modelSource() == Source::Download;
    m_downloadBody->setVisible(download);
    m_modelFolderBody->setVisible(!download);
    m_modelDownload->setEnabled(idle);
    m_modelFolderButton->setEnabled(idle);

    // The download: what it is, where it goes, what is there already.
    const std::string target = downloadTarget();
    const ModelInstaller::Status there = m_controller->inspectCascadeModel(target);
    const int64_t have = there.bytesPresent + there.bytesPartial;
    std::string line = format("%s from Hugging Face (%s, %d files).", gib(there.bytesTotal).c_str(),
                              CascadeModel::kRepo, there.files);
    if (there.complete())
        line += " All of them are there: Check looks them over.";
    else if (have > 0)
        line += format(" %s of it is there already: the download goes on from there.", gib(have).c_str());
    else
        line += " A download that stops resumes where it left off.";
    m_downloadLine->setText(line);
    m_downloadTo->setText("To " + Paths::toNative(target.empty() ? m_controller->cascadeOwnModelFolder() : target));
    m_downloadChange->setEnabled(idle);
    const bool replace = idle && offersReplace();
    m_downloadButton->setText(!idle               ? std::string("Cancel")
                              : replace           ? DisplayText::modelFilesReplace(static_cast<int>(m_differing.size()))
                              : there.complete()  ? std::string("Check")
                              : have > 0          ? std::string("Resume")
                                                  : std::string("Download"));
    m_downloadButton->setKind(idle ? PushButton::Kind::Accent : PushButton::Kind::Standard);
    m_downloadButton->setIcon(idle && !replace ? std::string(":/nibbler/icons/download.svg") : std::string());
    m_downloadProgress->setVisible(running);
    m_downloadPhase->setVisible(!idle);
    if (m_queued)
        m_downloadPhase->setText("Waits for the other download to finish, then starts by itself.");

    // The folder's.
    m_modelFolderPick->setEnabled(idle);
    m_modelFolderGlyph->setVisible(!m_modelFolder.empty());
    m_modelFolderGlyph->setKind(ok ? StatusGlyph::Kind::Success : StatusGlyph::Kind::Error);
    m_modelFolderLine->setTextRole(m_modelFolder.empty() || ok ? TextRole::Secondary : TextRole::Critical);
    if (m_modelFolder.empty())
        m_modelFolderLine->setText("No folder chosen: the one with config.json, tokenizer.json and the model's "
                                   ".safetensors files, or the one above it. Used where it is, never copied.");
    else if (ok)
        m_modelFolderLine->setText(Paths::toNative(m_model.folder) + "\n" + filesLine(m_model) + ".");
    else
        m_modelFolderLine->setText(Paths::toNative(m_modelFolder) + "\n" + m_model.problem);

    m_modelErrorLine->setText(m_modelError.empty() ? std::string() : "Not in place: " + m_modelError);
    m_modelErrorLine->setVisible(!m_modelError.empty() && !running);

    m_draft->refresh(open, draftShown());
}

} // namespace nibbler
