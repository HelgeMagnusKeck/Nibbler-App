// The Nemotron Cascade-3 server's page: its folders, checked as they are
// picked, its start options as a table of rows, saved through
// ServerController::saveCascadeSettings(), and what they take of the memory
// by the server's own plan.

#include "CascadeSettingsPage.h"

#include "CardBuilder.h"
#include "DisplayText.h"
#include "MemoryBar.h"
#include "PageKit.h"
#include "ServerController.h"
#include "core/utils/Paths.h"
#include "core/utils/StringUtils.h"
#include "platform/FolderDialog.h"
#include "platform/ShellOpen.h"
#include "server/ModelInstaller.h"
#include "server/ServerLayout.h"
#include "server/ServerMemory.h"
#include "theme/PlatformStyle.h"
#include "ui/Font.h"
#include "ui/Layout.h"
#include "widgets/InfoBar.h"
#include "widgets/Label.h"
#include "widgets/PushButton.h"
#include "widgets/ScrollArea.h"
#include "widgets/Separator.h"
#include "widgets/Slider.h"
#include "widgets/TextField.h"
#include "widgets/ToggleSwitch.h"

#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <span>
#include <string_view>
#include <utility>

namespace nibbler {

namespace {

constexpr int kCardGap = 12;

// Folder: the draft model's, shown on the row's line and picked with its
// button.
enum class Kind { Context, Slots, Number, OptionalNumber, Text, Toggle, Folder };

using Active = bool (*)(const CascadeSettings&);

bool always(const CascadeSettings&) { return true; }
bool withCopy(const CascadeSettings& s) { return s.copyDrafts; }

std::span<const int> stepsOf(Kind kind)
{
    if (kind == Kind::Slots)
        return CascadeLimits::kSlotSteps;
    return CascadeLimits::kCtxSteps;
}

std::optional<int> parseInt(const std::string& typed)
{
    const std::string text = trimmed(typed);
    int value = 0;
    const char* end = text.data() + text.size();
    const auto [at, error] = std::from_chars(text.data(), end, value);
    if (text.empty() || error != std::errc() || at != end)
        return std::nullopt;
    return value;
}

// Everything of this page: the network and what a newer application kept
// stay as they are.
void takeFields(CascadeSettings& to, const CascadeSettings& from)
{
    to.ctx = from.ctx;
    to.slots = from.slots;
    to.alias = from.alias;
    to.thinkingLoop = from.thinkingLoop;
    to.answerRoom = from.answerRoom;
    to.unknownCallsAsText = from.unknownCallsAsText;
    to.snapshots = from.snapshots;
    to.snapStride = from.snapStride;
    to.hostCacheGib = from.hostCacheGib;
    to.kv8 = from.kv8;
    to.copyDrafts = from.copyDrafts;
    to.copyWide = from.copyWide;
    to.prompt4bit = from.prompt4bit;
    to.promptChunk = from.promptChunk;
    to.warmHold = from.warmHold;
    to.drafter = from.drafter;
    to.drafterDir = from.drafterDir;
}

} // namespace

struct CascadeSettingsPage::Row {
    const char* field;
    const char* card;
    const char* name;
    const char* note;
    // The option it passes, "" for one every server takes.
    const char* flag;
    Kind kind;
    Active active = always;
    bool CascadeSettings::*flagMember = nullptr;
    int CascadeSettings::*number = nullptr;
    std::optional<int> CascadeSettings::*optionalNumber = nullptr;
    std::string CascadeSettings::*text = nullptr;
    const char* placeholder = "";
    // Left out where the server does not list its option, rather than
    // greyed: no server before had it.
    bool onlyListed = false;
    // The part of the memory plan it governs.
    std::optional<MemoryView::MemoryCost> costPart = std::nullopt;

    TextField* box = nullptr;
    ToggleSwitch* toggle = nullptr;
    Slider* slider = nullptr;
    Label* readout = nullptr;
    PushButton* browse = nullptr;
    Widget* control = nullptr;
    Label* line = nullptr;
    Label* cost = nullptr;
    CardPart* part = nullptr;
    ExpanderHeader* head = nullptr;
};

CascadeSettingsPage::CascadeSettingsPage(ServerController* controller, Window* owner, Widget* parent)
    : Widget(parent)
    , m_controller(controller)
    , m_owner(owner)
    , m_draft(std::make_unique<SideDownloadButton>(controller, SideDownload::cascadeDraft(controller), "Use it"))
{
    const NavigationStyle style = navigationStyle();
    auto* layout = new VBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    Widget* header = PageKit::column(this, 4);
    header->layout()->setContentsMargins(style.pageLeft, style.pageTop, style.pageMargin, 16);
    header->layout()->addWidget(PageKit::label(header, "Model", TextStyle::Title));
    header->layout()->addWidget(PageKit::label(header,
                                               std::string(ServerKinds::modelName(ServerKind::Cascade))
                                                   + ". Kept in Nibbler's own settings, read as the server starts.",
                                               TextStyle::Body, TextRole::Secondary, true));
    layout->addWidget(header);

    m_scroll = new ScrollArea(this);
    auto* page = new Widget;
    auto* pageLayout = new VBoxLayout(page);
    pageLayout->setContentsMargins(style.pageLeft, 0, style.pageMargin, 24);
    pageLayout->setSpacing(16);
    m_scroll->setContent(page);
    layout->addWidget(m_scroll, 1);

    m_info = new InfoBar(page);
    pageLayout->addWidget(m_info);
    Widget* cards = PageKit::column(page, kCardGap);
    pageLayout->addWidget(cards);

    PushButton* web = nullptr;
    {
        CardBuilder card(cards);
        card.setCollapsible(true);
        card.header("Folders");
        const auto browse = [] {
            auto* button = new PushButton("Browse", PushButton::Kind::Standard);
            button->setIcon(":/nibbler/icons/folder.svg");
            return button;
        };
        m_serverBrowse = browse();
        m_serverLine = card.detailRow("Server folder", m_serverBrowse, true);
        m_modelBrowse = browse();
        m_modelLine = card.detailRow("Model folder", m_modelBrowse, true);
        web = new PushButton("Open web page", PushButton::Kind::Standard);
        web->setIcon(":/nibbler/icons/open.svg");
        card.detailRow("Model files", web, true)
            ->setText("20.9 GB on Hugging Face. The setup downloads them.");
        cards->layout()->addWidget(card.finish());
    }
    buildMemory(cards);
    buildRows(cards);
    pageLayout->addWidget(PageKit::stretch(page), 1);

    // The foot, outside the scrolling: for all the rows.
    Widget* foot = PageKit::column(this, 0);
    foot->layout()->setContentsMargins(style.pageLeft, 0, style.pageMargin, 16);
    foot->layout()->addWidget(new Separator(foot));
    foot->layout()->addWidget(PageKit::space(foot, 0, 16));
    Widget* buttons = PageKit::row(foot, 8);
    m_reset = new PushButton("Reset to defaults", PushButton::Kind::Standard, buttons);
    buttons->layout()->addWidget(m_reset);
    buttons->layout()->addWidget(PageKit::stretch(buttons), 1);
    m_discard = new PushButton("Discard changes", PushButton::Kind::Standard, buttons);
    buttons->layout()->addWidget(m_discard);
    m_save = new PushButton("Save", PushButton::Kind::Accent, buttons);
    buttons->layout()->addWidget(m_save);
    foot->layout()->addWidget(buttons);
    layout->addWidget(foot);

    m_serverBrowse->clicked.connect(this, [this] {
        if (const auto picked = FolderDialog::pick(m_owner, "Choose the Nemotron Cascade-3 server's folder",
                                                   m_controller->cascadeServerFolder()))
            useServerFolder(*picked);
    });
    m_modelBrowse->clicked.connect(this, [this] {
        if (const auto picked = FolderDialog::pick(m_owner, "Choose the folder with Nemotron Cascade-3's model files",
                                                   m_controller->cascadeModelFolder()))
            useModelFolder(*picked);
    });
    web->clicked.connect(this, [] { ShellOpen::openUrl(CascadeLimits::kModelUrl); });
    m_reset->clicked.connect(this, [this] { resetToDefaults(); });
    m_discard->clicked.connect(this, [this] { discard(); });
    m_save->clicked.connect(this, [this] { save(); });
    m_info->actionClicked.connect(this, [this] {
        if (!m_controller->installation().isCascade())
            m_controller->switchTo(ServerKind::Cascade);
        else if (m_controller->restartNeeded())
            m_controller->restart();
        refresh();
    });
    m_preview.changed.connect(this, [this] { refreshMemory(); });
    m_draft->take.connect(this, [this] { useDrafterFolder(draftThere()); });
    m_draft->changed.connect(this, [this] { refresh(); });
    // Another job's end lets the button act again.
    for (Signal<ModelInstallResult>* job : { &m_controller->modelInstallFinished,
                                             &m_controller->mistralModelFinished,
                                             &m_controller->mistralTrunk4Finished,
                                             &m_controller->cascadeModelFinished })
        job->connect(this, [this](const ModelInstallResult&) { refresh(); });
    for (Signal<PackageResult>* job : { &m_controller->serverInstallFinished,
                                        &m_controller->mistralInstallFinished,
                                        &m_controller->cascadeInstallFinished })
        job->connect(this, [this](const PackageResult&) { refresh(); });
    m_controller->cascadeServerProbed.connect(
        this, [this](const std::string& folder, const CascadeCheck::ServerProbe& probe) {
            // The setup probes folders too, and keeps its own; what the
            // kept one takes is known from now on.
            if (folder == m_asked) {
                m_asked.clear();
                m_serverError = probe.problem;
                if (probe.ok())
                    m_controller->setCascadeFolders(folder, m_controller->cascadeModelFolder(), &m_serverError);
            }
            refresh();
        });
    m_controller->statusChanged.connect(this, [this](const ServerStatus&) { refresh(); });
    m_controller->serverOptionsChanged.connect(this, [this] { refresh(); });
    m_controller->kindChanged.connect(this, [this] { refresh(); });
    m_controller->installationChanged.connect(this, [this] {
        // Taken up where nothing typed would be lost.
        if (untouched())
            reload();
        else
            refresh();
    });
    reload();
}

CascadeSettingsPage::~CascadeSettingsPage() = default;

void CascadeSettingsPage::buildMemory(Widget* cards)
{
    CardBuilder builder(cards);
    builder.setCollapsible(true);
    m_memoryStatus = builder.header("Memory", {}, true).status;
    const Margins margins { CardBuilder::kSide, 12, CardBuilder::kSide, 12 };
    CardPart* verdict = builder.add(false, margins, CardBuilder::kRowHeight);
    verdict->layout()->setSpacing(2);
    m_memoryVerdict = PageKit::label(verdict, "", TextStyle::BodyStrong);
    verdict->layout()->addWidget(m_memoryVerdict);
    m_memoryDetail = PageKit::label(verdict, "", TextStyle::Caption, TextRole::Secondary, true);
    verdict->layout()->addWidget(m_memoryDetail);
    m_memoryNote = PageKit::label(verdict, "", TextStyle::Caption, TextRole::Secondary, true);
    verdict->layout()->addWidget(m_memoryNote);
    CardPart* bars = builder.add(false, margins, CardBuilder::kRowHeight);
    m_barsPart = bars;
    bars->layout()->setSpacing(16);
    for (MemoryBar*& bar : m_bars) {
        bar = new MemoryBar(bars);
        bars->layout()->addWidget(bar);
    }
    m_memoryCard = builder.finish();
    cards->layout()->addWidget(m_memoryCard);
    m_memoryCard->hide();
}

void CascadeSettingsPage::buildRows(Widget* cards)
{
    using S = CascadeSettings;
    using Cost = MemoryView::MemoryCost;
    const auto toggle = [](const char* field, const char* name, const char* note, const char* flag, bool S::*member,
                           Active active = always) {
        Row r { field, "Performance", name, note, flag, Kind::Toggle, active };
        r.flagMember = member;
        return r;
    };
    const auto optional = [](const char* field, const char* card, const char* name, const char* note,
                             const char* flag, std::optional<int> S::*member, const char* placeholder,
                             std::optional<Cost> cost = std::nullopt) {
        Row r { field, card, name, note, flag, Kind::OptionalNumber };
        r.optionalNumber = member;
        r.placeholder = placeholder;
        r.costPart = cost;
        return r;
    };
    constexpr const char* kConfiguration = "Configuration";
    constexpr const char* kPerformance = "Performance";

    Row context { "ctx", kConfiguration, "Context length", "Tokens a conversation may hold.", "", Kind::Context };
    context.number = &S::ctx;
    context.costPart = Cost::Context;
    Row slots { "slots", kConfiguration, "Requests at once",
                "How many requests the server works on together, from 1 to 8. More take more GPU memory.",
                CascadeFlags::kSlots, Kind::Slots };
    slots.number = &S::slots;
    slots.costPart = Cost::MoreRequests;
    slots.onlyListed = true;
    Row stride { "snapStride", kConfiguration, "Snapshot stride",
                 "A snapshot every this many tokens of a long read too; 0 off.", CascadeFlags::kSnapStride,
                 Kind::Number };
    stride.number = &S::snapStride;
    stride.onlyListed = true;
    Row host { "hostCacheGib", kConfiguration, "Conversations in RAM",
               "GiB for conversations the GPU's cache gives up: they come back without being read again. 0 off.",
               CascadeFlags::kHostCache, Kind::Number };
    host.number = &S::hostCacheGib;
    host.costPart = Cost::HostTier;
    Row calls = toggle("unknownCallsAsText", "Unknown tool calls as text",
                       "A call to a tool the request does not offer goes out as text.", CascadeFlags::kUnknownCalls,
                       &S::unknownCallsAsText);
    calls.card = kConfiguration;
    calls.onlyListed = true;
    Row alias { "alias", kConfiguration, "Model name", "The model's name in the API. Empty: the server's own.", "",
                Kind::Text };
    alias.text = &S::alias;
    Row drafter = toggle("drafter", "Draft model",
                         Machine::kX64
                             ? "Thinking and then code comes about 14 % faster, rewrites and edits 6-7 % slower."
                             : "On an RTX Spark new code comes about 14 % faster, thinking and then code 20 %. "
                               "Prompts are read 1-7 % slower.",
                         CascadeFlags::kDrafterDir, &S::drafter);
    drafter.costPart = Cost::Drafter;
    Row drafterDir { "drafterDir", kPerformance, "Draft model folder", "", CascadeFlags::kDrafterDir, Kind::Folder };
    drafterDir.text = &S::drafterDir;
    Row prompt4bit = toggle("prompt4bit", "4-bit prompt reading",
                            "Prompts are read 11-18 % faster, with slightly different numbers.",
                            CascadeFlags::kPrompt4bit, &S::prompt4bit);
    prompt4bit.onlyListed = true;

    m_rows = {
        context,
        slots,
        optional("snapshots", kConfiguration, "Snapshots",
                 "Points of a conversation kept to go on from. Empty: the server's choice.", CascadeFlags::kSnapshots,
                 &S::snapshots, "Auto", Cost::Snapshots),
        stride,
        host,
        optional("thinkingLoop", kConfiguration, "Thinking loop",
                 "This many equal tokens in a row end the thinking; 0 never. Empty: 256.", "", &S::thinkingLoop,
                 "256"),
        optional("answerRoom", kConfiguration, "Answer room",
                 "Tokens of a thinking request's limit kept for its answer; 0 none. Empty: the server's rule.", "",
                 &S::answerRoom, "-1"),
        calls,
        alias,
        toggle("copyDrafts", "Drafts from the text",
               "Words copied from the conversation are checked several at a time: faster rewrites and edits, the same "
               "answers.",
               CascadeFlags::kNoCopy, &S::copyDrafts),
        toggle("copyWide", "Wide copy rounds",
               Machine::kX64 ? "A long copy checks up to 256 tokens at a time: rewrites and edits come more than twice "
                               "as fast."
                             : "A long copy checks up to 128 tokens at a time.",
               CascadeFlags::kCopyWide, &S::copyWide, withCopy),
        drafter,
        drafterDir,
        toggle("kv8", "8-bit attention cache", "Half the memory for the context. Off: 16-bit.", CascadeFlags::kNoKv8,
               &S::kv8),
        prompt4bit,
        optional("promptChunk", kPerformance, "Prompt rows per pass",
                 "Fewer take less GPU memory and read long prompts slower. Empty: 16384.", CascadeFlags::kPromptChunk,
                 &S::promptChunk, "16384", Cost::Prompt),
        optional("warmHold", kPerformance, "Keep the GPU awake",
                 "Seconds after a request in which the next one starts at full speed; takes power. Empty: the "
                 "server's own.",
                 CascadeFlags::kWarmHold, &S::warmHold, "Auto"),
    };
    // On x64 the server works on one request at a time and reads prompts one
    // way whatever these say: nothing to set.
    if constexpr (Machine::kX64)
        std::erase_if(m_rows, [](const Row& r) {
            const std::string_view field = r.field;
            return field == "slots" || field == "prompt4bit";
        });

    const int boxWidth = settingsCardStyle().textBoxWidth;
    const int height = controlStyle().controlHeight;
    // The sliders' readouts as wide as the widest step, so they stay put
    // along their steps, and one under the other.
    const FontMetrics metrics(Typography::body());
    int widest = 0;
    for (const int tokens : CascadeLimits::kCtxSteps)
        widest = std::max(widest, metrics.horizontalAdvance(DisplayText::contextLength(tokens)));

    std::string current;
    std::unique_ptr<CardBuilder> card;
    ExpanderHeader* head = nullptr;
    const auto finishCard = [&] {
        if (card)
            cards->layout()->addWidget(card->finish());
        card.reset();
    };
    for (Row& r : m_rows) {
        if (current != r.card) {
            finishCard();
            current = r.card;
            card = std::make_unique<CardBuilder>(cards);
            card->setCollapsible(true);
            // Collapsible: its part is the header that opens and closes it.
            head = static_cast<ExpanderHeader*>(card->header(r.card, {}, false).part);
        }
        const std::string field = r.field;
        switch (r.kind) {
        case Kind::Context:
        case Kind::Slots: {
            // The value, then the slider as wide as the text boxes.
            Widget* line = PageKit::row(nullptr, controlStyle().toggleSwitchTextGap);
            r.readout = PageKit::label(line, "", TextStyle::Body);
            r.readout->setAlignment(AlignRight | AlignVCenter);
            r.readout->setMinimumSize(widest, 0);
            line->layout()->addWidget(r.readout, 0, AlignVCenter);
            r.slider = new Slider(line);
            r.slider->setStepCount(static_cast<int>(stepsOf(r.kind).size()));
            r.slider->setFixedSize(boxWidth, height);
            line->layout()->addWidget(r.slider, 0, AlignVCenter);
            r.control = line;
            const auto take = [this, field](int index) {
                if (!m_filling)
                    moveSlider(field, index);
            };
            r.slider->valueChanged.connect(this, take);
            // Let go on the step a number off the steps was shown at: a
            // choice of that step.
            r.slider->released.connect(this, take);
            break;
        }
        case Kind::Toggle:
            r.toggle = new ToggleSwitch;
            r.control = r.toggle;
            r.toggle->toggled.connect(this, [this, field](bool on) {
                if (!m_filling)
                    switchTo(field, on);
            });
            break;
        case Kind::Folder:
            // Its download left of it.
            r.control = PageKit::row(nullptr, controlStyle().spacingSmall);
            m_draft->buildButton(r.control);
            r.browse = new PushButton("Browse", PushButton::Kind::Standard, r.control);
            r.browse->setIcon(":/nibbler/icons/folder.svg");
            r.control->layout()->addWidget(r.browse, 0, AlignVCenter);
            r.browse->clicked.connect(this, [this] {
                if (const auto picked =
                        FolderDialog::pick(m_owner, "Choose the draft model's folder", m_form.drafterDir))
                    useDrafterFolder(*picked);
            });
            break;
        case Kind::Number:
        case Kind::OptionalNumber:
        case Kind::Text:
            r.box = new TextField;
            r.box->setMaxLength(ServerLimits::kTextMaxLength);
            r.box->setPlaceholder(r.placeholder);
            r.box->setFixedSize(r.kind == Kind::Text ? boxWidth : 160, height);
            r.control = r.box;
            r.box->textEdited.connect(this, [this, field](const std::string& value) { typeInto(field, value); });
            break;
        }
        r.line = card->detailRow(r.name, r.control, true);
        Widget* texts = r.line->parentWidget();
        r.part = static_cast<CardPart*>(texts->parentWidget());
        r.head = head;
        if (r.kind == Kind::Folder)
            m_draft->buildTexts(texts);
        if (r.costPart) {
            r.cost = PageKit::label(texts, "", TextStyle::Caption, TextRole::Secondary);
            r.cost->hide();
            texts->layout()->addWidget(r.cost);
        }
        if (r.kind == Kind::Context) {
            m_contextFit = PageKit::label(texts, "", TextStyle::Caption, TextRole::Secondary, true);
            m_contextFit->hide();
            texts->layout()->addWidget(m_contextFit);
        }
    }
    finishCard();
}

void CascadeSettingsPage::useServerFolder(const std::string& folder)
{
    m_serverError.clear();
    m_asked = folder;
    m_controller->probeCascadeServer(folder);
    refresh();
}

void CascadeSettingsPage::useModelFolder(const std::string& folder)
{
    const MistralCheck::ModelCheck check = CascadeCheck::checkModel(folder);
    m_checkedFolder.clear();
    m_modelError = check.problem;
    if (check.ok)
        m_controller->setCascadeFolders(m_controller->cascadeServerFolder(), folder, &m_modelError);
    refresh();
}

void CascadeSettingsPage::useDrafterFolder(const std::string& folder)
{
    // Picked to be used: on at once, unless it is no draft model, which the
    // row then says.
    m_form.drafterDir = ModelFolder::normalized(folder);
    m_drafterChecked.clear();
    m_form.drafter = true;
    fill();
    edited();
}

CascadeSettingsPage::Row* CascadeSettingsPage::row(const std::string& field)
{
    for (Row& r : m_rows)
        if (field == r.field)
            return &r;
    return nullptr;
}

const CascadeSettingsPage::Row* CascadeSettingsPage::row(const std::string& field) const
{
    for (const Row& r : m_rows)
        if (field == r.field)
            return &r;
    return nullptr;
}

bool CascadeSettingsPage::untouched() const
{
    return m_form == m_saved && m_typed.empty();
}

void CascadeSettingsPage::reload()
{
    m_saved = m_controller->cascadeSettings();
    m_form = m_saved;
    m_typed.clear();
    fill();
    refresh();
}

void CascadeSettingsPage::fill()
{
    m_filling = true;
    for (Row& r : m_rows) {
        // One typed that is no number stays as it is typed.
        if (m_typed.count(r.field))
            continue;
        switch (r.kind) {
        case Kind::Toggle:
            r.toggle->setOn(m_form.*r.flagMember);
            break;
        case Kind::Number:
            r.box->setText(std::to_string(m_form.*r.number));
            break;
        case Kind::OptionalNumber: {
            const std::optional<int>& value = m_form.*r.optionalNumber;
            r.box->setText(value ? std::to_string(*value) : std::string());
            break;
        }
        case Kind::Text:
            r.box->setText(m_form.*r.text);
            break;
        case Kind::Context:
        case Kind::Slots:
            showSlider(r);
            break;
        case Kind::Folder:
            break;
        }
    }
    m_filling = false;
}

void CascadeSettingsPage::showSlider(Row& r)
{
    // Off the steps: the thumb on the nearest, the number in the readout.
    const std::span<const int> steps = stepsOf(r.kind);
    const int value = m_form.*r.number;
    size_t nearest = 0;
    for (size_t i = 1; i < steps.size(); ++i)
        if (std::abs(steps[i] - value) < std::abs(steps[nearest] - value))
            nearest = i;
    const bool filling = std::exchange(m_filling, true);
    r.slider->setValue(static_cast<int>(nearest));
    m_filling = filling;
    r.readout->setText(r.kind == Kind::Slots      ? std::to_string(value)
                       : steps[nearest] == value ? DisplayText::contextLength(value)
                                                 : DisplayText::count(value));
}

void CascadeSettingsPage::edited()
{
    m_justSaved = false;
    m_error.clear();
    refresh();
}

void CascadeSettingsPage::moveSlider(const std::string& field, int index)
{
    Row* r = row(field);
    if (!r || !r->slider)
        return;
    const std::span<const int> steps = stepsOf(r->kind);
    m_form.*r->number = steps[static_cast<size_t>(std::clamp(index, 0, static_cast<int>(steps.size()) - 1))];
    showSlider(*r);
    edited();
}

int CascadeSettingsPage::sliderValue(const std::string& field) const
{
    const Row* r = row(field);
    return r && r->slider ? r->slider->value() : -1;
}

std::string CascadeSettingsPage::sliderReadout(const std::string& field) const
{
    const Row* r = row(field);
    return r && r->readout ? r->readout->text() : std::string();
}

void CascadeSettingsPage::typeInto(const std::string& field, const std::string& text)
{
    Row* r = row(field);
    if (!r || !r->box || m_filling)
        return;
    if (r->box->text() != text) {
        m_filling = true;
        r->box->setText(text);
        m_filling = false;
    }
    m_typed.erase(field);
    if (r->kind == Kind::Text)
        m_form.*r->text = trimmed(text);
    else if (r->kind == Kind::OptionalNumber && trimmed(text).empty())
        (m_form.*r->optionalNumber).reset();
    else if (const std::optional<int> value = parseInt(text); value && r->kind == Kind::OptionalNumber)
        m_form.*r->optionalNumber = *value;
    else if (value)
        m_form.*r->number = *value;
    else
        m_typed[field] = text;
    edited();
}

void CascadeSettingsPage::switchTo(const std::string& field, bool on)
{
    Row* r = row(field);
    if (!r || !r->toggle)
        return;
    if (r->toggle->isOn() != on) {
        m_filling = true;
        r->toggle->setOn(on);
        m_filling = false;
    }
    m_form.*r->flagMember = on;
    edited();
}

const std::string& CascadeSettingsPage::drafterProblem()
{
    if (m_form.drafterDir.empty()) {
        m_drafterChecked.clear();
        m_drafterProblem.clear();
    } else if (m_drafterChecked != m_form.drafterDir) {
        m_drafterChecked = m_form.drafterDir;
        m_drafterProblem = CascadeCheck::drafterProblem(m_form.drafterDir);
    }
    return m_drafterProblem;
}

bool CascadeSettingsPage::canSave() const
{
    if (m_form == m_saved || !m_typed.empty())
        return false;
    // A draft model that is none would stop the server's start.
    if (m_form.drafter && !m_drafterProblem.empty())
        return false;
    // The network's are Home's, which says there what is wrong with it.
    const std::vector<MistralProblem> problems = cascadeProblems(m_form);
    return std::none_of(problems.begin(), problems.end(),
                        [this](const MistralProblem& p) { return row(p.field) != nullptr; });
}

bool CascadeSettingsPage::save()
{
    if (!canSave())
        return false;
    // The network as it is kept now: a save here never undoes one made on
    // Home.
    CascadeSettings settings = m_controller->cascadeSettings();
    takeFields(settings, m_form);
    std::string error;
    if (!m_controller->saveCascadeSettings(settings, &error)) {
        m_error = error.empty() ? std::string("The settings could not be saved.") : error;
        m_justSaved = false;
        refresh();
        return false;
    }
    m_error.clear();
    m_justSaved = true;
    reload();
    return true;
}

void CascadeSettingsPage::discard()
{
    m_error.clear();
    m_justSaved = false;
    reload();
}

void CascadeSettingsPage::resetToDefaults()
{
    // The network kept, as on the other servers' pages, and the draft
    // model's folder: off, it is there for the next time.
    CascadeSettings defaults;
    defaults.drafterDir = m_form.drafterDir;
    takeFields(m_form, defaults);
    m_typed.clear();
    fill();
    edited();
}

std::string CascadeSettingsPage::serverLine() const
{
    return m_serverLine->text();
}

std::string CascadeSettingsPage::modelLine() const
{
    return m_modelLine->text();
}

std::string CascadeSettingsPage::rowLine(const std::string& field) const
{
    const Row* r = row(field);
    return r ? r->line->text() : std::string();
}

bool CascadeSettingsPage::rowEnabled(const std::string& field) const
{
    const Row* r = row(field);
    return r && (r->browse ? r->browse : r->control)->isEnabled();
}

bool CascadeSettingsPage::rowShown(const std::string& field) const
{
    const Row* r = row(field);
    return r && !r->head->leavesOut(r->part);
}

std::string CascadeSettingsPage::stateText() const
{
    return m_info->isHidden() ? std::string() : m_info->title() + " " + m_info->message();
}

std::string CascadeSettingsPage::stateAction() const
{
    return m_info->isHidden() ? std::string() : m_info->action();
}

void CascadeSettingsPage::clickStateAction()
{
    if (!stateAction().empty())
        m_info->actionClicked.emit();
}

bool CascadeSettingsPage::browseEnabled() const
{
    return m_serverBrowse->isEnabled() && m_modelBrowse->isEnabled();
}

void CascadeSettingsPage::showEvent()
{
    Widget::showEvent();
    m_checkedFolder.clear();
    m_drafterChecked.clear();
    if (untouched())
        reload();
    else
        refresh();
}

const MistralCheck::ModelCheck& CascadeSettingsPage::model() const
{
    const ServerController::Installation& installed = m_controller->installation();
    return installed.isCascade() ? installed.cascade.model : m_check;
}

void CascadeSettingsPage::refresh()
{
    const ServerController::Installation& installed = m_controller->installation();
    const bool active = installed.isCascade();
    const bool running = active && (m_controller->serverActive() || m_controller->switching());
    m_options = m_controller->cascadeOptions();

    // The folders: what is wrong with the one just picked, else the one
    // kept, else what goes here.
    const auto folder = [](Label* line, const std::string& error, const std::string& kept, const char* what) {
        line->setTextRole(error.empty() ? TextRole::Secondary : TextRole::Critical);
        line->setText(!error.empty()  ? error
                      : !kept.empty() ? Paths::toNative(kept)
                                      : std::string(what));
    };
    const std::string server = m_controller->cascadeServerFolder();
    const std::string modelFolder = m_controller->cascadeModelFolder();
    std::string serverError = m_serverError;
    if (serverError.empty() && !server.empty() && MistralCheck::findExe(server).empty())
        serverError = std::string("There is no ") + kServerExeName + " in " + Paths::toNative(server) + ".";
    std::string modelError = m_modelError;
    if (!active && modelFolder != m_checkedFolder) {
        m_check = modelFolder.empty() ? MistralCheck::ModelCheck() : CascadeCheck::checkModel(modelFolder);
        m_checkedFolder = modelFolder;
    }
    const MistralCheck::ModelCheck& check = model();
    if (modelError.empty() && !modelFolder.empty() && !check.ok)
        modelError = check.problem + " " + Paths::toNative(modelFolder);
    folder(m_serverLine, serverError, server, "The folder with the server's program, used where it is.");
    if (!m_asked.empty() && m_controller->cascadeProbeRunning()) {
        m_serverLine->setTextRole(TextRole::Secondary);
        m_serverLine->setText("Checking the folder.");
    }
    folder(m_modelLine, modelError, modelFolder, "The folder with the model's files, used where it is.");
    m_serverBrowse->setEnabled(!running && !m_controller->cascadeProbeRunning());
    m_modelBrowse->setEnabled(!running);

    refreshRows();

    m_save->setEnabled(canSave());
    m_discard->setEnabled(!untouched());
    if (running)
        m_justSaved = false;
    const auto show = [this](InfoBar::Severity severity, const char* title, const std::string& message,
                             const char* action) {
        m_info->setSeverity(severity);
        m_info->setTitle(title);
        m_info->setMessage(message);
        m_info->setAction(action);
        m_info->show();
    };
    if (!m_error.empty())
        show(InfoBar::Severity::Error, "Not saved", m_error, "");
    else if (active && m_controller->restarting())
        show(InfoBar::Severity::Informational, "Restarting",
             "The server is loading the model again with these settings.", "");
    else if (active && m_controller->restartNeeded())
        show(InfoBar::Severity::Warning, "Saved", "The server goes on with its old settings until it is restarted.",
             "Restart now");
    else if (!active && m_controller->canSwitchTo(ServerKind::Cascade) && check.ok)
        show(InfoBar::Severity::Informational, "Ready",
             std::string("The active model is ") + ServerKinds::modelName(m_controller->kind())
                 + ". A switch unloads it and loads this one.",
             "Switch to this model");
    else if (m_justSaved)
        show(InfoBar::Severity::Success, "Saved", "Read by the server as it starts.", "");
    else
        m_info->hide();
    requestMemory();
    updateGeometry();
}

void CascadeSettingsPage::refreshRows()
{
    const std::vector<MistralProblem> problems = cascadeProblems(m_form);
    for (Row& r : m_rows) {
        const bool listed = !m_options.known || !*r.flag || m_options.supports(r.flag);
        if (r.onlyListed)
            r.head->setPartShown(r.part, m_options.known && listed);
        // The folder's Browse alone: a download under way can be stopped
        // whatever the server takes.
        (r.browse ? r.browse : r.control)->setEnabled(listed && r.active(m_form));
        std::string problem = m_typed.count(r.field) ? "A whole number." : "";
        for (const MistralProblem& p : problems)
            if (problem.empty() && p.field == r.field)
                problem = p.message;
        const bool folder = r.kind == Kind::Folder;
        // Read also with the draft model off: the folder is kept for later,
        // and a wrong one said before it is turned on.
        if (folder && problem.empty())
            problem = drafterProblem();
        if (r.box)
            r.box->setInvalid(!problem.empty());
        if (!problem.empty()) {
            r.line->setTextRole(TextRole::Critical);
            r.line->setText(problem);
        } else if (!listed) {
            r.line->setTextRole(TextRole::Caution);
            r.line->setText(std::string("This server does not take ") + r.flag + ".");
        } else {
            r.line->setTextRole(TextRole::Secondary);
            r.line->setText(folder ? draftLine() : std::string(r.note));
        }
    }
    refreshDraft();
}

std::string CascadeSettingsPage::draftThere() const
{
    return m_controller->cascadeDraftThere(model().folder);
}

std::string CascadeSettingsPage::draftLine() const
{
    if (!m_form.drafterDir.empty())
        return Paths::toNative(m_form.drafterDir);
    const std::string there = draftThere();
    if (!there.empty())
        return "On this PC already: " + Paths::toNative(there);
    return DisplayText::bytes(m_controller->inspectCascadeDraft().bytesTotal)
         + " from Hugging Face, or a folder you have, used where it is.";
}

void CascadeSettingsPage::refreshDraft()
{
    // No such row on x64.
    if (!row("drafterDir"))
        return;
    using Has = SideDownloadButton::Row::Has;
    SideDownloadButton::Row now;
    now.on = rowEnabled("drafterDir");
    now.there = !draftThere().empty();
    if (!m_form.drafterDir.empty()) {
        if (ModelFolder::same(m_form.drafterDir, m_controller->cascadeOwnDraftFolder())) {
            // The application's own: whole, or offered to be completed.
            if (m_controller->inspectCascadeDraft().complete()) {
                now.has = Has::This;
                if (m_form.drafter && !m_saved.usesDrafter())
                    now.note = "Downloaded. Save turns it on.";
            }
        } else if (drafterProblem().empty()) {
            now.has = Has::Own;
        }
    }
    m_draft->refresh(now);
}

// ---------------------------------------------------------------------
// The memory
// ---------------------------------------------------------------------

void CascadeSettingsPage::requestMemory()
{
    const std::string exe = MistralCheck::findExe(m_controller->cascadeServerFolder());
    // Asked only while the page is on show: the plans are for someone
    // looking at them.
    if (exe.empty() || !model().ok || !m_options.known || !m_options.supports(CascadeFlags::kPlan)
        || m_controller->installing() || !isVisible()) {
        refreshMemory();
        return;
    }
    // The port of the server that runs, whichever it is: it would be
    // stopped for this start, and the plan counts it so.
    const int port = m_controller->servingPort();
    const std::string models = model().folder;
    const auto ask = [&](CascadeSettings settings) {
        MemoryPreview::Ask out;
        // The network is no part of what a plan costs.
        CascadeSettings memory;
        takeFields(memory, settings);
        memory.alias.clear();
        for (const std::string& argument : CascadeCommand::arguments(memory, models, m_options))
            out.key += argument + "\n";
        settings.port = port;
        out.run = [exe, arguments = CascadeCommand::arguments(settings, models, m_options)](
                      std::string* error, const std::function<bool()>& cancelled) {
            return ServerMemory::runPlanWith(exe, arguments, error, cancelled);
        };
        return out;
    };
    MemoryPreview::Asks asks;
    asks.form = ask(m_form);
    asks.saved = ask(m_saved);
    asks.scope = std::string(m_controller->serverActive() ? "loaded\n" : "\n") + exe + "\n" + m_options.toText();
    m_preview.request(std::move(asks));
    refreshMemory();
}

void CascadeSettingsPage::showMemoryLine(const std::string& line)
{
    m_memoryVerdict->hide();
    m_memoryNote->hide();
    m_barsPart->hide();
    m_memoryStatus->setText({});
    m_memoryDetail->setText(line);
    m_memoryDetail->show();
}

void CascadeSettingsPage::refreshMemory()
{
    // Without the server or its model there is nothing to plan: the folders
    // above say so.
    const bool there = m_options.known && model().ok && !m_controller->installing();
    const bool plans = there && m_options.supports(CascadeFlags::kPlan);
    const std::optional<MemoryPlan>& plan = m_preview.formPlan();
    const bool figures = plans && plan && plan->hasParts;
    m_memoryCard->setVisible(there);

    for (Row& r : m_rows) {
        if (!r.cost)
            continue;
        const std::string text = figures ? MemoryView::costText(*plan, *r.costPart) : std::string();
        r.cost->setText(text);
        r.cost->setVisible(!text.empty());
    }
    // The server takes what of the context fits: said where that is less
    // than asked, by the plan of the form as it is.
    const bool less = figures && plan->ok && m_preview.formCurrent() && plan->contextTokens > 0
        && plan->contextTokens < m_form.ctx;
    m_contextFit->setText(!less ? std::string()
                                : "With these settings: " + DisplayText::count(plan->contextTokens)
                                      + (m_form.slots > 1
                                             ? " tokens per request. Fewer requests at once leave more."
                                             : " tokens fit."));
    m_contextFit->setVisible(less);

    auto* head = static_cast<CardPart*>(m_barsPart)->owner();
    head->setPartShown(static_cast<CardPart*>(m_barsPart), figures);
    if (!there) {
        updateGeometry();
        return;
    }
    if (!figures) {
        showMemoryLine(!plans                  ? "This server does not say what its settings take. A newer one does."
                       : m_preview.busy()      ? std::string("Checking what these settings take.")
                       : plan && !plan->ok     ? plan->error
                       : !m_preview.error().empty()
                           ? "What these settings take could not be found out: " + m_preview.error()
                           : std::string("This server does not say what its settings take. A newer one does."));
        updateGeometry();
        return;
    }
    // The estimates of a plan made with the Qwen server's model loaded are
    // that server's rules: this one's figures as they come.
    const bool loaded = m_controller->serverActive();
    const auto asItIs = [](MemoryPlan p) {
        p.kvFromUnloaded = true;
        p.snapshotsAuto = false;
        return p;
    };
    const MemoryPicture now = MemoryView::picture(asItIs(*plan), loaded);
    m_memoryVerdict->setText(now.verdict);
    m_memoryVerdict->setTextRole(!now.fits ? TextRole::Critical : now.loaded ? TextRole::Primary : TextRole::Success);
    m_memoryVerdict->show();
    m_memoryDetail->setText(now.detail);
    m_memoryDetail->setVisible(!now.detail.empty());
    for (size_t i = 0; i < 2; ++i) {
        const bool bar = i < now.bars.size();
        m_bars[i]->setVisible(bar);
        if (bar)
            m_bars[i]->setModel(now.bars[i]);
        m_bars[i]->setMarker(-1.0);
    }
    std::string status;
    std::string note;
    const std::optional<MemoryPlan>& saved = m_preview.savedPlan();
    if (m_form == m_saved) {
        status = !now.fits ? "Does not fit" : now.loaded ? "With the model loaded" : "Fits";
        note = "The bars show the memory with the settings saved.";
    } else if (saved && saved->hasParts) {
        const MemoryPicture before = MemoryView::picture(asItIs(*saved), loaded);
        const std::string delta = MemoryView::deltaText(MemoryView::difference(before, now));
        status = delta.empty() ? std::string("After Save: no change") : "After Save: " + delta;
        for (size_t i = 0; i < 2 && i < now.bars.size() && i < before.bars.size(); ++i)
            m_bars[i]->setMarker(before.bars[i].othersBytes + before.bars[i].needBytes());
        note = "The bars show the memory after Save; the mark on each is where it is now.";
    } else {
        status = "After Save";
        note = "The bars show the memory after Save.";
    }
    // The GPU's share is the user's to set: what to set it to where these
    // settings do not fit, and on a PC with 64 GB, where a large one leaves
    // Windows short.
    if (!now.fits && !plan->advice.empty())
        note = plan->advice;
    else if (plan->minShareGb > 0 && plan->maxShareGb > 0 && plan->facts.installedBytes > 0
             && plan->facts.installedBytes <= 65 * MemoryView::kGiB)
        note += format(" On this 64 GB PC a GPU share of %d to %d GB fits them.", plan->minShareGb, plan->maxShareGb);
    // A GPU without room for the whole model, on x64: how much it has.
    if (now.fits && plan->expertsGpu < plan->expertsTotal)
        note += format(" The GPU holds %d %% of the model's experts, the processor computes the rest. A shorter "
                       "context leaves the GPU room for more, which is faster.",
                       plan->expertsGpu * 100 / plan->expertsTotal);
    if (m_preview.busy() || !m_preview.formCurrent())
        status = "Checking";
    m_memoryStatus->setText(status);
    m_memoryNote->setText(note);
    m_memoryNote->show();
    updateGeometry();
}

bool CascadeSettingsPage::memoryShown() const
{
    return !m_memoryCard->isHidden();
}

std::string CascadeSettingsPage::memoryStatus() const
{
    return memoryShown() ? m_memoryStatus->text() : std::string();
}

std::string CascadeSettingsPage::memoryText() const
{
    return !memoryShown()                 ? std::string()
           : m_memoryVerdict->isHidden() ? m_memoryDetail->text()
                                         : m_memoryVerdict->text();
}

std::string CascadeSettingsPage::memoryNote() const
{
    return memoryShown() && !m_memoryNote->isHidden() ? m_memoryNote->text() : std::string();
}

MemoryBar* CascadeSettingsPage::memoryBar(int index) const
{
    if (index < 0 || index > 1 || !memoryShown() || m_barsPart->isHidden() || m_bars[index]->isHidden())
        return nullptr;
    return m_bars[index];
}

std::string CascadeSettingsPage::memoryCost(const std::string& field) const
{
    const Row* r = row(field);
    return r && r->cost && !r->cost->isHidden() ? r->cost->text() : std::string();
}

std::string CascadeSettingsPage::contextFit() const
{
    return m_contextFit->isHidden() ? std::string() : m_contextFit->text();
}

} // namespace nibbler
