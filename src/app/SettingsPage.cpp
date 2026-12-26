#include "SettingsPage.h"
#include "CardBuilder.h"
#include "DisplayText.h"

#include "MemoryBar.h"
#include "PageKit.h"
#include "ServerController.h"
#include "core/utils/Paths.h"
#include "core/utils/StringUtils.h"
#include "platform/FolderDialog.h"
#include "theme/PlatformStyle.h"
#include "ui/Font.h"
#include "ui/Layout.h"
#include "widgets/ComboBox.h"
#include "widgets/InfoBar.h"
#include "widgets/Label.h"
#include "widgets/PushButton.h"
#include "widgets/ScrollArea.h"
#include "widgets/Separator.h"
#include "widgets/Slider.h"
#include "widgets/TextField.h"
#include "widgets/ToggleSwitch.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdlib>
#include <filesystem>
#include <optional>
#include <system_error>

namespace nibbler {

namespace {

// The text boxes' widths: a number, a line of text, a path.
constexpr int kNumberWidth = 160;
constexpr int kPathWidth = 320;
// Between two cards of a section, as on the Home page.
constexpr int kCardGap = 12;

std::string capitalised(std::string text)
{
    if (!text.empty() && text[0] >= 'a' && text[0] <= 'z')
        text[0] = static_cast<char>(text[0] - 'a' + 'A');
    return text;
}

bool blank(const std::string& text)
{
    return text.find_first_not_of(" \t\r\n") == std::string::npos;
}

// The context length's steps, 4K to 1M tokens (the benchmark reads the same).
constexpr const auto& kContextSteps = ServerLimits::kCtxSteps;

// The form's context length as a number, where it is one.
std::optional<long long> tokensOf(const std::string& text)
{
    const size_t first = text.find_first_not_of(" \t\r\n");
    if (first == std::string::npos)
        return std::nullopt;
    const size_t last = text.find_last_not_of(" \t\r\n");
    long long value = 0;
    const char* begin = text.data() + first;
    const char* end = text.data() + last + 1;
    const auto [stop, error] = std::from_chars(begin, end, value);
    if (error != std::errc() || stop != end)
        return std::nullopt;
    return value;
}

// The network's fields are Home's (its Server card): this page leaves
// them as the file has them, so a save here never undoes one there.
void takeNetwork(SettingsForm& form, const SettingsForm& from)
{
    form.port = from.port;
    form.lan = from.lan;
    form.listen = from.listen;
    form.apiKey = from.apiKey;
    form.allowedHosts = from.allowedHosts;
    form.trustedOrigins = from.trustedOrigins;
}

// The requests at once a form's text says, where it is a number.
std::optional<long long> slotsOf(const std::string& text)
{
    return tokensOf(text);
}

// The text a text box edits, in the form.
std::string* textOf(SettingsForm& form, SettingsField field)
{
    switch (field) {
    case SettingsField::Port: return &form.port;
    case SettingsField::ApiKey: return &form.apiKey;
    case SettingsField::AllowedHosts: return &form.allowedHosts;
    case SettingsField::TrustedOrigins: return &form.trustedOrigins;
    case SettingsField::Ctx: return &form.ctx;
    case SettingsField::Slots: return &form.slots;
    case SettingsField::KvGib: return &form.kvGib;
    case SettingsField::Snapshots: return &form.snapshots;
    case SettingsField::HostCacheGib: return &form.hostCacheGib;
    case SettingsField::KvDiskGib: return &form.kvDiskGib;
    case SettingsField::CopyCorpusMib: return &form.copyCorpusMib;
    case SettingsField::NgramCacheMib: return &form.ngramCacheMib;
    case SettingsField::W4File: return &form.w4File;
    case SettingsField::ImageMaxPixels: return &form.imageMaxPixels;
    case SettingsField::ImageCacheMib: return &form.imageCacheMib;
    case SettingsField::ThinkingLoop: return &form.thinkingLoop;
    case SettingsField::AnswerRoom: return &form.answerRoom;
    case SettingsField::Alias: return &form.alias;
    default: return nullptr;
    }
}

// The switch a toggle stands for, in the form.
bool* flagOf(SettingsForm& form, SettingsField field)
{
    if (const std::optional<UltraPart> part = SettingsForm::ultraPartOf(field))
        return &form.ultraParts[static_cast<size_t>(*part)];
    switch (field) {
    case SettingsField::Lan: return &form.lan;
    case SettingsField::Images: return &form.images;
    case SettingsField::ImageFetch: return &form.imageFetch;
    case SettingsField::ImageFetchPrivate: return &form.imageFetchPrivate;
    case SettingsField::UnknownCallsAsText: return &form.unknownCallsAsText;
    case SettingsField::PromptChunk: return &form.largePromptChunks;
    case SettingsField::Kv8: return &form.kv8;
    case SettingsField::KvOnDemand: return &form.kvOnDemand;
    case SettingsField::KvDisk: return &form.kvDisk;
    case SettingsField::PromptK8Min: return &form.shortPromptsK8;
    case SettingsField::CopyWide: return &form.copyWide;
    case SettingsField::SnapStride: return &form.snapStride;
    case SettingsField::QsaKey16: return &form.qsaKey16;
    case SettingsField::TablesGpu: return &form.tablesGpu;
    case SettingsField::NgramSsd: return &form.ngramSsd;
    case SettingsField::W4: return &form.w4;
    case SettingsField::PromptSliceMs: return &form.promptSlices;
    case SettingsField::AgentSliceMs: return &form.agentSlices;
    case SettingsField::Ultra: return &form.ultra;
    default: return nullptr;
    }
}

// Ultra mode's parts' switches, in kUltraParts' order: each on by default,
// in the rows Ultra mode's own opens and closes, off while it is off
// (refreshRows()). A later part is one more line here.
struct UltraToggle {
    UltraPart part;
    const char* name;
    const char* note;
};
constexpr UltraToggle kUltraToggles[] = {
    { UltraPart::GreedyAcceptance, "Lossy acceptance for greedy requests",
      "Keeps likely drafted tokens that the exact check turns down, in requests with temperature 0." },
    { UltraPart::SampledAcceptance, "Lossy acceptance for sampled requests",
      "The same for requests with a temperature above 0." },
    { UltraPart::State16, "16-bit linear-attention state",
      "Keeps the linear-attention state in 16 bits instead of 32: 31.5 MB less memory per request and resume "
      "point." },
};
static_assert(std::size(kUltraToggles) == kUltraPartCount);

} // namespace

SettingsPage::SettingsPage(ServerController* controller, Window* owner, Widget* parent)
    : Widget(parent)
    , m_controller(controller)
    , m_owner(owner)
{
    const SettingsCardStyle cards = settingsCardStyle();
    const ControlStyle controls = controlStyle();

    auto* layout = new VBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    // The heading, which stays as the rows scroll: the page's name.
    const NavigationStyle page = navigationStyle();
    Widget* header = PageKit::column(this, controls.spacingMedium);
    header->layout()->setContentsMargins(page.pageLeft, page.pageTop, page.pageMargin, 16);
    m_header = header;
    m_title = PageKit::label(header, kTitle, TextStyle::Title);
    header->layout()->addWidget(m_title);
    m_where = PageKit::label(header, "", TextStyle::Body, TextRole::Secondary, true);
    header->layout()->addWidget(m_where);
    // The Memory card's bars, smaller, where they stay in sight as the
    // rows scroll (updateMemoryStrip()).
    m_memoryStrip = PageKit::column(header, 4);
    m_stripLine = PageKit::label(m_memoryStrip, "Memory", TextStyle::Caption, TextRole::Secondary);
    m_memoryStrip->layout()->addWidget(m_stripLine);
    Widget* stripBars = PageKit::row(m_memoryStrip, 24);
    for (MemoryBar*& bar : m_stripBars) {
        bar = new MemoryBar(stripBars);
        bar->setCompact(true);
        stripBars->layout()->addWidget(bar, 1);
    }
    m_memoryStrip->layout()->addWidget(stripBars);
    m_memoryStrip->hide();
    header->layout()->addWidget(m_memoryStrip);
    m_info = new InfoBar(header);
    m_info->hide();
    header->layout()->addWidget(m_info);
    layout->addWidget(header);

    // The rows.
    m_scroll = new ScrollArea(this);
    m_content = new Widget;
    auto* rows = new VBoxLayout(m_content);
    rows->setContentsMargins(page.pageLeft, 0, page.pageMargin, 24);
    rows->setSpacing(cards.groupSpacing - cards.headingGap);
    m_scroll->setContent(m_content);
    layout->addWidget(m_scroll, 1);

    // The cards, as far apart as the Home page's: what the server holds
    // first, the options that change only its speed last.
    Widget* memory = PageKit::column(m_content, kCardGap);
    rows->addWidget(memory);
    // What the settings take of this PC's memory, above them.
    addMemoryCard(memory);
    Widget* model = card(memory, "Configuration");
    addContextRow(model);
    addSlotsRow(model);
    addTextRow(model, SettingsField::KvGib, "Conversation cache",
               "The GPU memory for conversations, in GiB. Empty: the server sizes it from the "
               "memory that is free.",
               kNumberWidth, "Automatic");
    addSwitchRow(model, SettingsField::KvOnDemand, "Conversation cache on demand",
                 "Takes GPU memory for conversations as they need it instead of the whole cache at start (16 GiB "
                 "less with the automatic cache); same answers. A program that fills the GPU later can leave "
                 "conversations short of room. Default: off.");
    addTextRow(model, SettingsField::Snapshots, "Resume points (snapshots)",
               "Saved states of conversations, from which a later turn goes on in about 0.06 s instead of "
               "reading the whole conversation again: what resumes a cached conversation. Each takes 74.4 MiB "
               "of pinned memory while the server runs. 0: none, every turn reads its whole prompt again. "
               "Empty: the server chooses: 32, or with a conversation cache over 4 GiB 8 per request (at "
               "least 64, at most 128, half as many again with fast follow-up questions) where there is room; "
               "fewer where memory is short (servers up to 0.4.6: 32, or 64 where there is room).",
               kNumberWidth, "Automatic");
#ifdef _WIN32
    addSwitchRow(model, SettingsField::TablesGpu, "Lookup tables in the GPU share (experimental, for 64 GB machines)",
                 "Keeps the model's lookup tables (20.3 GiB) in the GPU's memory share instead of pinned Windows "
                 "RAM, of which the GPU can map only a part. The share then needs about 20 GiB more: 48 GB on a "
                 "PC with 64 GB. The same answers at the same speed. Default: off.");
#else
    addSwitchRow(model, SettingsField::TablesGpu, "Lookup tables in the GPU share (experimental, for 64 GB machines)",
                 "Keeps the model's lookup tables (20.3 GiB) in the GPU's memory instead of pinned memory. On "
                 "the DGX Spark, where the system and the GPU share one memory, it changes nothing. The same "
                 "answers at the same speed. Default: off.");
#endif
#ifdef _WIN32
    addSwitchRow(model, SettingsField::NgramSsd, "Keep the n-gram table on the SSD (for 64 GB machines)",
                 "Leaves the model's n-gram table (19 GiB of its lookup tables) in the model's files on the SSD "
                 "instead of pinned Windows RAM, or instead of the GPU share with the lookup tables there; a "
                 "page cache in RAM holds the parts in use. Saves about 18 GB of Windows RAM; with the lookup "
                 "tables in the GPU share, the share needs 19 GiB less instead (32 GB rather than 48 on a PC "
                 "with 64 GB). The price, measured on a PC with 128 GB: writing about 9 % slower, long prompts "
                 "read about 15 % slower. The same answers. Default: off.");
#else
    addSwitchRow(model, SettingsField::NgramSsd, "Keep the n-gram table on the SSD (for 64 GB machines)",
                 "Leaves the model's n-gram table (19 GiB of its lookup tables) in the model's files on the SSD "
                 "instead of memory; a page cache in memory holds the parts in use. Saves about 18 GB of "
                 "memory. The price, measured on a Windows PC with 128 GB: writing about 9 % slower, long "
                 "prompts read about 15 % slower. The same answers. Default: off.");
#endif
    // Shown only with the table on the SSD (refreshRows()).
    addTextRow(model, SettingsField::NgramCacheMib, "N-gram page cache",
               "The RAM that holds the parts of the n-gram table in use, in MiB, from 64 to 65536 (plain RAM, "
               "not pinned). Empty: 1024.",
               kNumberWidth, std::to_string(ServerLimits::kNgramCacheMibDefault));
    addNgramBitsRow(model);
    {
        // The server's start for 64 GB, filled in at a click and kept
        // with Save, as the presets set the Performance card's switches.
        m_apply64Gb = new PushButton("Apply", PushButton::Kind::Standard);
#ifdef _WIN32
        const char* note =
            "Fills in what a PC with 64 GB needs: the lookup tables in the GPU share, 80K tokens of context, "
            "one request at once, an 8-bit conversation cache of 1 GiB, prompt chunks of 4,096 tokens, 8 resume "
            "points and a picture cache of 32 MiB (pictures off leaves about 1 GB more); Save keeps them. Set "
            "the GPU's memory share to 48 GB in the NVIDIA app first (System > Advanced > GPU memory), and give "
            "Windows a large pagefile (64 GB initial, 96 GB at most). Run on one such PC; servers up to 0.4.6 "
            "may fail while they build their CUDA graphs.";
#else
        const char* note =
            "Fills in what a machine with 64 GB needs: the lookup tables in the GPU share, 80K tokens of "
            "context, one request at once, an 8-bit conversation cache of 1 GiB, prompt chunks of 4,096 tokens, "
            "8 resume points and a picture cache of 32 MiB (pictures off leaves about 1 GB more); Save keeps "
            "them. Run on one such Windows PC; servers up to 0.4.6 may fail while they build their CUDA graphs.";
#endif
        addPart(model, "Settings for 64 GB machines (experimental)", note, m_apply64Gb, nullptr,
                &m_apply64GbMessage);
        m_apply64Gb->clicked.connect(this, [this] {
            m_form.apply64GbSettings();
            m_justSaved = false;
            m_saveError.clear();
            showForm();
            formChanged();
        });
    }
    {
        // The W4 side file, and the prompt options that act only with it
        // (the 8-bit prompt path, which the server runs only with the side
        // file's matrices, and the options on that path): Configuration's
        // last part, closed until asked for as Home's Network part is. Its
        // chevron on the card header's line, its text on the rows'.
        m_w4Head = m_builderOf.at(model)->expander(
            Margins { cards.padding.left, cards.padding.top, CardBuilder::kSide - 8, cards.padding.bottom });
        m_w4Head->setMinimumSize(0, cards.minHeight);
        Widget* texts = PageKit::column(m_w4Head, 0);
        texts->layout()->addWidget(PageKit::label(texts, "W4 side file", TextStyle::Body));
        texts->layout()->addWidget(PageKit::label(texts, "The 4-bit side file and the prompt options that need it",
                                                  TextStyle::Caption, TextRole::Secondary, true));
        m_w4Head->layout()->addWidget(texts, 1, AlignVCenter);
        m_w4Head->setOpen(false);
    }
    // The rows after the header are its body: off while the file is off or
    // not there.
    addSwitchRow(model, SettingsField::W4, "Use the 4-bit side file",
                 "The model's dense layers in 4-bit, from a side file next to the model's: the server reads "
                 "fewer bytes for each token. Without it, writing is about 13-20 % slower (measured 2026-12-09) "
                 "and long prompts read more slowly (the prompt options need it). Off, the file is not "
                 "downloaded or needed; a file already there stays. Default: on.");
    {
        // Whether the file is there, and the way to the setup that
        // downloads it.
        m_sideFileSetup = new PushButton("Open the setup", PushButton::Kind::Standard);
        addPart(model, "Side file", "", m_sideFileSetup, &m_sideFileState, nullptr);
        m_sideFileSetup->clicked.connect(this, [this] { sideFileRequested.emit(); });
    }
    {
        // The W4 file: its path, and the folder picker that finds the side
        // file in a folder (useW4Folder()).
        Widget* pick = PageKit::row(nullptr, controls.spacingSmall);
        auto* path = new TextField(pick);
        path->setPlaceholder("The models folder's");
        path->setFixedSize(kPathWidth, controls.controlHeight);
        pick->layout()->addWidget(path, 0, AlignVCenter);
        m_browse = new PushButton("Browse", PushButton::Kind::Standard, pick);
        m_browse->setIcon(":/nibbler/icons/folder.svg");
        pick->layout()->addWidget(m_browse, 0, AlignVCenter);
        Row& row = addRow(model, SettingsField::W4File, "W4 file",
                          "A dense_w4 side file to use instead of the one in the models folder: Browse "
                          "picks the folder that holds it, and the side file in it is taken. A path typed "
                          "may be the file's or its folder's.",
                          pick);
        connectText(row, path, SettingsField::W4File);
        // A path can be longer than a name.
        path->setMaxLength(1024);
        m_browse->clicked.connect(this, [this] { browseW4File(); });
    }
    {
        // The 8-bit prompt path: on unless the file says "off". On is the
        // server's own default, so switching it on leaves the key out of
        // settings.json; a file's "on" stays until the switch is touched.
        auto* toggle = new ToggleSwitch;
        Row& row = addRow(model, SettingsField::PromptK8, "8-bit prompt path",
                          "Reads prompts of 4,096 tokens or more about 5-8 % faster, with 8-bit "
                          "weights on the GPU's fast 8-bit arithmetic, and takes no extra memory; "
                          "shorter prompts always take the 4-bit path. It passed Nibbler's quality "
                          "checks, but an answer after a long prompt can differ a little from one "
                          "with it off. Default: on.",
                          toggle);
        row.toggle = toggle;
        toggle->toggled.connect(this, [this](bool on) {
            if (m_loading)
                return;
            m_form.promptK8 = on ? std::string() : std::string("off");
            m_justSaved = false;
            m_saveError.clear();
            formChanged();
        });
    }
    addSwitchRow(model, SettingsField::PromptK8Min, "8-bit reading for short prompts",
                 "Reads every prompt on the 8-bit path, not only those of 4,096 tokens or more: "
                 "prompts of 1,000-3,000 tokens are read 10-20 % faster. For testing. Default: off.");

    // Between what the server holds and its speed: thinking, pictures and
    // the API's compatibility, once sections of their own -- in the order
    // the Mistral server's page has them too.
    Widget* thinking = card(memory, "Thinking");
    addTextRow(thinking, SettingsField::ThinkingLoop, "Thinking loop",
               "This many equal tokens in a row end the thinking; 0 never. Empty: 256.",
               kNumberWidth, "256");
    addTextRow(thinking, SettingsField::AnswerRoom, "Answer room",
               "The tokens of a thinking request's limit kept for its answer; 0 none. Empty, or "
               "-1: a quarter of the limit, at least 512 and at most half.",
               kNumberWidth, "-1");

    // "Pictures", as the Mistral server's page names it (that server takes
    // no videos); the switch says that this one does.
    Widget* pictures = card(memory, "Pictures");
    addSwitchRow(pictures, SettingsField::Images, "Pictures and videos",
                 "Lets requests carry pictures and videos. Off leaves the vision model out of the "
                 "GPU's memory.");
    addSwitchRow(pictures, SettingsField::ImageFetch, "Pictures from links",
                 "Fetches pictures from web links the model is given, so it can see them.");
    addSwitchRow(pictures, SettingsField::ImageFetchPrivate, "Pictures from the local network",
                 "Lets picture links lead to any address, this PC and the local network included. Without it, "
                 "pictures come only from public addresses. Default: off.");
    addTextRow(pictures, SettingsField::ImageMaxPixels, "Largest picture",
               "Larger pictures are made this small, in pixels. Empty: 4194304, 2048 x 2048.",
               kNumberWidth, "4194304");
    addTextRow(pictures, SettingsField::ImageCacheMib, "Picture cache",
               "The memory for pictures already read, in MiB. Empty: 512.", kNumberWidth, "512");

    Widget* compatibility = card(memory, "Compatibility");
    addTextRow(compatibility, SettingsField::Alias, "Model name",
               "The model's name in the API. Empty: the server's own.", cards.textBoxWidth,
               ServerLimits::kDefaultAlias);
    addSwitchRow(compatibility, SettingsField::UnknownCallsAsText, "Unknown tool calls as text",
                 "Sends a call to a tool the request does not offer as the text the model wrote, not as a tool "
                 "call. Off, an agent gets it as a call and can answer that the tool does not exist. Default: off.");

    // The presets at the header's right: each sets the card's switches at
    // once; the box shows Custom for any other mix (formChanged()).
    m_preset = new ComboBox;
    {
        std::vector<std::string> names;
        for (const PerformancePreset preset : SettingsForm::performancePresets())
            names.emplace_back(SettingsForm::presetName(preset));
        m_preset->setItems(names);
    }
    m_preset->activated.connect(this, [this](int index) {
        const auto& presets = SettingsForm::performancePresets();
        if (index < 0 || index >= static_cast<int>(presets.size()))
            return;
        m_form.applyPerformancePreset(presets[static_cast<size_t>(index)]);
        m_justSaved = false;
        m_saveError.clear();
        showForm();
        formChanged();
    });
    // Closed at first: the presets in its header are what most will want.
    Widget* speed = card(memory, "Performance", { m_preset }, false);
    m_speedCard = speed;
    {
        // While the side file is off: what that costs, said in the
        // header too, which shows while the card is closed.
        auto* setup = new PushButton("Open the setup", PushButton::Kind::Standard);
        Label* note = nullptr;
        m_sideFilePart = addPart(speed, DisplayText::sideFileOffTitle().c_str(),
                                 DisplayText::sideFileOffDetail().c_str(), setup, &note, nullptr);
        note->setTextRole(TextRole::Caution);
        setup->clicked.connect(this, [this] { sideFileRequested.emit(); });
        // While the W4 file typed is there but is not the side file: as
        // slow, and the way is to the W4 file's row, not to the setup.
        auto* show = new PushButton("Show the W4 file", PushButton::Kind::Standard);
        Label* wrong = nullptr;
        m_w4WrongPart = addPart(speed, DisplayText::w4FileWrongTitle().c_str(),
                                DisplayText::w4FileWrongDetail().c_str(), show, &wrong, nullptr);
        wrong->setTextRole(TextRole::Caution);
        show->clicked.connect(this, [this] { w4FileRequested.emit(); });
    }
    addSwitchRow(speed, SettingsField::PromptChunk, "Larger prompt chunks",
                 "Reads long prompts in chunks of 16K tokens instead of 8K: prompts over 8K tokens "
                 "may read 1-2 % faster. Takes about 1.2 GB more GPU memory while reading, which "
                 "the conversation cache then lacks.");
    addSwitchRow(speed, SettingsField::Kv8, "8-bit conversation cache",
                 "Keeps the conversation cache as 8-bit codes instead of 16-bit: twice as much "
                 "context fits in the same memory and long prompts read faster; writing is about as "
                 "fast as with the 16-bit cache. It passed Nibbler's quality checks, but answers are "
                 "no longer exactly the same as with the 16-bit cache. Default: on (servers up to 0.4.8: off).");
    addSwitchRow(speed, SettingsField::CopyWide, "Wide copy rounds",
                 "When the model copies long stretches of your file verbatim, check up to 128 "
                 "tokens per step instead of 32. Rewrites and edits get 8-61 % faster; new code, "
                 "tests and thinking are unaffected. Uses about 0.6 GB more GPU memory; greedy "
                 "output is identical. Default: on, off with the lookup tables in the GPU share "
                 "(servers up to 0.4.8: off).");
    addSwitchRow(speed, SettingsField::SnapStride, "Fast follow-up questions on long documents",
                 "Long prompts keep extra snapshots, so a new conversation about the same large "
                 "document or codebase resumes near its end instead of reading it again. On a "
                 "104K-token document a new question took 0.9 s instead of 15 s, and every further "
                 "one 0.03 s. No measurable extra read time and no extra GPU memory. Default: on "
                 "(servers up to 0.4.8: off).");
    // An amount, as the conversation cache's: the RAM is taken as the
    // server starts, so the number matters, not only on or off.
    addTextRow(speed, SettingsField::HostCacheGib, "Keep evicted conversations in RAM",
               "When the GPU's conversation cache is full, conversations it pushes out are kept in "
               "this much Windows RAM (pinned, taken when the server starts) instead of being "
               "forgotten. A later turn copies them back in about 0.1 s instead of reading the "
               "whole prompt again (47K tokens: 72 ms instead of 6 s; 120K: 90 ms instead of "
               "18 s), with the same answers. 1 GiB holds about 92K tokens with the 8-bit cache. "
               "In GiB, up to 32; 8 is a good start. Empty or 0: off.",
               kNumberWidth, "Off");
    // No preset's: off by default, since the files keep what users wrote.
    // The note names the folder (formChanged()).
    addSwitchRow(speed, SettingsField::KvDisk, "Keep conversations across restarts",
                 DisplayText::keptConversations(Paths::toNative(ServerLayout::defaultKvDiskDir())).c_str());
    // Shown only with the switch on (refreshRows()).
    addTextRow(speed, SettingsField::KvDiskGib, "Disk space for kept conversations",
               "The most the folder holds, in GiB; the newest conversations stay. Empty: 8.", kNumberWidth,
               ServerCommand::numberText(ServerLimits::kKvDiskGibDefault));
    // An amount of RAM as well. No preset's: off by default, since a
    // request's speed can tell one user something of another's text.
    addTextRow(speed, SettingsField::CopyCorpusMib, "Drafts from earlier requests",
               "RAM that keeps what earlier requests read and wrote as drafts, in MiB up to 4096: a retried "
               "request or a file written again comes faster, with the same answers. A request's speed can then "
               "show that another user's text was alike. Empty or 0: off.",
               kNumberWidth, "Off");
    addSwitchRow(speed, SettingsField::QsaKey16, "Faster writing in long conversations",
                 "Keeps a compact 16-bit copy of the attention index so the server finds the "
                 "relevant parts of a long conversation with less memory traffic. Writing gets "
                 "about 4 % faster at 128K tokens, 16 % at 512K and 30 % at 1M, with exactly the "
                 "same output. The copy uses about 5 % of the conversation memory, so slightly "
                 "fewer tokens fit. Default: on, off with the lookup tables in the GPU share "
                 "(servers up to 0.4.8: off).");
    // Not one of the presets': it trades one request's speed for the
    // others', which depends on how many run at once.
    addSwitchRow(speed, SettingsField::PromptSliceMs, "Agents: read long prompts in slices",
                 "For several coding agents or sessions at once. While other requests are being "
                 "written, a long prompt is read in slices of about 0.6 s between their steps "
                 "instead of a small piece per step. With 8 agents the first token came about 4 "
                 "times sooner (4.0 s instead of 18.5 s on average) and the whole run about 10 % "
                 "faster; but a single answer being written pauses for up to about 0.7 s at a time "
                 "while another long prompt is read. No extra memory, the same answers. "
                 "Default: off.");
    addSwitchRow(speed, SettingsField::AgentSliceMs, "Agents: read long prompts in slices, but never pause a chat",
                 "Like the switch above, but only while every answer being written goes to an agent or is sent "
                 "whole, so a chat's answer never pauses. Recommended for PCs that serve coding agents. "
                 "Default: off.");
    // Ultra mode: no preset turns it on, since it changes the written text;
    // the user's own choice. Its row opens and closes its parts', a switch
    // each.
    addSwitchRow(speed, SettingsField::Ultra, "Ultra mode",
                 "Writes new code about 6-13 % faster, but does not pass Nibbler's own quality gate. Answers can "
                 "differ a little from the model's own, and rare slips, such as a word in the wrong language, are "
                 "possible.",
                 true);
    for (const UltraToggle& toggle : kUltraToggles)
        addSwitchRow(speed, SettingsForm::fieldOf(toggle.part), toggle.name, toggle.note);

    rows->addWidget(PageKit::stretch(m_content), 1);
    // Every card's outer corners rounded, now that its parts are all in.
    for (const auto& builder : m_builders)
        builder->finish();

    // The footer, which stays as the rows scroll.
    layout->addWidget(new Separator(this));
    Widget* footer = PageKit::row(this, controls.spacingSmall);
    footer->layout()->setContentsMargins(page.pageLeft, 12, page.pageMargin, 16);
    m_footer = footer;
    m_resetAll = new PushButton("Reset to defaults", PushButton::Kind::Standard, footer);
    m_resetAll->setIcon(":/nibbler/icons/reset.svg");
    footer->layout()->addWidget(m_resetAll);
    footer->layout()->addWidget(PageKit::stretch(footer), 1);
    m_discard = new PushButton("Discard changes", PushButton::Kind::Standard, footer);
    footer->layout()->addWidget(m_discard);
    m_save = new PushButton("Save", PushButton::Kind::Accent, footer);
    m_save->setDialogButton(true);
    footer->layout()->addWidget(m_save);
    layout->addWidget(footer);

    m_save->clicked.connect(this, [this] { save(); });
    m_discard->clicked.connect(this, [this] { discardChanges(); });
    m_resetAll->clicked.connect(this, [this] { resetToDefaults(); });
    m_info->actionClicked.connect(this, [this] {
        if (m_controller->restartNeeded())
            m_controller->restart();
        refreshInfo();
    });

    m_controller->statusChanged.connect(this, [this](const ServerStatus&) {
        refreshInfo();
        // The model loaded or unloaded: the plans are of another state.
        if (m_controller->serverActive() != m_planLoaded)
            requestMemory();
    });
    m_controller->serverOptionsChanged.connect(this, [this] {
        // Another program, maybe: whether it counts a running server as
        // stopped is learned again.
        m_countedPid = 0;
        refreshRows();
        refreshInfo();
        requestMemory();
    });
    m_preview.changed.connect(this, [this] { refreshMemory(); });
    m_scroll->scrolled.connect(this, [this] { updateMemoryStrip(); });
    m_memoryHeader->toggled.connect(this, [this](bool) { updateMemoryStrip(); });
    m_controller->installationChanged.connect(this, [this] {
        // Taken up where nothing typed would be lost.
        if (m_form == m_saved)
            reload();
        else
            formChanged();
    });

    reload();
}

Widget* SettingsPage::card(Widget* section, const char* title, const std::vector<Widget*>& trailing,
                           bool open)
{
    auto builder = std::make_unique<CardBuilder>(section);
    // A titled card opens and closes on its header.
    builder->setCollapsible(title != nullptr);
    if (title && trailing.empty())
        builder->header(title);
    ExpanderHeader* head = nullptr;
    Label* status = nullptr;
    if (title && !trailing.empty()) {
        const CardBuilder::Header header = builder->header(title, trailing, true);
        head = static_cast<ExpanderHeader*>(header.part);
        status = header.status;
        // Its parts hidden as they are added, until the header is clicked.
        if (!open)
            head->setOpen(false);
    }
    Widget* column = builder->finish();
    if (head) {
        m_headerOf[column] = head;
        m_statusOf[column] = status;
    }
    section->layout()->addWidget(column);
    m_builderOf[column] = builder.get();
    m_builders.push_back(std::move(builder));
    if (title)
        m_titled.emplace_back(title, column);
    return column;
}

Widget* SettingsPage::card(const std::string& title) const
{
    for (const auto& [name, column] : m_titled)
        if (name == title)
            return column;
    return nullptr;
}

void SettingsPage::showW4File()
{
    // Open, and every header it is in: a closed Configuration card would
    // hide it all the same.
    for (ExpanderHeader* head = m_w4Head; head; head = head->owner())
        head->setOpen(true);
    // Laid out now, from the window down: the page may have only just
    // been shown, its place not given yet, and the header's place is
    // needed before the frame gets to it.
    Widget* top = this;
    while (top->parentWidget() && !top->isWindow())
        top = top->parentWidget();
    top->activateLayout();
    // Its header at the top of the rows, the parts under it as far as
    // there is room.
    m_scroll->setScrollPosition(m_w4Head->mapTo(m_content, Point(0, 0)).y);
}

SettingsPage::Row& SettingsPage::addRow(Widget* group, SettingsField field, const char* name,
                                        const char* note, Widget* control, bool opens)
{
    Label* noteLabel = nullptr;
    Label* message = nullptr;
    Label* cost = nullptr;
    CardPart* card = addPart(group, name, note, control, &noteLabel, &message, &cost, opens);
    Row& row = m_rows[field];
    row.card = card;
    row.message = message;
    row.cost = cost;
    if (field == SettingsField::Port)
        m_portNote = noteLabel;
    if (field == SettingsField::KvDisk)
        m_kvDiskNote = noteLabel;
    return row;
}

CardPart* SettingsPage::addPart(Widget* group, const char* name, const char* note, Widget* control,
                                Label** noteOut, Label** messageOut, Label** costOut, bool opens)
{
    const SettingsCardStyle cards = settingsCardStyle();
    // A part of the card: the control as far in from its right edge as it
    // stands from the top and the bottom in a row of the least height, the
    // controls of every row on one edge.
    const int edge = (cards.minHeight - controlStyle().controlHeight) / 2;
    CardBuilder* builder = m_builderOf.at(group);
    CardPart* card = nullptr;
    if (opens) {
        // Closed until asked for, its chevron on the card header's line.
        ExpanderHeader* head = builder->expander(
            Margins { cards.padding.left, cards.padding.left, CardBuilder::kSide - 8, cards.padding.left }, false);
        head->setMinimumSize(0, cards.minHeight);
        head->addControl(control);
        head->setOpen(false);
        card = head;
    } else {
        card = builder->add(false, Margins { cards.padding.left, cards.padding.left, edge, cards.padding.left },
                            cards.minHeight);
    }
    card->layout()->setSpacing(controlStyle().spacingSmall);

    Widget* line = PageKit::row(card, cards.contentGap);
    Widget* texts = PageKit::column(line, 0);
    texts->layout()->addWidget(PageKit::label(texts, name, TextStyle::Body));
    Label* noteLabel = PageKit::label(texts, note, TextStyle::Caption, TextRole::Secondary, true);
    noteLabel->setVisible(note && *note);
    texts->layout()->addWidget(noteLabel);
    // What the setting takes of the memory, where the plan says (hidden
    // until it does).
    if (costOut) {
        *costOut = PageKit::label(texts, "", TextStyle::Caption, TextRole::Secondary);
        (*costOut)->hide();
        texts->layout()->addWidget(*costOut);
    }
    line->layout()->addWidget(texts, 1, AlignVCenter);

    // The control at the row's right edge; the footer's Reset to defaults
    // is the page's only way back to the defaults.
    control->setParent(line);
    line->layout()->addWidget(control, 0, AlignVCenter);
    card->layout()->addWidget(line);

    Label* message = PageKit::label(card, "", TextStyle::Caption, TextRole::Critical, true);
    message->hide();
    card->layout()->addWidget(message);

    if (noteOut)
        *noteOut = noteLabel;
    if (messageOut)
        *messageOut = message;
    return card;
}

TextField* SettingsPage::addTextRow(Widget* group, SettingsField field, const char* name,
                                    const char* note, int width, const std::string& placeholder)
{
    auto* text = new TextField;
    text->setPlaceholder(placeholder);
    text->setMaxLength(ServerLimits::kTextMaxLength);
    text->setFixedSize(width, controlStyle().controlHeight);
    Row& row = addRow(group, field, name, note, text);
    connectText(row, text, field);
    return text;
}

void SettingsPage::connectText(Row& row, TextField* text, SettingsField field)
{
    row.text = text;
    text->textEdited.connect(this, [this, field](const std::string& value) {
        if (std::string* target = textOf(m_form, field))
            *target = value;
        if (field == SettingsField::KvGib)
            m_form.kvAuto = blank(value);
        if (field == SettingsField::W4File)
            m_w4PickMessage.clear();
        m_justSaved = false;
        m_saveError.clear();
        formChanged();
    });
    // A box Tab reaches below the fold comes into view.
    text->focusChanged.connect(this, [this, card = row.card](bool focused) {
        if (focused)
            m_scroll->ensureVisible(card);
    });
}

ToggleSwitch* SettingsPage::addSwitchRow(Widget* group, SettingsField field, const char* name,
                                         const char* note, bool opens)
{
    auto* toggle = new ToggleSwitch;
    Row& row = addRow(group, field, name, note, toggle, opens);
    row.toggle = toggle;
    toggle->toggled.connect(this, [this, field](bool on) {
        if (m_loading)
            return;
        if (field == SettingsField::TablesGpu) {
            // The wide rounds and the index copy follow the tables where
            // the server's defaults do (SettingsForm::setTablesGpu).
            m_form.setTablesGpu(on);
            showForm();
        } else if (bool* target = flagOf(m_form, field)) {
            *target = on;
        }
        m_justSaved = false;
        m_saveError.clear();
        formChanged();
    });
    return toggle;
}

void SettingsPage::addContextRow(Widget* group)
{
    const ControlStyle controls = controlStyle();
    // The value, then the slider as wide as the rows' text boxes.
    Widget* line = PageKit::row(nullptr, controls.toggleSwitchTextGap);
    Label* readout = PageKit::label(line, "", TextStyle::Body);
    readout->setAlignment(AlignRight | AlignVCenter);
    // Room for the widest step, so the slider stays put along the steps.
    const FontMetrics metrics(Typography::body());
    int widest = 0;
    for (const int tokens : kContextSteps)
        widest = std::max(widest, metrics.horizontalAdvance(DisplayText::contextLength(tokens)));
    readout->setMinimumSize(widest, 0);
    line->layout()->addWidget(readout, 0, AlignVCenter);
    auto* slider = new Slider(line);
    slider->setStepCount(static_cast<int>(kContextSteps.size()));
    slider->setFixedSize(settingsCardStyle().textBoxWidth, controls.controlHeight);
    line->layout()->addWidget(slider, 0, AlignVCenter);

    Row& row = addRow(group, SettingsField::Ctx, "Context length",
                      "The most tokens a conversation can hold. More takes more GPU memory for "
                      "the conversation cache.",
                      line);
    row.slider = slider;
    row.readout = readout;
    // The form takes a step only from the user: a number off the steps in
    // settings.json stays as it is until the slider is moved -- or let go
    // on the step it was shown at, which is a choice of that step too.
    const auto take = [this](int index) {
        if (m_loading)
            return;
        const std::string tokens = std::to_string(kContextSteps[static_cast<size_t>(index)]);
        if (m_form.ctx == tokens)
            return;
        m_form.ctx = tokens;
        showContext();
        m_justSaved = false;
        m_saveError.clear();
        formChanged();
    };
    slider->valueChanged.connect(this, take);
    slider->released.connect(this, take);
}

void SettingsPage::addSlotsRow(Widget* group)
{
    const ControlStyle controls = controlStyle();
    Widget* line = PageKit::row(nullptr, controls.toggleSwitchTextGap);
    Label* readout = PageKit::label(line, "", TextStyle::Body);
    readout->setAlignment(AlignRight | AlignVCenter);
    readout->setMinimumSize(FontMetrics(Typography::body()).horizontalAdvance("32"), 0);
    line->layout()->addWidget(readout, 0, AlignVCenter);
    auto* slider = new Slider(line);
    slider->setStepCount(ServerLimits::kSlotsMax - ServerLimits::kSlotsMin + 1);
    slider->setFixedSize(settingsCardStyle().textBoxWidth, controls.controlHeight);
    line->layout()->addWidget(slider, 0, AlignVCenter);

    Row& row = addRow(group, SettingsField::Slots, "Requests at once",
                      "How many requests the server works on together, from 1 to 32. More take "
                      "more GPU memory.",
                      line);
    row.slider = slider;
    row.readout = readout;
    const auto take = [this](int index) {
        if (m_loading)
            return;
        const std::string slots = std::to_string(ServerLimits::kSlotsMin + index);
        if (m_form.slots == slots)
            return;
        m_form.slots = slots;
        showSlots();
        m_justSaved = false;
        m_saveError.clear();
        formChanged();
    };
    slider->valueChanged.connect(this, take);
    slider->released.connect(this, take);
}

void SettingsPage::addNgramBitsRow(Widget* group)
{
#ifdef _WIN32
    const char* note = "Takes 12.5 GiB (5 bits) or 10.7 GiB (4 bits) of Windows RAM instead of 19.1, or of the GPU "
                       "share with the lookup tables there. The same speed, the text slightly different, no "
                       "measurable loss. Default: 8 bits.";
#else
    const char* note = "Takes 12.5 GiB (5 bits) or 10.7 GiB (4 bits) of memory instead of 19.1. The same speed, the "
                       "text slightly different, no measurable loss. Default: 8 bits.";
#endif
    auto* choice = new ComboBox;
    std::vector<std::string> names;
    for (const int bits : ServerLimits::kNgramBits)
        names.push_back(std::to_string(bits) + " bits");
    choice->setItems(names);
    addRow(group, SettingsField::NgramBits, "N-gram table precision", note, choice).choice = choice;
    choice->activated.connect(this, [this](int index) {
        if (index < 0 || index >= static_cast<int>(ServerLimits::kNgramBits.size()))
            return;
        m_form.ngramBits = ServerLimits::kNgramBits[static_cast<size_t>(index)];
        m_justSaved = false;
        m_saveError.clear();
        formChanged();
    });
}

void SettingsPage::showNgramBits()
{
    // With the table on the SSD what the server has then: as in the files.
    const int bits = m_form.ngramSsd ? ServerLimits::kNgramBitsDefault : m_form.ngramBits;
    const auto& all = ServerLimits::kNgramBits;
    m_rows.at(SettingsField::NgramBits)
        .choice->setCurrentIndex(static_cast<int>(std::find(all.begin(), all.end(), bits) - all.begin()));
}

void SettingsPage::showSlots()
{
    const auto it = m_rows.find(SettingsField::Slots);
    if (it == m_rows.end() || !it->second.slider)
        return;
    long long slots = slotsOf(SettingsForm::defaults().slots).value_or(ServerLimits::kSlotsMin);
    std::string text = m_form.slots;
    if (const std::optional<long long> typed = slotsOf(m_form.slots)) {
        slots = *typed;
        text = std::to_string(*typed);
    }
    slots = std::clamp<long long>(slots, ServerLimits::kSlotsMin, ServerLimits::kSlotsMax);
    const bool loading = m_loading;
    m_loading = true;
    it->second.slider->setValue(static_cast<int>(slots - ServerLimits::kSlotsMin));
    m_loading = loading;
    it->second.readout->setText(text);
}

void SettingsPage::showContext()
{
    const auto it = m_rows.find(SettingsField::Ctx);
    if (it == m_rows.end() || !it->second.slider)
        return;
    // A number on a step: the step's name. Off the steps: the thumb on the
    // nearest, the number itself in the readout. Not a number at all: the
    // thumb on the default, the text as it is.
    int index = ServerLimits::nearestStep(kContextSteps, *tokensOf(SettingsForm::defaults().ctx));
    std::string text = m_form.ctx;
    if (const std::optional<long long> tokens = tokensOf(m_form.ctx)) {
        index = ServerLimits::nearestStep(kContextSteps, *tokens);
        const int step = kContextSteps[static_cast<size_t>(index)];
        text = step == *tokens ? DisplayText::contextLength(step) : DisplayText::count(*tokens);
    }
    const bool loading = m_loading;
    m_loading = true;
    it->second.slider->setValue(index);
    m_loading = loading;
    it->second.readout->setText(text);
}

void SettingsPage::reload()
{
    m_saved = SettingsForm::fromSettings(m_controller->installation().settings);
    m_form = m_saved;
    m_w4PickMessage.clear();
    m_where->setText("Saved in " + Paths::toNative(m_controller->layout().settingsFile())
                     + ", which the server reads as it starts.");
    showForm();
    formChanged();
}

void SettingsPage::showForm()
{
    m_loading = true;
    for (auto& [field, row] : m_rows) {
        if (row.text) {
            if (const std::string* value = textOf(m_form, field))
                row.text->setText(*value);
        }
        if (row.toggle) {
            if (const bool* value = flagOf(m_form, field))
                row.toggle->setOn(*value);
            else if (field == SettingsField::PromptK8)
                row.toggle->setOn(m_form.promptK8 != "off");
        }
    }
    showContext();
    showSlots();
    m_loading = false;
}

SideFileCheck SettingsPage::w4Check() const
{
    return SideFileCheck::onDisk(m_controller->installation().sideFiles);
}

void SettingsPage::formChanged()
{
    const ServerSettings saved = m_controller->installation().settings;
    const SettingsForm file = SettingsForm::fromSettings(saved);
    takeNetwork(m_form, file);
    takeNetwork(m_saved, file);
    const bool valid = m_form.valid(w4Check());
    const bool changed = !(m_form.toSettings(saved) == saved);
    m_save->setEnabled(valid && changed);
    m_discard->setEnabled(!(m_form == m_saved));
    // Of this page's rows only: the network's are Home's.
    bool atDefaults = true;
    for (const SettingsField field : SettingsForm::allFields())
        atDefaults = atDefaults && (!m_rows.count(field) || m_form.isDefault(field));
    m_resetAll->setEnabled(!atDefaults);

    if (m_portNote) {
        // The port typed where it will do, the one saved until then.
        const int port = m_form.toSettings(saved).port;
        m_portNote->setText("The server answers on http://127.0.0.1:" + std::to_string(port)
                            + (m_form.lan ? ", and on this PC's address on the network." : "."));
    }
    if (m_kvDiskNote)
        m_kvDiskNote->setText(DisplayText::keptConversations(m_form.kvDiskFolder()));
    if (m_preset) {
        const auto& presets = SettingsForm::performancePresets();
        const auto at = std::find(presets.begin(), presets.end(), m_form.performancePreset());
        m_preset->setCurrentIndex(static_cast<int>(at - presets.begin()));
    }
    refreshRows();
    refreshInfo();
    requestMemory();
}

void SettingsPage::refreshRows()
{
    const ServerOptions& options = m_controller->serverOptions();
    const SideFileCheck w4 = w4Check();
    const std::string block = sideFileBlock();
    {
        // The W4 part's line on the file, and the Performance card's note.
        const ServerController::Installation& installed = m_controller->installation();
        const bool present = sideFilePresent();
        const bool wrong = m_form.w4 && !w4FileWrong().empty();
        const std::string size = installed.hasSideFile() ? " (" + DisplayText::bytes(installed.sideFileBytes()) + ")"
                                                         : std::string();
        std::string state;
        if (!m_form.w4)
            state = "Side file off: " + DisplayText::sideFileOffDetail() + " The options below have no effect.";
        else if (wrong)
            state = "Wrong W4 file: " + Paths::fileName(m_form.w4Path()) + " is not the side file, so the server "
                    "goes without it and the options below have no effect. " + DisplayText::sideFileCost()
                    + " Choose the folder that holds " + w4.name + ", or leave the W4 file empty for the models "
                    "folder's.";
        else if (!present)
            state = "Side file not downloaded" + size + ": the options below have no effect until it is there. "
                    + DisplayText::sideFileCost() + " The setup downloads it.";
        else
            state = std::string(blank(m_form.w4File) ? "In place in the models folder" : "In place at the W4 file's path")
                    + (blank(m_form.w4File) ? size : std::string()) + ".";
        m_sideFileState->setText(state);
        m_sideFileState->setVisible(true);
        m_sideFileState->setTextRole(m_form.w4 && present ? TextRole::Secondary : TextRole::Caution);
        // To the setup where it has something to do: the file to fetch. A
        // wrong W4 file is the row's to put right.
        m_sideFileSetup->setVisible(!present && !wrong && installed.hasSideFile());
        const bool off = !m_form.w4;
        m_headerOf.at(m_speedCard)->setPartShown(m_sideFilePart, off);
        m_headerOf.at(m_speedCard)->setPartShown(m_w4WrongPart, wrong);
        Label* status = m_statusOf.at(m_speedCard);
        status->setText(off     ? DisplayText::sideFileOffTitle()
                        : wrong ? DisplayText::w4FileWrongTitle()
                                : std::string());
        status->setTextRole(TextRole::Caution);
    }
    for (auto& [field, row] : m_rows) {
        const std::string option = SettingsForm::optionOf(field);
        const bool supported = option.empty() || options.supports(option);
        const bool picturesOff = (field == SettingsField::ImageFetch
                                  || field == SettingsField::ImageFetchPrivate
                                  || field == SettingsField::ImageMaxPixels
                                  || field == SettingsField::ImageCacheMib)
                              && !m_form.images;
        // Where links may lead matters only while they are followed.
        const bool fetchOff = field == SettingsField::ImageFetchPrivate && !m_form.imageFetch;
        // The prompt options act on the 8-bit prompt path, which needs the
        // side file's 4-bit matrices: off, their values kept, while it is
        // off or not there.
        const bool promptOption = field == SettingsField::PromptK8 || field == SettingsField::PromptK8Min;
        const bool noEffect = promptOption && !block.empty();
        // The table on the SSD is read as it is in the files.
        const bool onSsd = field == SettingsField::NgramBits && m_form.ngramSsd;
        // Ultra mode's parts act only with it: off, their values kept,
        // while it is off.
        const bool ultraOff = SettingsForm::ultraPartOf(field) && !m_form.ultra;
        row.card->setEnabled(supported && !picturesOff && !fetchOff && !noEffect && !onSsd && !ultraOff);

        std::string message;
        TextRole role = TextRole::Critical;
        if (!supported) {
            message = options.known
                ? "The server installed does not take this setting; a newer one does."
                : "Available once the server has said which settings it takes.";
            role = TextRole::Secondary;
        } else if (noEffect) {
            message = block;
            role = TextRole::Caution;
        } else if (onSsd) {
            message = "Not with the n-gram table on the SSD, which stays as it is in the model's files.";
            role = TextRole::Secondary;
        } else if (field == SettingsField::W4File && !m_w4PickMessage.empty()) {
            // The folder just picked held no side file: said first, the
            // field as it was.
            message = m_w4PickMessage;
        } else if (const std::string problem = m_form.problem(field, w4); !problem.empty()) {
            message = problem;
        } else if (const std::string caution = m_form.caution(field); !caution.empty()) {
            message = caution;
            role = TextRole::Caution;
        }
        if (row.text)
            row.text->setInvalid(supported && !m_form.problem(field, w4).empty());
        row.message->setTextRole(role);
        row.message->setText(message);
        row.message->setVisible(!message.empty());
    }
    showNgramBits();
    if (const auto it = m_rows.find(SettingsField::NgramCacheMib); it != m_rows.end()) {
        // The page cache's size matters only with the table on the SSD, and
        // only to a server that can put it there.
        CardPart* part = it->second.card;
        if (ExpanderHeader* head = part->owner())
            head->setPartShown(part, m_form.ngramSsd && options.supports("--ngram-ssd"));
    }
    if (const auto it = m_rows.find(SettingsField::KvDiskGib); it != m_rows.end()) {
        // The folder's size, the same way: only with the folder on, and only
        // for a server that keeps conversations there.
        CardPart* part = it->second.card;
        if (ExpanderHeader* head = part->owner())
            head->setPartShown(part, m_form.kvDisk && options.supports("--kv-disk-dir"));
    }
    // Ultra mode's row, off for a server without it, could not be closed.
    if (const auto it = m_rows.find(SettingsField::Ultra);
        it != m_rows.end() && options.known && !options.supports("--ultra"))
        if (auto* head = dynamic_cast<ExpanderHeader*>(it->second.card))
            head->setOpen(false);
    if (m_apply64Gb) {
        // Only for a server that takes both of its new options; done once
        // the form has them all.
        const bool supported = options.supports("--tables-gpu") && options.supports("--snapshots");
        const bool applied = m_form.has64GbSettings();
        m_apply64Gb->setEnabled(supported && !applied);
        std::string message;
        if (!supported)
            message = options.known ? "The server installed does not take these settings; a newer one does."
                                    : "Available once the server has said which settings it takes.";
        else if (applied)
            message = m_form == m_saved ? "These settings are in use." : "Filled in: Save keeps them.";
        m_apply64GbMessage->setTextRole(TextRole::Secondary);
        m_apply64GbMessage->setText(message);
        m_apply64GbMessage->setVisible(!message.empty());
    }
    updateGeometry();
}

void SettingsPage::refreshInfo()
{
    // A save is news only while no server runs: one that runs or starts
    // has taken it up, or the restart bar says it has not.
    if (m_controller->serverActive())
        m_justSaved = false;
    if (!m_saveError.empty()) {
        m_info->setSeverity(InfoBar::Severity::Error);
        m_info->setTitle("Not saved");
        m_info->setMessage(m_saveError);
        m_info->setAction("");
        m_info->show();
    } else if (m_controller->restarting()) {
        m_info->setSeverity(InfoBar::Severity::Informational);
        m_info->setTitle("Restarting the server");
        m_info->setMessage("It stops, then loads the model again with the settings saved.");
        m_info->setAction("");
        m_info->show();
    } else if (m_controller->restartNeeded()) {
        m_info->setSeverity(InfoBar::Severity::Warning);
        m_info->setTitle("Restart the server to use these settings");
        m_info->setMessage("It goes on with the settings it was started with until then.");
        m_info->setAction("Restart now");
        m_info->show();
    } else if (m_justSaved && !m_controller->serverActive()) {
        // With the model loaded on what was saved there is nothing to say.
        m_info->setSeverity(InfoBar::Severity::Success);
        m_info->setTitle("Saved");
        m_info->setMessage("The server starts with these settings.");
        m_info->setAction("");
        m_info->show();
    } else if (m_controller->installation().serverPresent() && !m_controller->serverOptions().known) {
        m_info->setSeverity(InfoBar::Severity::Informational);
        m_info->setTitle("Asking the server what it takes");
        m_info->setMessage("Settings the installed server may not take stay off until it has "
                           "answered.");
        m_info->setAction("");
        m_info->show();
    } else {
        m_info->hide();
    }
    updateGeometry();
}

bool SettingsPage::sideFilePresent() const
{
    const std::string typed = m_form.w4Path();
    if (!typed.empty() && m_form.problem(SettingsField::W4File).empty()) {
        const SideFileCheck::Result found = w4Check().check(typed);
        if (found.ok())
            return true;
        // There, but not the side file: the server is told to read it, and
        // goes without. Nothing there: it is not passed, and the models
        // folder's is read (ServerCommand).
        if (found.wrong())
            return false;
    }
    const ServerController::Installation& installed = m_controller->installation();
    if (!installed.hasSideFile())
        return true;
    const ModelInstaller::Status& there = installed.sideFile;
    return there.files > 0 && there.present == there.files;
}

std::string SettingsPage::w4FileWrong() const
{
    const std::string typed = m_form.w4Path();
    if (typed.empty() || !m_form.problem(SettingsField::W4File).empty())
        return {};
    const SideFileCheck::Result found = w4Check().check(typed);
    return found.wrong() ? found.problem : std::string();
}

std::string SettingsPage::sideFileBlock() const
{
    if (!m_form.w4)
        return "No effect while the 4-bit side file is off: the 8-bit prompt path needs it.";
    if (!w4FileWrong().empty())
        return "No effect while the W4 file is not the 4-bit side file (" + Paths::fileName(m_form.w4Path())
             + "): the 8-bit prompt path needs the side file.";
    if (!sideFilePresent())
        return "No effect until the 4-bit side file is downloaded: the 8-bit prompt path needs it.";
    return {};
}

std::string SettingsPage::sideFileState() const
{
    return m_sideFileState ? m_sideFileState->text() : std::string();
}

bool SettingsPage::sideFileSetupShown() const
{
    return m_sideFileSetup && m_sideFileSetup->isVisible();
}

bool SettingsPage::sideFileOffShown() const
{
    return m_sideFilePart && !m_headerOf.at(m_speedCard)->leavesOut(m_sideFilePart);
}

bool SettingsPage::w4FileWrongShown() const
{
    return m_w4WrongPart && !m_headerOf.at(m_speedCard)->leavesOut(m_w4WrongPart);
}

std::string SettingsPage::performanceStatus() const
{
    return m_speedCard ? m_statusOf.at(m_speedCard)->text() : std::string();
}

bool SettingsPage::save()
{
    takeNetwork(m_form, SettingsForm::fromSettings(m_controller->installation().settings));
    const SideFileCheck w4 = w4Check();
    if (!m_form.valid(w4)) {
        formChanged();
        return false;
    }
    // A folder typed for the W4 file is saved as the side file in it.
    m_form.resolveW4File(w4);
    const ServerSettings settings = m_form.toSettings(m_controller->installation().settings);
    // Taken as saved before the controller says the installation changed.
    const SettingsForm before = m_saved;
    m_saved = m_form;
    std::string error;
    if (!m_controller->saveSettings(settings, &error)) {
        m_saved = before;
        m_justSaved = false;
        m_saveError = error.empty() ? std::string("settings.json could not be written.") : error;
        formChanged();
        return false;
    }
    m_saveError.clear();
    m_justSaved = true;
    // As the file has them now: a number as the server reads it.
    m_saved = SettingsForm::fromSettings(m_controller->installation().settings);
    m_form = m_saved;
    showForm();
    formChanged();
    return true;
}

void SettingsPage::resetToDefaults()
{
    m_w4PickMessage.clear();
    for (const SettingsField field : SettingsForm::allFields())
        if (m_rows.count(field))
            m_form.resetField(field);
    m_justSaved = false;
    m_saveError.clear();
    showForm();
    formChanged();
}

void SettingsPage::discardChanges()
{
    m_w4PickMessage.clear();
    m_form = m_saved;
    m_justSaved = false;
    m_saveError.clear();
    showForm();
    formChanged();
}

void SettingsPage::browseW4File()
{
    // A folder, not a file: a file dialog over the checkpoint's folder
    // offers its shards, which are .safetensors too.
    const std::optional<std::string> picked =
        FolderDialog::pick(m_owner, "Choose the folder that holds the W4 side file", w4StartFolder());
    if (!picked)
        return;
    useW4Folder(*picked);
}

void SettingsPage::useW4Folder(const std::string& folder)
{
    const SideFileCheck::Result found = w4Check().inFolder(folder);
    m_justSaved = false;
    m_saveError.clear();
    if (!found.ok()) {
        m_w4PickMessage = found.problem;
        refreshRows();
        return;
    }
    m_w4PickMessage.clear();
    m_form.w4File = found.file;
    showForm();
    formChanged();
}

std::string SettingsPage::w4StartFolder() const
{
    const auto isFolder = [](const std::string& path) {
        std::error_code ec;
        const std::filesystem::path native = Paths::toFsPath(path);
        return !native.empty() && std::filesystem::is_directory(native, ec);
    };
    const std::string typed = m_form.w4Path();
    if (!typed.empty()) {
        if (isFolder(typed))
            return typed;
        const std::string parent = Paths::parentDir(typed);
        if (!parent.empty() && isFolder(parent))
            return parent;
    }
    const std::string models = m_controller->layout().modelsDir();
    const std::string own = models + "/" + ModelManifest::kSideFileDir;
    return isFolder(own) ? own : models;
}

TextField* SettingsPage::textField(SettingsField field) const
{
    const auto it = m_rows.find(field);
    return it == m_rows.end() ? nullptr : it->second.text;
}

ComboBox* SettingsPage::comboBox(SettingsField field) const
{
    const auto it = m_rows.find(field);
    return it == m_rows.end() ? nullptr : it->second.choice;
}

ToggleSwitch* SettingsPage::toggleSwitch(SettingsField field) const
{
    const auto it = m_rows.find(field);
    return it == m_rows.end() ? nullptr : it->second.toggle;
}

Slider* SettingsPage::slider(SettingsField field) const
{
    const auto it = m_rows.find(field);
    return it == m_rows.end() ? nullptr : it->second.slider;
}

std::string SettingsPage::sliderReadout(SettingsField field) const
{
    const auto it = m_rows.find(field);
    return it == m_rows.end() || !it->second.readout ? std::string() : it->second.readout->text();
}

CardPart* SettingsPage::row(SettingsField field) const
{
    const auto it = m_rows.find(field);
    return it == m_rows.end() ? nullptr : it->second.card;
}

std::string SettingsPage::rowMessage(SettingsField field) const
{
    const auto it = m_rows.find(field);
    if (it == m_rows.end() || it->second.message->isHidden())
        return {};
    return it->second.message->text();
}

std::string SettingsPage::apply64GbMessage() const
{
    return m_apply64GbMessage && !m_apply64GbMessage->isHidden() ? m_apply64GbMessage->text() : std::string();
}

void SettingsPage::showEvent()
{
    Widget::showEvent();
    // Back from another page: what was typed and not saved is still here,
    // the navigation being only a way round the form; with nothing typed,
    // the file as it is now.
    m_justSaved = false;
    m_saveError.clear();
    if (m_form == m_saved)
        reload();
    else
        formChanged();
    m_scroll->setScrollPosition(0);
}

// ---------------------------------------------------------------------
// The Memory card
// ---------------------------------------------------------------------

void SettingsPage::addMemoryCard(Widget* section)
{
    const SettingsCardStyle cards = settingsCardStyle();
    auto builder = std::make_unique<CardBuilder>(section);
    // It opens and closes as the other cards do; its state in the header,
    // as Home's Server card carries its own.
    builder->setCollapsible(true);
    const CardBuilder::Header head = builder->header("Memory", {}, true);
    m_memoryHeader = static_cast<ExpanderHeader*>(head.part);
    m_memoryStatus = head.status;
    const Margins margins { cards.padding.left, cards.padding.top, cards.padding.left, cards.padding.bottom };

    CardPart* verdict = builder->add(false, margins, CardBuilder::kRowHeight);
    verdict->layout()->setSpacing(2);
    m_memoryVerdict = PageKit::label(verdict, "", TextStyle::BodyStrong);
    verdict->layout()->addWidget(m_memoryVerdict);
    m_memoryDetail = PageKit::label(verdict, "", TextStyle::Caption, TextRole::Secondary, true);
    verdict->layout()->addWidget(m_memoryDetail);
    m_memoryNote = PageKit::label(verdict, "", TextStyle::Caption, TextRole::Secondary, true);
    m_memoryNote->hide();
    verdict->layout()->addWidget(m_memoryNote);

    // The bars, the card's last part: as the Mistral server's page has it
    // (the resume points' number is on their own row).
    m_barsPart = builder->add(false, margins, CardBuilder::kRowHeight);
    m_barsPart->layout()->setSpacing(16);
    for (MemoryBar*& bar : m_bars) {
        bar = new MemoryBar(m_barsPart);
        m_barsPart->layout()->addWidget(bar);
    }

    Widget* column = builder->finish();
    section->layout()->addWidget(column);
    m_memoryCardWidget = column;
    m_builderOf[column] = builder.get();
    m_builders.push_back(std::move(builder));
    m_titled.emplace_back("Memory", column);
    refreshMemory();
}

void SettingsPage::setPlanRunner(MemoryPreview::Runner runner)
{
    m_planRunner = std::move(runner);
    m_preview.clear();
    requestMemory();
}

void SettingsPage::requestMemory()
{
    const ServerController::Installation& installed = m_controller->installation();
    const ServerOptions& options = m_controller->serverOptions();
    // Asked only of a server that has the dry run, with its model there,
    // while no job changes the installation, and while the page is on
    // show: the plans are for someone looking at them.
    if (!m_planRunner
        && (!installed.ready() || m_controller->installing() || !options.supports("--plan"))) {
        refreshMemory();
        return;
    }
    if (!isVisible()) {
        refreshMemory();
        return;
    }
    const ServerSettings base = installed.settings;
    MemoryPreview::Request request;
    request.saved = base;
    request.form = m_form.toSettings(base);
    // The port of the server that runs, if one does (it runs with the
    // port it was started with): servers from 0.4.6 count the one on the
    // plan's --port as stopped.
    request.saved.port = request.form.port = m_controller->servingPort();
    request.options = options;
    request.loaded = m_controller->serverActive();
    m_planLoaded = request.loaded;
    // With the model loaded an older dry run (or Linux's, which finds the
    // server but cannot count its memory) counts the running server as
    // another program: an automatic cache would be sized from the little
    // left free, and the resume points with it. Their sizes from a plan
    // made with nothing loaded are passed instead, where they are known;
    // where not, the page estimates them (MemoryView::asIfUnloaded()). A
    // server that counts the running one as stopped needs none of it.
    if (const std::optional<MemoryPlan>& setup = m_controller->memoryPlan(); setup && m_unloadedKvGib <= 0) {
        if (setup->kvAuto)
            m_unloadedKvGib = setup->kvGib;
        if (setup->snapshotsAuto) {
            m_unloadedSnapshots = setup->snapshots;
            m_unloadedTarget = ServerMemory::grownSnapshots(setup->slots > 0 ? setup->slots : base.slots,
                                                            base.snapStride, true);
        }
    }
    const bool standIns = request.loaded && m_countedPid == 0;
    m_kvPassed = standIns && m_unloadedKvGib > 0;
    std::vector<std::string> extra;
    if (standIns && m_unloadedSnapshots > 0 && options.supports("--snapshots"))
        extra = { "--snapshots", std::to_string(m_unloadedSnapshots) };
    // The resume points of a plan made with nothing loaded stand in for
    // the server's own choice only: a number set is passed as it is. In
    // the newer servers only for settings whose pool would be the same.
    const bool perSlot = ServerMemory::snapshotsPerSlot(options);
    request.extra = [extra, perSlot, target = m_unloadedTarget](const ServerSettings& settings) {
        if (settings.snapshots
            || (perSlot && ServerMemory::grownSnapshots(settings.slots, settings.snapStride, true) != target))
            return std::vector<std::string>();
        return extra;
    };
    const auto unloadedCache = [this](ServerSettings settings) {
        if (m_kvPassed && settings.kvGib <= 0)
            settings.kvGib = m_unloadedKvGib;
        return settings;
    };
    request.saved = unloadedCache(request.saved);
    request.form = unloadedCache(request.form);
    if (m_planRunner) {
        request.run = m_planRunner;
    } else {
        const ServerLayout layout = m_controller->layout();
        request.run = [layout, options](const ServerSettings& settings, const std::vector<std::string>& more,
                                        std::string* error, const std::function<bool()>& cancelled) {
            return ServerMemory::runPlan(layout, settings, options, error, cancelled, more);
        };
    }
    m_preview.request(std::move(request));
    refreshMemory();
}

void SettingsPage::refreshMemory()
{
    if (!m_memoryVerdict)
        return;
    const ServerController::Installation& installed = m_controller->installation();
    const ServerOptions& options = m_controller->serverOptions();
    // A plan of a cache passed for one the server sizes (the model
    // loaded) is read as the server's own choice.
    const auto read = [this](const MemoryPlan& raw, bool automatic) {
        MemoryPlan plan = raw;
        if (m_planLoaded && m_kvPassed && automatic) {
            plan.kvAuto = true;
            plan.kvFromUnloaded = true;
        }
        return plan;
    };
    const std::optional<MemoryPlan> plan =
        m_preview.formPlan() ? std::optional<MemoryPlan>(read(*m_preview.formPlan(), m_form.kvAuto)) : std::nullopt;
    // What the last plan made with the model loaded says of the running
    // server. Counted as stopped by a server not known to count (another
    // process: a new start, another program): asked again without the
    // stand-ins. Not counted where the stand-ins were left out (an older
    // server took the port, or Linux's): asked again with them.
    if (m_planLoaded && plan && m_preview.formCurrent()) {
        const int pid = plan->runningPid > 0 ? plan->runningPid : -1;
        if (plan->runningCounted && pid != m_countedPid) {
            m_countedPid = pid;
            requestMemory();
            return;
        }
        if (!plan->runningCounted && m_countedPid != 0) {
            m_countedPid = 0;
            requestMemory();
            return;
        }
    }
    // What a plan with nothing loaded chose by itself, for the plans made
    // while the model is loaded.
    if (!m_planLoaded && m_preview.savedPlan() && installed.settings.kvGib <= 0) {
        if (m_preview.savedPlan()->kvAuto)
            m_unloadedKvGib = m_preview.savedPlan()->kvGib;
        if (m_preview.savedPlan()->snapshotsAuto) {
            m_unloadedSnapshots = m_preview.savedPlan()->snapshots;
            m_unloadedTarget =
                ServerMemory::grownSnapshots(installed.settings.slots, installed.settings.snapStride, true);
        }
    }

    std::string status;
    std::string verdict;
    std::string detail;
    TextRole verdictRole = TextRole::Primary;
    bool showBars = false;
    std::string note;
    // The settings whose part of the plan is named, and the part.
    static constexpr std::pair<SettingsField, MemoryView::MemoryCost> kCosts[] = {
        { SettingsField::Ctx, MemoryView::MemoryCost::Context },
        { SettingsField::Slots, MemoryView::MemoryCost::Slots },
        { SettingsField::KvGib, MemoryView::MemoryCost::ConversationCache },
        { SettingsField::Snapshots, MemoryView::MemoryCost::Snapshots },
        { SettingsField::TablesGpu, MemoryView::MemoryCost::Tables },
        { SettingsField::NgramSsd, MemoryView::MemoryCost::NgramCache },
        { SettingsField::Images, MemoryView::MemoryCost::Pictures },
        { SettingsField::QsaKey16, MemoryView::MemoryCost::Key16 },
        { SettingsField::HostCacheGib, MemoryView::MemoryCost::HostTier },
        { SettingsField::KvDisk, MemoryView::MemoryCost::HostTier },
    };
    std::map<SettingsField, std::string> costs;

    if (!m_planRunner && !installed.serverPresent()) {
        verdict = "The memory figures appear once the server is installed.";
    } else if (!m_planRunner && !options.known) {
        verdict = "Asking the server what it takes";
        detail = "The memory figures follow.";
    } else if (!m_planRunner && !options.supports("--plan")) {
        verdict = "The memory figures need server 0.4.3 or newer";
        detail = "Update the server on Home to see what each setting takes of this PC's memory.";
    } else if (!m_planRunner && !installed.modelsComplete()) {
        verdict = "The memory figures appear once the model is installed.";
    } else if (!plan) {
        if (m_preview.busy()) {
            status = "Checking";
            verdict = "Checking the memory these settings take";
        } else if (!m_preview.error().empty()) {
            verdict = "The memory could not be checked";
            detail = capitalised(m_preview.error()) + ".";
        } else {
            verdict = "The memory figures appear when the page is shown.";
        }
    } else {
        // The resume points of a plan made with the model loaded are
        // estimated by the installed server's rule.
        const bool perSlot = ServerMemory::snapshotsPerSlot(options);
        const MemoryView::SnapshotRule rule { perSlot, m_form.toSettings(installed.settings).snapStride };
        const MemoryPicture now = MemoryView::picture(*plan, m_planLoaded, rule);
        showBars = true;
        // Each setting's part, of the plan as the bars show it (estimated
        // as with the model not loaded where they are).
        const MemoryPlan shown = now.loaded ? MemoryView::asIfUnloaded(*plan, rule) : *plan;
        for (const auto& [field, part] : kCosts)
            costs[field] = MemoryView::costText(shown, part);
        // How many resume points the server chose, where it chose: on
        // their row, beside what they take.
        if (plan->snapshotsAuto && now.snapshots > 0 && !costs[SettingsField::Snapshots].empty())
            costs[SettingsField::Snapshots] += format(" for %d resume points, chosen by the server", now.snapshots);
        // The RAM for evicted conversations is the amount set; without
        // one, the kept conversations take the server's own little tier to
        // be read back through: said on one row of the two.
        const ServerSettings asked = m_form.toSettings(installed.settings);
        costs[asked.hostCacheGib > 0 || asked.kvDiskDir.empty() ? SettingsField::KvDisk : SettingsField::HostCacheGib]
            .clear();
        verdict = now.verdict;
        // With the model loaded the dry run's verdict is no verdict: the
        // needs against the whole memory, said plainly -- unless the server
        // counted the running one as stopped.
        verdictRole = !now.fits ? TextRole::Critical : now.loaded ? TextRole::Primary : TextRole::Success;
        detail = now.detail;
        for (size_t i = 0; i < 2; ++i) {
            const bool there = i < now.bars.size();
            m_bars[i]->setVisible(there);
            if (there)
                m_bars[i]->setModel(now.bars[i]);
            m_bars[i]->setMarker(-1.0);
        }
        // The form against the settings saved: the difference, and where
        // the bars ended before.
        const bool edited = !(m_form.toSettings(installed.settings) == installed.settings);
        if (edited && m_preview.savedPlan()) {
            const MemoryPicture before =
                MemoryView::picture(read(*m_preview.savedPlan(), installed.settings.kvGib <= 0), m_planLoaded,
                                    { perSlot, installed.settings.snapStride });
            const std::string delta = MemoryView::deltaText(MemoryView::difference(before, now));
            status = delta.empty() ? std::string("After Save: no change") : "After Save: " + delta;
            for (size_t i = 0; i < 2 && i < now.bars.size() && i < before.bars.size(); ++i)
                m_bars[i]->setMarker(before.bars[i].othersBytes + before.bars[i].needBytes());
            note = "The bars show the memory after Save; the mark on each is where it is now.";
        } else if (edited) {
            status = "After Save";
            note = "The bars show the memory after Save.";
        } else {
            status = !now.fits ? "Does not fit" : now.loaded ? "With the model loaded" : "Fits";
            // A line always: one that came and went would move the rows
            // under a slider being dragged.
            note = "The bars show the memory with the settings saved.";
        }
        if (m_preview.busy() || !m_preview.formCurrent())
            status = "Checking";
        if (!plan->hasParts)
            note += std::string(note.empty() ? "" : " ")
                  + "A newer server names the parts of each figure.";
        if (plan->runningCounted)
            note += std::string(note.empty() ? "" : " ") + "The running server's memory is counted as free.";
    }

    m_memoryStatus->setText(status);
    m_memoryVerdict->setText(verdict);
    m_memoryVerdict->setTextRole(verdictRole);
    m_memoryDetail->setText(detail);
    m_memoryDetail->setVisible(!detail.empty());
    m_memoryNote->setText(note);
    m_memoryNote->setVisible(!note.empty());
    // Through the header, which rounds the last part shown.
    m_memoryHeader->setPartShown(m_barsPart, showBars);
    for (const auto& [field, part] : kCosts) {
        const auto row = m_rows.find(field);
        if (row == m_rows.end() || !row->second.cost)
            continue;
        const std::string& text = costs[field];
        row->second.cost->setText(text);
        row->second.cost->setVisible(!text.empty());
    }

    // The bars under the heading: the card's, smaller; their line says
    // what the card's header says. While new plans come the line keeps
    // what it said, so it does not flicker.
    m_barsShown = showBars;
    for (size_t i = 0; i < 2; ++i) {
        m_stripBars[i]->setVisible(showBars && !m_bars[i]->isHidden());
        m_stripBars[i]->setModel(m_bars[i]->model());
        m_stripBars[i]->setMarker(m_bars[i]->marker());
    }
    if (status != "Checking") {
        m_stripLine->setText(status.empty() ? std::string("Memory") : "Memory \xc2\xb7 " + status);
        m_stripLine->setTextRole(status.rfind("After Save", 0) == 0 ? TextRole::Accent : TextRole::Secondary);
    }
    updateMemoryStrip();
    updateGeometry();
}

void SettingsPage::updateMemoryStrip()
{
    if (!m_memoryStrip)
        return;
    // Out of sight: the top of the open card's first bar scrolled above
    // the rows' top -- from the first cut on, so a bar is never half seen.
    // A card closed by the user shows none, here either. Shown, the strip
    // makes the rows' area shorter from the top, so what was out of sight
    // stays so: no back and forth. Put away again only once the card's
    // header is back in sight: the card's parts change height as plans
    // come (a figure, a note), and the strip coming and going with them
    // would move the rows under a slider being dragged; the header's place
    // does not change.
    bool away = false;
    if (m_memoryHeader->isOpen() && m_barsPart && !m_barsPart->isHidden()) {
        const int position = m_scroll->scrollPosition();
        if (m_memoryStrip->isHidden())
            away = m_bars[0]->mapTo(m_content, Point(0, 0)).y < position;
        else
            away = m_memoryHeader->mapTo(m_content, Point(0, m_memoryHeader->height())).y <= position;
    }
    const bool shown = m_barsShown && away;
    if (shown != !m_memoryStrip->isHidden()) {
        m_memoryStrip->setVisible(shown);
        updateGeometry();
    }
}

bool SettingsPage::memoryStripShown() const
{
    return m_memoryStrip && !m_memoryStrip->isHidden();
}

std::string SettingsPage::memoryStripLine() const
{
    return m_stripLine ? m_stripLine->text() : std::string();
}

MemoryBar* SettingsPage::memoryStripBar(int index) const
{
    if (index < 0 || index > 1 || !memoryStripShown() || m_stripBars[index]->isHidden())
        return nullptr;
    return m_stripBars[index];
}

std::string SettingsPage::memoryStatus() const
{
    return m_memoryStatus ? m_memoryStatus->text() : std::string();
}

std::string SettingsPage::memoryVerdict() const
{
    return m_memoryVerdict ? m_memoryVerdict->text() : std::string();
}

std::string SettingsPage::memoryDetail() const
{
    return m_memoryDetail && !m_memoryDetail->isHidden() ? m_memoryDetail->text() : std::string();
}

std::string SettingsPage::memoryNote() const
{
    return m_memoryNote && !m_memoryNote->isHidden() ? m_memoryNote->text() : std::string();
}


std::string SettingsPage::kvDiskNote() const
{
    return m_kvDiskNote ? m_kvDiskNote->text() : std::string();
}

std::string SettingsPage::memoryCost(SettingsField field) const
{
    const auto row = m_rows.find(field);
    return row != m_rows.end() && row->second.cost && !row->second.cost->isHidden() ? row->second.cost->text()
                                                                                     : std::string();
}

MemoryBar* SettingsPage::memoryBar(int index) const
{
    if (index < 0 || index > 1 || !m_barsPart || m_barsPart->isHidden() || m_bars[index]->isHidden())
        return nullptr;
    return m_bars[index];
}

} // namespace nibbler
