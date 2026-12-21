#include "SetupPage.h"

#include "DisplayText.h"
#include "PageKit.h"
#include "ServerController.h"
#include "core/settings/ServerAppSettings.h"
#include "core/utils/Paths.h"
#include "core/utils/StringUtils.h"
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
    case PcCheckItem::Status::Warning:
        return StatusGlyph::Kind::Warning;
    }
    return StatusGlyph::Kind::None;
}

// "12.3 GB", as the PC check writes its figures.
std::string gb(double bytes)
{
    return format("%.1f GB", bytes / (1024.0 * 1024.0 * 1024.0));
}

// 789504 -> "789,504".
std::string grouped(int64_t value)
{
    std::string digits = std::to_string(std::max<int64_t>(0, value));
    for (int at = static_cast<int>(digits.size()) - 3; at > 0; at -= 3)
        digits.insert(static_cast<size_t>(at), ",");
    return digits;
}

const PcCheckItem* findItem(const std::vector<PcCheckItem>& items, const char* id)
{
    for (const PcCheckItem& item : items)
        if (item.id == id)
            return &item;
    return nullptr;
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

    m_controller->pcChecked.connect(this, [this] {
        applySixtyFourGb();
        refresh();
    });
    m_controller->memoryChecked.connect(this, [this] { refresh(); });
    // The server's options arrive a moment after it is installed: only
    // then does it say whether it has the dry run, and which of the
    // settings for 64 GB it takes.
    m_controller->serverOptionsChanged.connect(this, [this] {
        const bool applied = applySixtyFourGb();
        if (m_step == DoneStep && (applied || !m_controller->memoryPlan()))
            m_controller->checkMemory();
        refresh();
    });
    m_controller->releaseChanged.connect(this, [this] { refresh(); });
    m_controller->installationChanged.connect(this, [this] {
        m_destination.known = false;
        refresh();
    });
    m_controller->statusChanged.connect(this, [this](const ServerStatus& status) {
        // The server's update that waited for the model to be unloaded.
        if (m_serverJobAfterUnload && status.state == ServerState::Stopped) {
            m_serverJobAfterUnload = false;
            startServerJob();
            return;
        }
        if (m_serverJobAfterUnload && status.state != ServerState::Stopping) {
            m_serverJobAfterUnload = false;
            m_reloadAfterUpdate = false;
            m_serverError = status.error.empty() ? std::string("The model could not be unloaded.")
                                                 : status.error;
        }
        // The model job that waited for the model to be unloaded.
        if (m_modelJobAfterUnload && status.state == ServerState::Stopped) {
            m_modelJobAfterUnload = false;
            startModelJob();
            return;
        }
        if (m_modelJobAfterUnload && status.state != ServerState::Stopping) {
            // It could not be stopped, and says why; or it is up again.
            m_modelJobAfterUnload = false;
            m_modelError = status.error.empty() ? std::string("The model could not be unloaded.")
                                                : status.error;
        }
        refresh();
    });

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
        // Begun on Home: back there once it is in. A failure or a cancel
        // stays here, where the step says what happened.
        if (m_updateFromHome) {
            m_updateFromHome = false;
            const bool reload = m_reloadAfterUpdate;
            m_reloadAfterUpdate = false;
            if (result.ok)
                serverUpdated.emit(reload);
        }
    });

    m_controller->modelSourceScanned.connect(
        this, [this](const std::string& folder, const ModelInstaller::SourceScan& scan) {
            if (folder != m_sourceFolder)
                return;
            // Kept: what the line under the folder says of it depends on
            // whether the files are used where they are or copied.
            m_scan = scan;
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
        // In place now: the choice follows the installation again, and
        // what was picked for the job is done with.
        if (result.ok) {
            m_checkpointId.clear();
            m_changing = false;
            m_downloadPicked.reset();
            m_sourceFolder.clear();
            m_scan.reset();
        }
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
    // Eight rows and an info bar have to fit the setup's window, which
    // does not scroll.
    m_checkList = PageKit::column(m_checkCard, 10);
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
            startServerJob();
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
    page->layout()->addWidget(m_checkpointCard);
    m_checkpoint->selectionChanged.connect(this, [this](int index) {
        if (m_syncingCheckpoint || index < 0 || index >= static_cast<int>(m_checkpointRows.size()))
            return;
        m_checkpointId = m_checkpointRows[static_cast<size_t>(index)].id;
        // What the folder holds of this checkpoint's files.
        if (!m_sourceFolder.empty()) {
            m_scan.reset();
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
    // Which checkpoint, and where its files are: a path may take a
    // second line.
    m_modelDoneDetail = PageKit::label(doneText, "", TextStyle::Caption, TextRole::Secondary, true);
    doneText->layout()->addWidget(m_modelDoneDetail);
    doneRow->layout()->addWidget(doneText, 1, AlignVCenter);
    m_modelDoneChange = new PushButton("Change", PushButton::Kind::Standard, doneRow);
    doneRow->layout()->addWidget(m_modelDoneChange, 0, AlignVCenter);
    m_modelDoneCard->contentLayout()->addWidget(doneRow);
    page->layout()->addWidget(m_modelDoneCard);

    // Where the files come from. What each choice says stands under its
    // text, past the circle, as WinUI lines up a radio button's content.
    // Only the choice taken shows what it says: both, with where the
    // download goes and whether a folder's files are copied, do not fit
    // the setup's window beside the checkpoints.
    m_modelChoice = new Card(page);
    m_download = new RadioButton("Download the model", m_modelChoice);
    m_modelChoice->contentLayout()->addWidget(m_download);
    m_downloadBody = PageKit::column(m_modelChoice, 8);
    m_downloadBody->layout()->setContentsMargins(indent, 0, 0, 0);
    m_downloadDetail =
        PageKit::label(m_downloadBody, "", TextStyle::Caption, TextRole::Secondary, true);
    m_downloadBody->layout()->addWidget(m_downloadDetail);
    // Where it goes: Nibbler's own folder, or one the user picks.
    m_downloadToRow = PageKit::row(m_downloadBody, 8);
    m_downloadTo = PageKit::label(m_downloadToRow, "", TextStyle::Caption, TextRole::Primary);
    m_downloadToRow->layout()->addWidget(m_downloadTo, 1, AlignVCenter);
    m_downloadChange = new PushButton("Change", PushButton::Kind::Standard, m_downloadToRow);
    m_downloadChange->setIcon(":/nibbler/icons/folder.svg");
    m_downloadToRow->layout()->addWidget(m_downloadChange, 0, AlignVCenter);
    m_downloadOwn = new PushButton("Nibbler's folder", PushButton::Kind::Standard, m_downloadToRow);
    m_downloadToRow->layout()->addWidget(m_downloadOwn, 0, AlignVCenter);
    m_downloadBody->layout()->addWidget(m_downloadToRow);
    m_modelChoice->contentLayout()->addWidget(m_downloadBody);
    m_useFolder = new RadioButton("Use model files I already have", m_modelChoice);
    m_modelChoice->contentLayout()->addWidget(m_useFolder);
    m_folderBody = PageKit::column(m_modelChoice, 8);
    m_folderBody->layout()->setContentsMargins(indent, 0, 0, 0);
    m_folderHint = PageKit::label(m_folderBody, "", TextStyle::Caption, TextRole::Secondary, true);
    m_folderBody->layout()->addWidget(m_folderHint);
    m_modelChoice->contentLayout()->addWidget(m_folderBody);
    m_folderRow = PageKit::row(m_folderBody, 12);
    m_chooseFolder = new PushButton("Choose folder", PushButton::Kind::Standard, m_folderRow);
    m_chooseFolder->setIcon(":/nibbler/icons/folder.svg");
    m_folderRow->layout()->addWidget(m_chooseFolder, 0, AlignVCenter);
    m_modelFolder = PageKit::label(m_folderRow, "No folder chosen", TextStyle::Caption,
                                   TextRole::Secondary);
    m_folderRow->layout()->addWidget(m_modelFolder, 1, AlignVCenter);
    m_folderBody->layout()->addWidget(m_folderRow);
    // What the folder holds, and beside it -- in the same row, for the
    // room -- the way to have its files copied instead of used there.
    m_scanRow = PageKit::row(m_folderBody, 12);
    m_scanResult = PageKit::label(m_scanRow, "", TextStyle::Caption, TextRole::Secondary, true);
    m_scanRow->layout()->addWidget(m_scanResult, 1, AlignVCenter);
    m_copyInto = new CheckBox("Copy them into Nibbler's folder", m_scanRow);
    m_scanRow->layout()->addWidget(m_copyInto, 0, AlignVCenter);
    m_folderBody->layout()->addWidget(m_scanRow);
    // What the job does to the files there now: under both choices.
    m_switchNote = PageKit::label(m_modelChoice, "", TextStyle::Caption, TextRole::Primary, true);
    m_modelChoice->contentLayout()->addWidget(m_switchNote);
    page->layout()->addWidget(m_modelChoice);

    // The dense W4 side file, under the files since its download goes
    // with theirs. Saved at the click: off, the model is in place without
    // it; on, the download above fetches it.
    // Beside the box, always, what going without it costs: while it is
    // ticked as a line of its own, unticked as a warning (no room in the
    // step for a line more).
    m_sideFileRow = PageKit::row(page, 12);
    m_sideFileBox = new CheckBox("4-bit side file for faster writing", m_sideFileRow);
    m_sideFileRow->layout()->addWidget(m_sideFileBox, 0, AlignVCenter);
    m_sideFileDetail = PageKit::label(m_sideFileRow, "", TextStyle::Caption, TextRole::Secondary, true);
    m_sideFileRow->layout()->addWidget(m_sideFileDetail, 1, AlignVCenter);
    page->layout()->addWidget(m_sideFileRow);
    m_sideFileBox->toggled.connect(this, [this](bool on) {
        if (m_syncingSideFile)
            return;
        m_sideFileError.clear();
        if (!m_controller->setSideFileWanted(on, &m_sideFileError) && m_sideFileError.empty())
            m_sideFileError = "settings.json could not be written.";
        m_destination.known = false;
        refresh();
    });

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
    m_modelKeep = new PushButton("Keep it as it is", PushButton::Kind::Standard, actions);
    actions->layout()->addWidget(m_modelKeep);
    m_modelActionNote = PageKit::label(actions, "The model is loaded: it is unloaded first.",
                                       TextStyle::Caption, TextRole::Caution);
    actions->layout()->addWidget(m_modelActionNote, 0, AlignVCenter);
    actions->layout()->addWidget(PageKit::stretch(actions), 1);
    page->layout()->addWidget(actions);
    page->layout()->addWidget(PageKit::stretch(page), 1);

    m_source->selectionChanged.connect(this, [this](int) { refresh(); });
    m_chooseFolder->clicked.connect(this, [this] { chooseModelFolder(); });
    m_copyInto->toggled.connect(this, [this](bool) { refresh(); });
    m_downloadChange->clicked.connect(this, [this] { chooseDownloadFolder(); });
    m_downloadOwn->clicked.connect(this, [this] { useDownloadFolder(std::string()); });
    m_modelDoneChange->clicked.connect(this, [this] {
        // The choice of where the files are, open again. Next waits until
        // it is carried out, or closed with "Keep it as it is".
        m_changing = true;
        m_modelError.clear();
        m_modelCancelled = false;
        refresh();
    });
    m_modelKeep->clicked.connect(this, [this] {
        m_changing = false;
        m_downloadPicked.reset();
        m_modelError.clear();
        m_modelCancelled = false;
        refresh();
    });
    m_modelAction->clicked.connect(this, [this] {
        if (m_controller->modelInstallRunning()) {
            m_controller->cancelModelInstall();
        } else if (m_modelJobAfterUnload) {
            // Not begun yet: no file is touched. The model, on its way
            // down, stays unloaded.
            m_modelJobAfterUnload = false;
            refresh();
        } else {
            startModelJob();
        }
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

    // Whether the model fits this PC's memory as it is.
    m_memoryCard = new Card(page);
    Widget* memoryRow = PageKit::row(m_memoryCard, 12);
    m_memoryGlyph = new StatusGlyph(memoryRow);
    memoryRow->layout()->addWidget(m_memoryGlyph, 0, AlignTop);
    Widget* memoryText = PageKit::column(memoryRow, 2);
    m_memoryTitle = PageKit::label(memoryText, "", TextStyle::BodyStrong, TextRole::Primary, true);
    m_memoryDetail = PageKit::label(memoryText, "", TextStyle::Caption, TextRole::Secondary, true);
    memoryText->layout()->addWidget(m_memoryTitle);
    memoryText->layout()->addWidget(m_memoryDetail);
    memoryRow->layout()->addWidget(memoryText, 1, AlignVCenter);
    m_memoryAgain = new PushButton("Check again", PushButton::Kind::Standard, memoryRow);
    memoryRow->layout()->addWidget(m_memoryAgain, 0, AlignTop);
    m_memoryCard->contentLayout()->addWidget(memoryRow);
    page->layout()->addWidget(m_memoryCard);
    // A PC with 64 GB: the settings for it, used.
    m_sixtyFourGb = PageKit::label(page, "", TextStyle::Caption, TextRole::Secondary, true);
    page->layout()->addWidget(m_sixtyFourGb);
    // The server's dry run where it has one, the PC check otherwise.
    m_memoryAgain->clicked.connect(this, [this] {
        if (m_controller->serverOptions().supports("--plan"))
            m_controller->checkMemory();
        else
            m_controller->checkPc();
    });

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
    m_changing = false;
    m_downloadPicked.reset();
    m_modelJobAfterUnload = false;
    m_serverJobAfterUnload = false;
    m_updateFromHome = false;
    m_reloadAfterUpdate = false;
    m_controller->reinspect();
    if (m_settings)
        m_loadOnStart->setChecked(m_settings->startOnLaunch());
    showStep(PcStep);
    if (!m_controller->pcCheckRunning())
        m_controller->checkPc();
}

void SetupPage::showSideFile()
{
    m_modelError.clear();
    m_sideFileError.clear();
    m_checkpointId.clear();
    m_changing = false;
    m_downloadPicked.reset();
    m_modelJobAfterUnload = false;
    m_serverJobAfterUnload = false;
    m_updateFromHome = false;
    m_reloadAfterUpdate = false;
    if (m_settings)
        m_loadOnStart->setChecked(m_settings->startOnLaunch());
    // Reinspects as it comes up.
    showStep(ModelStep);
    if (!m_controller->pcCheckRunning())
        m_controller->checkPc();
}

void SetupPage::updateServer()
{
    m_serverError.clear();
    m_serverCancelled = false;
    m_serverJobAfterUnload = false;
    m_controller->reinspect();
    showStep(ServerStep);
    if (m_controller->serverInstallRunning() || !m_controller->updateAvailable())
        return;   // running already, or nothing to update to: the step says which
    m_updateFromHome = true;
    m_reloadAfterUpdate = m_controller->serverActive();
    startServerJob();
}

void SetupPage::startServerJob()
{
    m_serverError.clear();
    m_serverCancelled = false;
    if (m_controller->serverActive()) {
        // As for the model's files: Windows does not let a running server's
        // program be replaced. Unloaded first; the job starts when the
        // server has stopped (statusChanged).
        m_serverJobAfterUnload = true;
        m_controller->stop();
        refresh();
        return;
    }
    m_serverProgress->setIndeterminate(true);
    m_serverProgressText->setText("Starting");
    if (!m_controller->installServer()) {
        m_updateFromHome = false;
        m_reloadAfterUpdate = false;
    }
    refresh();
}

void SetupPage::showStep(Step step)
{
    m_step = step;
    for (int i = 0; i < StepCount; ++i)
        m_pages[i]->setVisible(i == step);
    m_steps->setCurrentIndex(step);
    m_title->setText(kStepText[step].title);
    m_subtitle->setText(kStepText[step].subtitle);

    // What a step needs as it comes up. On a PC with 64 GB the settings
    // for it first: the memory's plan is made with them.
    applySixtyFourGb();
    if (step == ServerStep && !m_controller->release() && !m_controller->releaseFetching())
        m_controller->fetchRelease();
    if (step == ModelStep)
        m_controller->reinspect();
    if (step == DoneStep) {
        m_memoryVerdict = 0;
        m_controller->checkMemory();
    }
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
        refreshDone();
        break;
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
    // What blocks comes first: beside a failed check a warning keeps its
    // mark but not its advice, which the window has no room for then and
    // which a check after the fix shows.
    const bool anyFailed = !PcCheck::allPassed(items);
    for (size_t i = 0; i < items.size(); ++i) {
        CheckRow& row = checkRow(i);
        const PcCheckItem& item = items[i];
        row.row->show();
        row.glyph->setKind(running ? StatusGlyph::Kind::Pending : glyphFor(item.status));
        row.name->setText(item.name);
        row.value->setText(item.value);
        row.value->setVisible(!item.value.empty());
        const bool failed = item.status == PcCheckItem::Status::Failed;
        const bool warns = item.status == PcCheckItem::Status::Warning;
        row.fix->setText(item.fix);
        row.fix->setTextRole(warns ? TextRole::Caution : TextRole::Critical);
        row.fix->setVisible((failed || (warns && !anyFailed)) && !item.fix.empty());
    }
    for (size_t i = items.size(); i < m_checkRows.size(); ++i)
        m_checkRows[i].row->hide();
    // A warning passes: a setting, not the hardware, so the installation
    // goes on, and its row says what to change -- no info bar, which the
    // window has no room for beside the row's advice.
    m_pcInfo->setVisible(!running && !items.empty() && anyFailed);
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
        if (m_serverJobAfterUnload) {
            m_serverDetail->setText(release ? "Unloading the model for the update to " + release->version
                                            : std::string("Unloading the model for the update"));
            m_serverAction->hide();
        } else if (m_controller->updateAvailable()) {
            m_serverDetail->setText("Version " + release->version + " is available.");
            m_serverAction->setText("Update");
            m_serverAction->setKind(PushButton::Kind::Standard);
            m_serverAction->show();
            m_serverAction->setEnabled(true);
            if (m_controller->serverActive())
                m_serverDetail->setText("Version " + release->version
                                        + " is available. Updating unloads the model first.");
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
    // The job, or the model being unloaded for it: one thing under way.
    const bool unloading = m_modelJobAfterUnload && !m_controller->modelInstallRunning();
    const bool running = m_controller->modelInstallRunning() || unloading;
    const bool complete = installed.modelsComplete();
    const ModelCheckpoints* choices =
        installed.manifest && installed.manifest->checkpoints ? &*installed.manifest->checkpoints
                                                              : nullptr;
    const std::string selected = selectedCheckpoint();
    // Picking the checkpoint that is not in place is a switch, with its
    // own download; "Change" opens the choice of where the files are for
    // the one that is. Either way there is a choice to make.
    const bool switching = complete && selected != installed.checkpoint;
    const bool changing = complete && !switching && m_changing;
    const bool choosing = !complete || switching || changing;
    // A folder of the user's own for the checkpoint, where the server can
    // be told of one; without, files go to Nibbler's folder as they did.
    const bool folders = m_controller->modelFolderSupported() && !installed.checkpointDir.empty();
    const bool useFolder = m_source->selectedIndex() == 1;
    const bool inPlaceUse = useFolder && folders && !m_copyInto->isChecked();
    const bool scanning = m_controller->modelSourceScanning();
    const ModelInstaller::SourceScan* scan =
        m_scan && !scanning && !m_sourceFolder.empty() ? &*m_scan : nullptr;

    refreshCheckpoints();
    // A choice of one is none: the card shows only where there are more.
    m_checkpointCard->setVisible(choices && choices->choices.size() > 1 && !running);
    refreshSideFile(running);

    // Where the checkpoint's files are now, and where the job on offer
    // would have them: "" is Nibbler's own folder. A folder to be used
    // where it is has no place to name until it has been looked through.
    const std::string current = installed.modelFolder;
    const std::string target = !useFolder          ? downloadFolder()
                             : inPlaceUse && scan ? scan->modelFolder
                                                  : std::string();
    const bool targetKnown = !inPlaceUse || (scan && !scan->modelFolder.empty());
    const bool moves = targetKnown && !ModelFolder::same(current, target);
    // The model is in place where the job would put it: nothing to do.
    const bool there = targetKnown && !moves && complete && !switching;
    // The folder chosen is the one the model is used from already.
    const bool inUse = inPlaceUse && there;

    // What the place the files go to holds of them: what is there is
    // checked, not fetched again; a stopped file goes on.
    const Destination& at = destinationFor(selected, useFolder ? std::string() : target);
    const ModelInstaller::Status& chosen = at.status;
    const int64_t total = chosen.bytesTotal;
    const int64_t have = chosen.bytesPresent + chosen.bytesPartial;
    const int64_t missing = std::max<int64_t>(0, total - have);

    // The installation's own checkpoint, all its files there (checked or
    // not): what a switch removes once the other one is in place.
    const ModelCheckpoint* inPlace = nullptr;
    if (choices && installed.models.files > 0 && installed.models.present == installed.models.files)
        inPlace = choices->find(installed.checkpoint);
    const ModelCheckpoint* picked = choices ? choices->find(selected) : nullptr;
    const bool otherInPlace = inPlace && picked && inPlace != picked;
    // The model in place, put elsewhere: its files are taken from where
    // they are, and nothing is downloaded.
    const bool moving = changing && !useFolder;

    // One line on what the job does to the files that are there now.
    std::string note;
    if (choosing && otherInPlace) {
        const std::string how = inPlaceUse  ? "used from the folder you choose"
                              : useFolder   ? "taken from the folder you choose or downloaded"
                                            : "downloaded";
        const std::string size = inPlaceUse ? std::string() : " (" + DisplayText::bytes(missing) + ")";
        // A model folder is the user's: the files in it stay.
        note = picked->name + "'s files" + size + " are " + how
             + (current.empty() ? ", and " + inPlace->name
                                      + "'s files are removed once they are all in place."
                                : ". " + inPlace->name + "'s files stay in "
                                      + DisplayText::modelFolderName(current) + ".");
    } else if (choosing && moves && !target.empty() && installed.ownCopyBytes > 0) {
        note = DisplayText::modelCopyRemoved(installed.ownCopyBytes);
    } else if (choosing && moves && !current.empty() && !installed.modelFolderMissing) {
        note = DisplayText::modelFilesStay(current);
    }
    m_switchNote->setText(note);
    m_switchNote->setVisible(!note.empty());

    m_modelDoneCard->setVisible(complete && !switching && !changing && !running);
    const ModelCheckpoint* installedChoice = choices ? choices->find(installed.checkpoint) : nullptr;
    m_modelDoneDetail->setText(DisplayText::modelInPlace(
        installedChoice ? installedChoice->name : std::string(), current, installed.models.bytesTotal,
        installed.models.files));
    m_modelDoneChange->setEnabled(!m_controller->installing());
    m_modelChoice->setVisible(choosing && !running);
    m_modelProgressCard->setVisible(running);
    if (unloading) {
        m_modelPhase->setText("Unloading the model");
        m_modelProgress->setIndeterminate(true);
        m_modelDetail->setText("Its files can't be changed while it is loaded.");
        m_modelFile->setText({});
    }

    // ---- Download, or for a model in place: move.
    m_download->setText(moving ? "Move the model's files" : "Download the model");
    m_downloadBody->setVisible(!useFolder);
    std::string detail;
    if (!at.foreign.empty())
        detail = DisplayText::modelFolderRefused(at.foreign);
    else if (moving)
        detail = moves ? "Nothing is downloaded: the files are taken from "
                             + DisplayText::modelFolderName(current) + " and checked."
                       : "They are in " + DisplayText::modelFolderName(current)
                             + " now. Choose another folder to move them to.";
    else if (otherInPlace)
        // The switch's note says what the download is.
        detail.clear();
    else
        detail = have > 0 ? DisplayText::bytes(missing) + " still to get from Hugging Face, of "
                                + DisplayText::bytes(total) + ". What is there already is kept."
                          : DisplayText::bytes(total)
                                + " from Hugging Face. A download that stops resumes where it left off.";
    m_downloadDetail->setText(detail);
    m_downloadDetail->setTextRole(at.foreign.empty() ? TextRole::Secondary : TextRole::Critical);
    m_downloadDetail->setVisible(!detail.empty());
    m_downloadToRow->setVisible(folders);
    m_downloadTo->setText("To " + DisplayText::modelFolderName(target));
    m_downloadOwn->setVisible(!target.empty());

    // ---- A folder of files the user has.
    m_folderBody->setVisible(useFolder);
    m_folderHint->setText(folders ? "From an earlier installation, or files you downloaded yourself. "
                                    "They are checked and used where they are; whatever is missing "
                                    "is downloaded."
                                  : "From an earlier installation, or files you downloaded yourself. "
                                    "Every file is checked, and whatever is missing is downloaded.");
    m_folderHint->setVisible(m_sourceFolder.empty());
    if (m_sourceFolder.empty()) {
        m_modelFolder->setText("No folder chosen");
        m_modelFolder->setTextRole(TextRole::Secondary);
    } else {
        // The folder that would be used: the one under the folder chosen
        // that holds the checkpoint's files.
        m_modelFolder->setText(Paths::toNative(inPlaceUse && scan && !scan->modelFolder.empty()
                                                   ? scan->modelFolder
                                                   : m_sourceFolder));
        m_modelFolder->setTextRole(TextRole::Primary);
    }
    m_scanRow->setVisible(!m_sourceFolder.empty());
    m_copyInto->setVisible(folders);
    if (scanning || !scan) {
        m_scanResult->setText(scanning ? "Looking through the folder" : "");
        m_scanResult->setTextRole(TextRole::Secondary);
    } else if (inUse) {
        m_scanResult->setText("The model is used from this folder already.");
        m_scanResult->setTextRole(TextRole::Secondary);
    } else if (inPlaceUse) {
        m_scanResult->setText(DisplayText::modelFolderUse(scan->modelFiles, scan->modelFound,
                                                          scan->modelBytes, scan->foreign));
        m_scanResult->setTextRole(scan->modelFound <= 0 || !scan->foreign.empty() ? TextRole::Critical
                                  : scan->modelFound >= scan->modelFiles          ? TextRole::Success
                                                                                  : TextRole::Secondary);
    } else {
        // Of the files still to get: those in place already (after a
        // switch of checkpoint, the drafter and the side file) are
        // neither looked for nor downloaded.
        const int needed = scan->files - scan->inPlace;
        m_scanResult->setText(
            DisplayText::modelSource(needed, scan->toTake, scan->bytesToTake, scan->inPlace > 0));
        m_scanResult->setTextRole(needed > 0 && scan->toTake == 0        ? TextRole::Critical
                                  : needed > 0 && scan->toTake == needed ? TextRole::Success
                                                                         : TextRole::Secondary);
    }

    // A job to start with the model loaded: the click unloads it first,
    // and the line beside the button says so.
    m_modelActionNote->setVisible(!running && choosing && m_controller->serverActive());
    m_modelKeep->setVisible(changing && !running);
    if (running) {
        m_modelAction->setText("Cancel");
        m_modelAction->setKind(PushButton::Kind::Standard);
        m_modelAction->setIcon(std::string());
        m_modelAction->show();
        m_modelAction->setEnabled(true);
    } else if (!choosing) {
        m_modelAction->hide();
    } else {
        std::string text;
        bool enabled = true;
        if (useFolder) {
            // Used where they are: once the folder has been looked
            // through, holds some of the files and nothing that rules it
            // out. Copied: whatever it holds, the rest is downloaded.
            text = inPlaceUse ? "Use this folder" : "Use these files";
            enabled = !m_sourceFolder.empty() && !there
                   && (!inPlaceUse || (targetKnown && scan->foreign.empty()));
        } else if (moving) {
            text = "Move the files";
            enabled = moves && at.foreign.empty();
        } else {
            // The files a switch keeps (the drafter's, say) are no
            // download stopped part way; nor is the model in place but for
            // the side file, just turned on.
            const bool sideFileOnly = installed.sideFileWanted() && installed.hasSideFile()
                                   && !installed.sideFile.complete() && missing <= installed.sideFileBytes();
            const bool resumes = chosen.bytesPartial > 0 || (have > 0 && !otherInPlace && !sideFileOnly);
            text = resumes ? "Resume" : "Download";
            enabled = at.foreign.empty();
        }
        m_modelAction->setText(text);
        m_modelAction->setKind(PushButton::Kind::Accent);
        m_modelAction->setIcon(useFolder || moving ? std::string()
                                                   : std::string(":/nibbler/icons/download.svg"));
        m_modelAction->show();
        // With the model loaded too: the click unloads it first.
        m_modelAction->setEnabled(enabled);
    }

    if (!running && !m_modelError.empty()) {
        m_modelInfo->setSeverity(InfoBar::Severity::Error);
        m_modelInfo->setTitle("The model's files couldn't all be put in place");
        m_modelInfo->setMessage(m_modelError);
        m_modelInfo->setAction("Try again");
        m_modelInfo->show();
    } else if (!running && m_modelCancelled && choosing) {
        m_modelInfo->setSeverity(InfoBar::Severity::Informational);
        m_modelInfo->setTitle("Paused");
        // The button below resumes it: no second one here.
        m_modelInfo->setMessage("What has arrived is kept. The download goes on from there.");
        m_modelInfo->setAction("");
        m_modelInfo->show();
    } else if (!running && installed.modelFolderMissing) {
        // settings.json names a folder that is gone: the configuration,
        // said as it is, with the choice below to make another.
        m_modelInfo->setSeverity(InfoBar::Severity::Warning);
        m_modelInfo->setTitle("The model folder was not found");
        m_modelInfo->setMessage(DisplayText::modelFolderName(current)
                                + " is not there. Connect its drive and open the setup again, or "
                                  "choose below where the model's files are.");
        m_modelInfo->setAction("");
        m_modelInfo->show();
    } else {
        m_modelInfo->hide();
    }
}

void SetupPage::refreshDone()
{
    const std::optional<MemoryPlan>& plan = m_controller->memoryPlan();
    const bool running = m_controller->memoryCheckRunning() || (!plan && m_controller->pcCheckRunning());
    // Without the server's word, the PC check's, where it has something
    // to say.
    const PcCheckItem* windows = findItem(m_controller->pcCheck(), "windowsMemory");
    const bool pcWarns = windows && (windows->status == PcCheckItem::Status::Warning
                                     || windows->status == PcCheckItem::Status::Failed);
    m_memoryAgain->setVisible(!running && (plan || pcWarns));
    // Beside a running server too (servers from 0.4.6 count it as
    // stopped); not while one starts or stops.
    m_memoryAgain->setEnabled(!m_controller->serverActive()
                              || m_controller->status().state == ServerState::Running);

    if (running) {
        m_memoryGlyph->setKind(StatusGlyph::Kind::Pending);
        m_memoryTitle->setText("Checking the memory the model needs");
        m_memoryDetail->setText("Looking at what the model would take of this PC's memory.");
        m_memoryCard->show();
    } else if (plan && plan->ok) {
        m_memoryGlyph->setKind(StatusGlyph::Kind::Success);
        m_memoryTitle->setText("The model fits this PC's memory");
        m_memoryDetail->setText(format(
            "It takes %s of the GPU's %s share and keeps %s of Windows' memory, which has %s free. "
            "Its conversation cache holds %s tokens (%s%s).",
            gb(plan->deviceBytes).c_str(), gb(plan->facts.gpuShareBytes).c_str(), gb(plan->pinnedBytes).c_str(),
            gb(plan->facts.windowsFreeBytes).c_str(), grouped(plan->kvTokens).c_str(),
            gb(plan->kvGib * 1024.0 * 1024.0 * 1024.0).c_str(),
            plan->kvAuto ? ", sized by the server" : ", as set"));
        m_memoryCard->show();
    } else if (plan) {
        m_memoryGlyph->setKind(StatusGlyph::Kind::Error);
        m_memoryTitle->setText("The model won't load with this PC's memory as it is");
        m_memoryDetail->setText(plan->error);
        m_memoryCard->show();
    } else if (pcWarns) {
        m_memoryGlyph->setKind(StatusGlyph::Kind::Warning);
        m_memoryTitle->setText("The model may not load with this PC's memory as it is");
        m_memoryDetail->setText(windows->fix);
        m_memoryCard->show();
    } else {
        m_memoryCard->hide();
    }

    const std::string sixtyFourGb = sixtyFourGbLine();
    m_sixtyFourGb->setText(sixtyFourGb);
    m_sixtyFourGb->setTextRole(m_sixtyFourGbCaution ? TextRole::Caution : TextRole::Secondary);
    m_sixtyFourGb->setVisible(!sixtyFourGb.empty());

    // A verdict against loading unticks "Load the model now", once: the
    // user may still tick it again.
    const int verdict = running ? 0 : plan ? (plan->ok ? 1 : -1) : pcWarns ? -1 : 0;
    if (verdict != m_memoryVerdict) {
        if (verdict < 0)
            m_loadNow->setChecked(false);
        m_memoryVerdict = verdict;
    }
}

bool SetupPage::applySixtyFourGb()
{
    const ServerController::Installation& installed = m_controller->installation();
    if (!PcCheck::sixtyFourGb(m_controller->pcCheck()) || !installed.serverPresent()
        || !m_controller->serverOptions().known)
        return false;
    const ServerMemory::SixtyFourGbChoice choice =
        ServerMemory::sixtyFourGb(installed.settings, m_controller->serverOptions());
    if (choice.own || choice.settings == installed.settings)
        return false;
    m_sixtyFourGbError.clear();
    if (!m_controller->saveSettings(choice.settings, &m_sixtyFourGbError)) {
        if (m_sixtyFourGbError.empty())
            m_sixtyFourGbError = "settings.json could not be written.";
        return false;
    }
    return true;
}

std::string SetupPage::sixtyFourGbLine()
{
    m_sixtyFourGbCaution = false;
    const ServerController::Installation& installed = m_controller->installation();
    if (!PcCheck::sixtyFourGb(m_controller->pcCheck()) || !installed.serverPresent())
        return {};
    // Run on one such PC (issue #4); an older server's graphs took 0.87 GiB
    // more than that start had.
#ifdef _WIN32
    static constexpr const char* kCaveat =
        " Run on one such PC; servers up to 0.4.6 may fail while they build their CUDA graphs. A large Windows "
        "pagefile is advised: 64 GB initial, 96 GB at most.";
#else
    static constexpr const char* kCaveat =
        " Run on one such Windows PC; servers up to 0.4.6 may fail while they build their CUDA graphs.";
#endif
    const ServerOptions& options = m_controller->serverOptions();
    if (!options.known)
        return std::string("64 GB machine: the experimental 64 GB settings are used once the server has said "
                           "which settings it takes.")
            + kCaveat;
    const ServerMemory::SixtyFourGbChoice choice = ServerMemory::sixtyFourGb(installed.settings, options);
    std::string line;
    if (choice.own) {
        line = "64 GB machine: your own settings are kept; Settings > Model > Settings for 64 GB machines fills "
               "in the experimental ones.";
    } else if (!choice.missing.empty()) {
        m_sixtyFourGbCaution = true;
        // "--tables-gpu and --snapshots", "--a, --b and --c".
        std::string flags;
        for (size_t i = 0; i < choice.missing.size(); ++i)
            flags += (i == 0 ? "" : i + 1 == choice.missing.size() ? " and " : ", ") + choice.missing[i];
        line = "64 GB machine: the installed server does not take " + flags
            + " yet, which the experimental 64 GB settings need; a newer server does. The rest of them are used; "
              "you can change them under Settings.";
    } else {
        line = "64 GB machine: the experimental 64 GB settings are used; you can change them under Settings.";
    }
    if (!m_sixtyFourGbError.empty() && !(choice.own || choice.settings == installed.settings)) {
        m_sixtyFourGbCaution = true;
        line = "64 GB machine: the experimental 64 GB settings could not be saved: " + m_sixtyFourGbError;
    }
    return line + kCaveat;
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

void SetupPage::refreshSideFile(bool running)
{
    const ServerController::Installation& installed = m_controller->installation();
    m_sideFileRow->setVisible(installed.hasSideFile());
    if (!installed.hasSideFile())
        return;
    const bool wanted = installed.sideFileWanted();
    if (m_sideFileBox->isChecked() != wanted) {
        m_syncingSideFile = true;
        m_sideFileBox->setChecked(wanted);
        m_syncingSideFile = false;
    }
    // Not while its files are being put in place: the job has its list.
    m_sideFileBox->setEnabled(!running);
    const ModelInstaller::Status& there = installed.sideFile;
    const bool present = there.files > 0 && there.present == there.files;
    if (!m_sideFileError.empty()) {
        m_sideFileDetail->setText(m_sideFileError);
        m_sideFileDetail->setTextRole(TextRole::Critical);
    } else {
        // Off and in effect (an older server with the file there uses it
        // all the same): the warning after it.
        const bool off = m_controller->sideFileOff();
        const std::string line = DisplayText::sideFile(wanted, present, installed.sideFileBytes(),
                                                       m_controller->sideFileSwitchSupported());
        m_sideFileDetail->setText(off ? line + " " + DisplayText::sideFileOffWarning() : line);
        m_sideFileDetail->setTextRole(off ? TextRole::Caution : TextRole::Secondary);
    }
}

void SetupPage::refreshFooter()
{
    const ServerController::Installation& installed = m_controller->installation();
    m_back->setVisible(m_step != PcStep);
    m_back->setEnabled(!m_controller->installing() && !m_modelJobAfterUnload && !m_serverJobAfterUnload);
    m_next->setText(m_step == DoneStep ? "Finish" : "Next");

    bool canGoOn = false;
    switch (m_step) {
    case PcStep:
        canGoOn = !m_controller->pcCheckRunning() && !m_controller->pcCheck().empty()
            && PcCheck::allPassed(m_controller->pcCheck());
        break;
    case ServerStep:
        canGoOn = installed.serverPresent() && !m_controller->serverInstallRunning() && !m_serverJobAfterUnload;
        break;
    case ModelStep:
        // The checkpoint picked is the one in place: with the other one
        // picked, the step is not through until its files are there, or
        // the installed one is picked again. Going on regardless would end
        // the setup with the choice on show not made. The same for the
        // choice of where the files are, opened with "Change".
        canGoOn = installed.modelsComplete() && !m_controller->modelInstallRunning()
            && !m_modelJobAfterUnload && selectedCheckpoint() == installed.checkpoint
            && !m_changing;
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
    useModelFolder(*picked);
}

void SetupPage::useModelFolder(const std::string& folder)
{
    m_sourceFolder = folder;
    m_scan.reset();
    m_source->setSelectedIndex(1);
    m_controller->scanModelSource(m_sourceFolder, selectedCheckpoint());
    refresh();
}

void SetupPage::chooseDownloadFolder()
{
    const std::string now = downloadFolder();
    const std::optional<std::string> picked = FolderDialog::pick(
        m_owner, "Choose where the model's files go",
        m_downloadPicked && !m_downloadPicked->empty() ? *m_downloadPicked : now);
    if (!picked)
        return;
    useDownloadFolder(*picked);
}

void SetupPage::useDownloadFolder(const std::string& folder)
{
    m_downloadPicked = folder;
    m_source->setSelectedIndex(0);
    refresh();
}

std::string SetupPage::downloadFolder() const
{
    const ServerController::Installation& installed = m_controller->installation();
    if (!m_controller->modelFolderSupported() || installed.checkpointDir.empty())
        return {};
    const std::string selected = selectedCheckpoint();
    if (m_downloadPicked)
        return m_downloadPicked->empty() ? std::string()
                                         : m_controller->modelFolderFor(*m_downloadPicked, selected);
    // None picked: the model folder settings.json names, while the model
    // is not all there -- a download begun in it goes on in it -- unless
    // it holds another checkpoint's weights. With a model in place, a
    // download is another checkpoint's or a move, and goes to Nibbler's
    // own folder until the user says otherwise.
    if (!installed.modelFolder.empty() && !installed.modelFolderMissing && !installed.modelsComplete()
        && m_controller->foreignWeights(installed.modelFolder, selected).empty())
        return installed.modelFolder;
    return {};
}

const SetupPage::Destination& SetupPage::destinationFor(const std::string& checkpoint,
                                                        const std::string& folder)
{
    if (!m_destination.known || m_destination.checkpoint != checkpoint
        || m_destination.folder != folder) {
        const ServerController::Installation& installed = m_controller->installation();
        m_destination.known = true;
        m_destination.checkpoint = checkpoint;
        m_destination.folder = folder;
        // Nibbler's own folder, where that is the place in use, is what
        // the installation was looked at with.
        m_destination.status = folder.empty() && installed.modelFolder.empty()
                                   ? installed.modelsFor(checkpoint)
                                   : m_controller->inspectModels(checkpoint, folder);
        m_destination.foreign = m_controller->foreignWeights(folder, checkpoint);
    }
    return m_destination;
}

void SetupPage::startModelJob()
{
    const ServerController::Installation& installed = m_controller->installation();
    const bool useFolder = m_source->selectedIndex() == 1;
    if (useFolder && m_sourceFolder.empty())
        return;
    // A folder's files used where they are: the folder in it that holds
    // them, which the look through it names.
    const bool folders = m_controller->modelFolderSupported() && !installed.checkpointDir.empty();
    const bool inPlaceUse = useFolder && folders && !m_copyInto->isChecked();
    if (inPlaceUse && (!m_scan || m_scan->modelFolder.empty() || !m_scan->foreign.empty()))
        return;
    m_modelError.clear();
    m_modelCancelled = false;
    if (m_controller->serverActive()) {
        // Windows does not let a running server's model files be
        // replaced: the model is unloaded first, and the job starts when
        // the server has stopped (statusChanged).
        m_modelJobAfterUnload = true;
        m_controller->stop();
        refresh();
        return;
    }
    m_modelPhase->setText("Looking at the model's files");
    m_modelProgress->setIndeterminate(true);
    m_modelDetail->setText({});
    m_modelFile->setText({});
    // Where the checkpoint's files are to be: the folder found, the place
    // the download goes to, or -- copied from a folder -- Nibbler's own.
    const std::string target = !useFolder ? downloadFolder()
                             : inPlaceUse ? m_scan->modelFolder
                                          : std::string();
    if (!m_controller->installModels(useFolder ? m_sourceFolder : std::string(),
                                     selectedCheckpoint(), target))
        m_modelError = "The model's files could not be changed now. Try again in a moment.";
    refresh();
}

} // namespace nibbler
