#include "SettingsPage.h"

#include "PageKit.h"
#include "ServerController.h"
#include "core/utils/Paths.h"
#include "platform/FolderDialog.h"
#include "theme/PlatformStyle.h"
#include "ui/Layout.h"
#include "widgets/Card.h"
#include "widgets/InfoBar.h"
#include "widgets/Label.h"
#include "widgets/PushButton.h"
#include "widgets/ScrollArea.h"
#include "widgets/Separator.h"
#include "widgets/TextField.h"
#include "widgets/ToggleSwitch.h"

#include <algorithm>
#include <optional>

namespace nibbler {

namespace {

// The text boxes' widths: a number, a line of text, a path.
constexpr int kNumberWidth = 160;
constexpr int kPathWidth = 320;
// The reset arrow's square.
constexpr int kResetSize = 32;

bool blank(const std::string& text)
{
    return text.find_first_not_of(" \t\r\n") == std::string::npos;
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
    case SettingsField::W4File: return &form.w4File;
    case SettingsField::ImageMaxPixels: return &form.imageMaxPixels;
    case SettingsField::ImageCacheMib: return &form.imageCacheMib;
    case SettingsField::ThinkingLoop: return &form.thinkingLoop;
    case SettingsField::AnswerRoom: return &form.answerRoom;
    case SettingsField::Alias: return &form.alias;
    case SettingsField::BuildInfo: return &form.buildInfo;
    default: return nullptr;
    }
}

// The switch a toggle stands for, in the form.
bool* flagOf(SettingsForm& form, SettingsField field)
{
    switch (field) {
    case SettingsField::Lan: return &form.lan;
    case SettingsField::Images: return &form.images;
    case SettingsField::ImageFetch: return &form.imageFetch;
    case SettingsField::LateSystemAsUser: return &form.lateSystemAsUser;
    default: return nullptr;
    }
}

// The 8-bit prompt path's three choices, in the order of the buttons.
constexpr const char* kPromptK8Values[] = { "", "on", "off" };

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

    // The heading, which stays as the rows scroll: the section's name.
    const NavigationStyle page = navigationStyle();
    Widget* header = PageKit::column(this, controls.spacingMedium);
    header->layout()->setContentsMargins(page.pageMargin, page.pageTop, page.pageMargin, 16);
    m_header = header;
    m_title = PageKit::label(header, "", TextStyle::Title);
    header->layout()->addWidget(m_title);
    m_where = PageKit::label(header, "", TextStyle::Body, TextRole::Secondary, true);
    header->layout()->addWidget(m_where);
    m_info = new InfoBar(header);
    m_info->hide();
    header->layout()->addWidget(m_info);
    layout->addWidget(header);

    // The rows.
    m_scroll = new ScrollArea(this);
    m_content = new Widget;
    auto* rows = new VBoxLayout(m_content);
    rows->setContentsMargins(page.pageMargin, 0, page.pageMargin, 24);
    rows->setSpacing(cards.groupSpacing - cards.headingGap);
    m_scroll->setContent(m_content);
    layout->addWidget(m_scroll, 1);

    Widget* network = group(m_content, "Network", ":/nibbler/icons/network.svg");
    addTextRow(network, SettingsField::Port, "Port", "The server answers on http://127.0.0.1:8085.",
               kNumberWidth);
    addSwitchRow(network, SettingsField::Lan, "Local network",
                 "Lets other computers on your network use the server, not only this PC.");
    TextField* key = addTextRow(network, SettingsField::ApiKey, "API key",
                                "Every request but /health has to carry it. Empty: none.",
                                cards.textBoxWidth, "None");
    key->setPassword(true);
    addTextRow(network, SettingsField::AllowedHosts, "Allowed host names",
               "Without a key: names the server answers to besides its addresses and localhost, "
               "separated by commas; * for any.",
               cards.textBoxWidth);
    addTextRow(network, SettingsField::TrustedOrigins, "Trusted web pages",
               "Without a key: web pages that may send the server requests, such as "
               "https://example.com, separated by commas; * for any.",
               cards.textBoxWidth);

    Widget* model = group(m_content, "Model and memory", ":/nibbler/icons/model.svg");
    addTextRow(model, SettingsField::Ctx, "Context length",
               "The most tokens a conversation can hold, from 256 to 1048576.", kNumberWidth);
    addTextRow(model, SettingsField::Slots, "Requests at once",
               "How many requests the server works on together, from 1 to 32.", kNumberWidth);
    addTextRow(model, SettingsField::KvGib, "Conversation cache",
               "The GPU memory for conversations, in GiB. Empty: the server sizes it from the "
               "memory that is free.",
               kNumberWidth, "Automatic");
    {
        // The W4 file: its path, and Windows' file picker for it.
        Widget* pick = PageKit::row(nullptr, controls.spacingSmall);
        auto* path = new TextField(pick);
        path->setPlaceholder("The models folder's");
        path->setFixedSize(kPathWidth, controls.controlHeight);
        pick->layout()->addWidget(path, 0, AlignVCenter);
        m_browse = new PushButton("Browse", PushButton::Kind::Standard, pick);
        m_browse->setIcon(":/nibbler/icons/folder.svg");
        pick->layout()->addWidget(m_browse, 0, AlignVCenter);
        Row& row = addRow(model, SettingsField::W4File, "W4 file",
                          "A dense_w4 side file to use instead of the one in the models folder.",
                          pick);
        connectText(row, path, SettingsField::W4File);
        // A path can be longer than a name.
        path->setMaxLength(1024);
        m_browse->clicked.connect(this, [this] { browseW4File(); });
    }
    {
        // The 8-bit prompt path: the build's choice, on or off.
        Widget* choice = PageKit::row(nullptr, controls.spacingLarge);
        for (const char* text : { "Default", "On", "Off" }) {
            auto* button = new RadioButton(text, choice);
            m_promptK8.addButton(button);
            choice->layout()->addWidget(button, 0, AlignVCenter);
        }
        addRow(model, SettingsField::PromptK8, "8-bit prompt path",
               "Reads prompts with 8-bit weights. Off: the 4-bit weights, about 6 % slower "
               "reading. Default: on.",
               choice);
        m_promptK8.selectionChanged.connect(this, [this](int index) {
            if (m_loading || index < 0 || index > 2)
                return;
            m_form.promptK8 = kPromptK8Values[index];
            m_justSaved = false;
            m_saveError.clear();
            formChanged();
        });
    }

    Widget* pictures = group(m_content, "Pictures", ":/nibbler/icons/pictures.svg");
    addSwitchRow(pictures, SettingsField::Images, "Pictures and video",
                 "Lets requests carry pictures and video. Off leaves the vision model out of the "
                 "GPU's memory.");
    addSwitchRow(pictures, SettingsField::ImageFetch, "Pictures from links",
                 "Fetches pictures from web links the model is given, so it can see them.");
    addTextRow(pictures, SettingsField::ImageMaxPixels, "Largest picture",
               "Larger pictures are made this small, in pixels. Empty: 4194304, 2048 x 2048.",
               kNumberWidth, "4194304");
    addTextRow(pictures, SettingsField::ImageCacheMib, "Picture cache",
               "The memory for pictures already read, in MiB. Empty: 512.", kNumberWidth, "512");

    Widget* thinking = group(m_content, "Thinking", ":/nibbler/icons/thinking.svg");
    addTextRow(thinking, SettingsField::ThinkingLoop, "Thinking loop",
               "This many equal tokens in a row end the thinking; 0 never. Empty: 256.",
               kNumberWidth, "256");
    addTextRow(thinking, SettingsField::AnswerRoom, "Answer room",
               "The tokens of a thinking request's limit kept for its answer; 0 none. Empty, or "
               "-1: a quarter of the limit, at least 512 and at most half.",
               kNumberWidth, "-1");

    Widget* compatibility = group(m_content, "Compatibility", ":/nibbler/icons/compatibility.svg");
    addTextRow(compatibility, SettingsField::Alias, "Model name",
               "The model's name in the API. Empty: the server's own.", cards.textBoxWidth,
               ServerLimits::kDefaultAlias);
    addTextRow(compatibility, SettingsField::BuildInfo, "Build information",
               "What the server says it is (/props). Empty: the server's own.", cards.textBoxWidth,
               "The server's own");
    addSwitchRow(compatibility, SettingsField::LateSystemAsUser, "Late system messages as the user's",
                 "System messages after the first one are passed on as the user's.");

    rows->addWidget(PageKit::stretch(m_content), 1);

    // The footer, which stays as the rows scroll.
    layout->addWidget(new Separator(this));
    Widget* footer = PageKit::row(this, controls.spacingSmall);
    footer->layout()->setContentsMargins(page.pageMargin, 12, page.pageMargin, 16);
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

    m_controller->statusChanged.connect(this, [this](const ServerStatus&) { refreshInfo(); });
    m_controller->serverOptionsChanged.connect(this, [this] {
        refreshRows();
        refreshInfo();
    });
    m_controller->installationChanged.connect(this, [this] {
        // Taken up where nothing typed would be lost.
        if (m_form == m_saved)
            reload();
        else
            formChanged();
    });

    reload();
    setSection(0);
}

Widget* SettingsPage::group(Widget* content, const char* title, const char* icon)
{
    // No heading of its own: shown one at a time, a section has the
    // page's title.
    Widget* column = PageKit::column(content, settingsCardStyle().rowSpacing);
    content->layout()->addWidget(column);
    m_groups.push_back(Group { column, title, icon });
    return column;
}

std::string SettingsPage::sectionTitle(int index) const
{
    return index >= 0 && index < sectionCount() ? m_groups[static_cast<size_t>(index)].title
                                                : std::string();
}

std::string SettingsPage::sectionIcon(int index) const
{
    return index >= 0 && index < sectionCount() ? m_groups[static_cast<size_t>(index)].icon
                                                : std::string();
}

void SettingsPage::setSection(int index)
{
    if (index < 0 || index >= sectionCount())
        return;
    m_section = index;
    for (int i = 0; i < sectionCount(); ++i)
        m_groups[static_cast<size_t>(i)].column->setVisible(i == index);
    m_title->setText(m_groups[static_cast<size_t>(index)].title);
    m_scroll->setScrollPosition(0);
    updateGeometry();
}

SettingsPage::Row& SettingsPage::addRow(Widget* group, SettingsField field, const char* name,
                                        const char* note, Widget* control)
{
    const SettingsCardStyle cards = settingsCardStyle();
    auto* card = new Card(group);
    card->setCornerRadius(cards.cornerRadius);
    card->setPadding(cards.padding.left);
    card->setMinimumSize(0, cards.minHeight);
    // The control as far in from the card's right edge as it stands from
    // the top and the bottom in a row of the least height, the controls of
    // every row on one edge.
    const int edge = (cards.minHeight - controlStyle().controlHeight) / 2;
    card->contentLayout()->setContentsMargins(cards.padding.left, cards.padding.left, edge,
                                              cards.padding.left);

    Widget* line = PageKit::row(card, cards.contentGap);
    Widget* texts = PageKit::column(line, 0);
    texts->layout()->addWidget(PageKit::label(texts, name, TextStyle::Body));
    Label* noteLabel = PageKit::label(texts, note, TextStyle::Caption, TextRole::Secondary, true);
    noteLabel->setVisible(note && *note);
    texts->layout()->addWidget(noteLabel);
    line->layout()->addWidget(texts, 1, AlignVCenter);

    // The arrow back to the default just before the control, its room kept
    // while it is hidden so the control stays where it is.
    Widget* end = PageKit::row(line, controlStyle().spacingSmall);
    auto* slot = new Widget(end);
    slot->setFixedSize(kResetSize, kResetSize);
    auto* reset = new PushButton("", PushButton::Kind::Subtle, slot);
    reset->setIcon(":/nibbler/icons/reset.svg");
    reset->setFixedSize(kResetSize, kResetSize);
    reset->setGeometry(Rect(0, 0, kResetSize, kResetSize));
    reset->hide();
    end->layout()->addWidget(slot, 0, AlignVCenter);
    control->setParent(end);
    end->layout()->addWidget(control, 0, AlignVCenter);
    line->layout()->addWidget(end, 0, AlignVCenter);
    card->contentLayout()->addWidget(line);

    Label* message = PageKit::label(card, "", TextStyle::Caption, TextRole::Critical, true);
    message->hide();
    card->contentLayout()->addWidget(message);
    group->layout()->addWidget(card);

    reset->clicked.connect(this, [this, field] {
        m_form.resetField(field);
        m_justSaved = false;
        m_saveError.clear();
        showForm();
        formChanged();
    });

    Row& row = m_rows[field];
    row.card = card;
    row.message = message;
    row.reset = reset;
    if (field == SettingsField::Port)
        m_portNote = noteLabel;
    return row;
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
                                         const char* note)
{
    auto* toggle = new ToggleSwitch;
    Row& row = addRow(group, field, name, note, toggle);
    row.toggle = toggle;
    toggle->toggled.connect(this, [this, field](bool on) {
        if (m_loading)
            return;
        if (bool* target = flagOf(m_form, field))
            *target = on;
        m_justSaved = false;
        m_saveError.clear();
        formChanged();
    });
    return toggle;
}

void SettingsPage::reload()
{
    m_saved = SettingsForm::fromSettings(m_controller->installation().settings);
    m_form = m_saved;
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
        }
    }
    int index = 0;
    for (int i = 0; i < 3; ++i)
        if (m_form.promptK8 == kPromptK8Values[i])
            index = i;
    m_promptK8.setSelectedIndex(index);
    m_loading = false;
}

bool SettingsPage::fileExists(const std::string& path) const
{
    return Paths::isFile(path);
}

void SettingsPage::formChanged()
{
    const ServerSettings saved = m_controller->installation().settings;
    const auto exists = [this](const std::string& path) { return fileExists(path); };
    const bool valid = m_form.valid(exists);
    const bool changed = !(m_form.toSettings(saved) == saved);
    m_save->setEnabled(valid && changed);
    m_discard->setEnabled(!(m_form == m_saved));
    bool atDefaults = true;
    for (const SettingsField field : SettingsForm::allFields())
        atDefaults = atDefaults && m_form.isDefault(field);
    m_resetAll->setEnabled(!atDefaults);

    if (m_portNote) {
        // The port typed where it will do, the one saved until then.
        const int port = m_form.toSettings(saved).port;
        m_portNote->setText("The server answers on http://127.0.0.1:" + std::to_string(port)
                            + (m_form.lan ? ", and on this PC's address on the network." : "."));
    }
    refreshRows();
    refreshInfo();
}

void SettingsPage::refreshRows()
{
    const ServerOptions& options = m_controller->serverOptions();
    const auto exists = [this](const std::string& path) { return fileExists(path); };
    for (auto& [field, row] : m_rows) {
        const std::string option = SettingsForm::optionOf(field);
        const bool supported = option.empty() || options.supports(option);
        const bool picturesOff = (field == SettingsField::ImageFetch
                                  || field == SettingsField::ImageMaxPixels
                                  || field == SettingsField::ImageCacheMib)
                              && !m_form.images;
        row.card->setEnabled(supported && !picturesOff);

        std::string message;
        TextRole role = TextRole::Critical;
        if (!supported) {
            message = options.known
                ? "The server installed does not take this setting; a newer one does."
                : "Available once the server has said which settings it takes.";
            role = TextRole::Secondary;
        } else if (const std::string problem = m_form.problem(field, exists); !problem.empty()) {
            message = problem;
        } else if (const std::string caution = m_form.caution(field); !caution.empty()) {
            message = caution;
            role = TextRole::Caution;
        }
        if (row.text)
            row.text->setInvalid(supported && !m_form.problem(field, exists).empty());
        row.message->setTextRole(role);
        row.message->setText(message);
        row.message->setVisible(!message.empty());
        row.reset->setVisible(supported && !picturesOff && !m_form.isDefault(field));
    }
    updateGeometry();
}

void SettingsPage::refreshInfo()
{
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
    } else if (m_justSaved) {
        m_info->setSeverity(InfoBar::Severity::Success);
        m_info->setTitle("Saved");
        m_info->setMessage(m_controller->serverActive()
                               ? "The server runs with these settings."
                               : "The server starts with these settings.");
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

bool SettingsPage::save()
{
    const auto exists = [this](const std::string& path) { return fileExists(path); };
    if (!m_form.valid(exists)) {
        formChanged();
        return false;
    }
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
    for (const SettingsField field : SettingsForm::allFields())
        m_form.resetField(field);
    m_justSaved = false;
    m_saveError.clear();
    showForm();
    formChanged();
}

void SettingsPage::discardChanges()
{
    m_form = m_saved;
    m_justSaved = false;
    m_saveError.clear();
    showForm();
    formChanged();
}

void SettingsPage::browseW4File()
{
    const std::string current = m_form.w4File.empty() ? m_controller->layout().modelsDir()
                                                      : m_form.w4File;
    const std::optional<std::string> picked = FolderDialog::pickFile(
        m_owner, "Choose the W4 file", current, "Safetensors files", "*.safetensors");
    if (!picked)
        return;
    m_form.w4File = Paths::toNative(*picked);
    m_justSaved = false;
    m_saveError.clear();
    showForm();
    formChanged();
}

TextField* SettingsPage::textField(SettingsField field) const
{
    const auto it = m_rows.find(field);
    return it == m_rows.end() ? nullptr : it->second.text;
}

ToggleSwitch* SettingsPage::toggleSwitch(SettingsField field) const
{
    const auto it = m_rows.find(field);
    return it == m_rows.end() ? nullptr : it->second.toggle;
}

Card* SettingsPage::row(SettingsField field) const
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

PushButton* SettingsPage::resetButton(SettingsField field) const
{
    const auto it = m_rows.find(field);
    return it == m_rows.end() ? nullptr : it->second.reset;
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

} // namespace nibbler
