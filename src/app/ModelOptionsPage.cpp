#include "ModelOptionsPage.h"

#include "CardBuilder.h"
#include "DisplayText.h"
#include "MemoryBar.h"
#include "PageKit.h"
#include "ServerController.h"
#include "core/utils/Paths.h"
#include "core/utils/StringUtils.h"
#include "platform/FolderDialog.h"
#include "theme/PlatformStyle.h"
#include "theme/ThemeManager.h"
#include "ui/Font.h"
#include "ui/Layout.h"
#include "widgets/ComboBox.h"
#include "widgets/PushButton.h"
#include "widgets/Slider.h"
#include "widgets/TextField.h"
#include "widgets/ToggleSwitch.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdlib>

namespace nibbler {

namespace {

constexpr const char* kContext = "context";
constexpr const char* kSlots = "slots";
constexpr const char* kNameRow = "name";
constexpr const char* kFolderRow = "dir";
constexpr const char* kKeepRow = "keepLoaded";
constexpr const char* kUnloadRow = "unloadAfterS";
constexpr const char* kAutomatic = "Automatic";
constexpr int kNumberWidth = 160;
constexpr int kTextMaxLength = 1024;

constexpr std::array<long long, 10> kContextSteps { 4096,   8192,   16384,  32768,  65536,
                                                    131072, 196608, 262144, 524288, 1048576 };
constexpr int kMostSlots = 32;

std::optional<double> numberOf(const std::string& text, bool whole)
{
    const std::string t = trimmed(text);
    if (t.empty())
        return std::nullopt;
    if (whole) {
        long long value = 0;
        const auto [end, error] = std::from_chars(t.data(), t.data() + t.size(), value);
        if (error != std::errc() || end != t.data() + t.size())
            return std::nullopt;
        return static_cast<double>(value);
    }
    char* end = nullptr;
    const double value = std::strtod(t.c_str(), &end);
    return end && *end == '\0' ? std::optional<double>(value) : std::nullopt;
}

std::string startingUpper(std::string text)
{
    if (!text.empty() && text.front() >= 'a' && text.front() <= 'z')
        text.front() = static_cast<char>(text.front() - 'a' + 'A');
    return text;
}

PushButton* browseButton(Widget* parent)
{
    auto* button = new PushButton("Browse", PushButton::Kind::Standard, parent);
    button->setIcon(":/nibbler/icons/folder.svg");
    return button;
}

} // namespace

std::string ModelOptionsPage::titleOf(const KernelOption& option)
{
    if (!option.title.empty())
        return option.title;
    if (option.key == kContext)
        return "Context length";
    if (option.key == kSlots)
        return "Requests at once";
    return startingUpper(replaceAll(option.name, "-", " "));
}

std::string ModelOptionsPage::withTitles(const std::string& text, const Kernel& kernel)
{
    const auto inFlag = [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-'; };
    std::string out;
    for (size_t at = 0; at < text.size();) {
        size_t end = at;
        while (end < text.size() && inFlag(text[end]))
            ++end;
        const std::string word = text.substr(at, std::max<size_t>(end - at, 1));
        // Not a word without a dash: "copy" may be just that.
        const KernelOption* named = word.find('-') == std::string::npos ? nullptr
                                                                        : kernel.option(startsWith(word, "--") ? word.substr(2) : word);
        out += named ? "\"" + titleOf(*named) + "\"" : word;
        at += word.size();
    }
    return out;
}

std::string ModelOptionsPage::helpOf(const KernelOption& option, const Kernel& kernel)
{
    std::string help = asSentence(withTitles(option.help, kernel));
    if (!option.defaultText.empty())
        help += (help.empty() ? "" : " ") + std::string("Default: ")
                + (option.key == kContext ? DisplayText::count(std::atoll(option.defaultText.c_str()))
                                          : option.defaultText)
                + ".";
    return help;
}

ModelOptionsPage::ModelOptionsPage(ServerController* controller, Window* owner, Widget* parent)
    : FormPage(controller, "Options", true, parent)
    , m_owner(owner)
{
    m_preview.changed.connect(this, [this] { refreshMemory(); });
    m_controller->changed.connect(this, [this] {
        if (m_name.empty())
            return;
        // Taken up where nothing typed would be lost; from the queue, as a
        // click on a row of this page may be what changed it.
        postSelf([this] {
            const ModelEntry* entry = m_controller->settings().model(m_name);
            const Kernel* kernel = entry ? m_controller->kernel(entry->kernel) : nullptr;
            if (entry && !changed() && (*entry != m_saved || (kernel && kernel->options.size() != m_kernel.options.size())))
                setModel(m_name);
            else
                refresh();
        });
    });
    m_controller->statusChanged.connect(this, [this](const ServerStatus&) { refresh(); });
    m_controller->pcChecked.connect(this, [this] { refreshMemory(); });
}

ModelOptionsPage::~ModelOptionsPage() = default;

void ModelOptionsPage::setModel(const std::string& name)
{
    // Another model's plan is not shown for this one meanwhile.
    if (name != m_name)
        m_preview.clear();
    m_name = name;
    const ModelEntry* entry = m_controller->settings().model(name);
    m_saved = entry ? *entry : ModelEntry();
    // An option the file has by the name of the command line, by its key.
    if (const Kernel* kernel = m_controller->kernel(m_saved.kernel)) {
        m_kernel = *kernel;
        std::map<std::string, std::string> byKey;
        for (const auto& [key, value] : m_saved.options) {
            const KernelOption* option = m_kernel.option(key);
            byKey[option ? option->key : key] = value;
        }
        m_saved.options = std::move(byKey);
    } else {
        m_kernel = {};
    }
    m_form = m_saved;
    m_unload = m_form.unloadAfterS > 0 ? std::to_string(m_form.unloadAfterS) : std::string();
    clearSaved();
    rebuild();
}

// ---------------------------------------------------------------------
// The rows
// ---------------------------------------------------------------------

void ModelOptionsPage::rebuild()
{
    m_rows.clear();
    m_outputHead = nullptr;
    m_sections.clear();
    setSubtitle(m_controller->modelTitle(m_name));
    Widget* cards = newCards();
    buildMemory(cards);

    const auto finish = [&](CardBuilder& card) { cards->layout()->addWidget(card.finish()); };
    {
        CardBuilder card(cards);
        card.setCollapsible(true);
        card.header("Model");
        auto* name = new TextField;
        name->setMaxLength(kTextMaxLength);
        name->setFixedSize(settingsCardStyle().textBoxWidth, controlStyle().controlHeight);
        name->textEdited.connect(this, [this](const std::string& text) { setValue(kNameRow, text); });
        Row row { .key = kNameRow, .note = "What programs ask for, and see in the server's list." };
        row.box = name;
        addRow(card, std::move(row), name, "Name");
        PushButton* browse = browseButton(nullptr);
        browse->clicked.connect(this, [this] {
            if (const auto picked = FolderDialog::pick(m_owner, "Choose the model's folder", m_form.dir))
                setValue(kFolderRow, *picked);
        });
        addRow(card, Row { .key = kFolderRow }, browse, "Folder");
        auto* keep = new ToggleSwitch;
        keep->toggled.connect(this, [this](bool on) { setValue(kKeepRow, on ? "on" : "off"); });
        Row kept { .key = kKeepRow, .note = "Never unloaded to make room for another model." };
        kept.toggle = keep;
        addRow(card, std::move(kept), keep, "Keep it loaded");
        auto* unload = new TextField;
        unload->setMaxLength(kTextMaxLength);
        unload->setPlaceholder("Never");
        unload->setFixedSize(kNumberWidth, controlStyle().controlHeight);
        unload->textEdited.connect(this, [this](const std::string& text) { setValue(kUnloadRow, text); });
        Row idle { .key = kUnloadRow, .note = "Seconds without a request until it is unloaded." };
        idle.box = unload;
        addRow(card, std::move(idle), unload, "Unload when idle");
        finish(card);
    }
    const auto group = [&](const char* title, const auto& belongs) -> ExpanderHeader* {
        if (std::none_of(m_kernel.options.begin(), m_kernel.options.end(), belongs))
            return nullptr;
        CardBuilder card(cards);
        card.setCollapsible(true);
        auto* head = static_cast<ExpanderHeader*>(card.header(title, {}, false).part);
        for (const KernelOption& option : m_kernel.options)
            if (belongs(option))
                addOption(card, option);
        finish(card);
        return head;
    };
    const auto first = [](const KernelOption& o) { return o.key == kContext || o.key == kSlots; };
    const auto loose = [&](const KernelOption& o) {
        return !first(o) && !m_kernel.isSection(o) && !m_kernel.sectionOf(o);
    };
    group("Conversations", first);
    group("More options", [&](const KernelOption& o) { return loose(o) && !o.changesOutput; });
    m_outputHead = group("Options that change the replies",
                         [&](const KernelOption& o) { return loose(o) && o.changesOutput; });
    if (m_outputHead) {
        // Open where one of them is set.
        const bool set = std::any_of(m_kernel.options.begin(), m_kernel.options.end(), [&](const KernelOption& o) {
            return loose(o) && o.changesOutput && m_form.options.contains(o.key);
        });
        m_outputHead->setOpen(set);
    }
    for (const KernelOption& option : m_kernel.options)
        if (m_kernel.isSection(option))
            addSection(cards, option);
    for (Row& row : m_rows)
        fill(row);
    refresh();
}

void ModelOptionsPage::addRow(CardBuilder& card, Row row, Widget* control, const std::string& title)
{
    row.line = card.detailRow(title.c_str(), control, true);
    m_rows.push_back(std::move(row));
}

void ModelOptionsPage::addSection(Widget* cards, const KernelOption& flag)
{
    CardBuilder card(cards);
    card.setCollapsible(true);
    auto* toggle = new ToggleSwitch;
    toggle->toggled.connect(this, [this, key = flag.key](bool on) {
        if (!m_filling)
            setValue(key, on ? "on" : "off");
    });
    auto* head = static_cast<ExpanderHeader*>(card.header(titleOf(flag).c_str(), { toggle }, false).part);
    // What the switch does, over the options it is for.
    CardPart* about = card.add(false, Margins { CardBuilder::kSide, 12, CardBuilder::kSide, 12 }, CardBuilder::kRowHeight);
    Row its { .key = flag.key, .option = m_kernel.option(flag.key), .note = helpOf(flag, m_kernel) };
    its.toggle = toggle;
    its.line = PageKit::label(about, "", TextStyle::Caption, TextRole::Secondary, true);
    about->layout()->addWidget(its.line, 1, AlignVCenter);
    m_rows.push_back(std::move(its));
    for (const KernelOption& option : m_kernel.options) {
        const KernelOption* under = m_kernel.sectionOf(option);
        if (!under || under->key != flag.key || option.key == kContext || option.key == kSlots)
            continue;
        addOption(card, option);
        m_rows.back().part = card.lastPart();
        m_rows.back().section = flag.key;
    }
    cards->layout()->addWidget(card.finish());
    head->setOpen(false);
    m_sections[flag.key] = head;
}

void ModelOptionsPage::addOption(CardBuilder& card, const KernelOption& option)
{
    using Kind = KernelOption::Kind;
    const std::string key = option.key;
    const int height = controlStyle().controlHeight;
    const int wide = settingsCardStyle().textBoxWidth;
    Row row;
    row.key = key;
    row.option = m_kernel.option(key);
    row.note = helpOf(option, m_kernel);
    Widget* control = nullptr;

    if (key == kContext || key == kSlots) {
        // The value, then the slider as wide as the text boxes: its steps,
        // after "Automatic" where the kernel may decide.
        control = PageKit::row(nullptr, controlStyle().toggleSwitchTextGap);
        row.readout = PageKit::label(control, "", TextStyle::Body);
        row.readout->setAlignment(AlignRight | AlignVCenter);
        row.readout->setMinimumSize(FontMetrics(Typography::body()).horizontalAdvance("1,048,576"), 0);
        control->layout()->addWidget(row.readout, 0, AlignVCenter);
        row.slider = new Slider(control);
        if (option.defaultText.empty())
            row.automatic = kAutomatic;
        const int before = row.automatic.empty() ? 0 : 1;
        row.slider->setStepCount(before + (key == kContext ? static_cast<int>(kContextSteps.size()) : kMostSlots));
        row.slider->setFixedSize(wide, height);
        control->layout()->addWidget(row.slider, 0, AlignVCenter);
        const auto take = [this, key, before](int index) {
            const int step = index - before;
            if (!m_filling)
                setValue(key, step < 0          ? std::string()
                              : key == kContext ? std::to_string(kContextSteps[static_cast<size_t>(step)])
                                                : std::to_string(step + 1));
        };
        row.slider->valueChanged.connect(this, take);
        row.slider->released.connect(this, take);
    } else if (option.kind == Kind::Flag && !option.defaultText.empty()) {
        row.toggle = new ToggleSwitch;
        control = row.toggle;
        row.toggle->toggled.connect(this, [this, key](bool on) {
            if (!m_filling)
                setValue(key, on ? "on" : "off");
        });
    } else if (option.kind == Kind::Flag || option.kind == Kind::Choice) {
        // A switch the kernel decides about has a third state.
        std::vector<std::string> items;
        row.values = option.kind == Kind::Flag ? std::vector<std::string> { "on", "off" } : option.choices;
        for (const std::string& value : row.values)
            items.push_back(startingUpper(value));
        if (option.defaultText.empty()) {
            row.values.insert(row.values.begin(), std::string());
            items.insert(items.begin(), kAutomatic);
            row.automatic = kAutomatic;
        }
        row.combo = new ComboBox;
        row.combo->setItems(items);
        control = row.combo;
        row.combo->activated.connect(this, [this, key, values = row.values](int index) {
            if (!m_filling && index >= 0 && index < static_cast<int>(values.size()))
                setValue(key, values[static_cast<size_t>(index)]);
        });
    } else {
        const bool number = option.kind == Kind::Integer || option.kind == Kind::Real;
        const auto field = [&](Widget* parent, int width) {
            row.box = new TextField(parent);
            row.box->setMaxLength(kTextMaxLength);
            if (number && option.defaultText.empty())
                row.automatic = kAutomatic;
            row.box->setPlaceholder(!option.defaultText.empty() ? option.defaultText : row.automatic);
            row.box->setFixedSize(width, height);
            row.box->textEdited.connect(this, [this, key](const std::string& text) { setValue(key, text); });
        };
        if (option.kind == Kind::Path) {
            control = PageKit::row(nullptr, controlStyle().spacingSmall);
            field(control, wide);
            control->layout()->addWidget(row.box, 0, AlignVCenter);
            PushButton* browse = browseButton(control);
            control->layout()->addWidget(browse, 0, AlignVCenter);
            // A file where the model's own list has one for it.
            bool file = false;
            if (const ModelCard* card_ = m_controller->card(m_kernel.name))
                for (const ModelPart& part : card_->parts)
                    file = file || (part.option == key && !part.file.empty());
            browse->clicked.connect(this, [this, key, file, title = titleOf(option)] {
                const auto picked = file ? FolderDialog::pickFile(m_owner, title, value(key))
                                         : FolderDialog::pick(m_owner, title, value(key));
                if (picked)
                    setValue(key, *picked);
            });
        } else {
            field(nullptr, number ? kNumberWidth : wide);
            control = row.box;
        }
    }
    addRow(card, std::move(row), control, titleOf(option));
}

ModelOptionsPage::Row* ModelOptionsPage::row(const std::string& key)
{
    const auto it = std::find_if(m_rows.begin(), m_rows.end(), [&](const Row& r) { return r.key == key; });
    return it == m_rows.end() ? nullptr : &*it;
}

std::string ModelOptionsPage::value(const std::string& key) const
{
    if (key == kNameRow)
        return m_form.name;
    if (key == kFolderRow)
        return m_form.dir;
    if (key == kKeepRow)
        return m_form.keepLoaded ? "on" : "off";
    if (key == kUnloadRow)
        return m_unload;
    const auto it = m_form.options.find(key);
    return it == m_form.options.end() ? std::string() : it->second;
}

void ModelOptionsPage::setValue(const std::string& key, const std::string& value)
{
    Row* its = row(key);
    if (!its || m_filling)
        return;
    const std::string text = trimmed(value);
    if (key == kNameRow)
        m_form.name = text;
    else if (key == kFolderRow)
        m_form.dir = ServerLayout::normalized(text);
    else if (key == kKeepRow)
        m_form.keepLoaded = text == "on";
    else if (key == kUnloadRow) {
        m_unload = text;
        m_form.unloadAfterS = static_cast<int>(std::clamp(numberOf(text, true).value_or(0), 0.0, 1e9));
    } else if (text.empty() || text == its->option->defaultText)
        m_form.options.erase(key);
    else
        m_form.options[key] = text;
    clearSaved();
    // What is typed stays as it is typed.
    if (!its->box || trimmed(its->box->text()) != text)
        fill(*its);
    refresh();
}

void ModelOptionsPage::fill(Row& r)
{
    m_filling = true;
    const std::string set = value(r.key);
    const std::string now = set.empty() && r.option ? r.option->defaultText : set;
    if (r.toggle) {
        r.toggle->setOn(now == "on");
    } else if (r.combo) {
        const auto it = std::find(r.values.begin(), r.values.end(), now);
        r.combo->setCurrentIndex(it == r.values.end() ? -1 : static_cast<int>(it - r.values.begin()));
    } else if (r.slider) {
        // Off the steps: the thumb on the nearest, the number beside it.
        const long long number = std::atoll(now.c_str());
        size_t at = 0;
        if (r.key == kContext) {
            for (size_t i = 1; i < kContextSteps.size(); ++i)
                if (std::llabs(kContextSteps[i] - number) < std::llabs(kContextSteps[at] - number))
                    at = i;
            r.readout->setText(DisplayText::contextLength(number));
        } else {
            at = static_cast<size_t>(std::clamp(number, 1LL, static_cast<long long>(kMostSlots)) - 1);
            r.readout->setText(std::to_string(number));
        }
        if (!r.automatic.empty())
            ++at;
        if (now.empty()) {
            at = 0;
            r.readout->setText(r.automatic);
        }
        r.slider->setValue(static_cast<int>(at));
    } else if (r.box) {
        r.box->setText(set);
    }
    m_filling = false;
}

std::string ModelOptionsPage::problem(const std::string& key) const
{
    const Row* its = row(key);
    if (!its)
        return {};
    const std::string text = value(key);
    if (key == kNameRow) {
        if (text.empty())
            return "The model needs a name.";
        if (text != m_name && m_controller->settings().model(text))
            return "Another model has this name.";
        return {};
    }
    if (key == kFolderRow)
        return !text.empty() && !Paths::isDir(text) ? "This folder is not there: " + Paths::toNative(text) + "."
                                                    : std::string();
    using Kind = KernelOption::Kind;
    if (text.empty() || key == kKeepRow)
        return {};
    if (key == kUnloadRow) {
        const std::optional<double> seconds = numberOf(text, true);
        return seconds && *seconds >= 0 && *seconds <= 1e9 ? std::string() : "A whole number of seconds, or nothing.";
    }
    if (its->option->kind == Kind::Integer && !numberOf(text, true))
        return "A whole number, or nothing.";
    if (its->option->kind == Kind::Real && !numberOf(text, false))
        return "A number, or nothing.";
    return {};
}

std::string ModelOptionsPage::rowLine(const std::string& key) const
{
    const Row* its = row(key);
    return its ? its->line->text() : std::string();
}

bool ModelOptionsPage::hasRow(const std::string& key) const
{
    return row(key) != nullptr;
}

bool ModelOptionsPage::outputGroupOpen() const
{
    return m_outputHead && m_outputHead->isOpen();
}

bool ModelOptionsPage::rowEnabled(const std::string& key) const
{
    const Row* its = row(key);
    return its && (!its->part || its->part->isEnabled());
}

ExpanderHeader* ModelOptionsPage::section(const std::string& key) const
{
    const auto it = m_sections.find(key);
    return it == m_sections.end() ? nullptr : it->second;
}

std::string ModelOptionsPage::automaticText(const std::string& key) const
{
    const Row* its = row(key);
    return its ? its->automatic : std::string();
}

// ---------------------------------------------------------------------
// Saving
// ---------------------------------------------------------------------

bool ModelOptionsPage::canSave() const
{
    return changed()
        && std::all_of(m_rows.begin(), m_rows.end(), [this](const Row& r) { return problem(r.key).empty(); });
}

bool ModelOptionsPage::save()
{
    ServerSettings settings = m_controller->settings();
    ModelEntry* entry = settings.model(m_name);
    if (!canSave() || !entry)
        return false;
    if (settings.defaultModel == m_name)
        settings.defaultModel = m_form.name;
    *entry = m_form;
    // Before the save, whose signal looks at them.
    const std::string before = std::exchange(m_name, m_form.name);
    const ModelEntry saved = std::exchange(m_saved, m_form);
    std::string error;
    const bool ok = m_controller->saveSettings(std::move(settings), &error);
    if (!ok) {
        m_name = before;
        m_saved = saved;
    }
    setSaved(ok, error);
    setSubtitle(m_controller->modelTitle(m_name));
    refresh();
    return ok;
}

void ModelOptionsPage::discard()
{
    m_form = m_saved;
    m_unload = m_form.unloadAfterS > 0 ? std::to_string(m_form.unloadAfterS) : std::string();
    clearSaved();
    for (Row& row : m_rows)
        fill(row);
    refresh();
}

void ModelOptionsPage::resetToDefaults()
{
    // The files' places are no choice to undo; the rest as a new model has
    // it.
    std::map<std::string, std::string> kept;
    for (const auto& [key, value] : m_form.options)
        if (const KernelOption* option = m_kernel.option(key); !option || option->kind == KernelOption::Kind::Path)
            kept[key] = value;
    if (const ModelCard* card = m_controller->card(m_kernel.name))
        card->startOptions(kept, m_controller->gpus());
    m_form.options = std::move(kept);
    m_form.keepLoaded = false;
    m_form.unloadAfterS = 0;
    m_unload.clear();
    clearSaved();
    for (Row& row : m_rows)
        fill(row);
    refresh();
}

void ModelOptionsPage::showEvent()
{
    Widget::showEvent();
    if (!m_factsSet)
        m_facts = ServerMemory::read();
    refresh();
}

void ModelOptionsPage::refresh()
{
    for (Row& r : m_rows) {
        const std::string wrong = problem(r.key);
        if (r.box)
            r.box->setInvalid(!wrong.empty());
        r.line->setTextRole(wrong.empty() ? TextRole::Secondary : TextRole::Critical);
        r.line->setText(!wrong.empty() ? wrong : r.key == kFolderRow ? Paths::toNative(m_form.dir) : r.note);
        if (r.part) {
            const std::string set = value(r.section);
            r.part->setEnabled((set.empty() ? row(r.section)->option->defaultText : set) == "on");
        }
    }
    refreshState(changed());
    refreshMemory();
}

// ---------------------------------------------------------------------
// The memory
// ---------------------------------------------------------------------

void ModelOptionsPage::buildMemory(Widget* cards)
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
    m_barsPart = builder.add(false, margins, CardBuilder::kRowHeight);
    m_barsPart->layout()->setSpacing(16);
    for (MemoryBar*& bar : m_bars) {
        bar = new MemoryBar(m_barsPart);
        m_barsPart->layout()->addWidget(bar);
    }
    cards->layout()->addWidget(builder.finish());
}

void ModelOptionsPage::setMemoryFacts(const MemoryFacts& facts)
{
    m_facts = facts;
    m_factsSet = true;
    refreshMemory();
}

std::string ModelOptionsPage::memoryText() const
{
    return m_memoryVerdict ? m_memoryVerdict->text() : std::string();
}

void ModelOptionsPage::refreshMemory()
{
    if (!m_memoryVerdict)
        return;
    // Only for someone looking at it, and not of a number half typed.
    const bool valid = std::all_of(m_rows.begin(), m_rows.end(),
                                   [this](const Row& r) { return r.key == kNameRow || problem(r.key).empty(); });
    if (isVisible() && valid && m_controller->installed().present && !m_name.empty()) {
        ServerSettings asked = m_controller->settings();
        ModelEntry entry = m_form;
        // Its name costs nothing.
        entry.name = m_name;
        asked.models = { std::move(entry) };
        asked.defaultModel.clear();
        m_preview.request(m_controller->layout(), std::move(asked));
    }

    refreshAutomatic();
    const std::optional<ModelPlan>& plan = m_preview.plan();
    const auto line = [this](Label* label, const std::string& text) {
        label->setText(text);
        label->setVisible(!text.empty());
    };
    m_barsPart->owner()->setPartShown(m_barsPart, plan && plan->error.empty());
    if (!plan) {
        line(m_memoryStatus, "");
        line(m_memoryVerdict, m_preview.busy() || m_preview.error().empty() ? "Checking what these options take"
                                                                           : "Not known");
        m_memoryVerdict->setTextRole(TextRole::Secondary);
        line(m_memoryDetail, m_preview.error());
        updateGeometry();
        return;
    }
    MemoryFacts facts = m_facts;
    // That of the GPU this model runs on, which need not be the first.
    if (!m_factsSet && m_controller->pcFacts())
        facts.gpuBytes = m_controller->memoryFor(m_kernel.name).gpuBytes;
    const MemoryPicture picture = MemoryView::picture(*plan, facts);
    line(m_memoryVerdict, picture.verdict);
    m_memoryVerdict->setTextRole(picture.fits ? TextRole::Success : TextRole::Critical);
    line(m_memoryDetail, plan->error.empty() ? picture.detail : withTitles(picture.detail, m_kernel));
    const ModelPlan* saved = m_controller->plan(m_name);
    const MemoryPicture before = saved ? MemoryView::picture(*saved, facts) : MemoryPicture();
    for (size_t i = 0; i < 2; ++i) {
        const bool shown = i < picture.bars.size();
        m_bars[i]->setVisible(shown);
        if (shown)
            m_bars[i]->setModel(picture.bars[i]);
        // Where it is with the settings saved.
        m_bars[i]->setMarker(shown && changed() && i < before.bars.size() ? before.bars[i].needBytes() : -1.0);
    }
    std::string status;
    if (m_preview.busy())
        status = "Checking";
    else if (changed() && saved) {
        const std::string delta = MemoryView::deltaText(*saved, *plan, facts.unified);
        status = "After Save: " + (delta.empty() ? std::string("no change") : delta);
    }
    line(m_memoryStatus, status);
    updateGeometry();
}

void ModelOptionsPage::refreshAutomatic()
{
    const std::optional<ModelPlan>& plan = m_preview.plan();
    for (Row& r : m_rows) {
        if (r.automatic.empty() || (r.combo && r.combo->isPopupVisible()))
            continue;
        std::string now;
        if (plan) {
            if (const auto told = plan->options.find(r.key); told != plan->options.end()) {
                const std::optional<double> count =
                    r.option->kind == KernelOption::Kind::Integer ? numberOf(told->second, true) : std::nullopt;
                now = count ? DisplayText::count(static_cast<long long>(*count)) : told->second;
            } else if (r.key == kContext && value(r.key).empty() && plan->context > 0) {
                // Every plan has the one it is for.
                now = DisplayText::contextLength(plan->context);
            }
        }
        const std::string text = kAutomatic + (now.empty() ? std::string() : " (" + now + ")");
        if (text == r.automatic)
            continue;
        r.automatic = text;
        if (r.box) {
            r.box->setPlaceholder(text);
        } else if (r.combo) {
            std::vector<std::string> items = r.combo->items();
            items.front() = text;
            r.combo->setItems(items);
        } else if (r.readout && value(r.key).empty()) {
            r.readout->setText(text);
        }
    }
}

} // namespace nibbler
