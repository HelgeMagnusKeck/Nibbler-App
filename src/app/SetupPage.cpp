#include "SetupPage.h"

#include "DisplayText.h"
#include "PageKit.h"
#include "ServerController.h"
#include "core/settings/ServerAppSettings.h"
#include "core/utils/Paths.h"
#include "platform/FolderDialog.h"
#include "platform/ShellOpen.h"
#include "theme/PlatformStyle.h"
#include "ui/Layout.h"
#include "ui/Window.h"
#include "widgets/Card.h"
#include "widgets/CheckBox.h"
#include "widgets/InfoBar.h"
#include "widgets/Label.h"
#include "widgets/ProgressBar.h"
#include "widgets/ProgressRing.h"
#include "widgets/PushButton.h"
#include "widgets/RadioButton.h"
#include "widgets/Separator.h"
#include "widgets/StatusGlyph.h"
#include "widgets/StepIndicator.h"

#include <algorithm>

namespace nibbler {

namespace {

// The page's text runs no wider than this; the room either side grows.
constexpr int kReadableWidth = 760;
constexpr int kSideMargin = 40;

struct StepText {
    const char* title;
    const char* subtitle;
};

const StepText kStepText[SetupPage::StepCount] = {
    { "Let's check this PC",
      "Nibbler runs its model on this PC's NVIDIA graphics. This is what it needs." },
    { "Install the Nibbler server",
      "The server runs the model and answers requests on this PC. Its latest release comes "
      "from GitHub." },
    { "Get the model",
      "The model's files are large. Download them, or use files you already have from an "
      "earlier installation." },
    { "You're all set",
      "Nibbler lives in the notification area, by the clock. Click its icon to load or unload "
      "the model and to see how fast it works." },
};

StatusGlyph::Kind glyphFor(PcCheckItem::Status status)
{
    switch (status) {
    case PcCheckItem::Status::Ok:
        return StatusGlyph::Kind::Success;
    case PcCheckItem::Status::Failed:
        return StatusGlyph::Kind::Error;
    case PcCheckItem::Status::Unknown:
        return StatusGlyph::Kind::Warning;
    }
    return StatusGlyph::Kind::None;
}

} // namespace

SetupPage::SetupPage(ServerController* controller, ServerAppSettings* settings, Window* owner,
                     Widget* parent)
    : Widget(parent)
    , m_controller(controller)
    , m_settings(settings)
    , m_owner(owner)
    , m_checkpoint(std::make_unique<RadioGroup>())
    , m_source(std::make_unique<RadioGroup>())
{
    auto* layout = new VBoxLayout(this);
    layout->setContentsMargins(kSideMargin, 28, kSideMargin, 24);
    layout->setSpacing(0);

    m_steps = new StepIndicator({ "This PC", "Server", "Model", "Done" }, this);
    layout->addWidget(m_steps);
    layout->addWidget(PageKit::space(this, 0, 32));

    m_title = PageKit::label(this, "", TextStyle::Title);
    layout->addWidget(m_title);
    layout->addWidget(PageKit::space(this, 0, 8));
    m_subtitle = PageKit::label(this, "", TextStyle::Body, TextRole::Secondary, /*wrap=*/true);
    layout->addWidget(m_subtitle);
    layout->addWidget(PageKit::space(this, 0, 24));

    for (int i = 0; i < StepCount; ++i) {
        m_pages[i] = PageKit::column(this, 12);
        layout->addWidget(m_pages[i], 1);
    }
    buildPcStep(m_pages[PcStep]);
    buildServerStep(m_pages[ServerStep]);
    buildModelStep(m_pages[ModelStep]);
    buildDoneStep(m_pages[DoneStep]);

    layout->addWidget(new Separator(this));
    layout->addWidget(PageKit::space(this, 0, 20));
    Widget* footer = PageKit::row(this, 8);
    m_aside = new PushButton("", PushButton::Kind::Standard, footer);
    footer->layout()->addWidget(m_aside);
    footer->layout()->addWidget(PageKit::stretch(footer), 1);
    m_back = new PushButton("Back", PushButton::Kind::Standard, footer);
    m_back->setDialogButton(true);
    footer->layout()->addWidget(m_back);
    m_next = new PushButton("Next", PushButton::Kind::Accent, footer);
    m_next->setDialogButton(true);
    footer->layout()->addWidget(m_next);
    layout->addWidget(footer);

    m_back->clicked.connect(this, [this] { back(); });
    m_next->clicked.connect(this, [this] { next(); });
    m_aside->clicked.connect(this, [this] {
        if (m_step == PcStep)
            m_controller->checkPc();
    });

    m_controller->pcChecked.connect(this, [this] { refresh(); });
    m_controller->releaseChanged.connect(this, [this] { refresh(); });
    m_controller->installationChanged.connect(this, [this] { refresh(); });
    m_controller->statusChanged.connect(this, [this](const ServerStatus&) { refresh(); });

    m_controller->serverInstallProgress.connect(this, [this](const PackageProgress& progress) {
        const double fraction = DisplayText::packageFraction(progress);
        m_serverProgress->setIndeterminate(fraction < 0);
        if (fraction >= 0)
            m_serverProgress->setValue(fraction);
        std::string line = DisplayText::packagePhase(progress);
        const std::string detail = DisplayText::packageDetail(progress);
        if (!detail.empty())
            line += " \xc2\xb7 " + detail;
        m_serverProgressText->setText(line);
    });
    m_controller->serverInstallFinished.connect(this, [this](const PackageResult& result) {
        m_serverCancelled = result.cancelled;
        m_serverError = result.ok || result.cancelled ? std::string() : result.error;
        refresh();
    });

    m_controller->modelSourceScanned.connect(
        this, [this](const std::string& folder, const ModelInstaller::SourceScan& scan) {
            if (folder != m_sourceFolder)
                return;
            const int files = scan.files;
            if (scan.found == 0) {
                m_scanResult->setText("No model files were found in this folder.");
                m_scanResult->setTextRole(TextRole::Critical);
            } else if (scan.found == files) {
                m_scanResult->setText("Found all " + std::to_string(files) + " files ("
                                      + DisplayText::bytes(scan.bytes)
                                      + "). Each is checked as it is taken.");
                m_scanResult->setTextRole(TextRole::Success);
            } else {
                m_scanResult->setText("Found " + std::to_string(scan.found) + " of "
                                      + std::to_string(files) + " files ("
                                      + DisplayText::bytes(scan.bytes)
                                      + "). The others are downloaded.");
                m_scanResult->setTextRole(TextRole::Secondary);
            }
            m_scanResult->show();
            refresh();
        });
    m_controller->modelInstallProgress.connect(this, [this](const ModelInstallProgress& progress) {
        m_modelPhase->setText(DisplayText::modelPhase(progress));
        const double fraction = DisplayText::modelFraction(progress);
        m_modelProgress->setIndeterminate(fraction < 0);
        if (fraction >= 0)
            m_modelProgress->setValue(fraction);
        m_modelDetail->setText(DisplayText::modelDetail(progress));
        m_modelFile->setText(DisplayText::modelFile(progress));
    });
    m_controller->modelInstallFinished.connect(this, [this](const ModelInstallResult& result) {
        m_modelCancelled = result.cancelled;
        m_modelError = result.ok || result.cancelled ? std::string() : result.error;
        // In place now: the choice follows the installation again.
        if (result.ok)
            m_checkpointId.clear();
        refresh();
    });

    restart();
}

SetupPage::~SetupPage() = default;

void SetupPage::resizeEvent(const Size& oldSize, const Size& newSize)
{
    Widget::resizeEvent(oldSize, newSize);
    // The text keeps a readable width; the room either side takes the
    // rest.
    const int side = std::max(kSideMargin, (newSize.width - kReadableWidth) / 2);
    layout()->setContentsMargins(side, 28, side, 24);
    updateGeometry();
}

// ---------------------------------------------------------------------
// The steps
// ---------------------------------------------------------------------

void SetupPage::buildPcStep(Widget* page)
{
    m_checking = PageKit::row(page, 12);
    m_checking->layout()->addWidget(new ProgressRing(20, m_checking), 0, AlignVCenter);
    m_checking->layout()->addWidget(
        PageKit::label(m_checking, "Checking this PC", TextStyle::Body, TextRole::Secondary), 1,
        AlignVCenter);
    page->layout()->addWidget(m_checking);

    m_checkCard = new Card(page);
    m_checkList = PageKit::column(m_checkCard, 14);
    m_checkCard->contentLayout()->addWidget(m_checkList);
    page->layout()->addWidget(m_checkCard);

    m_pcInfo = new InfoBar(InfoBar::Severity::Error, "This PC can't run the model yet",
                           "Fix what is marked, then check again.", page);
    page->layout()->addWidget(m_pcInfo);
    page->layout()->addWidget(PageKit::stretch(page), 1);
}

SetupPage::CheckRow& SetupPage::checkRow(size_t index)
{
    while (m_checkRows.size() <= index) {
        CheckRow row;
        row.row = PageKit::row(m_checkList, 12);
        row.glyph = new StatusGlyph(row.row);
        row.row->layout()->addWidget(row.glyph, 0, AlignTop);
        Widget* text = PageKit::column(row.row, 2);
        row.name = PageKit::label(text, "", TextStyle::BodyStrong);
        row.value = PageKit::label(text, "", TextStyle::Caption, TextRole::Secondary, true);
        row.fix = PageKit::label(text, "", TextStyle::Caption, TextRole::Critical, true);
        text->layout()->addWidget(row.name);
        text->layout()->addWidget(row.value);
        text->layout()->addWidget(row.fix);
        row.row->layout()->addWidget(text, 1);
        m_checkList->layout()->addWidget(row.row);
        m_checkRows.push_back(row);
    }
    return m_checkRows[index];
}

void SetupPage::buildServerStep(Widget* page)
{
    // Where it goes.
    auto* where = new Card(page);
    Widget* whereRow = PageKit::row(where, 12);
    Widget* whereText = PageKit::column(whereRow, 2);
    whereText->layout()->addWidget(PageKit::label(whereText, "Install location", TextStyle::BodyStrong));
    m_folder = PageKit::label(whereText, "", TextStyle::Caption, TextRole::Secondary);
    whereText->layout()->addWidget(m_folder);
    whereRow->layout()->addWidget(whereText, 1, AlignVCenter);
    m_changeFolder = new PushButton("Change", PushButton::Kind::Standard, whereRow);
    m_changeFolder->setIcon(":/nibbler/icons/folder.svg");
    whereRow->layout()->addWidget(m_changeFolder, 0, AlignVCenter);
    where->contentLayout()->addWidget(whereRow);
    page->layout()->addWidget(where);

    // The server.
    auto* server = new Card(page);
    Widget* serverRow = PageKit::row(server, 12);
    m_serverGlyph = new StatusGlyph(serverRow);
    serverRow->layout()->addWidget(m_serverGlyph, 0, AlignVCenter);
    Widget* serverText = PageKit::column(serverRow, 2);
    m_serverTitle = PageKit::label(serverText, "", TextStyle::BodyStrong);
    m_serverDetail = PageKit::label(serverText, "", TextStyle::Caption, TextRole::Secondary, true);
    serverText->layout()->addWidget(m_serverTitle);
    serverText->layout()->addWidget(m_serverDetail);
    serverRow->layout()->addWidget(serverText, 1, AlignVCenter);
    m_serverAction = new PushButton("Install", PushButton::Kind::Accent, serverRow);
    serverRow->layout()->addWidget(m_serverAction, 0, AlignVCenter);
    server->contentLayout()->addWidget(serverRow);
    m_serverProgress = new ProgressBar(server);
    server->contentLayout()->addWidget(m_serverProgress);
    m_serverProgressText = PageKit::label(server, "", TextStyle::Caption, TextRole::Secondary);
    server->contentLayout()->addWidget(m_serverProgressText);
    page->layout()->addWidget(server);

    m_serverInfo = new InfoBar(page);
    page->layout()->addWidget(m_serverInfo);
    page->layout()->addWidget(PageKit::stretch(page), 1);

    m_changeFolder->clicked.connect(this, [this] { changeInstallFolder(); });
    m_serverAction->clicked.connect(this, [this] {
        if (m_controller->serverInstallRunning()) {
            m_controller->cancelServerInstall();
        } else if (!m_controller->release()) {
            m_controller->fetchRelease();
        } else {
            m_serverError.clear();
            m_serverCancelled = false;
            m_serverProgress->setIndeterminate(true);
            m_serverProgressText->setText("Starting");
            if (m_controller->installServer())
                refresh();
        }
    });
    m_serverInfo->actionClicked.connect(this, [this] {
        if (m_controller->release())
            m_serverAction->clicked.emit();
        else
            m_controller->fetchRelease();
    });
}

void SetupPage::buildModelStep(Widget* page)
{
    const ControlStyle style = controlStyle();
    const int indent = style.radioButtonSize + style.toggleTextGap;

    // Which checkpoint, where the server's models.json offers a choice: its
    // options come with the manifest (refreshCheckpoints()). Kept short, so
    // the step still fits the setup's window.
    m_checkpointCard = new Card(page);
    m_checkpointList = PageKit::column(m_checkpointCard, 8);
    m_checkpointCard->contentLayout()->addWidget(m_checkpointList);
    m_switchNote = PageKit::label(m_checkpointCard, "", TextStyle::Caption, TextRole::Primary, true);
    m_checkpointCard->contentLayout()->addWidget(m_switchNote);
    page->layout()->addWidget(m_checkpointCard);
    m_checkpoint->selectionChanged.connect(this, [this](int index) {
        if (m_syncingCheckpoint || index < 0 || index >= static_cast<int>(m_checkpointRows.size()))
            return;
        m_checkpointId = m_checkpointRows[static_cast<size_t>(index)].id;
        // What the folder holds of this checkpoint's files.
        if (!m_sourceFolder.empty()) {
            m_scanResult->setText("Looking through the folder");
            m_scanResult->setTextRole(TextRole::Secondary);
            m_controller->scanModelSource(m_sourceFolder, selectedCheckpoint());
        }
        refresh();
    });

    // Already in place.
    m_modelDoneCard = new Card(page);
    Widget* doneRow = PageKit::row(m_modelDoneCard, 12);
    doneRow->layout()->addWidget(new StatusGlyph(StatusGlyph::Kind::Success, doneRow), 0,
                                 AlignVCenter);
    Widget* doneText = PageKit::column(doneRow, 2);
    doneText->layout()->addWidget(
        PageKit::label(doneText, "The model is in place", TextStyle::BodyStrong));
    m_modelDoneDetail = PageKit::label(doneText, "", TextStyle::Caption, TextRole::Secondary);
    doneText->layout()->addWidget(m_modelDoneDetail);
    doneRow->layout()->addWidget(doneText, 1, AlignVCenter);
    m_modelDoneCard->contentLayout()->addWidget(doneRow);
    page->layout()->addWidget(m_modelDoneCard);

    // Where the files come from. What each choice says stands under its
    // text, past the circle, as WinUI lines up a radio button's content.
    m_modelChoice = new Card(page);
    m_download = new RadioButton("Download the model", m_modelChoice);
    m_modelChoice->contentLayout()->addWidget(m_download);
    Widget* downloadBody = PageKit::column(m_modelChoice, 8);
    downloadBody->layout()->setContentsMargins(indent, 0, 0, 0);
    m_downloadDetail = PageKit::label(downloadBody, "", TextStyle::Caption, TextRole::Secondary, true);
    downloadBody->layout()->addWidget(m_downloadDetail);
    m_modelChoice->contentLayout()->addWidget(downloadBody);
    m_modelChoice->contentLayout()->addWidget(PageKit::space(m_modelChoice, 0, 4));
    m_useFolder = new RadioButton("Use model files I already have", m_modelChoice);
    m_modelChoice->contentLayout()->addWidget(m_useFolder);
    Widget* folderBody = PageKit::column(m_modelChoice, 8);
    folderBody->layout()->setContentsMargins(indent, 0, 0, 0);
    folderBody->layout()->addWidget(PageKit::label(
        folderBody,
        "From an earlier installation, or files you downloaded yourself. Every file is checked, "
        "and whatever is missing is downloaded.",
        TextStyle::Caption, TextRole::Secondary, true));
    m_modelChoice->contentLayout()->addWidget(folderBody);
    m_folderRow = PageKit::row(folderBody, 12);
    m_chooseFolder = new PushButton("Choose folder", PushButton::Kind::Standard, m_folderRow);
    m_chooseFolder->setIcon(":/nibbler/icons/folder.svg");
    m_folderRow->layout()->addWidget(m_chooseFolder, 0, AlignVCenter);
    m_modelFolder = PageKit::label(m_folderRow, "No folder chosen", TextStyle::Caption,
                                   TextRole::Secondary);
    m_folderRow->layout()->addWidget(m_modelFolder, 1, AlignVCenter);
    folderBody->layout()->addWidget(m_folderRow);
    m_scanResult = PageKit::label(folderBody, "", TextStyle::Caption, TextRole::Secondary, true);
    folderBody->layout()->addWidget(m_scanResult);
    page->layout()->addWidget(m_modelChoice);
    m_source->addButton(m_download);
    m_source->addButton(m_useFolder);
    m_source->setSelectedIndex(0);

    // The job.
    m_modelProgressCard = new Card(page);
    m_modelPhase = PageKit::label(m_modelProgressCard, "", TextStyle::BodyStrong);
    m_modelProgressCard->contentLayout()->addWidget(m_modelPhase);
    m_modelProgress = new ProgressBar(m_modelProgressCard);
    m_modelProgressCard->contentLayout()->addWidget(m_modelProgress);
    m_modelDetail = PageKit::label(m_modelProgressCard, "", TextStyle::Caption, TextRole::Secondary);
    m_modelProgressCard->contentLayout()->addWidget(m_modelDetail);
    m_modelFile = PageKit::label(m_modelProgressCard, "", TextStyle::Caption, TextRole::Tertiary);
    m_modelProgressCard->contentLayout()->addWidget(m_modelFile);
    page->layout()->addWidget(m_modelProgressCard);

    m_modelInfo = new InfoBar(page);
    page->layout()->addWidget(m_modelInfo);

    Widget* actions = PageKit::row(page, 8);
    m_modelAction = new PushButton("Download", PushButton::Kind::Accent, actions);
    m_modelAction->setIcon(":/nibbler/icons/download.svg");
    actions->layout()->addWidget(m_modelAction);
    actions->layout()->addWidget(PageKit::stretch(actions), 1);
    page->layout()->addWidget(actions);
    page->layout()->addWidget(PageKit::stretch(page), 1);

    m_source->selectionChanged.connect(this, [this](int) { refresh(); });
    m_chooseFolder->clicked.connect(this, [this] { chooseModelFolder(); });
    m_modelAction->clicked.connect(this, [this] {
        if (m_controller->modelInstallRunning())
            m_controller->cancelModelInstall();
        else
            startModelJob();
    });
    m_modelInfo->actionClicked.connect(this, [this] { startModelJob(); });
}

void SetupPage::buildDoneStep(Widget* page)
{
    auto* card = new Card(page);
    Widget* row = PageKit::row(card, 16);
    row->layout()->addWidget(new AppMark(48, row), 0, AlignVCenter);
    Widget* text = PageKit::column(row, 4);
    text->layout()->addWidget(PageKit::label(text, "Nibbler is ready", TextStyle::Subtitle));
    text->layout()->addWidget(PageKit::label(
        text, "The server and its model are installed. Loading the model takes a few seconds "
              "and uses most of the graphics memory until it is unloaded.",
        TextStyle::Body, TextRole::Secondary, true));
    row->layout()->addWidget(text, 1, AlignVCenter);
    card->contentLayout()->addWidget(row);
    page->layout()->addWidget(card);

    m_loadNow = new CheckBox("Load the model now", page);
    m_loadNow->setChecked(true);
    page->layout()->addWidget(m_loadNow);
    m_loadOnStart = new CheckBox("Load the model whenever Nibbler starts", page);
    page->layout()->addWidget(m_loadOnStart);
    page->layout()->addWidget(PageKit::stretch(page), 1);

    m_loadOnStart->toggled.connect(this, [this](bool on) {
        if (m_settings)
            m_settings->setStartOnLaunch(on);
    });
}

// ---------------------------------------------------------------------
// Moving between them
// ---------------------------------------------------------------------

void SetupPage::restart()
{
    m_serverError.clear();
    m_modelError.clear();
    m_checkpointId.clear();
    m_controller->reinspect();
    if (m_settings)
        m_loadOnStart->setChecked(m_settings->startOnLaunch());
    showStep(PcStep);
    if (!m_controller->pcCheckRunning())
        m_controller->checkPc();
}

void SetupPage::showStep(Step step)
{
    m_step = step;
    for (int i = 0; i < StepCount; ++i)
        m_pages[i]->setVisible(i == step);
    m_steps->setCurrentIndex(step);
    m_title->setText(kStepText[step].title);
    m_subtitle->setText(kStepText[step].subtitle);

    // What a step needs as it comes up.
    if (step == ServerStep && !m_controller->release() && !m_controller->releaseFetching())
        m_controller->fetchRelease();
    if (step == ModelStep)
        m_controller->reinspect();
    refresh();
}

void SetupPage::next()
{
    if (m_step == DoneStep) {
        if (m_settings)
            m_settings->setSetupDone(true);
        finished.emit(m_loadNow->isChecked());
        return;
    }
    showStep(static_cast<Step>(m_step + 1));
}

void SetupPage::back()
{
    if (m_step > PcStep)
        showStep(static_cast<Step>(m_step - 1));
}

void SetupPage::refresh()
{
    switch (m_step) {
    case PcStep:
        refreshPc();
        break;
    case ServerStep:
        refreshServer();
        break;
    case ModelStep:
        refreshModel();
        break;
    case DoneStep:
    case StepCount:
        break;
    }
    refreshFooter();
    updateGeometry();
}

void SetupPage::refreshPc()
{
    const bool running = m_controller->pcCheckRunning();
    const std::vector<PcCheckItem>& items = m_controller->pcCheck();
    m_checking->setVisible(running);
    m_checkCard->setVisible(!items.empty());
    for (size_t i = 0; i < items.size(); ++i) {
        CheckRow& row = checkRow(i);
        const PcCheckItem& item = items[i];
        row.row->show();
        row.glyph->setKind(running ? StatusGlyph::Kind::Pending : glyphFor(item.status));
        row.name->setText(item.name);
        row.value->setText(item.value);
        row.value->setVisible(!item.value.empty());
        const bool failed = item.status == PcCheckItem::Status::Failed;
        row.fix->setText(item.fix);
        row.fix->setVisible(failed && !item.fix.empty());
    }
    for (size_t i = items.size(); i < m_checkRows.size(); ++i)
        m_checkRows[i].row->hide();
    m_pcInfo->setVisible(!running && !items.empty() && !PcCheck::allPassed(items));
}

void SetupPage::refreshServer()
{
    const ServerController::Installation& installed = m_controller->installation();
    const bool installing = m_controller->serverInstallRunning();
    const bool fetching = m_controller->releaseFetching();
    const std::optional<ServerReleaseInfo>& release = m_controller->release();

    m_folder->setText(Paths::toNative(m_controller->installFolder()));
    m_changeFolder->setEnabled(!installing && !m_controller->installing()
                               && !m_controller->serverActive());

    m_serverProgress->setVisible(installing);
    m_serverProgressText->setVisible(installing);

    if (installing) {
        m_serverGlyph->setKind(StatusGlyph::Kind::Pending);
        m_serverTitle->setText(release ? "Installing Nibbler server " + release->version
                                       : std::string("Installing Nibbler server"));
        m_serverDetail->setText(release ? DisplayText::bytes(release->zipSize) + " from GitHub"
                                        : std::string());
        m_serverAction->setText("Cancel");
        m_serverAction->setKind(PushButton::Kind::Standard);
        m_serverAction->show();
        m_serverAction->setEnabled(true);
    } else if (installed.serverPresent()) {
        const std::string version = installed.server.version.empty()
            ? std::string("Nibbler server")
            : "Nibbler server " + installed.server.version;
        m_serverGlyph->setKind(StatusGlyph::Kind::Success);
        m_serverTitle->setText(version + " is installed");
        if (m_controller->updateAvailable()) {
            m_serverDetail->setText("Version " + release->version + " is available.");
            m_serverAction->setText("Update");
            m_serverAction->setKind(PushButton::Kind::Standard);
            m_serverAction->show();
            m_serverAction->setEnabled(!m_controller->serverActive());
            if (m_controller->serverActive())
                m_serverDetail->setText("Version " + release->version
                                        + " is available. Unload the model to update.");
        } else {
            m_serverDetail->setText(fetching ? std::string("Looking for updates")
                                             : std::string("This is the latest version."));
            m_serverAction->hide();
        }
    } else if (fetching) {
        m_serverGlyph->setKind(StatusGlyph::Kind::Pending);
        m_serverTitle->setText("Looking for the latest release");
        m_serverDetail->setText("On GitHub");
        m_serverAction->hide();
    } else if (release) {
        m_serverGlyph->setKind(StatusGlyph::Kind::Info);
        m_serverTitle->setText("Nibbler server " + release->version);
        m_serverDetail->setText(DisplayText::bytes(release->zipSize) + " from GitHub");
        m_serverAction->setText("Install");
        m_serverAction->setKind(PushButton::Kind::Accent);
        m_serverAction->setIcon(":/nibbler/icons/download.svg");
        m_serverAction->show();
        m_serverAction->setEnabled(true);
    } else {
        m_serverGlyph->setKind(StatusGlyph::Kind::Error);
        m_serverTitle->setText("The latest release couldn't be found");
        m_serverDetail->setText("Check the connection to the internet.");
        m_serverAction->setText("Try again");
        m_serverAction->setKind(PushButton::Kind::Standard);
        m_serverAction->show();
        m_serverAction->setEnabled(true);
    }

    if (!installing && !m_serverError.empty()) {
        m_serverInfo->setSeverity(InfoBar::Severity::Error);
        m_serverInfo->setTitle("The server couldn't be installed");
        m_serverInfo->setMessage(m_serverError);
        m_serverInfo->setAction("Try again");
        m_serverInfo->show();
    } else if (!installing && !fetching && !release && !m_controller->releaseError().empty()) {
        m_serverInfo->setSeverity(InfoBar::Severity::Error);
        m_serverInfo->setTitle("GitHub didn't answer");
        m_serverInfo->setMessage(m_controller->releaseError());
        m_serverInfo->setAction("Try again");
        m_serverInfo->show();
    } else if (!installing && m_serverCancelled) {
        m_serverInfo->setSeverity(InfoBar::Severity::Informational);
        m_serverInfo->setTitle("Cancelled");
        m_serverInfo->setMessage("Nothing was changed.");
        m_serverInfo->setAction("");
        m_serverInfo->show();
    } else {
        m_serverInfo->hide();
    }
}

void SetupPage::refreshModel()
{
    const ServerController::Installation& installed = m_controller->installation();
    const bool running = m_controller->modelInstallRunning();
    const bool complete = installed.modelsComplete();
    const ModelCheckpoints* choices =
        installed.manifest && installed.manifest->checkpoints ? &*installed.manifest->checkpoints
                                                              : nullptr;
    const std::string selected = selectedCheckpoint();
    // The files of the checkpoint picked, as against those of the one in
    // place: picking the other one is a switch, with its own download.
    const ModelInstaller::Status& chosen = installed.modelsFor(selected);
    const bool switching = complete && selected != installed.checkpoint;
    const int64_t total = chosen.bytesTotal;

    refreshCheckpoints();
    m_checkpointCard->setVisible(choices && !running);

    // The installation's own checkpoint, all its files there (checked or
    // not): what a switch removes once the other one is in place.
    const ModelCheckpoint* inPlace = nullptr;
    if (choices && installed.models.files > 0 && installed.models.present == installed.models.files)
        inPlace = choices->find(installed.checkpoint);
    const ModelCheckpoint* picked = choices ? choices->find(selected) : nullptr;
    const bool useFolder = m_source->selectedIndex() == 1;
    // What is there is checked, not fetched again; a stopped file goes on.
    const int64_t have = chosen.bytesPresent + chosen.bytesPartial;
    const int64_t missing = std::max<int64_t>(0, total - have);
    const bool otherInPlace = inPlace && picked && inPlace != picked;
    if (otherInPlace) {
        m_switchNote->setText(picked->name + "'s files (" + DisplayText::bytes(missing) + ") are "
                              + (useFolder ? "taken from the folder you choose or downloaded"
                                           : "downloaded")
                              + ", and " + inPlace->name
                              + "'s files are removed once they are all in place.");
        m_switchNote->show();
    } else {
        m_switchNote->hide();
    }

    m_modelDoneCard->setVisible(complete && !switching && !running);
    const ModelCheckpoint* installedChoice = choices ? choices->find(installed.checkpoint) : nullptr;
    m_modelDoneDetail->setText((installedChoice ? "The " + installedChoice->name + " checkpoint: "
                                                : std::string())
                               + DisplayText::bytes(installed.models.bytesTotal) + " in "
                               + std::to_string(installed.models.files) + " files, checked.");
    m_modelChoice->setVisible((!complete || switching) && !running);
    m_modelProgressCard->setVisible(running);

    m_downloadDetail->setText(
        have > 0
            ? DisplayText::bytes(missing) + " still to get from Hugging Face, of "
                + DisplayText::bytes(total) + ". What is there already is kept."
            : DisplayText::bytes(total) + " from Hugging Face. A download that stops resumes "
                                         "where it left off.");
    // The switch's note says what the download is.
    m_downloadDetail->setVisible(!otherInPlace);

    m_folderRow->setEnabled(useFolder);
    m_scanResult->setVisible(useFolder && !m_sourceFolder.empty()
                             && !m_scanResult->text().empty());
    if (m_controller->modelSourceScanning() && useFolder) {
        m_scanResult->setText("Looking through the folder");
        m_scanResult->setTextRole(TextRole::Secondary);
        m_scanResult->show();
    }

    if (running) {
        m_modelAction->setText("Cancel");
        m_modelAction->setKind(PushButton::Kind::Standard);
        m_modelAction->setIcon(std::string());
        m_modelAction->show();
        m_modelAction->setEnabled(true);
    } else if (complete && !switching) {
        m_modelAction->hide();
    } else {
        // The files a switch keeps (the drafter's, say) are no download
        // stopped part way.
        const bool resumes = chosen.bytesPartial > 0 || (have > 0 && !otherInPlace);
        m_modelAction->setText(useFolder ? "Use these files" : resumes ? "Resume" : "Download");
        m_modelAction->setKind(PushButton::Kind::Accent);
        m_modelAction->setIcon(useFolder ? std::string() : std::string(":/nibbler/icons/download.svg"));
        m_modelAction->show();
        m_modelAction->setEnabled(!m_controller->serverActive()
                                  && (!useFolder || !m_sourceFolder.empty()));
    }

    if (!running && !m_modelError.empty()) {
        m_modelInfo->setSeverity(InfoBar::Severity::Error);
        m_modelInfo->setTitle("The model's files couldn't all be put in place");
        m_modelInfo->setMessage(m_modelError);
        m_modelInfo->setAction("Try again");
        m_modelInfo->show();
    } else if (!running && m_modelCancelled && !complete) {
        m_modelInfo->setSeverity(InfoBar::Severity::Informational);
        m_modelInfo->setTitle("Paused");
        // The button below resumes it: no second one here.
        m_modelInfo->setMessage("What has arrived is kept. The download goes on from there.");
        m_modelInfo->setAction("");
        m_modelInfo->show();
    } else if (!running && !complete && m_controller->serverActive()) {
        m_modelInfo->setSeverity(InfoBar::Severity::Warning);
        m_modelInfo->setTitle("The model is loaded");
        m_modelInfo->setMessage("Unload it before its files are changed.");
        m_modelInfo->setAction("");
        m_modelInfo->show();
    } else {
        m_modelInfo->hide();
    }
}

std::string SetupPage::selectedCheckpoint() const
{
    const ServerController::Installation& installed = m_controller->installation();
    if (!installed.manifest || !installed.manifest->checkpoints)
        return {};
    if (!m_checkpointId.empty() && installed.manifest->checkpoints->find(m_checkpointId))
        return m_checkpointId;
    return installed.checkpoint;
}

void SetupPage::refreshCheckpoints()
{
    const ServerController::Installation& installed = m_controller->installation();
    const ModelCheckpoints* choices =
        installed.manifest && installed.manifest->checkpoints ? &*installed.manifest->checkpoints
                                                              : nullptr;

    // Built anew only when the server's package offers other choices.
    std::vector<std::string> ids;
    if (choices)
        for (const ModelCheckpoint& choice : choices->choices)
            ids.push_back(choice.id);
    bool same = ids.size() == m_checkpointRows.size();
    for (size_t i = 0; same && i < ids.size(); ++i)
        same = ids[i] == m_checkpointRows[i].id;
    if (!same) {
        m_syncingCheckpoint = true;
        for (CheckpointRow& row : m_checkpointRows)
            delete row.box;
        m_checkpointRows.clear();
        const ControlStyle style = controlStyle();
        const int indent = style.radioButtonSize + style.toggleTextGap;
        for (const std::string& id : ids) {
            // As the source choice below: the name by the circle, what it
            // is under the name, past the circle.
            CheckpointRow row;
            row.id = id;
            row.box = PageKit::column(m_checkpointList, 0);
            Widget* head = PageKit::row(row.box, 8);
            row.button = new RadioButton("", head);
            head->layout()->addWidget(row.button, 0, AlignVCenter);
            row.badge = PageKit::label(head, "Recommended", TextStyle::Caption, TextRole::Accent);
            head->layout()->addWidget(row.badge, 0, AlignVCenter);
            head->layout()->addWidget(PageKit::stretch(head), 1);
            row.size = PageKit::label(head, "", TextStyle::Caption, TextRole::Secondary);
            head->layout()->addWidget(row.size, 0, AlignVCenter);
            row.box->layout()->addWidget(head);
            Widget* body = PageKit::column(row.box, 0);
            body->layout()->setContentsMargins(indent, 0, 0, 0);
            row.detail = PageKit::label(body, "", TextStyle::Caption, TextRole::Secondary, true);
            body->layout()->addWidget(row.detail);
            row.box->layout()->addWidget(body);
            m_checkpointList->layout()->addWidget(row.box);
            m_checkpoint->addButton(row.button);
            m_checkpointRows.push_back(row);
        }
        m_syncingCheckpoint = false;
    }
    if (!choices)
        return;

    const std::string selected = selectedCheckpoint();
    const bool complete = installed.modelsComplete();
    int selectedIndex = -1;
    for (size_t i = 0; i < m_checkpointRows.size(); ++i) {
        CheckpointRow& row = m_checkpointRows[i];
        const ModelCheckpoint& choice = choices->choices[i];
        row.button->setText(choice.name);
        row.badge->setVisible(choice.id == choices->defaultId);
        row.detail->setText(choice.detail);
        row.detail->setVisible(!choice.detail.empty());
        const std::string size = DisplayText::bytes(choice.totalBytes());
        row.size->setText(complete && choice.id == installed.checkpoint ? "Installed \xc2\xb7 " + size
                                                                        : size);
        row.button->setEnabled(!m_controller->installing());
        if (choice.id == selected)
            selectedIndex = static_cast<int>(i);
    }
    m_syncingCheckpoint = true;
    m_checkpoint->setSelectedIndex(selectedIndex);
    m_syncingCheckpoint = false;
}

void SetupPage::refreshFooter()
{
    const ServerController::Installation& installed = m_controller->installation();
    m_back->setVisible(m_step != PcStep);
    m_back->setEnabled(!m_controller->installing());
    m_next->setText(m_step == DoneStep ? "Finish" : "Next");

    bool canGoOn = false;
    switch (m_step) {
    case PcStep:
        canGoOn = !m_controller->pcCheckRunning() && !m_controller->pcCheck().empty()
            && PcCheck::allPassed(m_controller->pcCheck());
        break;
    case ServerStep:
        canGoOn = installed.serverPresent() && !m_controller->serverInstallRunning();
        break;
    case ModelStep:
        canGoOn = installed.modelsComplete() && !m_controller->modelInstallRunning();
        break;
    case DoneStep:
        canGoOn = installed.ready();
        break;
    case StepCount:
        break;
    }
    m_next->setEnabled(canGoOn);

    m_aside->setVisible(m_step == PcStep);
    m_aside->setText("Check again");
    m_aside->setEnabled(!m_controller->pcCheckRunning());
}

// ---------------------------------------------------------------------
// The user's choices
// ---------------------------------------------------------------------

void SetupPage::changeInstallFolder()
{
    const std::optional<std::string> picked =
        FolderDialog::pick(m_owner, "Choose where to install Nibbler", m_controller->installFolder());
    if (!picked)
        return;
    m_controller->setInstallFolder(ServerController::installFolderFor(*picked));
    refresh();
}

void SetupPage::chooseModelFolder()
{
    const std::optional<std::string> picked = FolderDialog::pick(
        m_owner, "Choose the folder with the model's files",
        m_sourceFolder.empty() ? std::string() : m_sourceFolder);
    if (!picked)
        return;
    m_sourceFolder = *picked;
    m_modelFolder->setText(Paths::toNative(m_sourceFolder));
    m_modelFolder->setTextRole(TextRole::Primary);
    m_scanResult->setText("Looking through the folder");
    m_scanResult->setTextRole(TextRole::Secondary);
    m_source->setSelectedIndex(1);
    m_controller->scanModelSource(m_sourceFolder, selectedCheckpoint());
    refresh();
}

void SetupPage::startModelJob()
{
    const bool useFolder = m_source->selectedIndex() == 1;
    if (useFolder && m_sourceFolder.empty())
        return;
    m_modelError.clear();
    m_modelCancelled = false;
    m_modelPhase->setText("Looking at the model's files");
    m_modelProgress->setIndeterminate(true);
    m_modelDetail->setText({});
    m_modelFile->setText({});
    m_controller->installModels(useFolder ? m_sourceFolder : std::string(), selectedCheckpoint());
    refresh();
}

} // namespace nibbler
