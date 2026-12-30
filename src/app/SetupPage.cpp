#include "SetupPage.h"

#include "DisplayText.h"
#include "MemoryPreview.h"
#include "ModelCards.h"
#include "PageKit.h"
#include "ServerController.h"
#include "core/settings/ServerAppSettings.h"
#include "core/utils/Paths.h"
#include "platform/FolderDialog.h"
#include "theme/PlatformStyle.h"
#include "ui/Layout.h"
#include "widgets/Card.h"
#include "widgets/CheckBox.h"
#include "widgets/ComboBox.h"
#include "widgets/InfoBar.h"
#include "widgets/Label.h"
#include "widgets/ProgressBar.h"
#include "widgets/ProgressRing.h"
#include "widgets/PushButton.h"
#include "widgets/ScrollArea.h"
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
    { "Let's check this PC", "Nibbler runs AI models on this PC's GPU. This is what it needs." },
    { "Install the server", "It runs the models and answers requests on this PC." },
    { "Get a model",
      "Download one, or use a folder that has its files. More can be added at any time." },
    { "You're all set",
      "Nibbler lives in the notification area, by the clock. Click its icon to load a model and to see how "
      "fast it works." },
};

#ifdef _WIN32
constexpr const char* kPackagePattern = "*.zip";
#else
constexpr const char* kPackagePattern = "*.tar.gz";
#endif

StatusGlyph::Kind glyphFor(PcCheckItem::Status status)
{
    switch (status) {
    case PcCheckItem::Status::Ok: return StatusGlyph::Kind::Success;
    case PcCheckItem::Status::Failed: return StatusGlyph::Kind::Error;
    case PcCheckItem::Status::Unknown:
    case PcCheckItem::Status::Warning: return StatusGlyph::Kind::Warning;
    }
    return StatusGlyph::Kind::None;
}

// A card's row: a mark (where one is asked for), a title with a line under
// it, and the row itself for what comes at the right.
Widget* textRow(Card* card, StatusGlyph** glyph, Label** title, Label** detail)
{
    Widget* row = PageKit::row(card, 12);
    if (glyph) {
        *glyph = new StatusGlyph(row);
        row->layout()->addWidget(*glyph, 0, AlignVCenter);
    }
    Widget* text = PageKit::column(row, 2);
    *title = PageKit::label(text, "", TextStyle::BodyStrong, TextRole::Primary, true);
    *detail = PageKit::label(text, "", TextStyle::Caption, TextRole::Secondary, true);
    text->layout()->addWidget(*title);
    text->layout()->addWidget(*detail);
    row->layout()->addWidget(text, 1, AlignVCenter);
    card->contentLayout()->addWidget(row);
    return row;
}

} // namespace

SetupPage::SetupPage(ServerController* controller, ServerAppSettings* settings, Window* owner, Widget* parent)
    : Widget(parent)
    , m_controller(controller)
    , m_settings(settings)
    , m_owner(owner)
{
    auto* layout = new VBoxLayout(this);
    layout->setContentsMargins(kSideMargin, 28, kSideMargin, 24);
    layout->setSpacing(0);

    m_steps = new StepIndicator({ "This PC", "Server", "Models", "Done" }, this);
    layout->addWidget(m_steps);
    layout->addWidget(PageKit::space(this, 0, 32));
    m_title = PageKit::label(this, "", TextStyle::Title);
    layout->addWidget(m_title);
    layout->addWidget(PageKit::space(this, 0, 8));
    m_subtitle = PageKit::label(this, "", TextStyle::Body, TextRole::Secondary, true);
    layout->addWidget(m_subtitle);
    layout->addWidget(PageKit::space(this, 0, 24));

    // Several models' cards are taller than the window: the step scrolls
    // then, its heading and the buttons at the foot stay.
    m_scroll = new ScrollArea(this);
    Widget* content = PageKit::column(nullptr, 0);
    m_scroll->setContent(content);
    layout->addWidget(m_scroll, 1);
    for (Widget*& page : m_pages) {
        page = PageKit::column(content, 12);
        content->layout()->addWidget(page, 1);
    }
    buildPcStep(m_pages[PcStep]);
    buildServerStep(m_pages[ServerStep]);
    buildModelStep(m_pages[ModelStep]);
    buildDoneStep(m_pages[DoneStep]);

    layout->addWidget(new Separator(this));
    layout->addWidget(PageKit::space(this, 0, 20));
    Widget* footer = PageKit::row(this, 8);
    m_cancel = new PushButton("Cancel", PushButton::Kind::Standard, footer);
    footer->layout()->addWidget(m_cancel);
    m_again = new PushButton("Check again", PushButton::Kind::Standard, footer);
    footer->layout()->addWidget(m_again);
    m_waiting = PageKit::label(footer, "", TextStyle::Caption, TextRole::Secondary, true);
    m_waiting->setAlignment(AlignRight | AlignVCenter);
    footer->layout()->addWidget(m_waiting, 1, AlignVCenter);
    m_back = new PushButton("Back", PushButton::Kind::Standard, footer);
    m_back->setDialogButton(true);
    footer->layout()->addWidget(m_back);
    m_next = new PushButton("Next", PushButton::Kind::Accent, footer);
    m_next->setDialogButton(true);
    footer->layout()->addWidget(m_next);
    layout->addWidget(footer);

    m_cancel->clicked.connect(this, [this] { cancel(); });
    m_back->clicked.connect(this, [this] { back(); });
    m_next->clicked.connect(this, [this] { next(); });
    m_again->clicked.connect(this, [this] { m_controller->checkPc(); });

    m_controller->pcChecked.connect(this, [this] { refresh(); });
    m_controller->changed.connect(this, [this] { refresh(); });
    m_controller->plansChanged.connect(this, [this] { refresh(); });
    m_controller->releaseChanged.connect(this, [this] { refresh(); });
    m_controller->statusChanged.connect(this, [this](const ServerStatus&) { refresh(); });
    m_controller->modelInstallFinished.connect(this, [this](const ModelInstallResult&) { refresh(); });
    m_controller->serverInstallProgress.connect(this, [this](const PackageProgress& progress) {
        m_package = progress;
        refresh();
    });
    m_controller->serverInstallFinished.connect(this, [this](const PackageResult& result) {
        m_serverError = result.ok || result.cancelled ? std::string() : result.error;
        m_package = {};
        refresh();
    });
    showStep(PcStep);
}

void SetupPage::resizeEvent(const Size& oldSize, const Size& newSize)
{
    Widget::resizeEvent(oldSize, newSize);
    const int side = std::max(kSideMargin, (newSize.width - kReadableWidth) / 2);
    layout()->setContentsMargins(side, 28, side, 24);
    updateGeometry();
}

// ---------------------------------------------------------------------
// The steps' pages
// ---------------------------------------------------------------------

void SetupPage::buildPcStep(Widget* page)
{
    m_checking = PageKit::row(page, 12);
    m_checking->layout()->addWidget(new ProgressRing(20, m_checking), 0, AlignVCenter);
    m_checking->layout()->addWidget(PageKit::label(m_checking, "Checking this PC", TextStyle::Body, TextRole::Secondary),
                                    1, AlignVCenter);
    page->layout()->addWidget(m_checking);
    m_checkCard = new Card(page);
    m_checkList = PageKit::column(m_checkCard, 10);
    m_checkCard->contentLayout()->addWidget(m_checkList);
    page->layout()->addWidget(m_checkCard);
    m_pcInfo = new InfoBar(InfoBar::Severity::Error, "This PC can't run the models yet",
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
    auto* where = new Card(page);
    Label* title = nullptr;
    Widget* row = textRow(where, nullptr, &title, &m_folder);
    title->setText("Install location");
    m_changeFolder = new PushButton("Change", PushButton::Kind::Standard, row);
    m_changeFolder->setIcon(":/nibbler/icons/folder.svg");
    row->layout()->addWidget(m_changeFolder, 0, AlignVCenter);
    page->layout()->addWidget(where);

    auto* server = new Card(page);
    row = textRow(server, &m_serverGlyph, &m_serverTitle, &m_serverDetail);
    m_serverFile = new PushButton("From a file", PushButton::Kind::Standard, row);
    m_serverFile->setIcon(":/nibbler/icons/open.svg");
    row->layout()->addWidget(m_serverFile, 0, AlignVCenter);
    m_serverAction = new PushButton("Install", PushButton::Kind::Accent, row);
    row->layout()->addWidget(m_serverAction, 0, AlignVCenter);
    m_serverProgress = new ProgressBar(server);
    server->contentLayout()->addWidget(m_serverProgress);
    page->layout()->addWidget(server);
    m_serverInfo = new InfoBar(page);
    page->layout()->addWidget(m_serverInfo);
    page->layout()->addWidget(PageKit::stretch(page), 1);

    m_changeFolder->clicked.connect(this, [this] {
        if (const auto picked = FolderDialog::pick(m_owner, "Choose where the server goes",
                                                   Paths::parentDir(m_controller->installFolder())))
            useInstallFolder(*picked);
    });
    m_serverFile->clicked.connect(this, [this] {
        if (const auto picked = FolderDialog::pickFile(m_owner, "Choose the server's package", "", "Server package",
                                                       kPackagePattern))
            installFrom(*picked);
    });
    m_serverAction->clicked.connect(this, [this] {
        m_serverError.clear();
        if (m_controller->serverInstallRunning())
            m_controller->cancelServerInstall();
        else if (m_controller->release())
            m_controller->installServer();
        else
            m_controller->fetchRelease();
        refresh();
    });
}

void SetupPage::buildModelStep(Widget* page)
{
    m_models = new ModelCards(m_controller, m_owner, true, page);
    page->layout()->addWidget(m_models);
    page->layout()->addWidget(PageKit::stretch(page), 1);
}

void SetupPage::buildDoneStep(Widget* page)
{
    auto* card = new Card(page);
    Widget* row = PageKit::row(card, 16);
    row->layout()->addWidget(new AppMark(48, row), 0, AlignVCenter);
    Widget* text = PageKit::column(row, 4);
    text->layout()->addWidget(PageKit::label(text, "Nibbler is ready", TextStyle::Subtitle));
    text->layout()->addWidget(PageKit::label(text, "Programs on this PC reach it like any OpenAI-compatible server.",
                                             TextStyle::Body, TextRole::Secondary, true));
    row->layout()->addWidget(text, 1, AlignVCenter);
    card->contentLayout()->addWidget(row);
    page->layout()->addWidget(card);

    m_firstCard = new Card(page);
    Label* title = nullptr;
    Label* detail = nullptr;
    row = textRow(m_firstCard, nullptr, &title, &detail);
    title->setText("Default model");
    detail->setText("Loads first, and answers requests that name no model.");
    m_first = new ComboBox(row);
    row->layout()->addWidget(m_first, 0, AlignVCenter);
    page->layout()->addWidget(m_firstCard);
    m_first->activated.connect(this, [this](int index) {
        if (index < 0 || index >= static_cast<int>(m_firstNames.size()))
            return;
        ServerSettings settings = m_controller->settings();
        settings.defaultModel = m_firstNames[static_cast<size_t>(index)];
        m_controller->saveSettings(std::move(settings));
        refresh();
    });

    m_memoryCard = new Card(page);
    textRow(m_memoryCard, &m_memoryGlyph, &m_memoryTitle, &m_memoryDetail);
    page->layout()->addWidget(m_memoryCard);

    m_loadNow = new CheckBox("Load the model now", page);
    m_loadNow->setChecked(true);
    page->layout()->addWidget(m_loadNow);
    m_loadOnStart = new CheckBox("Start the server whenever Nibbler starts", page);
    page->layout()->addWidget(m_loadOnStart);
    page->layout()->addWidget(PageKit::stretch(page), 1);
    m_loadOnStart->toggled.connect(this, [this](bool on) {
        if (m_settings)
            m_settings->setStartOnLaunch(on);
    });
}

// ---------------------------------------------------------------------
// From step to step
// ---------------------------------------------------------------------

void SetupPage::restart()
{
    m_serverError.clear();
    m_controller->reinspect();
    showStep(PcStep);
    // Said here too: at the first start the window is not up yet.
    m_controller->checkPc();
}

void SetupPage::showStep(Step step)
{
    m_step = step;
    m_steps->setCurrentIndex(step);
    m_title->setText(kStepText[step].title);
    m_subtitle->setText(kStepText[step].subtitle);
    for (int i = 0; i < StepCount; ++i)
        m_pages[i]->setVisible(i == step);
    if (step == PcStep && isVisible())
        m_controller->checkPc();
    if (step == ServerStep && !m_controller->releaseChecked())
        m_controller->fetchRelease();
    if (step == ModelStep)
        m_controller->refreshKernelList();
    if (step == DoneStep && m_settings)
        m_loadOnStart->setChecked(m_settings->startOnLaunch());
    refresh();
    m_scroll->setScrollPosition(0);
}

std::string SetupPage::waitingText() const
{
    switch (m_step) {
    case PcStep:
        if (m_controller->pcCheckRunning() || !m_controller->pcFacts())
            return "Checking this PC";
        return PcCheck::allPassed(m_controller->pcCheck()) ? std::string() : "Fix what is marked first";
    case ServerStep:
        if (m_controller->serverInstallRunning())
            return "Installing the server";
        if (!m_controller->installed().present)
            return "Install the server first";
        if (!m_controller->settingsError().empty() || !m_controller->kernelsError().empty())
            return "The server cannot be used as it is";
        return m_controller->kernelsReading() ? "Looking at what the server can run" : std::string();
    case ModelStep:
        if (m_controller->modelInstallRunning())
            return "The model is on its way";
        if (m_controller->installing())
            return "The models are changing";
        if (m_controller->takingOver())
            return "Looking at the models' files";
        return m_controller->ready() ? std::string() : "Add a model first";
    case DoneStep:
    case StepCount: break;
    }
    return {};
}

void SetupPage::next()
{
    if (!canGoOn())
        return;
    if (m_step == DoneStep) {
        finished.emit(m_loadNow->isChecked());
        return;
    }
    if (m_step == ModelStep && m_settings) {
        m_settings->setSetupDone(true);
        progressKept.emit();
    }
    showStep(static_cast<Step>(m_step + 1));
}

void SetupPage::back()
{
    if (m_step != PcStep && !m_controller->installing())
        showStep(static_cast<Step>(m_step - 1));
}

bool SetupPage::canCancel() const
{
    return m_settings && m_settings->setupDone() && !m_controller->installing();
}

void SetupPage::cancel()
{
    if (canCancel())
        cancelled.emit();
}

void SetupPage::useInstallFolder(const std::string& picked)
{
    m_serverError.clear();
    m_controller->setInstallFolder(ServerController::installFolderFor(picked));
    refresh();
}

void SetupPage::installFrom(const std::string& file)
{
    m_serverError.clear();
    m_controller->installServer(file);
    refresh();
}

// ---------------------------------------------------------------------
// How it stands
// ---------------------------------------------------------------------

void SetupPage::refresh()
{
    switch (m_step) {
    case PcStep: refreshPc(); break;
    case ServerStep: refreshServer(); break;
    case ModelStep:
    case StepCount: break;
    case DoneStep: refreshDone(); break;
    }
    m_cancel->setVisible(m_settings && m_settings->setupDone());
    m_cancel->setEnabled(canCancel());
    m_again->setVisible(m_step == PcStep);
    m_again->setEnabled(!m_controller->pcCheckRunning());
    m_back->setVisible(m_step != PcStep);
    m_back->setEnabled(!m_controller->installing());
    m_next->setText(m_step == DoneStep ? "Finish" : "Next");
    const std::string waiting = waitingText();
    m_next->setEnabled(waiting.empty());
    m_waiting->setText(waiting);
    updateGeometry();
}

void SetupPage::refreshPc()
{
    const bool running = m_controller->pcCheckRunning();
    const std::vector<PcCheckItem> items = m_controller->pcCheck();
    const bool failed = !PcCheck::allPassed(items);
    m_checking->setVisible(running);
    m_checkCard->setVisible(!items.empty());
    for (size_t i = 0; i < items.size(); ++i) {
        CheckRow& row = checkRow(i);
        const PcCheckItem& item = items[i];
        const bool warns = item.status == PcCheckItem::Status::Warning;
        row.row->show();
        row.glyph->setKind(running ? StatusGlyph::Kind::Pending : glyphFor(item.status));
        row.name->setText(item.name);
        row.value->setText(item.value);
        row.value->setVisible(!item.value.empty());
        row.fix->setText(item.fix);
        row.fix->setTextRole(warns ? TextRole::Caution : TextRole::Critical);
        row.fix->setVisible(!item.fix.empty());
    }
    for (size_t i = items.size(); i < m_checkRows.size(); ++i)
        m_checkRows[i].row->hide();
    m_pcInfo->setVisible(!running && !items.empty() && failed);
}

void SetupPage::refreshServer()
{
    const bool installing = m_controller->serverInstallRunning();
    const bool fetching = m_controller->releaseFetching();
    const std::optional<ServerReleaseInfo>& release = m_controller->release();
    const InstalledServer& installed = m_controller->installed();
    const bool update = m_controller->updateAvailable();

    m_folder->setText(Paths::toNative(m_controller->installFolder()));
    m_changeFolder->setEnabled(!m_controller->installing() && !m_controller->serverActive());
    m_serverFile->setVisible(!installing);
    m_serverFile->setEnabled(!m_controller->installing());
    m_serverProgress->setVisible(installing);
    m_serverAction->setIcon(IconSpec {});
    const auto show = [this](StatusGlyph::Kind glyph, const std::string& title, const std::string& detail,
                             const char* action, bool accent) {
        m_serverGlyph->setKind(glyph);
        m_serverTitle->setText(title);
        m_serverDetail->setText(detail);
        m_serverAction->setText(action);
        m_serverAction->setKind(accent ? PushButton::Kind::Accent : PushButton::Kind::Standard);
        m_serverAction->setVisible(*action != '\0');
        m_serverAction->setEnabled(m_controller->serverInstallRunning() || !m_controller->installing());
    };
    const std::string size = release ? DisplayText::bytes(release->packageSize) + " from GitHub" : std::string();
    if (installing) {
        const double fraction = DisplayText::packageFraction(m_package);
        m_serverProgress->setIndeterminate(fraction < 0);
        if (fraction >= 0)
            m_serverProgress->setValue(fraction);
        show(StatusGlyph::Kind::Pending, DisplayText::packagePhase(m_package), DisplayText::packageDetail(m_package),
             "Cancel", false);
    } else if (installed.present) {
        show(StatusGlyph::Kind::Success,
             installed.version.empty() ? std::string("The server is installed")
                                       : "Server " + installed.version + " is installed",
             fetching  ? std::string("Looking for updates")
             : update  ? "Version " + release->version + " is out, " + size + "."
             : release ? std::string("This is the newest version.")
                       : std::string("No newer version was found."),
             update ? "Update" : release ? "Install again" : "", update);
    } else if (fetching) {
        show(StatusGlyph::Kind::Pending, "Looking for the latest release", "On GitHub", "", false);
    } else if (release) {
        show(StatusGlyph::Kind::Info, "Server " + release->version,
             installed.earlier ? size + ". Replaces the earlier Nibbler here; its models and settings stay." : size,
             installed.earlier ? "Update" : "Install", true);
        m_serverAction->setIcon(":/nibbler/icons/download.svg");
    } else {
        show(StatusGlyph::Kind::Info, "No release found",
             "Try again later, or install a package you have: From a file.", "Try again", false);
    }

    const std::string& problem = !m_serverError.empty()                 ? m_serverError
                               : !m_controller->settingsError().empty() ? m_controller->settingsError()
                                                                        : m_controller->kernelsError();
    if (!installing && installed.present && m_serverError.empty() && !problem.empty()) {
        m_serverInfo->setSeverity(InfoBar::Severity::Error);
        m_serverInfo->setTitle("The server cannot be used as it is");
        m_serverInfo->setMessage(problem);
        m_serverInfo->show();
    } else if (!installing && !m_serverError.empty()) {
        m_serverInfo->setSeverity(InfoBar::Severity::Error);
        m_serverInfo->setTitle("The server could not be installed");
        m_serverInfo->setMessage(m_serverError);
        m_serverInfo->show();
    } else if (!installing && !fetching && !release && m_controller->releaseChecked() && !installed.present) {
        m_serverInfo->setSeverity(InfoBar::Severity::Informational);
        m_serverInfo->setTitle("GitHub");
        m_serverInfo->setMessage(m_controller->releaseError());
        m_serverInfo->show();
    } else {
        m_serverInfo->hide();
    }
}

void SetupPage::refreshDone()
{
    const ServerSettings& settings = m_controller->settings();
    m_firstNames.clear();
    std::vector<std::string> titles;
    for (const ModelEntry& entry : settings.models) {
        m_firstNames.push_back(entry.name);
        titles.push_back(m_controller->modelTitle(entry.name));
    }
    if (titles != m_first->items())
        m_first->setItems(titles);
    const auto at = std::find(m_firstNames.begin(), m_firstNames.end(), settings.defaultName());
    m_first->setCurrentIndex(at == m_firstNames.end() ? -1 : static_cast<int>(at - m_firstNames.begin()));
    m_firstCard->setVisible(titles.size() > 1);

    const ModelPlan* plan = m_controller->plan(settings.defaultName());
    m_memoryCard->setVisible(plan != nullptr);
    if (!plan)
        return;
    const ModelEntry* first = settings.model(settings.defaultName());
    const MemoryFacts facts = m_controller->memoryFor(first ? first->kernel : std::string());
    const MemoryPicture picture = MemoryView::picture(*plan, facts);
    const bool fits = plan->error.empty() && picture.fits;
    m_memoryGlyph->setKind(fits ? StatusGlyph::Kind::Success : StatusGlyph::Kind::Warning);
    m_memoryTitle->setText(plan->error.empty() ? picture.verdict : std::string("The model cannot be loaded as it is"));
    const std::string need = "It takes " + MemoryView::needText(*plan, facts) + ".";
    m_memoryDetail->setText(!plan->error.empty()     ? plan->error
                            : picture.detail.empty() ? need
                                                     : picture.detail + " " + need);
}

std::string SetupPage::serverText() const
{
    return m_serverTitle->text() + "\n" + m_serverDetail->text();
}

std::string SetupPage::memoryText() const
{
    return m_memoryCard->isHidden() ? std::string() : m_memoryTitle->text() + "\n" + m_memoryDetail->text();
}

} // namespace nibbler
