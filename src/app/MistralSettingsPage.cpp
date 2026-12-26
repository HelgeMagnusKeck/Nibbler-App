// The Mistral 5 Nano server's start options as a settings page: a table of
// rows, each bound to a field of MistralSettings, checked as typed and
// saved through ServerController::saveMistralSettings(); beside the 4-bit
// side file's field, the button that downloads it.

#include "MistralSettingsPage.h"

#include "CardBuilder.h"
#include "DisplayText.h"
#include "MemoryBar.h"
#include "PageKit.h"
#include "ServerController.h"

#include "core/utils/Paths.h"
#include "core/utils/StringUtils.h"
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
#include <memory>

namespace nibbler {

namespace {

constexpr int kCardGap = 12;
constexpr int kTextMaxLength = 1024;

// Context and Slots: a number on a slider, as the Qwen server's page has them.
// The network has no rows here: it is on Home's Server card, as the Qwen
// server's is.
// FolderSwitch: a switch whose setting is a folder, empty for off.
enum class Kind { Toggle, FolderSwitch, Number, OptionalNumber, Text, Context, Slots };

// Ultra mode's row, over its parts' (kMistralUltraParts).
constexpr const char* kUltra = "ultra";

// Whether the server takes any of Ultra mode's parts.
bool takesUltra(const ServerOptions& options)
{
    return !options.known
        || std::any_of(std::begin(kMistralUltraParts), std::end(kMistralUltraParts),
                       [&options](const MistralUltraPart& part) { return options.supports(part.option); });
}

// Whether a row acts, as far as the other settings go.
using Active = bool (*)(const MistralSettings&);

bool always(const MistralSettings&) { return true; }
bool withHead8(const MistralSettings& s) { return s.head8; }
bool withTrunk8(const MistralSettings& s) { return s.trunk8; }
bool withTrunk4(const MistralSettings& s) { return s.trunk4; }
bool withKv8(const MistralSettings& s) { return s.kv8; }
bool withMtp(const MistralSettings& s) { return s.mtp > 0; }
bool withCopy(const MistralSettings& s) { return s.copy > 0; }
bool withWideCopy(const MistralSettings& s) { return s.copy >= MistralLimits::kCopyWideMinCopy; }
bool withMoeSparse(const MistralSettings& s) { return s.moeSparse; }
bool withCache(const MistralSettings& s) { return s.cache; }
bool withKvDisk(const MistralSettings& s) { return s.cache && !s.kvDiskDir.empty(); }
bool withVision(const MistralSettings& s) { return s.vision; }
bool withImageFetch(const MistralSettings& s) { return s.vision && s.imageFetch; }

std::optional<int> parseInt(const std::string& text)
{
    int value = 0;
    const char* end = text.data() + text.size();
    const auto [at, error] = std::from_chars(text.data(), end, value);
    if (error != std::errc() || at != end || text.empty())
        return std::nullopt;
    return value;
}

} // namespace

struct MistralSettingsPage::Row {
    const char* field;
    const char* card;
    const char* name;
    const char* note;
    // The option it passes, "" for one always passed.
    const char* flag;
    Kind kind;
    Active active;
    bool MistralSettings::*flagMember = nullptr;
    int MistralSettings::*number = nullptr;
    std::optional<int> MistralSettings::*optionalNumber = nullptr;
    std::string MistralSettings::*text = nullptr;
    // An empty box's grey text: the server's own value.
    const char* placeholder = nullptr;
    // A part of Ultra mode: under its row, off while that is off.
    bool ultraPart = false;

    TextField* box = nullptr;
    ToggleSwitch* toggle = nullptr;
    Slider* slider = nullptr;
    Label* readout = nullptr;
    Label* line = nullptr;
    Widget* control = nullptr;
    // The row itself, a part of its card.
    CardPart* cardPart = nullptr;
    // The part of the memory plan it governs, where one, and the line on
    // what that takes, under its own.
    std::optional<MemoryView::MemoryCost> costPart = std::nullopt;
    Label* cost = nullptr;
};

MistralSettingsPage::MistralSettingsPage(ServerController* controller, Widget* parent)
    : Widget(parent)
    , m_controller(controller)
    , m_trunk4(std::make_unique<SideDownloadButton>(controller, SideDownload::mistralTrunk4(controller),
                                                    "Use downloaded"))
{
    const NavigationStyle style = navigationStyle();
    auto* layout = new VBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    Widget* header = PageKit::column(this, 4);
    header->layout()->setContentsMargins(style.pageLeft, style.pageTop, style.pageMargin, 16);
    header->layout()->addWidget(PageKit::label(header, "Model", TextStyle::Title));
    m_folders = PageKit::label(header, "", TextStyle::Body, TextRole::Secondary, true);
    header->layout()->addWidget(m_folders);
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
    buildRows(page);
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

    m_reset->clicked.connect(this, [this] { resetToDefaults(); });
    m_discard->clicked.connect(this, [this] { discard(); });
    m_save->clicked.connect(this, [this] { save(); });
    m_info->actionClicked.connect(this, [this] {
        if (m_controller->restartNeeded())
            m_controller->restart();
        refresh();
    });
    m_controller->statusChanged.connect(this, [this](const ServerStatus&) { refresh(); });
    m_controller->serverOptionsChanged.connect(this, [this] { refresh(); });
    m_controller->installationChanged.connect(this, [this] {
        // Taken up where nothing typed would be lost.
        if (m_form == m_saved && m_typed.empty())
            reload();
        else
            refresh();
    });
    m_trunk4->take.connect(
        this, [this] { typeInto("trunk4File", Paths::toNative(m_controller->mistralTrunk4File())); });
    m_trunk4->changed.connect(this, [this] { refresh(); });
    m_controller->mistralTrunk4Checked.connect(this, [this](const std::string&) { refresh(); });
    // Another job's end lets the button act again.
    m_controller->mistralModelFinished.connect(this, [this](const ModelInstallResult&) { refresh(); });
    m_controller->modelInstallFinished.connect(this, [this](const ModelInstallResult&) { refresh(); });
    m_controller->mistralInstallFinished.connect(this, [this](const PackageResult&) { refresh(); });
    m_controller->serverInstallFinished.connect(this, [this](const PackageResult&) { refresh(); });
    reload();
}

MistralSettingsPage::~MistralSettingsPage() = default;

void MistralSettingsPage::buildRows(Widget* page)
{
    using S = MistralSettings;
    const auto toggle = [](const char* field, const char* card, const char* name, const char* note,
                           const char* flag, bool S::*member, Active active = always) {
        Row r { field, card, name, note, flag, Kind::Toggle, active };
        r.flagMember = member;
        return r;
    };
    const auto number = [](const char* field, const char* card, const char* name, const char* note,
                           const char* flag, int S::*member, Active active = always) {
        Row r { field, card, name, note, flag, Kind::Number, active };
        r.number = member;
        return r;
    };
    const auto slider = [](const char* field, const char* card, const char* name, const char* note,
                           const char* flag, int S::*member, Kind kind) {
        Row r { field, card, name, note, flag, kind, always };
        r.number = member;
        return r;
    };
    const auto text = [](const char* field, const char* card, const char* name, const char* note,
                         const char* flag, std::string S::*member, Active active = always,
                         Kind kind = Kind::Text) {
        Row r { field, card, name, note, flag, kind, active };
        r.text = member;
        return r;
    };
    const auto optional = [](const char* field, const char* card, const char* name, const char* note,
                             const char* flag, std::optional<int> S::*member, const char* placeholder,
                             Active active = always) {
        Row r { field, card, name, note, flag, Kind::OptionalNumber, active };
        r.optionalNumber = member;
        r.placeholder = placeholder;
        return r;
    };

    m_rows = {
        slider("ctx", "Configuration", "Context length",
               "Tokens asked for; the server takes as much of it as fits the GPU's free memory.", "--ctx",
               &S::ctx, Kind::Context),
        slider("slots", "Configuration", "Requests at once", "Each one a slot of the context.", "", &S::slots,
               Kind::Slots),
        toggle("ctxStrict", "Configuration", "Exact context",
               "Stops the start where the context does not fit, rather than taking less. Default: off.",
               "--ctx-strict", &S::ctxStrict),
        toggle("cache", "Configuration", "Conversation cache",
               "A conversation's next request reads only what is new.", "--no-cache", &S::cache),
        Row { "snapshots", "Configuration", "Snapshots", "Per request; empty: the server's choice.",
              "--snapshots", Kind::OptionalNumber, withCache },
        optional("thinkingLoop", "Thinking", "Thinking loop",
                 "This many equal tokens in a row end the thinking; 0 never. Empty: 256.", "--thinking-loop",
                 &S::thinkingLoop, "256"),
        optional("answerRoom", "Thinking", "Answer room",
                 "Tokens of a thinking request's limit kept for its answer; 0 none. Empty: -1, the server's rule.",
                 "--answer-room", &S::answerRoom, "-1"),
        toggle("vision", "Pictures", "Pictures",
               "Lets requests carry pictures. Off leaves the image encoder out of memory.", "--no-vision",
               &S::vision),
        toggle("imageFetch", "Pictures", "Pictures from links", "Fetches pictures from web links in requests.",
               "--no-image-fetch", &S::imageFetch, withVision),
        toggle("imageFetchPrivate", "Pictures", "Links to private addresses",
               "Also from this PC and the local network. Off: public addresses only.", "--image-fetch-private",
               &S::imageFetchPrivate, withImageFetch),
        optional("imageSize", "Pictures", "Largest picture", "Its longer side in pixels. Empty: 1540.",
                 "--image-size", &S::imageSize, "1540", withVision),
        optional("imageCacheMib", "Pictures", "Picture cache", "In MiB. Empty: 256.", "--image-cache-mib",
                 &S::imageCacheMib, "256", withVision),
        text("alias", "Compatibility", "Model name", "The model's name in the API. Empty: mistral-5-nano.",
             "--alias", &S::alias),
        toggle("unknownCallsAsText", "Compatibility", "Unknown tool calls as text",
               "A call to a tool the request does not offer goes out as text, as up to 0.4.12. Default: off.",
               "--unknown-calls-as-text", &S::unknownCallsAsText),
        text("buildInfo", "Compatibility", "Build info", "What /props says the server is. Empty: its own.",
             "--build-info", &S::buildInfo),
        toggle("trunk8", "Performance", "8-bit trunk", "The block linears as 8-bit rows.", "--trunk8",
               &S::trunk8),
        toggle("head8", "Performance", "8-bit output head", "The output head as 8-bit rows.", "--head8",
               &S::head8),
        toggle("headScreen", "Performance", "Head screen",
               "The 8-bit head screened by a 4-bit copy. Only with the 8-bit head.", "--head-screen",
               &S::headScreen, withHead8),
        number("promptA8", "Performance", "8-bit prompt rows",
               "0 off, 1 a scale per row, 2 a scale per 32 values. Only with the 8-bit trunk.", "--prompt-a8",
               &S::promptA8, withTrunk8),
        toggle("trunk4", "Performance", "4-bit trunk",
               "The block linears as NVFP4: faster, a little less exact. Best with a calibrated side file.",
               "--trunk4", &S::trunk4),
        text("trunk4Groups", "Performance", "4-bit groups",
             "Of gdp, dsa, dense, shared, latent and mtp, joined by commas.", "--trunk4", &S::trunk4Groups,
             withTrunk4),
        text("trunk4Skip", "Performance", "Blocks left out of 4-bit",
             "Block numbers 0 to 39 and ranges, as 0-2,12. Empty: none.", "--trunk4-skip", &S::trunk4Skip,
             withTrunk4),
        text("trunk4File", "Performance", "4-bit side file",
             "Its calibrated values (*.safetensors), a little more exact. Download fetches it. Empty: rounded "
             "as the model loads.",
             "--trunk4-file", &S::trunk4File, withTrunk4),
        toggle("promptT4x2", "Performance", "Two-term FP4 prompt rows", "Only with the 4-bit trunk.",
               "--prompt-t4x2", &S::promptT4x2, withTrunk4),
        toggle("promptMoe4", "Performance", "Prompt experts on FP4",
               "The prompt's routed experts on two-term FP4 rows.", "--prompt-moe4", &S::promptMoe4),
        toggle("kv8", "Performance", "FP8 caches", "The attention caches in FP8: twice the context.", "--kv8",
               &S::kv8),
        toggle("moeSparse", "Performance", "Sparse experts", "The experts' w2 over the hidden units in use.",
               "--moe-sparse", &S::moeSparse),
        toggle("expertS2", "Performance", "2-bit expert scales",
               "Off: E4M3 scales, the same output with 4.6 GiB more memory. Only with sparse experts.",
               "--no-expert-s2", &S::expertS2, withMoeSparse),
        number("expertsHostGib", "Performance", "Experts in RAM",
               "GiB of the least used experts read from RAM, which leaves more GPU memory for context; writing a "
               "little slower. 0 off. Only with sparse experts.",
               "--experts-host-gib", &S::expertsHostGib, withMoeSparse),
        number("mtp", "Performance", "MTP drafts", "Drafts a round from the model's own MTP head; 0 off.",
               "--mtp", &S::mtp),
        number("mtpHot", "Performance", "Frequent ids", "The MTP head over this many ids; 0 the whole head.",
               "--mtp-hot", &S::mtpHot, withMtp),
        number("copy", "Performance", "Copy drafts", "Drafts a round copied from the context; 0 off.", "--copy",
               &S::copy),
        toggle("copyWide", "Performance", "Wide copy rounds",
               "A long verbatim copy checks up to 128 tokens a round: faster rewrites, the same output. "
               "Only with 16 or more copy drafts. Default: on.",
               "--copy-wide", &S::copyWide, withWideCopy),
        number("copyCorpusMib", "Performance", "Drafts from earlier requests",
               "MiB of RAM that keep what earlier requests wrote as drafts: a retried request comes faster, with "
               "the same answers. A request's speed can then show that another user's text was alike. 0 off. "
               "Only with copy drafts.",
               "--copy-corpus", &S::copyCorpusMib, withCopy),
        number("snapStride", "Performance", "Snapshot stride",
               "A snapshot every this many tokens of a long read; 0 off.", "--snap-stride", &S::snapStride,
               withCache),
        // Its line names the folder: refresh() writes it.
        text("kvDiskDir", "Performance", "Keep conversations across restarts", "", "--kv-disk-dir", &S::kvDiskDir,
             withCache, Kind::FolderSwitch),
        optional("kvDiskGib", "Performance", "Disk space for kept conversations",
                 "The most the folder holds, in GiB; the newest conversations stay. Empty: 8.", "--kv-disk-gib",
                 &S::kvDiskGib, "8", withKvDisk),
        number("promptChunk", "Performance", "Prompt rows per pass", "0 the engine's own.",
               "--prompt-chunk", &S::promptChunk),
        number("promptBudget", "Performance", "Prompt rows per round",
               "While others write; 0 a whole chunk.", "--prompt-budget", &S::promptBudget),
        // Ultra mode last, its parts under it, as the Qwen page has Ultra
        // mode: a switch each, in the rows its own opens and closes, off
        // while it is off (refresh()). No option of its own: the parts are
        // the server's.
        toggle(kUltra, "Performance", "Ultra mode",
               "Reads and writes a little faster and shares the memory between requests. The text can differ "
               "slightly, with no measurable loss. Default: off.",
               "", &S::ultra),
        toggle("router8", "Performance", "8-bit expert routers",
               "The expert routers in 8 bits too: a little faster. Only with the 8-bit trunk.", "--router8",
               &S::router8, withTrunk8),
        toggle("mtpAuto", "Performance", "MTP drafts as they pay",
               "Each round drafts only as many as their odds pay for; meant for 3 MTP drafts.", "--mtp-auto",
               &S::mtpAuto, withMtp),
        toggle("mtpSample", "Performance", "Sampled MTP drafts",
               "With a temperature above 0 more drafts are kept: prose a little faster and just as good, but a seed "
               "gives another text. Only with MTP drafts.",
               "--mtp-sample", &S::mtpSample, withMtp),
        toggle("promptGdpc", "Performance", "Long prompts in blocks",
               "Reads long prompts in blocks of 16 tokens: an estimated 3-6 % faster.", "--prompt-gdpc",
               &S::promptGdpc),
        toggle("promptDsa8", "Performance", "8-bit prompt attention",
               "Reads prompts with 8-bit attention: an estimated 2 % faster. Only with FP8 caches.",
               "--prompt-dsa8", &S::promptDsa8, withKv8),
        toggle("kvPool", "Performance", "Shared attention cache",
               "One cache for all requests: a long request may take what short ones leave, more requests fit, and "
               "newer servers keep more conversations than requests at once. Same answers.",
               "--kv-pool", &S::kvPool),
    };
    for (const MistralUltraPart& part : kMistralUltraParts)
        row(part.key)->ultraPart = true;
    row("snapshots")->optionalNumber = &S::snapshots;
    // The rows whose part the memory plan names; the vision weights are
    // the pinned buffers.
    row("ctx")->costPart = MemoryView::MemoryCost::Context;
    row("slots")->costPart = MemoryView::MemoryCost::Slots;
    row("snapshots")->costPart = MemoryView::MemoryCost::Snapshots;
    row("vision")->costPart = MemoryView::MemoryCost::PicturesPinned;
    row("mtp")->costPart = MemoryView::MemoryCost::Drafter;
    row("expertsHostGib")->costPart = MemoryView::MemoryCost::PinnedExperts;

    const int boxWidth = settingsCardStyle().textBoxWidth;
    const int height = controlStyle().controlHeight;
    // The sliders' readouts as wide as their widest step, so a slider stays
    // put along its steps.
    const FontMetrics metrics(Typography::body());
    int widestContext = 0;
    for (const int tokens : MistralLimits::kCtxSteps)
        widestContext = std::max(widestContext, metrics.horizontalAdvance(DisplayText::contextLength(tokens)));
    const int widestSlots = metrics.horizontalAdvance(std::to_string(MistralLimits::kSlotsMax));
    Widget* cards = PageKit::column(page, kCardGap);
    page->layout()->addWidget(cards);
    std::string current;
    // A pointer, not an optional: GCC's -O3 takes the optional's payload
    // for uninitialized (-Wmaybe-uninitialized) in the Linux release build.
    std::unique_ptr<CardBuilder> card;
    const auto finishCard = [&] {
        if (card)
            cards->layout()->addWidget(card->finish());
        card.reset();
    };
    for (Row& r : m_rows) {
        if (current != r.card) {
            finishCard();
            // What the settings take, above them.
            if (std::string(r.card) == "Configuration")
                addMemoryCard(cards);
            current = r.card;
            card = std::make_unique<CardBuilder>(cards);
            // It opens and closes on its header, as the Qwen page's cards.
            card->setCollapsible(true);
            card->header(r.card);
        }
        if (r.kind == Kind::Context || r.kind == Kind::Slots) {
            // The value, then the slider as wide as the text boxes.
            Widget* line = PageKit::row(nullptr, controlStyle().toggleSwitchTextGap);
            r.readout = PageKit::label(line, "", TextStyle::Body);
            r.readout->setAlignment(AlignRight | AlignVCenter);
            r.readout->setMinimumSize(r.kind == Kind::Context ? widestContext : widestSlots, 0);
            line->layout()->addWidget(r.readout, 0, AlignVCenter);
            r.slider = new Slider(line);
            r.slider->setStepCount(r.kind == Kind::Context
                                       ? static_cast<int>(MistralLimits::kCtxSteps.size())
                                       : MistralLimits::kSlotsMax - MistralLimits::kSlotsMin + 1);
            r.slider->setFixedSize(boxWidth, height);
            line->layout()->addWidget(r.slider, 0, AlignVCenter);
            r.control = line;
            const std::string field = r.field;
            // The form takes a step only from the user: a number off the
            // steps stays as it is until the slider is moved -- or let go on
            // the step it was shown at, which is a choice of that step too.
            const auto take = [this, field](int index) {
                if (!m_filling)
                    moveSlider(field, index);
            };
            r.slider->valueChanged.connect(this, take);
            r.slider->released.connect(this, take);
        } else if (r.kind == Kind::Toggle || r.kind == Kind::FolderSwitch) {
            r.toggle = new ToggleSwitch;
            r.control = r.toggle;
            const std::string field = r.field;
            r.toggle->toggled.connect(this, [this, field](bool on) {
                if (!m_filling)
                    switchTo(field, on);
            });
        } else {
            r.box = new TextField;
            r.box->setMaxLength(kTextMaxLength);
            r.box->setFixedSize(r.kind == Kind::Text ? boxWidth : 160, height);
            if (r.placeholder)
                r.box->setPlaceholder(r.placeholder);
            r.control = r.box;
            const std::string field = r.field;
            r.box->textEdited.connect(this, [this, field](const std::string& value) { typeInto(field, value); });
        }
        Widget* cell = r.control;
        const bool sideFile = std::string(r.field) == "trunk4File";
        if (sideFile) {
            // The side file's field with its button to the right; the bar
            // and the line on its download under the row's own line.
            cell = PageKit::row(nullptr, controlStyle().spacingSmall);
            r.box->setParent(cell);
            cell->layout()->addWidget(r.box, 0, AlignVCenter);
            m_trunk4->buildButton(cell);
        }
        if (std::string(r.field) == kUltra) {
            // The rows after it, its parts, are its body.
            r.cardPart = card->detailExpander(r.name, cell, &r.line);
        } else {
            r.line = card->detailRow(r.name, cell, true);
            r.cardPart = static_cast<CardPart*>(r.line->parentWidget()->parentWidget());
        }
        if (sideFile)
            m_trunk4->buildTexts(r.line->parentWidget());
        if (r.costPart) {
            Widget* texts = r.line->parentWidget();
            r.cost = PageKit::label(texts, "", TextStyle::Caption, TextRole::Secondary);
            r.cost->hide();
            texts->layout()->addWidget(r.cost);
        }
        if (std::string(r.field) == "ctx") {
            // What a request gets where less fits than is asked for.
            Widget* texts = r.line->parentWidget();
            m_contextFit = PageKit::label(texts, "", TextStyle::Caption, TextRole::Secondary, true);
            m_contextFit->hide();
            texts->layout()->addWidget(m_contextFit);
        }
    }
    finishCard();
}

void MistralSettingsPage::addMemoryCard(Widget* cards)
{
    CardBuilder builder(cards);
    // It opens and closes as the other cards do; its state in the header.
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
    bars->layout()->setSpacing(16);
    for (MemoryBar*& bar : m_bars) {
        bar = new MemoryBar(bars);
        bars->layout()->addWidget(bar);
    }
    m_memoryCard = builder.finish();
    cards->layout()->addWidget(m_memoryCard);
    m_memoryCard->hide();
    m_preview.changed.connect(this, [this] { refreshMemory(); });
}

bool MistralSettingsPage::plansMemory() const
{
    const ServerController::Installation& installation = m_controller->installation();
    return installation.isMistral() && installation.ready() && !m_controller->installing()
        && m_controller->serverOptions().supports("--plan");
}

void MistralSettingsPage::requestMemory()
{
    // Asked only while the page is on show: the plans are for someone
    // looking at them.
    if (!plansMemory() || !isVisible()) {
        refreshMemory();
        return;
    }
    const ServerController::Installation::Mistral& m = m_controller->installation().mistral;
    const ServerOptions options = m_controller->serverOptions();
    const std::string models = m.model.folder.empty() ? m.modelFolder : m.model.folder;
    // The port of the server that runs, if one does: a server that counts
    // the one on the plan's --port as stopped plans as with it unloaded.
    const int port = m_controller->servingPort();
    const auto ask = [&](MistralSettings settings) {
        settings.port = port;
        MemoryPreview::Ask out;
        // The network is no part of what a plan costs, nor are the
        // conversations kept on the disk.
        MistralSettings memory = settings;
        memory.port = 0;
        memory.listen.clear();
        memory.apiKey.clear();
        memory.allowedHosts.clear();
        memory.trustedOrigins.clear();
        memory.kvDiskDir.clear();
        for (const std::string& argument : MistralCommand::arguments(memory, models, options))
            out.key += argument + "\n";
        out.run = [exe = m.exe, arguments = MistralCommand::arguments(settings, models, options)](
                      std::string* error, const std::function<bool()>& cancelled) {
            return ServerMemory::runPlanWith(exe, arguments, error, cancelled);
        };
        return out;
    };
    MemoryPreview::Asks asks;
    asks.form = ask(m_form);
    asks.saved = ask(m_saved);
    asks.scope = std::string(m_controller->serverActive() ? "loaded\n" : "\n") + options.toText();
    m_preview.request(std::move(asks));
    refreshMemory();
}

void MistralSettingsPage::refreshMemory()
{
    if (!m_memoryCard)
        return;
    // Only a plan with the parts: the servers before it answer that they
    // have none.
    const std::optional<MemoryPlan>& plan = m_preview.formPlan();
    const bool shown = plansMemory() && plan && plan->hasParts;
    m_memoryCard->setVisible(shown);
    for (Row& r : m_rows) {
        if (!r.cost)
            continue;
        const std::string text = shown ? MemoryView::costText(*plan, *r.costPart) : std::string();
        r.cost->setText(text);
        r.cost->setVisible(!text.empty());
    }
    if (m_contextFit) {
        // The server takes what of the context fits the GPU's memory: said
        // where that is less than asked, by the plan of the form as it is
        // (an older one was made for another context).
        // With the shared cache the requests share the pool the plan names,
        // one of them up to the context: said whenever more than one runs.
        std::string text;
        const bool current = shown && plan->ok && m_preview.formCurrent() && plan->contextTokens > 0;
        if (current && plan->kvPool && m_form.slots > 1 && plan->kvTokens > 0) {
            text = "With these settings: " + DisplayText::count(plan->kvTokens) + " tokens shared by the requests, up "
                   "to " + DisplayText::count(plan->contextTokens) + " for one.";
        } else if (current && plan->contextTokens < m_form.ctx) {
            text = "With these settings: " + DisplayText::count(plan->contextTokens) + " tokens per request.";
            if (m_form.slots > 1)
                text += " Fewer requests at once leave more.";
        }
        m_contextFit->setText(text);
        m_contextFit->setVisible(!text.empty());
    }
    if (!shown) {
        updateGeometry();
        return;
    }
    // The Qwen server's estimates of a plan made with its model loaded (its
    // cache's and resume points' rules) are not this server's: its figures
    // as they come, judged against the whole memory.
    const bool loaded = m_controller->serverActive();
    const auto asItIs = [](MemoryPlan p) {
        p.kvFromUnloaded = true;
        p.snapshotsAuto = false;
        return p;
    };
    const MemoryPicture now = MemoryView::picture(asItIs(*plan), loaded);
    m_memoryVerdict->setText(now.verdict);
    m_memoryVerdict->setTextRole(!now.fits ? TextRole::Critical : now.loaded ? TextRole::Primary : TextRole::Success);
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
    if (!(m_form == m_saved) && saved && saved->hasParts) {
        const MemoryPicture before = MemoryView::picture(asItIs(*saved), loaded);
        const std::string delta = MemoryView::deltaText(MemoryView::difference(before, now));
        status = delta.empty() ? std::string("After Save: no change") : "After Save: " + delta;
        for (size_t i = 0; i < 2 && i < now.bars.size() && i < before.bars.size(); ++i)
            m_bars[i]->setMarker(before.bars[i].othersBytes + before.bars[i].needBytes());
        note = "The bars show the memory after Save; the mark on each is where it is now.";
    } else if (!(m_form == m_saved)) {
        status = "After Save";
        note = "The bars show the memory after Save.";
    } else {
        status = !now.fits ? "Does not fit" : now.loaded ? "With the model loaded" : "Fits";
        note = "The bars show the memory with the settings saved.";
    }
    if (m_preview.busy() || !m_preview.formCurrent())
        status = "Checking";
    m_memoryStatus->setText(status);
    m_memoryNote->setText(note);
    updateGeometry();
}

bool MistralSettingsPage::memoryShown() const
{
    return m_memoryCard && !m_memoryCard->isHidden();
}

std::string MistralSettingsPage::memoryStatus() const
{
    return memoryShown() ? m_memoryStatus->text() : std::string();
}

std::string MistralSettingsPage::memoryVerdict() const
{
    return memoryShown() ? m_memoryVerdict->text() : std::string();
}

MemoryBar* MistralSettingsPage::memoryBar(int index) const
{
    if (index < 0 || index > 1 || !memoryShown() || m_bars[index]->isHidden())
        return nullptr;
    return m_bars[index];
}

std::string MistralSettingsPage::memoryCost(const std::string& field) const
{
    const Row* r = row(field);
    return r && r->cost && !r->cost->isHidden() ? r->cost->text() : std::string();
}

std::string MistralSettingsPage::contextFit() const
{
    return m_contextFit && !m_contextFit->isHidden() ? m_contextFit->text() : std::string();
}

MistralSettingsPage::Row* MistralSettingsPage::row(const std::string& field)
{
    for (Row& r : m_rows)
        if (field == r.field)
            return &r;
    return nullptr;
}

const MistralSettingsPage::Row* MistralSettingsPage::row(const std::string& field) const
{
    for (const Row& r : m_rows)
        if (field == r.field)
            return &r;
    return nullptr;
}

void MistralSettingsPage::reload()
{
    m_saved = m_controller->mistralSettings();
    m_form = m_saved;
    m_typed.clear();
    fill();
    refresh();
}

void MistralSettingsPage::fill()
{
    m_filling = true;
    for (Row& r : m_rows) {
        switch (r.kind) {
        case Kind::Toggle:
            r.toggle->setOn(m_form.*r.flagMember);
            break;
        case Kind::FolderSwitch:
            r.toggle->setOn(!(m_form.*r.text).empty());
            break;
        case Kind::Number:
            r.box->setText(std::to_string(m_form.*r.number));
            break;
        case Kind::Context:
        case Kind::Slots:
            showSlider(r);
            break;
        case Kind::OptionalNumber: {
            const std::optional<int>& value = m_form.*r.optionalNumber;
            r.box->setText(value ? std::to_string(*value) : std::string());
            break;
        }
        case Kind::Text:
            r.box->setText(m_form.*r.text);
            break;
        }
    }
    m_filling = false;
}

void MistralSettingsPage::typeInto(const std::string& field, const std::string& text)
{
    Row* r = row(field);
    if (r && r->slider) {
        // As a hand-edited settings file has it: off the steps, if so.
        if (const std::optional<int> value = parseInt(text)) {
            m_form.*r->number = *value;
            m_justSaved = false;
            m_error.clear();
            showSlider(*r);
            refresh();
        }
        return;
    }
    if (!r || !r->box)
        return;
    if (r->box->text() != text) {
        m_filling = true;
        r->box->setText(text);
        m_filling = false;
    }
    m_justSaved = false;
    m_error.clear();
    if (r->kind == Kind::Text) {
        m_form.*r->text = text;
    } else if (r->kind == Kind::OptionalNumber && text.empty()) {
        m_form.*r->optionalNumber = std::nullopt;
        m_typed.erase(field);
    } else if (const std::optional<int> value = parseInt(text)) {
        if (r->kind == Kind::Number)
            m_form.*r->number = *value;
        else
            m_form.*r->optionalNumber = *value;
        m_typed.erase(field);
    } else {
        m_typed[field] = text;
    }
    refresh();
}

void MistralSettingsPage::moveSlider(const std::string& field, int index)
{
    Row* r = row(field);
    if (!r || !r->slider)
        return;
    if (r->slider->value() != index) {
        m_filling = true;
        r->slider->setValue(index);
        m_filling = false;
    }
    index = r->slider->value();
    const int value = r->kind == Kind::Context ? MistralLimits::kCtxSteps[static_cast<size_t>(index)]
                                               : MistralLimits::kSlotsMin + index;
    if (m_form.*r->number == value)
        return;
    m_form.*r->number = value;
    m_justSaved = false;
    m_error.clear();
    showSlider(*r);
    refresh();
}

void MistralSettingsPage::showSlider(Row& r)
{
    // A number on a step: the step's name. Off the steps: the thumb on the
    // nearest, the number itself in the readout.
    const int value = m_form.*r.number;
    int index = 0;
    std::string text;
    if (r.kind == Kind::Context) {
        index = ServerLimits::nearestStep(MistralLimits::kCtxSteps, value);
        text = MistralLimits::kCtxSteps[static_cast<size_t>(index)] == value ? DisplayText::contextLength(value)
                                                                             : DisplayText::count(value);
    } else {
        index = std::clamp(value, MistralLimits::kSlotsMin, MistralLimits::kSlotsMax) - MistralLimits::kSlotsMin;
        text = std::to_string(value);
    }
    const bool filling = m_filling;
    m_filling = true;
    r.slider->setValue(index);
    m_filling = filling;
    r.readout->setText(text);
}

int MistralSettingsPage::sliderValue(const std::string& field) const
{
    const Row* r = row(field);
    return r && r->slider ? r->slider->value() : -1;
}

std::string MistralSettingsPage::sliderReadout(const std::string& field) const
{
    const Row* r = row(field);
    return r && r->readout ? r->readout->text() : std::string();
}

void MistralSettingsPage::switchTo(const std::string& field, bool on)
{
    Row* r = row(field);
    if (!r || !r->toggle)
        return;
    if (r->toggle->isOn() != on) {
        m_filling = true;
        r->toggle->setOn(on);
        m_filling = false;
    }
    m_justSaved = false;
    m_error.clear();
    if (r->kind == Kind::FolderSwitch)
        m_form.*r->text = on ? kvDiskFolder() : std::string();
    else
        m_form.*r->flagMember = on;
    refresh();
}

std::string MistralSettingsPage::kvDiskFolder() const
{
    if (!m_form.kvDiskDir.empty())
        return m_form.kvDiskDir;
    return m_saved.kvDiskDir.empty() ? Paths::toNative(ServerLayout::defaultMistralKvDiskDir()) : m_saved.kvDiskDir;
}

bool MistralSettingsPage::canSave() const
{
    // Only this page's rows: the network is Home's, which says what is
    // wrong with it there.
    for (const MistralProblem& p : mistralProblems(m_form, m_controller->qwenPort(), m_controller->cascadePort()))
        if (row(p.field))
            return false;
    return m_typed.empty() && !(m_form == m_saved);
}

bool MistralSettingsPage::save()
{
    if (!canSave())
        return false;
    // The network as it is kept now: a save here never undoes one made on
    // Home.
    MistralSettings settings = m_form;
    const MistralSettings kept = m_controller->mistralSettings();
    settings.port = kept.port;
    settings.listen = kept.listen;
    settings.apiKey = kept.apiKey;
    settings.allowedHosts = kept.allowedHosts;
    settings.trustedOrigins = kept.trustedOrigins;
    settings.others = kept.others;
    std::string error;
    if (!m_controller->saveMistralSettings(settings, &error)) {
        m_error = error.empty() ? std::string("The settings could not be saved.") : error;
        m_justSaved = false;
        refresh();
        return false;
    }
    m_error.clear();
    reload();
    m_justSaved = true;
    refresh();
    return true;
}

void MistralSettingsPage::discard()
{
    m_error.clear();
    m_justSaved = false;
    m_form = m_saved;
    m_typed.clear();
    fill();
    refresh();
}

void MistralSettingsPage::resetToDefaults()
{
    // The network kept: a reset of the speed settings should not move the
    // server to another port or take its key away.
    MistralSettings defaults;
    defaults.port = m_form.port;
    defaults.listen = m_form.listen;
    defaults.apiKey = m_form.apiKey;
    defaults.allowedHosts = m_form.allowedHosts;
    defaults.trustedOrigins = m_form.trustedOrigins;
    // A newer application's settings are not this page's to reset.
    defaults.others = m_form.others;
    m_form = defaults;
    m_typed.clear();
    m_justSaved = false;
    m_error.clear();
    fill();
    refresh();
}

bool MistralSettingsPage::hasRow(const std::string& field) const
{
    return row(field) != nullptr;
}

bool MistralSettingsPage::rowShown(const std::string& field) const
{
    const Row* r = row(field);
    return r && !r->cardPart->isHidden();
}

ExpanderHeader* MistralSettingsPage::rowHeader(const std::string& field) const
{
    const Row* r = row(field);
    return r ? dynamic_cast<ExpanderHeader*>(r->cardPart) : nullptr;
}

int MistralSettingsPage::rowCorners(const std::string& field) const
{
    const Row* r = row(field);
    return r ? r->cardPart->corners() : 0;
}

bool MistralSettingsPage::rowEnabled(const std::string& field) const
{
    const Row* r = row(field);
    return r && r->control->isEnabled();
}

std::string MistralSettingsPage::rowLine(const std::string& field) const
{
    const Row* r = row(field);
    return r ? r->line->text() : std::string();
}

bool MistralSettingsPage::rowInvalid(const std::string& field) const
{
    const Row* r = row(field);
    return r && (m_typed.count(field) > 0 || r->line->textRole() == TextRole::Critical);
}

std::string MistralSettingsPage::stateText() const
{
    return m_info->isHidden() ? std::string() : m_info->title() + " " + m_info->message();
}

std::string MistralSettingsPage::stateAction() const
{
    return m_info->isHidden() ? std::string() : m_info->action();
}

void MistralSettingsPage::clickStateAction()
{
    if (!m_info->isHidden() && !m_info->action().empty())
        m_info->actionClicked.emit();
}

void MistralSettingsPage::showEvent()
{
    Widget::showEvent();
    if (m_form == m_saved && m_typed.empty())
        reload();
    else
        refresh();
}

void MistralSettingsPage::refresh()
{
    const ServerController::Installation& installation = m_controller->installation();
    m_folders->setText(installation.isMistral()
                           ? "Server: " + Paths::toNative(installation.mistral.serverFolder) + "\nModel: "
                                 + Paths::toNative(installation.mistral.modelFolder)
                                 + "\nKept in Nibbler's own settings, read as the server starts."
                           : std::string("Kept in Nibbler's own settings, read as the server starts."));

    const std::vector<MistralProblem> problems = mistralProblems(m_form, m_controller->qwenPort(), m_controller->cascadePort());
    const ServerOptions& options = m_controller->serverOptions();
    for (Row& r : m_rows) {
        std::string problem;
        if (m_typed.count(r.field))
            problem = "A whole number.";
        for (const MistralProblem& p : problems)
            if (problem.empty() && p.field == r.field)
                problem = p.message;
        const bool isUltra = r.flagMember == &MistralSettings::ultra;
        const bool listed = isUltra ? takesUltra(options) : !options.known || !*r.flag || options.supports(r.flag);
        const bool active = r.active(m_form) && (!r.ultraPart || m_form.ultra);
        r.control->setEnabled(listed && active);
        if (r.box)
            r.box->setInvalid(!problem.empty());
        if (!problem.empty()) {
            r.line->setTextRole(TextRole::Critical);
            r.line->setText(problem);
        } else if (!listed) {
            r.line->setTextRole(TextRole::Caution);
            r.line->setText(isUltra ? std::string("This server has none of its options.")
                                    : std::string("This server does not take ") + r.flag + ".");
        } else {
            r.line->setTextRole(TextRole::Secondary);
            r.line->setText(r.kind == Kind::FolderSwitch ? DisplayText::keptConversations(kvDiskFolder())
                                                         : std::string(r.note));
        }
    }

    const bool changed = !(m_form == m_saved) || !m_typed.empty();
    m_save->setEnabled(canSave());
    m_discard->setEnabled(changed);
    // A save is news only while no server runs: one that runs or starts
    // has taken it up, or the restart bar says it has not.
    if (m_controller->serverActive())
        m_justSaved = false;
    if (!m_error.empty()) {
        m_info->setSeverity(InfoBar::Severity::Error);
        m_info->setTitle("Not saved");
        m_info->setMessage(m_error);
        m_info->setAction("");
        m_info->show();
    } else if (m_controller->restarting()) {
        m_info->setSeverity(InfoBar::Severity::Informational);
        m_info->setTitle("Restarting");
        m_info->setMessage("The server is loading the model again with these settings.");
        m_info->setAction("");
        m_info->show();
    } else if (installation.isMistral() && m_controller->restartNeeded()) {
        // The bar's only button: the server runs with older settings.
        m_info->setSeverity(InfoBar::Severity::Warning);
        m_info->setTitle("Saved");
        m_info->setMessage("The server goes on with its old settings until it is restarted.");
        m_info->setAction("Restart now");
        m_info->show();
    } else if (m_justSaved && !m_controller->serverActive()) {
        m_info->setSeverity(InfoBar::Severity::Success);
        m_info->setTitle("Saved");
        m_info->setMessage("Read by the server as it starts.");
        m_info->setAction("");
        m_info->show();
    } else {
        // Nothing to do: no bar, also with the model loaded on what was
        // saved. The folders change through Home's setup.
        m_info->hide();
    }
    refreshTrunk4();
    requestMemory();
    updateGeometry();
}

// ---------------------------------------------------------------------
// The 4-bit side file's download
// ---------------------------------------------------------------------

void MistralSettingsPage::refreshTrunk4()
{
    using Has = SideDownloadButton::Row::Has;
    using Match = ServerController::Trunk4Match;
    const Row* r = row("trunk4File");
    const std::string typed = trimmed(m_form.trunk4File);
    SideDownloadButton::Row now;
    // The row's own state: the 4-bit trunk on, the server taking the option.
    now.on = r && r->control->isEnabled();
    const Match match = m_controller->mistralTrunk4Match(typed);
    // Not hashed while the download runs: its end may be the answer.
    if (match == Match::Unknown && !m_controller->mistralTrunk4InstallRunning())
        m_controller->checkMistralTrunk4File(typed);
    now.has = match == Match::Yes ? Has::This : match == Match::Unknown ? Has::Checking : Has::Other;
    now.there = m_controller->inspectMistralTrunk4().complete();
    if (!typed.empty() && typed != trimmed(m_saved.trunk4File)
        && ModelFolder::same(typed, m_controller->mistralTrunk4File()))
        now.note = "Downloaded. Save keeps its path.";
    m_trunk4->refresh(now);
}

} // namespace nibbler
