#include "SetupPage.h"

#include "CascadeSetupCards.h"
#include "DisplayText.h"
#include "MistralSetupCards.h"
#include "PageKit.h"
#include "ServerController.h"
#include "core/Timer.h"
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

// The text keeps a readable width; the room either side takes the rest.
int sideMargin(int width)
{
    return std::max(kSideMargin, (width - kReadableWidth) / 2);
}

struct StepText {
    const char* title;
    const char* subtitle;
};

// With the Qwen server alone, as the setup always said it.
const StepText kStepText[SetupPage::StepCount] = {
    { "Choose your models",
      "Nibbler runs AI models on this PC's NVIDIA graphics. Pick one or more: one runs at a time, and you "
      "can switch between them whenever you like." },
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

// With Mistral 5 Nano or Nemotron Cascade-3 alone, and with several, where
// they say otherwise.
const StepText kMistralText[SetupPage::StepCount] = {
    kStepText[SetupPage::ChooseStep],
    { "Let's check this PC",
      "Nibbler runs its models on this PC's NVIDIA graphics. This is what they need." },
    { "Install the Mistral 5 Nano server",
      "The server runs Mistral 5 Nano and answers requests on this PC. Install its latest release, or use "
      "a server folder you already have." },
    { "Get the model",
      "Mistral 5 Nano's files are large. Download them, or use files you already have: they are used "
      "where they are, never copied." },
    kStepText[SetupPage::DoneStep],
};
// On x64 its first step says what the model is, as there is none to choose.
const StepText kCascadeText[SetupPage::StepCount] = {
    kStepText[SetupPage::ChooseStep],
    Machine::kX64 ? StepText { "Let's check this PC",
                               "Nibbler runs Nemotron Cascade-3 (a preview), NVIDIA's 30B model with 3B active, on this "
                               "laptop's NVIDIA graphics and its processor. This is what it needs." }
                  : kMistralText[SetupPage::PcStep],
    { "Install the Nemotron Cascade-3 server",
      "The server runs Nemotron Cascade-3 and answers requests on this PC. Install its latest release, or use "
      "a server folder you already have." },
    { "Get the model",
      "Nemotron Cascade-3's files are large. Download them, or use files you already have: they are used "
      "where they are, never copied." },
    kStepText[SetupPage::DoneStep],
};
const StepText kSeveralText[SetupPage::StepCount] = {
    kStepText[SetupPage::ChooseStep],
    kMistralText[SetupPage::PcStep],
    { "Install the servers",
      "Each model has its own server, which runs it and answers requests on this PC. One runs at a time." },
    { "Get the models",
      "The models' files are large. Download them, or use files you already have. A second download waits "
      "for the first and then starts by itself." },
    kStepText[SetupPage::DoneStep],
};

constexpr const char* kQwenLine =
    "A 35B coding model: new code at about 250 tokens a second. About 45 GB to download.";
constexpr const char* kMistralLine =
    "Mistral's 95B model with 7B active: new code at about 100 tokens a second. About 63 GB to download, "
    "and it needs a 64 GB GPU share.";
// The same, for one already there: nothing to download, its steps done.
constexpr const char* kQwenThere = "A 35B coding model. Already set up: its steps show it as done.";
constexpr const char* kMistralThere = "Mistral's 95B model with 7B active. Already set up: its steps show it as done.";
constexpr const char* kCascadeLine =
    "NVIDIA's 30B model with 3B active, a preview: new code at about 140 tokens a second. About 21 GB to download, "
    "and it needs about 20 GB of the GPU's memory.";
constexpr const char* kCascadeThere =
    "NVIDIA's 30B model with 3B active, a preview. Already set up: its steps show it as done.";

// Nemotron Cascade-3 on the Done step, by the machine: a share of the one
// memory on Arm; on x64 the GPU's own, and the PC's for the rest of it.
struct CascadeMemoryText {
    const char* ready;
    const char* unknown;
    // After the size of the GPU's memory.
    const char* share;
};
constexpr CascadeMemoryText kCascadeMemory = Machine::kX64
    ? CascadeMemoryText { "Nemotron Cascade-3's server and model are in place. Loading it takes about 10 seconds "
                          "and uses nearly all of the graphics memory and about 13 GB of the PC's own until it is "
                          "unloaded.",
                          "Nemotron Cascade-3 takes nearly all of the GPU's memory and about 13 GB of the PC's", "" }
    : CascadeMemoryText { "Nemotron Cascade-3's server and model are in place. Loading it takes about 10 seconds "
                          "and uses about 20 GB of graphics memory until it is unloaded.",
                          "Nemotron Cascade-3 takes about 20 GB of the GPU's share", " share" };

// A model to tick on the Choose step: a card with its name by the check
// box, what it is under the name, and "Installed" at the right where it
// is there. A click anywhere on the card ticks it, as on the box.
class ChoiceCard : public Card
{
public:
    ChoiceCard(const std::string& name, const std::string& line, Widget* parent)
        : Card(parent)
    {
        const ControlStyle style = controlStyle();
        const int indent = style.checkBoxSize + style.toggleTextGap;
        Widget* head = PageKit::row(this, 8);
        box = new CheckBox(name, head);
        head->layout()->addWidget(box, 0, AlignVCenter);
        head->layout()->addWidget(PageKit::stretch(head), 1);
        badge = PageKit::label(head, "Installed", TextStyle::Caption, TextRole::Success);
        badge->setAttributeTransparentForMouse(true);
        head->layout()->addWidget(badge, 0, AlignVCenter);
        contentLayout()->addWidget(head);
        Widget* body = PageKit::column(this, 0);
        body->layout()->setContentsMargins(indent, 0, 0, 0);
        body->setAttributeTransparentForMouse(true);
        text = PageKit::label(body, line, TextStyle::Caption, TextRole::Secondary, true);
        text->setAttributeTransparentForMouse(true);
        body->layout()->addWidget(text);
        contentLayout()->addWidget(body);
    }

    CheckBox* box = nullptr;
    Label* badge = nullptr;
    Label* text = nullptr;

protected:
    void mousePressEvent(MouseEvent& e) override { e.accept(); }
    void mouseReleaseEvent(MouseEvent& e) override
    {
        e.accept();
        if (e.button == MouseButton::Left && rect().contains(e.pos) && box->isEnabled())
            box->setChecked(!box->isChecked());
    }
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

// The steps across the top, from kFirstStep on: one model's, or several
// models'.
std::vector<std::string> fromFirst(std::vector<std::string> steps)
{
    steps.erase(steps.begin(), steps.begin() + SetupPage::kFirstStep);
    return steps;
}
const std::vector<std::string>& oneModelSteps()
{
    static const std::vector<std::string> steps =
        fromFirst({ "Choose models", "This PC", "Server", "Model", "Done" });
    return steps;
}
const std::vector<std::string>& severalModelsSteps()
{
    static const std::vector<std::string> steps =
        fromFirst({ "Choose models", "This PC", "Servers", "Models", "Done" });
    return steps;
}

// A model's name over its group of cards, where several are ticked.
Label* groupHeading(Widget* parent, ServerKind kind)
{
    return PageKit::label(parent, ServerKinds::modelName(kind), TextStyle::BodyStrong);
}

// A kind's place in the Done step's choice of the active model.
int indexOf(ServerKind kind)
{
    return static_cast<int>(ServerKinds::indexOf(kind));
}

} // namespace

SetupPage::SetupPage(ServerController* controller, ServerAppSettings* settings, Window* owner,
                     Widget* parent)
    : Widget(parent)
    , m_controller(controller)
    , m_settings(settings)
    , m_owner(owner)
    , m_mistral(std::make_unique<MistralSetupCards>(controller, settings, owner))
    , m_cascade(std::make_unique<CascadeSetupCards>(controller, owner))
    , m_checkpoint(std::make_unique<RadioGroup>())
    , m_source(std::make_unique<RadioGroup>())
    , m_active(std::make_unique<RadioGroup>())
{
    auto* layout = new VBoxLayout(this);
    layout->setContentsMargins(kSideMargin, 28, kSideMargin, 24);
    layout->setSpacing(0);

    m_steps = new StepIndicator(oneModelSteps(), this);
    layout->addWidget(m_steps);
    layout->addWidget(PageKit::space(this, 0, 32));

    m_title = PageKit::label(this, "", TextStyle::Title);
    layout->addWidget(m_title);
    layout->addWidget(PageKit::space(this, 0, 8));
    m_subtitle = PageKit::label(this, "", TextStyle::Body, TextRole::Secondary, /*wrap=*/true);
    layout->addWidget(m_subtitle);
    layout->addWidget(PageKit::space(this, 0, 24));

    // Three models' cards are taller than the window: the step scrolls
    // then, its heading and the buttons at the foot stay.
    m_stepArea = new ScrollArea(this);
    m_stepContent = PageKit::column(nullptr, 0);
    m_stepArea->setContent(m_stepContent);
    layout->addWidget(m_stepArea, 1);
    for (int i = 0; i < StepCount; ++i) {
        m_pages[i] = PageKit::column(m_stepContent, 12);
        m_stepContent->layout()->addWidget(m_pages[i], 1);
    }
    buildChooseStep(m_pages[ChooseStep]);
    buildPcStep(m_pages[PcStep]);
    buildServerStep(m_pages[ServerStep]);
    buildModelStep(m_pages[ModelStep]);
    buildDoneStep(m_pages[DoneStep]);

    layout->addWidget(new Separator(this));
    layout->addWidget(PageKit::space(this, 0, 20));
    Widget* footer = PageKit::row(this, 8);
    m_cancel = new PushButton("Cancel", PushButton::Kind::Standard, footer);
    footer->layout()->addWidget(m_cancel);
    m_aside = new PushButton("", PushButton::Kind::Standard, footer);
    footer->layout()->addWidget(m_aside);
    // What Next waits for, right beside it.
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
    m_mistral->changed.connect(this, [this] { refresh(); });
    m_cascade->changed.connect(this, [this] { refresh(); });
    m_aside->clicked.connect(this, [this] {
        if (m_step == PcStep)
            m_controller->checkPc(cascadeOnly());
    });

    m_controller->pcChecked.connect(this, [this] {
        applySixtyFourGb();
        // One under way for other models as the step came up: the step's
        // own after it.
        if (m_step == PcStep)
            checkPc();
        refresh();
    });
    m_controller->memoryChecked.connect(this, [this] { refresh(); });
    // The server's options arrive a moment after it is installed: only
    // then does it say whether it has the dry run, and which of the
    // settings for 64 GB it takes.
    m_controller->serverOptionsChanged.connect(this, [this] {
        const bool applied = applySixtyFourGb();
        if (m_step == DoneStep && qwenInstallation() && (applied || !m_controller->memoryPlan()))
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
        endServerJob(result.ok);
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
        // Files of the model folder left as they were: named, with the way
        // to replace them. A cancelled job tells nothing new of them.
        if (!result.cancelled) {
            m_differing = result.ok ? std::vector<std::string>() : result.differing;
            m_differingFolder = m_differing.empty() ? std::string() : m_jobTarget;
            m_otherFailures = static_cast<int>(result.failed.size() - result.differing.size());
        }
        // In place now: the choice follows the installation again, and
        // what was picked for the job is done with.
        if (result.ok) {
            m_checkpointId.clear();
            m_changing = false;
            m_downloadPicked.reset();
            m_sourceFolder.clear();
            m_scan.reset();
            forgetDiffering();
        }
        refresh();
    });
    // The other servers' jobs: the Qwen model's job that waited for one
    // starts once it ends.
    const auto afterOtherJob = [this] { Timer::singleShot(0, this, [this] { runQueuedModelJob(); }); };
    m_controller->mistralModelFinished.connect(this, [afterOtherJob](const ModelInstallResult&) {
        afterOtherJob();
    });
    m_controller->mistralInstallFinished.connect(this, [this, afterOtherJob](const PackageResult& result) {
        afterOtherJob();
        endServerJob(result.ok);
    });
    m_controller->cascadeModelFinished.connect(this, [afterOtherJob](const ModelInstallResult&) {
        afterOtherJob();
    });
    m_controller->cascadeInstallFinished.connect(this, [this, afterOtherJob](const PackageResult& result) {
        afterOtherJob();
        endServerJob(result.ok);
    });
    m_controller->mistralTrunk4Finished.connect(this, [afterOtherJob](const ModelInstallResult&) {
        afterOtherJob();
    });
    m_controller->cascadeDraftFinished.connect(this, [afterOtherJob](const ModelInstallResult&) {
        afterOtherJob();
    });

    restart();
}

SetupPage::~SetupPage() = default;

void SetupPage::resizeEvent(const Size& oldSize, const Size& newSize)
{
    Widget::resizeEvent(oldSize, newSize);
    const int side = sideMargin(newSize.width);
    layout()->setContentsMargins(side, 28, side, 24);
    updateGeometry();
}

int SetupPage::heightForWidth(int width) const
{
    return Widget::heightForWidth(width) - m_stepArea->effectiveSizeHint().height
         + m_stepContent->heightForWidth(width - 2 * sideMargin(width));
}

// ---------------------------------------------------------------------
// The steps
// ---------------------------------------------------------------------

void SetupPage::buildChooseStep(Widget* page)
{
    const auto choice = [this, page](ServerKind kind, const char* line, const char* there) {
        if (!ServerKinds::has(kind))
            return Choice();
        auto* card = new ChoiceCard(ServerKinds::modelName(kind), line, page);
        page->layout()->addWidget(card);
        card->box->toggled.connect(this, [this](bool) { refresh(); });
        return Choice{ card, card->box, card->badge, card->text, line, there };
    };
    m_qwenChoice = choice(ServerKind::Qwen, kQwenLine, kQwenThere);
    m_mistralChoice = choice(ServerKind::Mistral, kMistralLine, kMistralThere);
    m_cascadeChoice = choice(ServerKind::Cascade, kCascadeLine, kCascadeThere);
    m_choiceNote = PageKit::label(page, "", TextStyle::Caption, TextRole::Secondary, true);
    page->layout()->addWidget(m_choiceNote);
    page->layout()->addWidget(PageKit::stretch(page), 1);
}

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

    // The other models' own needs, which the checks above do not cover.
    m_pcNote = PageKit::row(page, 12);
    m_pcNote->layout()->addWidget(new StatusGlyph(StatusGlyph::Kind::Info, m_pcNote), 0, AlignTop);
    m_pcNoteText = PageKit::label(m_pcNote, "", TextStyle::Caption, TextRole::Secondary, true);
    m_pcNote->layout()->addWidget(m_pcNoteText, 1, AlignVCenter);
    page->layout()->addWidget(m_pcNote);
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

void SetupPage::buildServerStep(Widget* step)
{
    // The Qwen server's cards in a group of their own, under its name where
    // several are ticked; the other servers' cards after them.
    m_qwenServerHeading = groupHeading(step, ServerKind::Qwen);
    step->layout()->addWidget(m_qwenServerHeading);
    m_qwenServer = PageKit::column(step, 12);
    step->layout()->addWidget(m_qwenServer);
    Widget* page = m_qwenServer;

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

    m_mistralServerGap = PageKit::space(step, 0, 12);
    step->layout()->addWidget(m_mistralServerGap);
    m_mistralServerHeading = groupHeading(step, ServerKind::Mistral);
    step->layout()->addWidget(m_mistralServerHeading);
    m_mistralServerCard = m_mistral->buildServerCard(step);
    step->layout()->addWidget(m_mistralServerCard);
    m_cascadeServerGap = PageKit::space(step, 0, 12);
    step->layout()->addWidget(m_cascadeServerGap);
    m_cascadeServerHeading = groupHeading(step, ServerKind::Cascade);
    step->layout()->addWidget(m_cascadeServerHeading);
    m_cascadeServerCard = m_cascade->buildServerCard(step);
    step->layout()->addWidget(m_cascadeServerCard);
    step->layout()->addWidget(PageKit::stretch(step), 1);

    m_changeFolder->clicked.connect(this, [this] { changeInstallFolder(); });
    m_serverAction->clicked.connect(this, [this] {
        if (qwenServerInstalling()) {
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

void SetupPage::buildModelStep(Widget* step)
{
    // As the Servers step: Qwen's group, then the other models' cards.
    m_qwenModelHeading = groupHeading(step, ServerKind::Qwen);
    step->layout()->addWidget(m_qwenModelHeading);
    m_qwenModel = PageKit::column(step, 12);
    step->layout()->addWidget(m_qwenModel);
    Widget* page = m_qwenModel;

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

    // The dense W4 side file, last in the card of the files since its
    // download goes with theirs (placeSideFile()). Saved at the click: off,
    // the model is in place without it; on, the download above fetches it.
    // Beside the box, always, what going without it costs: while it is
    // ticked as a line of its own, unticked as a warning (no room in the
    // step for a line more).
    m_sideFileRow = PageKit::row(m_modelDoneCard, 12);
    m_sideFileBox = new CheckBox("4-bit side file for faster writing", m_sideFileRow);
    m_sideFileRow->layout()->addWidget(m_sideFileBox, 0, AlignVCenter);
    m_sideFileDetail = PageKit::label(m_sideFileRow, "", TextStyle::Caption, TextRole::Secondary, true);
    m_sideFileRow->layout()->addWidget(m_sideFileDetail, 1, AlignVCenter);
    m_modelDoneCard->contentLayout()->addWidget(m_sideFileRow);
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

    m_mistralModelGap = PageKit::space(step, 0, 12);
    step->layout()->addWidget(m_mistralModelGap);
    m_mistralModelHeading = groupHeading(step, ServerKind::Mistral);
    step->layout()->addWidget(m_mistralModelHeading);
    m_mistralModelCard = m_mistral->buildModelCard(step);
    step->layout()->addWidget(m_mistralModelCard);
    m_cascadeModelGap = PageKit::space(step, 0, 12);
    step->layout()->addWidget(m_cascadeModelGap);
    m_cascadeModelHeading = groupHeading(step, ServerKind::Cascade);
    step->layout()->addWidget(m_cascadeModelHeading);
    m_cascadeModelCard = m_cascade->buildModelCard(step);
    step->layout()->addWidget(m_cascadeModelCard);
    step->layout()->addWidget(PageKit::stretch(step), 1);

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
        forgetDiffering();
        refresh();
    });
    m_modelKeep->clicked.connect(this, [this] {
        m_changing = false;
        m_downloadPicked.reset();
        m_modelError.clear();
        m_modelCancelled = false;
        forgetDiffering();
        refresh();
    });
    m_modelAction->clicked.connect(this, [this] {
        if (qwenModelRunning()) {
            m_controller->cancelModelInstall();
        } else if (m_modelJobQueued) {
            // Waiting for another model's download: not begun.
            m_modelJobQueued = false;
            refresh();
        } else if (m_modelJobAfterUnload) {
            // Not begun yet: no file is touched. The model, on its way
            // down, stays unloaded.
            m_modelJobAfterUnload = false;
            refresh();
        } else {
            startModelJob();
        }
    });
    // "Try again" after an error; "Replace it" for files of the model
    // folder that differ -- the user's word to replace them.
    m_modelInfo->actionClicked.connect(this, [this] {
        if (m_infoReplaces)
            replaceDiffering();
        else
            startModelJob();
    });
}

void SetupPage::buildDoneStep(Widget* page)
{
    auto* card = new Card(page);
    Widget* row = PageKit::row(card, 16);
    row->layout()->addWidget(new AppMark(48, row), 0, AlignVCenter);
    Widget* text = PageKit::column(row, 4);
    text->layout()->addWidget(PageKit::label(text, "Nibbler is ready", TextStyle::Subtitle));
    m_readyDetail = PageKit::label(text, "", TextStyle::Body, TextRole::Secondary, true);
    text->layout()->addWidget(m_readyDetail);
    row->layout()->addWidget(text, 1, AlignVCenter);
    card->contentLayout()->addWidget(row);
    page->layout()->addWidget(card);

    // With several models there: which is the active model, the one that
    // starts. Side by side, under what it means.
    {
        m_activeCard = new Card(page);
        m_activeCard->contentLayout()->addWidget(PageKit::label(m_activeCard, "Active model", TextStyle::BodyStrong));
        m_activeCard->contentLayout()->addWidget(PageKit::label(
            m_activeCard,
            "The one Nibbler loads: one runs at a time. Home and the tray icon switch to another whenever "
            "you like.",
            TextStyle::Caption, TextRole::Secondary, true));
        Widget* models = PageKit::row(m_activeCard, 24);
        for (const ServerKind kind : ServerKinds::kAll) {
            auto* button = new RadioButton(ServerKinds::modelName(kind), models);
            models->layout()->addWidget(button);
            m_active->addButton(button);
        }
        models->layout()->addWidget(PageKit::stretch(models), 1);
        m_activeCard->contentLayout()->addWidget(models);
        m_active->setSelectedIndex(0);
        page->layout()->addWidget(m_activeCard);
        m_active->selectionChanged.connect(this, [this](int) {
            if (!m_syncingActive)
                m_activePicked = true;
            // The memory check is by the server of the one to load.
            if (m_step == DoneStep) {
                m_memoryVerdict = 0;
                checkMemory(activeModel());
            }
            refresh();
        });
    }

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
        const ServerKind target = activeModelShown() ? activeModel() : firstTicked();
        if (target != ServerKind::Qwen)
            m_controller->checkOwnMemory(target);
        else if (m_controller->serverOptions().supports("--plan"))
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
    // The models there ticked; the first, Qwen, where there is none.
    const auto& all = ServerKinds::kAll;
    const bool any = std::any_of(all.begin(), all.end(),
                                 [this](ServerKind kind) { return m_controller->kindInstalled(kind); });
    const auto wanted = [this, any](ServerKind kind) {
        return any ? m_controller->kindInstalled(kind) : kind == ServerKinds::kDefault;
    };
    restart(wanted(ServerKind::Qwen), wanted(ServerKind::Mistral), wanted(ServerKind::Cascade));
}

void SetupPage::restart(bool qwen, bool mistral, bool cascade)
{
    m_serverError.clear();
    m_modelError.clear();
    forgetDiffering();
    m_checkpointId.clear();
    m_changing = false;
    m_downloadPicked.reset();
    m_modelJobAfterUnload = false;
    m_modelJobQueued = false;
    m_serverJobAfterUnload = false;
    m_updateFromHome = false;
    m_reloadAfterUpdate = false;
    m_activePicked = false;
    m_qwenSeenReady.reset();
    m_kindAtStart = m_controller->kind();
    m_cancelable = m_settings && m_settings->setupDone();
    tick(ServerKind::Qwen, qwen);
    tick(ServerKind::Mistral, mistral);
    tick(ServerKind::Cascade, cascade);
    m_mistral->reset();
    m_cascade->reset();
    m_controller->reinspect();
    if (m_settings)
        m_loadOnStart->setChecked(m_settings->startOnLaunch());
    showStep(kFirstStep);
    // Under way while the models are chosen: ready by the next step.
    if (!m_controller->pcCheckRunning())
        m_controller->checkPc(cascadeOnly());
}

void SetupPage::showSideFile()
{
    m_modelError.clear();
    forgetDiffering();
    m_sideFileError.clear();
    m_checkpointId.clear();
    m_changing = false;
    m_downloadPicked.reset();
    m_modelJobAfterUnload = false;
    m_modelJobQueued = false;
    m_serverJobAfterUnload = false;
    m_updateFromHome = false;
    m_reloadAfterUpdate = false;
    // The Qwen server's own way here: its setup alone.
    m_kindAtStart = m_controller->kind();
    m_cancelable = m_settings && m_settings->setupDone();
    tick(ServerKind::Qwen, true);
    tick(ServerKind::Mistral, false);
    tick(ServerKind::Cascade, false);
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
    m_updateFromHome = false;
    m_reloadAfterUpdate = false;
    m_kindAtStart = m_controller->kind();
    m_cancelable = m_settings && m_settings->setupDone();
    const ServerKind which = m_kindAtStart;
    for (const ServerKind kind : ServerKinds::kAll)
        tick(kind, kind == which);
    if (which == ServerKind::Mistral)
        m_mistral->reset();
    if (which == ServerKind::Cascade)
        m_cascade->reset();
    m_controller->reinspect();
    showStep(ServerStep);
    if (m_controller->serverInstallRunning() || !m_controller->updateAvailable())
        return;   // running already, or nothing to update to: the step says which
    m_updateFromHome = true;
    m_reloadAfterUpdate = m_controller->serverActive();
    // The other servers' cards unload their model themselves.
    if (which == ServerKind::Mistral)
        m_mistral->installServer();
    else if (which == ServerKind::Cascade)
        m_cascade->installServer();
    else
        startServerJob();
}

void SetupPage::endServerJob(bool ok)
{
    // Begun on Home: back there once it is in. A failure or a cancel stays
    // here, where the step says what happened.
    if (!m_updateFromHome)
        return;
    m_updateFromHome = false;
    const bool reload = m_reloadAfterUpdate;
    m_reloadAfterUpdate = false;
    if (ok)
        serverUpdated.emit(reload);
}

void SetupPage::checkPc()
{
    if (!m_controller->pcCheckRunning() && m_controller->pcCheckForCascade() != cascadeOnly())
        m_controller->checkPc(cascadeOnly());
}

void SetupPage::checkMemory(ServerKind kind)
{
    if (kind != ServerKind::Qwen)
        m_controller->checkOwnMemory(kind);
    else if (qwenInstallation() && !m_controller->memoryPlan() && !m_controller->memoryCheckRunning())
        m_controller->checkMemory();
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

const std::vector<std::string>& SetupPage::stepNames() const
{
    return severalTicked() ? severalModelsSteps() : oneModelSteps();
}

void SetupPage::applyStepText()
{
    const StepText* texts = severalTicked() ? kSeveralText
                          : withMistral()   ? kMistralText
                          : withCascade()   ? kCascadeText
                                            : kStepText;
    m_title->setText(texts[m_step].title);
    m_subtitle->setText(texts[m_step].subtitle);
}

void SetupPage::showStep(Step step)
{
    m_step = step;
    for (int i = 0; i < StepCount; ++i)
        m_pages[i]->setVisible(i == step);
    m_stepArea->setScrollPosition(0);

    // What a step needs as it comes up. On a PC with 64 GB the settings
    // for it first: the memory's plan is made with them.
    applySixtyFourGb();
    if (step == ServerStep && withQwen() && !m_controller->release() && !m_controller->releaseFetching())
        m_controller->fetchRelease();
    if (step == ServerStep && withMistral())
        m_mistral->enterServers();
    if (step == ServerStep && withCascade())
        m_cascade->enterServers();
    if (step == PcStep)
        checkPc();
    if (step == ModelStep)
        m_controller->reinspect();
    if (step == DoneStep) {
        // The active model follows what is ticked until the user picks it.
        if (!m_activePicked) {
            m_syncingActive = true;
            m_active->setSelectedIndex(indexOf(ticked(m_kindAtStart) ? m_kindAtStart : firstTicked()));
            m_syncingActive = false;
        }
        m_memoryVerdict = 0;
        if (qwenInstallation())
            m_controller->checkMemory();
        if (const ServerKind target = activeModelShown() ? activeModel() : firstTicked(); target != ServerKind::Qwen)
            m_controller->checkOwnMemory(target);
    }
    refresh();
}

void SetupPage::next()
{
    if (!canGoOn())
        return;
    switch (m_step) {
    case ChooseStep:
        // The Qwen part works on the controller's installation, which is
        // the active model's: Qwen's for the setup's length (Cancel puts
        // the one before back).
        if (withQwen() && m_controller->kind() != ServerKind::Qwen && !m_controller->setKind(ServerKind::Qwen))
            return;
        break;
    case ModelStep:
        if (!keepProgress())
            return;
        break;
    case DoneStep:
        finish();
        return;
    case PcStep:
    case ServerStep:
    case StepCount:
        break;
    }
    showStep(static_cast<Step>(m_step + 1));
}

bool SetupPage::keepProgress()
{
    if (withMistral() && !m_mistral->keepFolders(nullptr))
        return false;
    if (withCascade() && !m_cascade->keepFolders())
        return false;
    // Without Qwen, and the active model not there: the first one set up
    // here is the one that runs, so that a stop from here on opens on it (a
    // Qwen server that runs is switched at Finish).
    if (!withQwen() && !there(m_controller->kind())) {
        // What the Qwen installation was, now it is no longer the one
        // looked at: a server without its model is not one to load.
        m_qwenSeenReady = qwenInstallation() ? std::optional<bool>(m_controller->installation().ready())
                                             : std::nullopt;
        m_controller->setKind(firstTicked());
    }
    if (m_settings)
        m_settings->setSetupDone(true);
    m_cancelable = true;
    progressKept.emit();
    return true;
}

void SetupPage::runQueuedModelJob()
{
    if (!m_modelJobQueued)
        return;
    // The job that ended may count as running a moment past its
    // signal (its thread still on its way out): looked at again shortly.
    if (m_controller->installing()) {
        Timer::singleShot(100, this, [this] { runQueuedModelJob(); });
        return;
    }
    m_modelJobQueued = false;
    startModelJob();
}

void SetupPage::finish()
{
    bool loadNow = m_loadNow->isChecked();
    // The active model is the one that starts from now on.
    const ServerKind target = activeModelShown() ? activeModel() : firstTicked();
    if (target != m_controller->kind() && !m_controller->setKind(target)) {
        // A server runs (the Qwen one, loaded during the setup): the switch
        // stops it and loads the other in its place.
        if (m_controller->switchTo(target))
            loadNow = false;
    }
    if (m_settings)
        m_settings->setSetupDone(true);
    finished.emit(loadNow);
}

void SetupPage::back()
{
    if (m_back->isHidden() || !m_back->isEnabled() || m_step == kFirstStep)
        return;
    showStep(static_cast<Step>(m_step - 1));
}

bool SetupPage::canCancel() const
{
    return (m_cancelable || (m_settings && m_settings->setupDone())) && !m_controller->installing()
        && !m_modelJobAfterUnload && !m_serverJobAfterUnload && !m_mistral->unloading() && !m_cascade->unloading();
}

void SetupPage::cancel()
{
    if (!canCancel())
        return;
    // What is through is kept: a server's folders where both are there.
    if (withMistral() && m_mistral->serverReady() && m_mistral->modelReady())
        m_mistral->keepFolders(nullptr);
    if (withCascade() && m_cascade->serverReady() && m_cascade->modelReady())
        m_cascade->keepFolders();
    m_modelJobQueued = false;
    // The active model as it was, where it is there to run.
    if (m_controller->kind() != m_kindAtStart && m_controller->kindInstalled(m_kindAtStart))
        m_controller->setKind(m_kindAtStart);
    cancelled.emit();
}

void SetupPage::tick(ServerKind kind, bool on)
{
    if (CheckBox* box = choiceBox(kind))
        box->setChecked(on);
}

bool SetupPage::ticked(ServerKind kind) const
{
    const CheckBox* box = choiceBox(kind);
    return box && box->isChecked();
}

CheckBox* SetupPage::choiceBox(ServerKind kind) const
{
    return kind == ServerKind::Qwen    ? m_qwenChoice.box
         : kind == ServerKind::Mistral ? m_mistralChoice.box
                                       : m_cascadeChoice.box;
}

bool SetupPage::severalTicked() const
{
    return withQwen() + withMistral() + withCascade() > 1;
}

ServerKind SetupPage::firstTicked() const
{
    for (const ServerKind kind : ServerKinds::kAll)
        if (ticked(kind))
            return kind;
    return ServerKinds::kDefault;
}

bool SetupPage::there(ServerKind kind) const
{
    return kind == ServerKind::Qwen ? qwenThere() : m_controller->kindInstalled(kind);
}

bool SetupPage::qwenServerInstalling() const
{
    return m_controller->serverInstallRunning() && !m_controller->mistralInstallRunning()
        && !m_controller->cascadeInstallRunning();
}

bool SetupPage::qwenModelRunning() const
{
    return m_controller->modelInstallRunning() && !m_controller->mistralModelInstallRunning()
        && !m_controller->mistralTrunk4InstallRunning() && !m_controller->cascadeModelInstallRunning()
        && !m_controller->cascadeDraftInstallRunning();
}

bool SetupPage::qwenInstallation() const
{
    return m_controller->installation().isQwen();
}

bool SetupPage::qwenThere() const
{
    // Its model ready where its installation is the one looked at; else
    // (another model active) its server there.
    if (qwenInstallation())
        return m_controller->installation().ready();
    return m_qwenSeenReady ? *m_qwenSeenReady : m_controller->kindInstalled(ServerKind::Qwen);
}

void SetupPage::setActiveModel(ServerKind kind)
{
    m_active->setSelectedIndex(indexOf(kind));
}

ServerKind SetupPage::activeModel() const
{
    return ServerKinds::kAll[static_cast<size_t>(std::max(0, m_active->selectedIndex()))];
}

bool SetupPage::activeModelShown() const
{
    return activeChoices() > 1;
}

int SetupPage::activeChoices() const
{
    // Those there once this setup is through: the ones ticked are by Done.
    const auto& all = ServerKinds::kAll;
    return static_cast<int>(
        std::count_if(all.begin(), all.end(), [this](ServerKind kind) { return ticked(kind) || there(kind); }));
}

void SetupPage::refresh()
{
    m_steps->setSteps(stepNames());
    m_steps->setCurrentIndex(static_cast<int>(m_step) - static_cast<int>(kFirstStep));
    applyStepText();
    // Each model's group under its name, where several are ticked.
    const bool several = severalTicked();
    m_qwenServerHeading->setVisible(several && withQwen());
    m_mistralServerGap->setVisible(withMistral() && withQwen());
    m_mistralServerHeading->setVisible(several && withMistral());
    m_cascadeServerGap->setVisible(several && withCascade());
    m_cascadeServerHeading->setVisible(several && withCascade());
    m_qwenModelHeading->setVisible(several && withQwen());
    m_mistralModelGap->setVisible(withMistral() && withQwen());
    m_mistralModelHeading->setVisible(several && withMistral());
    m_cascadeModelGap->setVisible(several && withCascade());
    m_cascadeModelHeading->setVisible(several && withCascade());
    // Room for the scroll bar beside the cards, where they may scroll.
    const bool scrolls = withQwen() && withMistral() && withCascade() && (m_step == ServerStep || m_step == ModelStep);
    m_stepContent->layout()->setContentsMargins(0, 0, scrolls ? controlStyle().scrollBarWidth + 4 : 0, 0);
    m_qwenServer->setVisible(withQwen());
    m_qwenModel->setVisible(withQwen());
    m_mistralServerCard->setVisible(withMistral());
    m_mistralModelCard->setVisible(withMistral());
    m_cascadeServerCard->setVisible(withCascade());
    m_cascadeModelCard->setVisible(withCascade());
    switch (m_step) {
    case ChooseStep:
        refreshChoose();
        break;
    case PcStep:
        refreshPc();
        break;
    case ServerStep:
        if (withQwen() && qwenInstallation())
            refreshServer();
        m_mistral->refresh();
        m_cascade->refresh();
        break;
    case ModelStep:
        if (withQwen() && qwenInstallation())
            refreshModel();
        m_mistral->refresh();
        m_cascade->refresh();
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

void SetupPage::refreshChoose()
{
    // "Installed": the Qwen model ready (qwenThere()); another server's
    // folder kept, with its model.
    // One that is there says so instead of what it takes to download:
    // ticked, its steps show it as done.
    const auto mark = [](Choice& choice, bool there) {
        if (!choice.card)
            return;
        choice.badge->setVisible(there);
        choice.line->setText(there ? choice.thereText : choice.text);
    };
    mark(m_qwenChoice, qwenThere());
    mark(m_mistralChoice, m_controller->kindInstalled(ServerKind::Mistral) && m_mistral->modelOk());
    mark(m_cascadeChoice, m_controller->kindInstalled(ServerKind::Cascade) && m_cascade->modelOk());
    const bool any = withQwen() || withMistral() || withCascade();
    m_choiceNote->setText(severalTicked() ? "They are set up in the same steps. At the end you choose which one "
                                            "Nibbler loads."
                                          : "You can add the others later from Home.");
    m_choiceNote->setVisible(any);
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
    std::string note;
    if (withMistral())
        note = "Mistral 5 Nano needs a 64 GB GPU share, set in the NVIDIA app, and about 63 GB of disk space for "
               "its model.";
    // On x64 the checks above are of what it needs.
    if (withCascade() && !Machine::kX64)
        note += std::string(note.empty() ? "" : "\n") + "Nemotron Cascade-3 needs about 20 GB of the GPU's memory "
                "and about 21 GB of disk space for its model.";
    m_pcNoteText->setText(note);
    m_pcNote->setVisible(!note.empty() && !items.empty());
}

void SetupPage::refreshServer()
{
    const ServerController::Installation& installed = m_controller->installation();
    const bool installing = qwenServerInstalling();
    // The Mistral server's job uses the same installer: Install waits.
    const bool otherJob = m_controller->installing() && !installing;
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
    if (otherJob)
        m_serverAction->setEnabled(false);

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
    const bool unloading = m_modelJobAfterUnload && !qwenModelRunning();
    // Or waiting for another model's download to end.
    const bool queued = m_modelJobQueued && !qwenModelRunning();
    const bool running = qwenModelRunning() || unloading || queued;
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
    placeSideFile(running ? m_modelProgressCard : choosing ? m_modelChoice : m_modelDoneCard);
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
    } else if (queued) {
        m_modelPhase->setText("Waiting for the other download");
        m_modelProgress->setIndeterminate(true);
        m_modelDetail->setText("This one starts by itself once that one is done.");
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
    m_folderHint->setText(DisplayText::modelFolderHint(folders));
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

    // Files of the folder the job on offer works on that the last job left
    // as they were: the user decides on them, and nothing else is said
    // before that (their Replace tries the other files again too).
    const bool differs = !running && !m_differing.empty() && !target.empty()
                      && ModelFolder::same(m_differingFolder, target);
    m_infoReplaces = differs;
    if (differs) {
        std::vector<std::string> names;
        int64_t replaceBytes = 0;
        if (installed.manifest) {
            for (const ModelFile& file : installed.manifest->filesFor(selected)) {
                const std::string key = toLower(file.key());
                for (const std::string& differing : m_differing)
                    if (toLower(differing) == key) {
                        names.push_back(file.name);
                        replaceBytes += file.size;
                    }
            }
        }
        // A key the manifest no longer has (read anew since): by its name.
        if (names.size() < m_differing.size()) {
            names.clear();
            for (const std::string& key : m_differing)
                names.push_back(Paths::fileName(key));
        }
        const int count = static_cast<int>(names.size());
        m_modelInfo->setSeverity(InfoBar::Severity::Warning);
        m_modelInfo->setTitle(DisplayText::modelFilesDifferTitle(count));
        m_modelInfo->setMessage(
            DisplayText::modelFilesDiffer(names, m_differingFolder, replaceBytes, m_otherFailures));
        m_modelInfo->setAction(DisplayText::modelFilesReplace(count));
        m_modelInfo->show();
    } else if (!running && !m_modelError.empty()) {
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
    const bool both = activeModelShown();
    m_activeCard->setVisible(both);
    for (const ServerKind kind : ServerKinds::kAll)
        m_active->buttons()[static_cast<size_t>(indexOf(kind))]->setVisible(ticked(kind) || there(kind));
    const ServerKind target = both ? activeModel() : firstTicked();
    m_readyDetail->setText(
        both ? std::string(activeChoices() > 2 ? "All three" : "Both")
                   + " models are set up. Loading the active model takes 10 to 20 seconds and "
                     "uses the graphics memory it needs until it is unloaded."
        : target == ServerKind::Mistral
            ? "Mistral 5 Nano's server and model are in place. Loading it takes 10 to 20 seconds "
              "and uses most of the graphics memory until it is unloaded."
        : target == ServerKind::Cascade
            ? kCascadeMemory.ready
            : "The server and its model are installed. Loading the model takes a few seconds "
              "and uses most of the graphics memory until it is unloaded.");
    // With several models, every line here names the one it is about: the
    // active model, as picked above.
    const std::string model = both ? ServerKinds::modelName(target) : std::string("the model");
    const std::string Model = both ? model : std::string("The model");
    m_loadNow->setText("Load " + model + " now");
    // One setting for all: it loads whichever is active then.
    m_loadOnStart->setText(both ? "Load the active model whenever Nibbler starts"
                                : "Load the model whenever Nibbler starts");
    // A verdict against loading unticks "Load the model now", once: the
    // user may still tick it again.
    const auto judge = [this](int verdict) {
        if (verdict == m_memoryVerdict)
            return;
        if (verdict < 0)
            m_loadNow->setChecked(false);
        m_memoryVerdict = verdict;
    };
    if (target != ServerKind::Qwen) {
        const std::optional<MemoryPlan>& own = m_controller->ownMemoryPlan(target);
        if (m_controller->ownMemoryCheckRunning()) {
            m_memoryGlyph->setKind(StatusGlyph::Kind::Pending);
            m_memoryTitle->setText("Checking the memory " + model + " needs");
            m_memoryDetail->setText("Looking at what the model would take of this PC's memory.");
        } else if (own && own->ok) {
            m_memoryGlyph->setKind(StatusGlyph::Kind::Success);
            m_memoryTitle->setText(Model + " fits this PC's memory");
            m_memoryDetail->setText(format(
                "It takes %s of the GPU's %s%s and keeps %s of Windows' memory. A conversation can hold %s "
                "tokens.",
                gb(own->deviceBytes).c_str(), gb(own->facts.gpuShareBytes).c_str(), kCascadeMemory.share,
                gb(own->pinnedBytes).c_str(), grouped(own->contextTokens).c_str()));
        } else if (own) {
            m_memoryGlyph->setKind(StatusGlyph::Kind::Error);
            m_memoryTitle->setText(Model + " won't load with this PC's memory as it is");
            m_memoryDetail->setText(own->advice.empty() ? own->error : own->error + " " + own->advice);
        } else {
            // An older server without the figures: what it takes, said as
            // it is.
            m_memoryGlyph->setKind(StatusGlyph::Kind::Info);
            m_memoryTitle->setText(target == ServerKind::Mistral
                                       ? "Mistral 5 Nano takes about 55 to 61 GB of the GPU's share"
                                       : kCascadeMemory.unknown);
            m_memoryDetail->setText("This server can't say beforehand whether it fits.");
        }
        m_memoryAgain->setVisible(own && !m_controller->ownMemoryCheckRunning());
        m_memoryAgain->setEnabled(!m_controller->serverActive()
                                  || m_controller->status().state == ServerState::Running);
        m_memoryCard->show();
        m_sixtyFourGb->hide();
        judge(own ? (own->ok ? 1 : -1) : 0);
        return;
    }
    if (!qwenInstallation()) {
        // The Qwen server not the one looked at (another model was active
        // and Qwen is not part of this setup): nothing to say of it.
        m_memoryCard->hide();
        m_sixtyFourGb->hide();
        return;
    }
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
        m_memoryTitle->setText("Checking the memory " + model + " needs");
        m_memoryDetail->setText("Looking at what the model would take of this PC's memory.");
        m_memoryCard->show();
    } else if (plan && plan->ok) {
        m_memoryGlyph->setKind(StatusGlyph::Kind::Success);
        m_memoryTitle->setText(Model + " fits this PC's memory");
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
        m_memoryTitle->setText(Model + " won't load with this PC's memory as it is");
        m_memoryDetail->setText(plan->error);
        m_memoryCard->show();
    } else if (pcWarns) {
        m_memoryGlyph->setKind(StatusGlyph::Kind::Warning);
        m_memoryTitle->setText(Model + " may not load with this PC's memory as it is");
        m_memoryDetail->setText(windows->fix);
        m_memoryCard->show();
    } else {
        m_memoryCard->hide();
    }

    const std::string sixtyFourGb = sixtyFourGbLine();
    m_sixtyFourGb->setText(sixtyFourGb);
    m_sixtyFourGb->setTextRole(m_sixtyFourGbCaution ? TextRole::Caution : TextRole::Secondary);
    m_sixtyFourGb->setVisible(!sixtyFourGb.empty());

    judge(running ? 0 : plan ? (plan->ok ? 1 : -1) : pcWarns ? -1 : 0);
}

bool SetupPage::applySixtyFourGb()
{
    const ServerController::Installation& installed = m_controller->installation();
    // The Qwen server's settings.json: never while another server is the
    // one looked at.
    if (!installed.isQwen() || !PcCheck::sixtyFourGb(m_controller->pcCheck()) || !installed.serverPresent()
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
    if (!installed.isQwen() || !PcCheck::sixtyFourGb(m_controller->pcCheck()) || !installed.serverPresent())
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

void SetupPage::placeSideFile(Card* card)
{
    Widget* from = m_sideFileRow->parentWidget();
    if (from == card)
        return;
    if (from && from->layout())
        from->layout()->removeWidget(m_sideFileRow);
    m_sideFileRow->setParent(card);
    card->contentLayout()->addWidget(m_sideFileRow);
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

bool SetupPage::canGoOn() const
{
    return waitingText().empty();
}

std::string SetupPage::waitingText() const
{
    const ServerController::Installation& installed = m_controller->installation();
    const bool several = severalTicked();
    // The Qwen part's state, where it is ticked and its installation is
    // the one looked at (the Choose step's Next makes it so).
    const bool qwen = withQwen();
    const bool qwenHere = qwen && qwenInstallation();
    switch (m_step) {
    case ChooseStep:
        if (!withQwen() && !withMistral() && !withCascade())
            return "Tick at least one model to go on.";
        // The Qwen part needs its installation looked at: refused while
        // another server runs or a job does.
        if (qwen && m_controller->kind() != ServerKind::Qwen
            && (m_controller->serverActive() || m_controller->installing() || m_controller->switching()))
            return std::string("Unload ") + ServerKinds::modelName(m_controller->kind())
                 + " first: the setup can't work on Qwen4-35B-A3B while it runs.";
        return {};
    case PcStep:
        if (m_controller->pcCheckRunning() || m_controller->pcCheck().empty())
            return "Checking this PC.";
        if (!PcCheck::allPassed(m_controller->pcCheck()))
            return "Fix what is marked, then click Check again.";
        return {};
    case ServerStep:
        if (qwen && !qwenHere)
            return "Go back and choose the models again.";
        if (qwenHere) {
            const std::string server = several ? "the Nibbler server for Qwen4-35B-A3B" : "the Nibbler server";
            if (qwenServerInstalling())
                return "Wait for " + server + " to finish installing.";
            if (m_serverJobAfterUnload)
                return "Unloading the model for the update.";
            if (!installed.serverPresent()) {
                if (m_controller->releaseFetching())
                    return "Looking for the Nibbler server's latest release.";
                if (m_controller->release())
                    return "Install " + server + " to go on.";
                return "The Nibbler server's release couldn't be found: click Try again.";
            }
        }
        if (withMistral() && !m_mistral->serverWaiting().empty())
            return m_mistral->serverWaiting();
        return withCascade() ? m_cascade->serverWaiting() : std::string();
    case ModelStep:
        if (qwen && !qwenHere)
            return "Go back and choose the models again.";
        if (qwenHere) {
            const std::string model = several ? "Qwen4-35B-A3B's" : "the model's";
            if (m_modelJobQueued)
                return "Qwen4-35B-A3B's download starts once the other one is done.";
            if (qwenModelRunning() || m_modelJobAfterUnload)
                return "Wait for " + model + " files to be put in place.";
            // The checkpoint picked is the one in place: with the other one
            // picked, the step is not through until its files are there, or
            // the installed one is picked again. Going on regardless would
            // end the setup with the choice on show not made. The same for
            // the choice of where the files are, opened with "Change".
            if (installed.modelsComplete() && selectedCheckpoint() != installed.checkpoint)
                return "Get the model you picked, or pick the installed one again.";
            if (installed.modelsComplete() && m_changing)
                return "Carry out the change, or click Keep it as it is.";
            if (!installed.modelsComplete())
                return several ? "Download Qwen4-35B-A3B's model, or use model files you already have."
                               : "Download the model, or use model files you already have.";
        }
        if (withMistral()) {
            if (!m_mistral->serverReady())
                return "Go back and set up the Mistral 5 Nano server first.";
            if (!m_mistral->modelWaiting().empty())
                return m_mistral->modelWaiting();
        }
        if (withCascade())
            return m_cascade->serverReady() ? m_cascade->modelWaiting()
                                            : "Go back and set up the Nemotron Cascade-3 server first.";
        return {};
    case DoneStep:
        if ((qwenHere && !installed.ready()) || (qwen && !qwenHere)
            || (withMistral() && !(m_mistral->serverOk() && m_mistral->modelOk()))
            || (withCascade() && !(m_cascade->serverOk() && m_cascade->modelOk())))
            return "A server or a model isn't all there: go back and finish it.";
        return {};
    case StepCount:
        break;
    }
    return {};
}

void SetupPage::refreshFooter()
{
    m_cancel->setVisible(m_cancelable || (m_settings && m_settings->setupDone()));
    m_cancel->setEnabled(canCancel());
    m_back->setVisible(m_step != kFirstStep);
    m_back->setEnabled(!m_controller->installing() && !m_modelJobAfterUnload && !m_serverJobAfterUnload
                       && !m_mistral->unloading() && !m_cascade->unloading());
    m_next->setText(m_step == DoneStep ? "Finish" : "Next");
    const std::string waiting = waitingText();
    m_next->setEnabled(waiting.empty());
    // Stays shown when empty: it is also the footer's stretch, keeping Back and Next on the right.
    m_waiting->setText(waiting);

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
    forgetDiffering();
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
    forgetDiffering();
    m_source->setSelectedIndex(0);
    refresh();
}

void SetupPage::forgetDiffering()
{
    m_differing.clear();
    m_differingFolder.clear();
    m_otherFailures = 0;
    m_replaceAgreed.clear();
    m_replaceFolder.clear();
}

void SetupPage::replaceDiffering()
{
    if (m_differing.empty())
        return;
    // The user's word, for these files in this folder: kept for every job
    // into it until the choice of folder changes.
    m_replaceAgreed = m_differing;
    m_replaceFolder = m_differingFolder;
    startModelJob();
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
    if (m_controller->mistralModelInstallRunning() || m_controller->mistralInstallRunning()
        || m_controller->mistralTrunk4InstallRunning() || m_controller->cascadeModelInstallRunning()
        || m_controller->cascadeDraftInstallRunning() || m_controller->cascadeInstallRunning()) {
        // One job at a time: this one after the other server's, by
        // itself.
        m_modelJobQueued = true;
        refresh();
        return;
    }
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
    m_jobTarget = target;
    // The files of that folder the user agreed to have replaced; none
    // in any other.
    const std::vector<std::string> replace = !target.empty() && !m_replaceFolder.empty()
                                                     && ModelFolder::same(target, m_replaceFolder)
                                                 ? m_replaceAgreed
                                                 : std::vector<std::string>();
    if (!m_controller->installModels(useFolder ? m_sourceFolder : std::string(),
                                     selectedCheckpoint(), target, replace))
        m_modelError = "The model's files could not be changed now. Try again in a moment.";
    refresh();
}

} // namespace nibbler
