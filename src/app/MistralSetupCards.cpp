// The Mistral 5 Nano server's and model's cards in the setup: its server
// from its release or a folder, its model from Hugging Face or a folder,
// each checked before it is kept.

#include "MistralSetupCards.h"

#include "DisplayText.h"
#include "PageKit.h"
#include "ServerController.h"
#include "core/Timer.h"
#include "core/settings/ServerAppSettings.h"
#include "core/utils/Paths.h"
#include "core/utils/StringUtils.h"
#include "platform/FolderDialog.h"
#include "platform/ShellOpen.h"
#include "server/ServerLayout.h"
#include "theme/PlatformStyle.h"
#include "ui/Layout.h"
#include "ui/Window.h"
#include "widgets/Card.h"
#include "widgets/CheckBox.h"
#include "widgets/Label.h"
#include "widgets/ProgressBar.h"
#include "widgets/PushButton.h"
#include "widgets/RadioButton.h"
#include "widgets/StatusGlyph.h"

#include <optional>

namespace nibbler {

namespace {

std::string gib(int64_t bytes)
{
    return format("%.1f GB", static_cast<double>(bytes) / (1024.0 * 1024.0 * 1024.0));
}

// A card's head, as the Qwen server's card has it: the glyph, the title
// over a line, a button at the right.
struct Head {
    Widget* row;
    StatusGlyph* glyph;
    Label* title;
    Label* detail;
    PushButton* button;
};

Head head(Widget* parent)
{
    Head h;
    h.row = PageKit::row(parent, 12);
    h.glyph = new StatusGlyph(h.row);
    h.row->layout()->addWidget(h.glyph, 0, AlignVCenter);
    Widget* text = PageKit::column(h.row, 2);
    h.title = PageKit::label(text, "", TextStyle::BodyStrong);
    h.detail = PageKit::label(text, "", TextStyle::Caption, TextRole::Secondary, true);
    text->layout()->addWidget(h.title);
    text->layout()->addWidget(h.detail);
    h.row->layout()->addWidget(text, 1, AlignVCenter);
    h.button = new PushButton("Change", PushButton::Kind::Standard, h.row);
    h.row->layout()->addWidget(h.button, 0, AlignVCenter);
    return h;
}

// A folder choice's row, under its radio button: the picker's button, then
// the folder and what it holds, with a glyph.
struct FolderRow {
    Widget* body;
    PushButton* pick;
    StatusGlyph* glyph;
    Label* line;
};

FolderRow folderRow(Widget* parent, int indent)
{
    FolderRow f;
    f.body = PageKit::column(parent, 0);
    f.body->layout()->setContentsMargins(indent, 0, 0, 0);
    Widget* row = PageKit::row(f.body, 12);
    f.pick = new PushButton("Choose folder", PushButton::Kind::Standard, row);
    f.pick->setIcon(":/nibbler/icons/folder.svg");
    row->layout()->addWidget(f.pick, 0, AlignVCenter);
    f.glyph = new StatusGlyph(row);
    row->layout()->addWidget(f.glyph, 0, AlignVCenter);
    f.line = PageKit::label(row, "", TextStyle::Caption, TextRole::Secondary, true);
    row->layout()->addWidget(f.line, 1, AlignVCenter);
    f.body->layout()->addWidget(row);
    return f;
}

constexpr const char* kName = "Mistral 5 Nano";
// What the 4-bit trunk is, beside its tick: short, as the App's info texts.
constexpr const char* kTrunk4Line = "Faster writing, a little less exact.";

} // namespace

MistralSetupCards::MistralSetupCards(ServerController* controller, ServerAppSettings* settings, Window* owner)
    : m_controller(controller)
    , m_settings(settings)
    , m_owner(owner)
    , m_serverSource(std::make_unique<RadioGroup>())
    , m_modelSource(std::make_unique<RadioGroup>())
{
    m_controller->mistralServerProbed.connect(
        this, [this](const std::string& folder, const MistralCheck::ServerProbe& probe) {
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
    m_controller->mistralReleaseChanged.connect(this, [this] {
        // None to install: the folder, unless the user chose otherwise.
        if (m_controller->mistralReleaseKnown() && !m_controller->mistralRelease().release && !m_sourceTouched
            && serverSource() == Source::Download)
            m_serverSource->setSelectedIndex(1);
        emitChanged();
    });
    m_controller->mistralInstallProgress.connect(this, [this](const PackageProgress& progress) {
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
    m_controller->mistralInstallFinished.connect(this, [this](const PackageResult& result) {
        m_serverError = result.ok || result.cancelled ? std::string() : result.error;
        // In: the folder it went to, probed as a folder the user picks is.
        if (result.ok) {
            m_serverChanging = false;
            m_sourceTouched = true;
            useServerFolder(m_controller->mistralRoot());
            m_serverSource->setSelectedIndex(0);
        }
        emitChanged();
    });
    m_controller->mistralModelProgress.connect(this, [this](const ModelInstallProgress& progress) {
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
    m_controller->mistralModelFinished.connect(this, [this](const ModelInstallResult& result) {
        m_modelError = result.ok || result.cancelled ? std::string() : result.error;
        // Files of the folder left as they were: the button offers to
        // replace them. A cancelled job tells nothing new of them.
        if (result.ok) {
            forgetDiffering();
        } else if (!result.cancelled) {
            m_differing = result.differing;
            m_differingFolder = m_differing.empty() ? std::string() : m_jobTarget;
        }
        // In place: the folder it went to, checked as a folder the user
        // picks is.
        if (result.ok && m_settings) {
            m_modelChanging = false;
            useModelFolder(m_settings->mistralModelFolder());
        }
        emitChanged();
    });
    m_controller->mistralTrunk4Progress.connect(this, [this](const ModelInstallProgress& progress) {
        m_trunk4Line = DisplayText::trunk4Phase(progress);
        const std::string detail = DisplayText::modelDetail(progress);
        if (!detail.empty())
            m_trunk4Line += " \xc2\xb7 " + detail;
        if (m_trunk4Progress) {
            const double fraction = DisplayText::modelFraction(progress);
            m_trunk4Progress->setIndeterminate(fraction < 0);
            if (fraction >= 0)
                m_trunk4Progress->setValue(fraction);
            m_trunk4Detail->setText(m_trunk4Line);
        }
    });
    m_controller->mistralTrunk4Finished.connect(this, [this](const ModelInstallResult& result) {
        // Failed: the tick off again, why beside it; ticked again, it
        // tries again. A cancel is the user's own untick.
        if (!result.ok && !result.cancelled) {
            m_trunk4Error = result.error;
            m_trunk4 = false;
            m_trunk4Queued = false;
        }
        emitChanged();
    });
    // The other jobs: a download that waited for one starts once it ends.
    const auto afterJob = [this] { Timer::singleShot(0, this, [this] { runQueued(); }); };
    m_controller->modelInstallFinished.connect(this, [afterJob](const ModelInstallResult&) { afterJob(); });
    m_controller->serverInstallFinished.connect(this, [afterJob](const PackageResult&) { afterJob(); });
    m_controller->mistralInstallFinished.connect(this, [afterJob](const PackageResult&) { afterJob(); });
    // Its own two: the side file after the model's files, or the other
    // way round.
    m_controller->mistralModelFinished.connect(this, [afterJob](const ModelInstallResult&) { afterJob(); });
    m_controller->mistralTrunk4Finished.connect(this, [afterJob](const ModelInstallResult&) { afterJob(); });
    m_controller->statusChanged.connect(this, [this](const ServerStatus&) { emitChanged(); });
}

MistralSetupCards::~MistralSetupCards() = default;

void MistralSetupCards::emitChanged()
{
    refresh();
    changed.emit();
}

// ---------------------------------------------------------------------
// The cards
// ---------------------------------------------------------------------

Card* MistralSetupCards::buildServerCard(Widget* parent)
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
    m_serverFolderPick = folder.pick;
    m_serverFolderGlyph = folder.glyph;
    m_serverFolderLine = folder.line;
    m_serverChoice->layout()->addWidget(m_serverFolderBody);
    card->contentLayout()->addWidget(m_serverChoice);
    m_serverErrorLine = PageKit::label(card, "", TextStyle::Caption, TextRole::Critical, true);
    card->contentLayout()->addWidget(m_serverErrorLine);

    m_serverSource->addButton(m_serverDownload);
    m_serverSource->addButton(m_serverFolderButton);
    m_serverSource->setSelectedIndex(0);
    m_serverSource->selectionChanged.connect(this, [this](int) {
        m_serverError.clear();
        // The release looked for once it is wanted.
        if (serverSource() == Source::Download && !m_controller->mistralReleaseKnown()
            && !m_controller->mistralReleaseFetching())
            m_controller->fetchMistralRelease();
        emitChanged();
    });
    m_serverDownload->clicked.connect(this, [this] { m_sourceTouched = true; });
    m_serverFolderButton->clicked.connect(this, [this] { m_sourceTouched = true; });
    m_installButton->clicked.connect(this, [this] { installServer(); });
    m_serverFolderPick->clicked.connect(this, [this] { chooseServerFolder(); });
    m_serverChange->clicked.connect(this, [this] { changeServer(!m_serverChanging); });
    refreshServer();
    return card;
}

Card* MistralSetupCards::buildModelCard(Widget* parent)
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
    // The folder's choice in a row: the 4-bit trunk's tick beside it while
    // the choice is open.
    m_folderChoiceRow = PageKit::row(m_modelChoice, 32);
    m_modelFolderButton = new RadioButton("Use model files I already have", m_folderChoiceRow);
    m_folderChoiceRow->layout()->addWidget(m_modelFolderButton, 0, AlignVCenter);
    m_modelChoice->layout()->addWidget(m_folderChoiceRow);
    const FolderRow folder = folderRow(m_modelChoice, indent);
    m_modelFolderBody = folder.body;
    m_modelFolderPick = folder.pick;
    m_modelFolderGlyph = folder.glyph;
    m_modelFolderLine = folder.line;
    m_modelChoice->layout()->addWidget(m_modelFolderBody);
    card->contentLayout()->addWidget(m_modelChoice);
    // The 4-bit trunk: its tick, what it is beside it, a bar under them
    // while its side file downloads. In its own row while the choice is
    // closed (placeTrunk4()).
    m_trunk4Foot = PageKit::row(card, 0);
    card->contentLayout()->addWidget(m_trunk4Foot);
    m_trunk4Group = PageKit::column(m_trunk4Foot, 2);
    Widget* tickRow = PageKit::row(m_trunk4Group, 12);
    m_trunk4Box = new CheckBox("4-bit trunk", tickRow);
    tickRow->layout()->addWidget(m_trunk4Box, 0, AlignVCenter);
    m_trunk4Detail = PageKit::label(tickRow, "", TextStyle::Caption, TextRole::Secondary, true);
    tickRow->layout()->addWidget(m_trunk4Detail, 1, AlignVCenter);
    m_trunk4Group->layout()->addWidget(tickRow);
    m_trunk4Progress = new ProgressBar(m_trunk4Group);
    m_trunk4Group->layout()->addWidget(m_trunk4Progress);
    m_trunk4Foot->layout()->addWidget(m_trunk4Group, 1);
    m_modelErrorLine = PageKit::label(card, "", TextStyle::Caption, TextRole::Critical, true);
    card->contentLayout()->addWidget(m_modelErrorLine);

    m_modelSource->addButton(m_modelDownload);
    m_modelSource->addButton(m_modelFolderButton);
    m_modelSource->setSelectedIndex(0);
    m_modelSource->selectionChanged.connect(this, [this](int) {
        m_modelError.clear();
        emitChanged();
    });
    m_licenseLink->clicked.connect(this, [] { ShellOpen::openUrl(MistralModel::kLicenseUrl); });
    m_downloadChange->clicked.connect(this, [this] { chooseDownloadFolder(); });
    m_downloadButton->clicked.connect(this, [this] { downloadModel(); });
    m_modelFolderPick->clicked.connect(this, [this] { chooseModelFolder(); });
    m_modelChange->clicked.connect(this, [this] { changeModel(!m_modelChanging); });
    m_trunk4Box->toggled.connect(this, [this](bool on) {
        if (!m_syncingTrunk4)
            useTrunk4(on);
    });
    refreshModel();
    return card;
}

// ---------------------------------------------------------------------
// The state
// ---------------------------------------------------------------------

void MistralSetupCards::reset()
{
    m_serverError.clear();
    m_modelError.clear();
    forgetDiffering();
    m_sourceTouched = false;
    m_serverChanging = false;
    m_modelChanging = false;
    m_queued = false;
    m_downloadPicked.clear();
    // The 4-bit trunk ticked where the kept settings use the side file the
    // setup downloads, and it is there; off otherwise, as by default.
    m_trunk4Queued = false;
    m_trunk4Error.clear();
    const MistralSettings kept = m_controller->mistralSettings();
    m_trunk4Kept = kept.trunk4 && !trimmed(kept.trunk4File).empty()
                && ModelFolder::same(kept.trunk4File, m_controller->mistralTrunk4File());
    m_trunk4 = (m_trunk4Kept && trunk4Ok()) || m_controller->mistralTrunk4InstallRunning();
    // The folders as kept, looked at again: they may have changed since.
    m_serverFolder.clear();
    m_modelFolder.clear();
    m_probe = {};
    m_probedFolder.clear();
    m_probing = false;
    m_model = {};
    const std::string server = m_settings ? m_settings->mistralServerFolder() : std::string();
    const std::string model = m_settings ? m_settings->mistralModelFolder() : std::string();
    // The download to begin with; a folder kept, the folder (the server's
    // own release folder counts as the download's).
    if (!server.empty()) {
        useServerFolder(server);
        if (ModelFolder::same(server, m_controller->mistralRoot()))
            m_serverSource->setSelectedIndex(0);
    } else {
        m_serverSource->setSelectedIndex(0);
    }
    if (!model.empty()) {
        useModelFolder(model);
    } else {
        m_modelSource->setSelectedIndex(0);
    }
    refresh();
}

void MistralSetupCards::enterServers()
{
    if (serverSource() == Source::Download && !m_controller->mistralReleaseKnown()
        && !m_controller->mistralReleaseFetching())
        m_controller->fetchMistralRelease();
    refresh();
}

bool MistralSetupCards::serverReady() const
{
    return serverOk() && !m_probing && !m_controller->mistralInstallRunning();
}

bool MistralSetupCards::modelReady() const
{
    return modelOk() && !m_controller->mistralModelInstallRunning() && !m_queued && trunk4Ready();
}

bool MistralSetupCards::busy() const
{
    return m_probing || m_controller->mistralInstallRunning() || m_controller->mistralModelInstallRunning()
        || m_controller->mistralTrunk4InstallRunning();
}

std::string MistralSetupCards::serverWaiting() const
{
    if (m_controller->mistralInstallRunning())
        return "Wait for the Mistral 5 Nano server to finish installing.";
    if (m_probing)
        return "Checking the Mistral 5 Nano server's folder.";
    if (serverOk())
        return {};
    if (serverSource() == Source::Download) {
        const MistralRelease::Lookup& lookup = m_controller->mistralRelease();
        if (m_controller->mistralReleaseFetching())
            return "Looking for the Mistral 5 Nano server's latest release.";
        if (lookup.release)
            return "Install the Mistral 5 Nano server, or use a server folder you already have.";
        return "Choose a folder with the Mistral 5 Nano server.";
    }
    if (m_serverFolder.empty())
        return "Choose a folder for the Mistral 5 Nano server.";
    return "That folder doesn't hold the Mistral 5 Nano server: choose another.";
}

std::string MistralSetupCards::modelWaiting() const
{
    if (m_controller->mistralModelInstallRunning())
        return "Wait for Mistral 5 Nano's download to finish.";
    if (m_queued)
        return "Mistral 5 Nano's download starts once the other one is done.";
    if (!modelOk()) {
        if (modelSource() == Source::Download)
            return "Download Mistral 5 Nano's model, or use model files you already have.";
        if (m_modelFolder.empty())
            return "Choose the folder with Mistral 5 Nano's model files.";
        return "That folder doesn't hold Mistral 5 Nano's model files: choose another.";
    }
    if (!m_trunk4)
        return {};
    if (m_controller->mistralTrunk4InstallRunning())
        return "Wait for the 4-bit side file to finish downloading.";
    if (m_trunk4Queued)
        return "The 4-bit side file's download starts once the other one is done.";
    if (!trunk4Ok())
        return "Tick 4-bit trunk again to download its side file, or leave it off.";
    return {};
}

bool MistralSetupCards::keepFolders(std::string* error)
{
    const std::string model = m_model.folder.empty() ? m_modelFolder : m_model.folder;
    std::string why;
    if (!m_controller->setMistralFolders(m_serverFolder, model, &why)) {
        m_modelError = why.empty() ? std::string("The folders could not be kept.") : why;
        if (error)
            *error = m_modelError;
        emitChanged();
        return false;
    }
    // Its port the Qwen server's: the next free one of its own instead, so
    // that the two are told apart.
    MistralSettings options = m_controller->mistralSettings();
    const MistralSettings before = options;
    if (options.port == m_controller->qwenPort()) {
        options.port = options.port == MistralLimits::kDefaultPort ? MistralLimits::kDefaultPort + 1
                                                                   : MistralLimits::kDefaultPort;
    }
    // The 4-bit trunk as ticked: on with the side file downloaded; off
    // again where the setup had it on and the tick is taken away. A trunk
    // of the user's own (another file, or none) is left as it is.
    if (m_trunk4 && trunk4Ok()) {
        options.trunk4 = true;
        options.trunk4File = Paths::toNative(m_controller->mistralTrunk4File());
    } else if (!m_trunk4 && m_trunk4Kept) {
        options.trunk4 = false;
    }
    if (!(options == before)) {
        why.clear();
        if (!m_controller->saveMistralSettings(options, &why) && options.trunk4 != before.trunk4) {
            m_modelError = "The 4-bit trunk could not be saved: " + why;
            if (error)
                *error = m_modelError;
            emitChanged();
            return false;
        }
        m_trunk4Kept = options.trunk4 && ModelFolder::same(options.trunk4File, m_controller->mistralTrunk4File());
    }
    return true;
}

// ---------------------------------------------------------------------
// The server
// ---------------------------------------------------------------------

void MistralSetupCards::useServerSource(Source source)
{
    m_sourceTouched = true;
    m_serverSource->setSelectedIndex(source == Source::Download ? 0 : 1);
}

MistralSetupCards::Source MistralSetupCards::serverSource() const
{
    return m_serverSource->selectedIndex() == 1 ? Source::Folder : Source::Download;
}

bool MistralSetupCards::serverChoiceOpen() const
{
    if (m_controller->mistralInstallRunning() || m_serverChanging)
        return true;
    if (serverOk())
        return false;
    // The folder kept, being looked at again: said in the head.
    if (m_probing && m_settings && ModelFolder::same(m_serverFolder, m_settings->mistralServerFolder()))
        return false;
    return true;
}

void MistralSetupCards::changeServer(bool open)
{
    m_serverChanging = open && serverOk();
    m_serverError.clear();
    if (m_serverChanging && serverSource() == Source::Download && !m_controller->mistralReleaseKnown()
        && !m_controller->mistralReleaseFetching())
        m_controller->fetchMistralRelease();
    emitChanged();
}

void MistralSetupCards::useServerFolder(const std::string& folder)
{
    m_serverFolder = ModelFolder::normalized(folder);
    m_serverError.clear();
    m_probing = true;
    m_serverSource->setSelectedIndex(1);
    m_controller->probeMistralServer(m_serverFolder);
    emitChanged();
}

void MistralSetupCards::installServer()
{
    if (m_controller->mistralInstallRunning()) {
        m_controller->cancelServerInstall();
        return;
    }
    m_serverError.clear();
    if (!m_controller->mistralRelease().release) {
        m_controller->fetchMistralRelease();
        emitChanged();
        return;
    }
    if (m_installProgress) {
        m_installProgress->setIndeterminate(true);
        m_installText->setText("Starting");
    }
    if (!m_controller->installMistralServer())
        m_serverError = "The server can't be installed while another job runs. Try again in a moment.";
    emitChanged();
}

std::string MistralSetupCards::releaseText() const
{
    return m_releaseLine ? m_releaseLine->text() : std::string();
}

std::string MistralSetupCards::serverText() const
{
    return m_serverFolderLine ? m_serverFolderLine->text() : std::string();
}

void MistralSetupCards::chooseServerFolder()
{
    const std::optional<std::string> picked =
        FolderDialog::pick(m_owner, "Choose the Mistral 5 Nano server's folder", m_serverFolder);
    if (picked)
        useServerFolder(*picked);
}

// ---------------------------------------------------------------------
// The model
// ---------------------------------------------------------------------

void MistralSetupCards::useModelSource(Source source)
{
    m_modelSource->setSelectedIndex(source == Source::Download ? 0 : 1);
}

MistralSetupCards::Source MistralSetupCards::modelSource() const
{
    return m_modelSource->selectedIndex() == 1 ? Source::Folder : Source::Download;
}

bool MistralSetupCards::modelChoiceOpen() const
{
    if (m_controller->mistralModelInstallRunning() || m_queued || m_modelChanging)
        return true;
    return !modelOk();
}

void MistralSetupCards::changeModel(bool open)
{
    m_modelChanging = open && modelOk();
    m_modelError.clear();
    forgetDiffering();
    emitChanged();
}

void MistralSetupCards::useModelFolder(const std::string& folder)
{
    m_modelFolder = ModelFolder::normalized(folder);
    m_modelError.clear();
    forgetDiffering();
    m_modelSource->setSelectedIndex(1);
    // Names and sizes only: quick enough for the click.
    m_model = MistralCheck::checkModel(m_modelFolder);
    if (m_model.ok)
        m_modelChanging = false;
    emitChanged();
}

void MistralSetupCards::useDownloadFolder(const std::string& folder)
{
    m_downloadPicked = ModelFolder::normalized(folder);
    forgetDiffering();
    m_modelSource->setSelectedIndex(0);
    emitChanged();
}

void MistralSetupCards::forgetDiffering()
{
    m_differing.clear();
    m_differingFolder.clear();
    m_replaceAgreed.clear();
    m_replaceFolder.clear();
}

bool MistralSetupCards::offersReplace() const
{
    const std::string target = downloadTarget();
    return !m_differing.empty() && !target.empty() && ModelFolder::same(target, m_differingFolder)
        && !(ModelFolder::same(target, m_replaceFolder) && m_replaceAgreed == m_differing);
}

std::string MistralSetupCards::downloadButtonText() const
{
    return m_downloadButton ? m_downloadButton->text() : std::string();
}

std::string MistralSetupCards::downloadTarget() const
{
    return m_downloadPicked.empty() ? std::string() : m_controller->mistralModelFolderFor(m_downloadPicked);
}

void MistralSetupCards::downloadModel()
{
    if (m_controller->mistralModelInstallRunning()) {
        m_controller->cancelModelInstall();
        return;
    }
    if (m_queued) {
        // Not begun: nothing to undo.
        m_queued = false;
        emitChanged();
        return;
    }
    // The button read Replace: the user's word for those files there,
    // kept for every download into that folder until it changes.
    if (offersReplace()) {
        m_replaceAgreed = m_differing;
        m_replaceFolder = m_differingFolder;
    }
    m_modelError.clear();
    if (m_controller->installing()) {
        // Another job first (the Qwen model's download, say): this one
        // after it, by itself.
        m_queued = true;
        emitChanged();
        return;
    }
    startDownload();
}

void MistralSetupCards::runQueued()
{
    if (!m_queued && !m_trunk4Queued)
        return;
    // The job that ended may count as running a moment past its signal
    // (its thread still on its way out): looked at again shortly.
    if (m_controller->installing()) {
        Timer::singleShot(100, this, [this] { runQueued(); });
        return;
    }
    // The model's files first; the side file once they are through.
    if (m_queued) {
        m_queued = false;
        startDownload();
        return;
    }
    m_trunk4Queued = false;
    if (m_trunk4 && !trunk4Ok())
        startTrunk4();
    else
        emitChanged();
}

// ---------------------------------------------------------------------
// The 4-bit trunk
// ---------------------------------------------------------------------

bool MistralSetupCards::trunk4Ok() const
{
    return m_controller->inspectMistralTrunk4().complete();
}

bool MistralSetupCards::trunk4Ready() const
{
    return !m_trunk4 || (trunk4Ok() && !m_controller->mistralTrunk4InstallRunning() && !m_trunk4Queued);
}

void MistralSetupCards::useTrunk4(bool on)
{
    if (on == m_trunk4) {
        refresh();
        return;
    }
    m_trunk4 = on;
    m_trunk4Error.clear();
    if (!on) {
        // Stopped: what it has is kept, for the next tick to go on from.
        m_trunk4Queued = false;
        if (m_controller->mistralTrunk4InstallRunning())
            m_controller->cancelModelInstall();
    } else if (!trunk4Ok()) {
        // Another job first (the model's download, say): this one after
        // it, by itself.
        if (!m_controller->installing()) {
            startTrunk4();
            return;
        }
        m_trunk4Queued = true;
    }
    emitChanged();
}

void MistralSetupCards::startTrunk4()
{
    m_trunk4Error.clear();
    m_trunk4Line = "Looking at the side file";
    if (m_trunk4Progress)
        m_trunk4Progress->setIndeterminate(true);
    if (!m_controller->installMistralTrunk4())
        m_trunk4Queued = true;
    emitChanged();
}

std::string MistralSetupCards::trunk4Text() const
{
    return m_trunk4Detail ? m_trunk4Detail->text() : std::string();
}

void MistralSetupCards::placeTrunk4(bool inChoice)
{
    Widget* host = inChoice ? m_folderChoiceRow : m_trunk4Foot;
    Widget* from = m_trunk4Group->parentWidget();
    if (from == host)
        return;
    if (from && from->layout())
        from->layout()->removeWidget(m_trunk4Group);
    m_trunk4Group->setParent(host);
    host->layout()->addWidget(m_trunk4Group, 1);
}

void MistralSetupCards::refreshTrunk4()
{
    const bool open = modelChoiceOpen();
    placeTrunk4(open);
    m_trunk4Foot->setVisible(!open);
    if (m_trunk4Box->isChecked() != m_trunk4) {
        m_syncingTrunk4 = true;
        m_trunk4Box->setChecked(m_trunk4);
        m_syncingTrunk4 = false;
    }
    const bool running = m_controller->mistralTrunk4InstallRunning();
    m_trunk4Progress->setVisible(running);
    if (running) {
        m_trunk4Detail->setText(m_trunk4Line);
        m_trunk4Detail->setTextRole(TextRole::Secondary);
    } else if (m_trunk4Queued) {
        m_trunk4Detail->setText("Downloads once the other download is done.");
        m_trunk4Detail->setTextRole(TextRole::Secondary);
    } else if (!m_trunk4Error.empty()) {
        m_trunk4Detail->setText(m_trunk4Error);
        m_trunk4Detail->setTextRole(TextRole::Critical);
    } else {
        const ModelInstaller::Status there = m_controller->inspectMistralTrunk4();
        m_trunk4Detail->setText(std::string(kTrunk4Line)
                                + (there.complete() ? std::string(" Its side file is downloaded.")
                                                    : " Downloads " + DisplayText::bytes(there.bytesTotal) + " more."));
        m_trunk4Detail->setTextRole(TextRole::Secondary);
    }
}

void MistralSetupCards::startDownload()
{
    if (m_downloadProgress) {
        m_downloadPhase->setText("Looking at the model's files");
        m_downloadProgress->setIndeterminate(true);
    }
    m_jobTarget = downloadTarget();
    const std::vector<std::string> replace = !m_jobTarget.empty() && !m_replaceFolder.empty()
                                                     && ModelFolder::same(m_jobTarget, m_replaceFolder)
                                                 ? m_replaceAgreed
                                                 : std::vector<std::string>();
    if (!m_controller->installMistralModel(m_jobTarget, replace))
        m_modelError = "The model's files can't be downloaded while another job runs. Try again in a moment.";
    emitChanged();
}

std::string MistralSetupCards::downloadText() const
{
    return m_downloadLine ? m_downloadLine->text() : std::string();
}

std::string MistralSetupCards::modelText() const
{
    return m_modelFolderLine ? m_modelFolderLine->text() : std::string();
}

void MistralSetupCards::chooseModelFolder()
{
    const std::optional<std::string> picked =
        FolderDialog::pick(m_owner, "Choose the folder with Mistral 5 Nano's model files", m_modelFolder);
    if (picked)
        useModelFolder(*picked);
}

void MistralSetupCards::chooseDownloadFolder()
{
    const std::optional<std::string> picked =
        FolderDialog::pick(m_owner, "Choose where Mistral 5 Nano's model files go", m_downloadPicked);
    if (picked)
        useDownloadFolder(*picked);
}

std::string MistralSetupCards::errorText() const
{
    if (!m_serverError.empty())
        return m_serverError;
    return m_modelError;
}

// ---------------------------------------------------------------------
// What is on show
// ---------------------------------------------------------------------

void MistralSetupCards::refresh()
{
    if (m_serverCard)
        refreshServer();
    if (m_modelCard)
        refreshModel();
}

void MistralSetupCards::refreshServer()
{
    const bool installing = m_controller->mistralInstallRunning();
    const bool ok = serverOk();
    const bool open = serverChoiceOpen();
    const std::string folder = Paths::toNative(m_serverFolder);

    // The head: the server there (or being looked at again), with Change.
    m_serverHead->setVisible(!open || (ok && !installing));
    if (ok) {
        m_serverGlyph->setKind(StatusGlyph::Kind::Success);
        m_serverTitle->setText(std::string(kName) + " server"
                               + (m_probe.version.empty() ? std::string() : " " + m_probe.version) + " is installed");
        m_serverDetail->setText(folder);
    } else {
        m_serverGlyph->setKind(StatusGlyph::Kind::Pending);
        m_serverTitle->setText("Checking the Mistral 5 Nano server");
        m_serverDetail->setText(folder);
    }
    m_serverChange->setVisible(ok && !installing);
    m_serverChange->setText(m_serverChanging ? "Keep it as it is" : "Change");
    m_serverChange->setEnabled(!m_probing);

    // The choice.
    m_serverChoice->setVisible(open);
    const bool download = serverSource() == Source::Download;
    const MistralRelease::Lookup& lookup = m_controller->mistralRelease();
    // Without a release to install, why the folder is the choice taken
    // stays under the first one, whichever is picked.
    m_releaseBody->setVisible(download || (m_controller->mistralReleaseKnown() && !lookup.release));
    if (m_controller->mistralReleaseFetching()) {
        m_releaseLine->setText("Looking for the latest release on GitHub.");
        m_releaseLine->setTextRole(TextRole::Secondary);
    } else if (lookup.release) {
        m_releaseLine->setText(format("Version %s (%s) from GitHub, into %s.", lookup.release->version.c_str(),
                                      DisplayText::bytes(lookup.release->zipSize).c_str(),
                                      Paths::toNative(m_controller->mistralRoot()).c_str()));
        m_releaseLine->setTextRole(TextRole::Secondary);
    } else if (m_controller->mistralReleaseKnown() && lookup.none) {
        m_releaseLine->setText("No public Mistral 5 Nano server release yet: use a server folder you already "
                               "have.");
        m_releaseLine->setTextRole(TextRole::Caution);
    } else if (m_controller->mistralReleaseKnown()) {
        m_releaseLine->setText("The latest release couldn't be looked up: " + lookup.error);
        m_releaseLine->setTextRole(TextRole::Caution);
    } else {
        m_releaseLine->setText({});
    }
    m_installButton->setText(installing ? "Cancel" : lookup.release ? "Install" : "Look again");
    m_installButton->setKind(lookup.release && !installing ? PushButton::Kind::Accent : PushButton::Kind::Standard);
    m_installButton->setIcon(lookup.release && !installing ? std::string(":/nibbler/icons/download.svg")
                                                           : std::string());
    m_installButton->setVisible(!m_controller->mistralReleaseFetching());
    m_installButton->setEnabled(installing || !m_controller->installing());
    m_installProgress->setVisible(installing);
    m_installText->setVisible(installing);

    m_serverFolderBody->setVisible(!download);
    if (m_serverFolder.empty()) {
        m_serverFolderGlyph->hide();
        m_serverFolderLine->setText(std::string("No folder chosen: the one with the Mistral 5 Nano server's ")
                                    + kServerExeName + ", or the one above its bin folder.");
        m_serverFolderLine->setTextRole(TextRole::Secondary);
    } else if (m_probing || m_probedFolder != m_serverFolder) {
        m_serverFolderGlyph->show();
        m_serverFolderGlyph->setKind(StatusGlyph::Kind::Pending);
        m_serverFolderLine->setText(folder + "\nChecking the folder.");
        m_serverFolderLine->setTextRole(TextRole::Secondary);
    } else if (m_probe.ok()) {
        m_serverFolderGlyph->show();
        m_serverFolderGlyph->setKind(StatusGlyph::Kind::Success);
        m_serverFolderLine->setText(folder + "\nThe Mistral 5 Nano server"
                                    + (m_probe.version.empty() ? std::string() : " " + m_probe.version) + ".");
        m_serverFolderLine->setTextRole(TextRole::Secondary);
    } else {
        m_serverFolderGlyph->show();
        m_serverFolderGlyph->setKind(StatusGlyph::Kind::Error);
        m_serverFolderLine->setText(folder + "\n"
                                    + (m_probe.problem.empty() ? std::string("This is not the Mistral 5 Nano server.")
                                                               : m_probe.problem));
        m_serverFolderLine->setTextRole(TextRole::Critical);
    }
    m_serverFolderPick->setEnabled(!installing);
    m_serverDownload->setEnabled(!installing);
    m_serverFolderButton->setEnabled(!installing);

    m_serverErrorLine->setText(m_serverError.empty() ? std::string() : "Not installed: " + m_serverError);
    m_serverErrorLine->setVisible(!m_serverError.empty() && !installing);
}

void MistralSetupCards::refreshModel()
{
    const bool running = m_controller->mistralModelInstallRunning();
    const bool ok = modelOk();
    const bool open = modelChoiceOpen();

    m_modelHead->setVisible(!open || (ok && !running && !m_queued));
    m_modelGlyph->setKind(StatusGlyph::Kind::Success);
    m_modelTitle->setText("Mistral 5 Nano's model is in place");
    m_modelDetail->setText(Paths::toNative(m_model.folder.empty() ? m_modelFolder : m_model.folder) + " \xc2\xb7 "
                           + std::to_string(m_model.shards) + (m_model.shards == 1 ? " file, " : " files, ")
                           + gib(m_model.bytes));
    m_modelChange->setVisible(ok && !running && !m_queued);
    m_modelChange->setText(m_modelChanging ? "Keep it as it is" : "Change");

    m_modelChoice->setVisible(open);
    const bool download = modelSource() == Source::Download;
    m_downloadBody->setVisible(download);
    m_modelFolderBody->setVisible(!download);

    // The download: what it is, where it goes, what is there already.
    const std::string target = downloadTarget();
    const ModelInstaller::Status there = m_controller->inspectMistralModel(target);
    const int64_t have = there.bytesPresent + there.bytesPartial;
    std::string line = format("%s from Hugging Face (%s, %d files).", gib(there.bytesTotal).c_str(),
                              MistralModel::kRepo, there.files);
    if (there.complete())
        line += " All of them are there: Check looks them over.";
    else if (have > 0)
        line += format(" %s of it is there already: the download goes on from there.", gib(have).c_str());
    else
        line += " A download that stops resumes where it left off.";
    m_downloadLine->setText(line);
    m_downloadTo->setText("To " + Paths::toNative(target.empty() ? m_controller->mistralOwnModelFolder() : target));
    m_downloadChange->setEnabled(!running && !m_queued);
    if (running || m_queued) {
        m_downloadButton->setText("Cancel");
        m_downloadButton->setKind(PushButton::Kind::Standard);
        m_downloadButton->setIcon(std::string());
    } else if (offersReplace()) {
        // Files there left as they were: the line under the card names
        // them, and only this click replaces them.
        m_downloadButton->setText(DisplayText::modelFilesReplace(static_cast<int>(m_differing.size())));
        m_downloadButton->setKind(PushButton::Kind::Accent);
        m_downloadButton->setIcon(std::string());
    } else {
        m_downloadButton->setText(there.complete() ? "Check" : have > 0 ? "Resume" : "Download");
        m_downloadButton->setKind(PushButton::Kind::Accent);
        m_downloadButton->setIcon(std::string(":/nibbler/icons/download.svg"));
    }
    m_downloadProgress->setVisible(running);
    m_downloadPhase->setVisible(running || m_queued);
    if (m_queued)
        m_downloadPhase->setText("Waits for the other download to finish, then starts by itself.");
    m_modelDownload->setEnabled(!running && !m_queued);
    m_modelFolderButton->setEnabled(!running && !m_queued);

    // The folder's.
    if (m_modelFolder.empty()) {
        m_modelFolderGlyph->hide();
        m_modelFolderLine->setText("No folder chosen: the one with params.json, tekken.json and the model's "
                                   ".safetensors files, or the one above it. Used where it is, never copied.");
        m_modelFolderLine->setTextRole(TextRole::Secondary);
    } else if (m_model.ok) {
        m_modelFolderGlyph->show();
        m_modelFolderGlyph->setKind(StatusGlyph::Kind::Success);
        m_modelFolderLine->setText(Paths::toNative(m_model.folder) + "\n" + std::to_string(m_model.shards)
                                   + (m_model.shards == 1 ? " file, " : " files, ") + gib(m_model.bytes) + ".");
        m_modelFolderLine->setTextRole(TextRole::Secondary);
    } else {
        m_modelFolderGlyph->show();
        m_modelFolderGlyph->setKind(StatusGlyph::Kind::Error);
        m_modelFolderLine->setText(Paths::toNative(m_modelFolder) + "\n" + m_model.problem);
        m_modelFolderLine->setTextRole(TextRole::Critical);
    }
    m_modelFolderPick->setEnabled(!running && !m_queued);

    m_modelErrorLine->setText(m_modelError.empty() ? std::string() : "Not in place: " + m_modelError);
    m_modelErrorLine->setVisible(!m_modelError.empty() && !running);

    refreshTrunk4();
}

} // namespace nibbler
