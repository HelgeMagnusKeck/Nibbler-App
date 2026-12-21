// The Mistral 5 Nano server's start options as a settings page: a table of
// rows, each bound to a field of MistralSettings, checked as typed and
// saved through ServerController::saveMistralSettings().

#include "MistralSettingsPage.h"

#include "CardBuilder.h"
#include "PageKit.h"
#include "ServerController.h"
#include "core/utils/Paths.h"
#include "theme/PlatformStyle.h"
#include "ui/Layout.h"
#include "widgets/InfoBar.h"
#include "widgets/Label.h"
#include "widgets/PushButton.h"
#include "widgets/ScrollArea.h"
#include "widgets/Separator.h"
#include "widgets/TextField.h"
#include "widgets/ToggleSwitch.h"

#include <charconv>
#include <memory>

namespace nibbler {

namespace {

constexpr int kCardGap = 12;
constexpr int kTextMaxLength = 1024;

enum class Kind { Toggle, Lan, Number, OptionalNumber, Text, Password };

// Whether a row acts, as far as the other settings go.
using Active = bool (*)(const MistralSettings&);

bool always(const MistralSettings&) { return true; }
bool withHead8(const MistralSettings& s) { return s.head8; }
bool withTrunk8(const MistralSettings& s) { return s.trunk8; }
bool withPromptA8Groups(const MistralSettings& s) { return s.trunk8 && s.promptA8 == 2; }
bool withTrunk4(const MistralSettings& s) { return s.trunk4; }
bool withMtp(const MistralSettings& s) { return s.mtp > 0; }
bool withCache(const MistralSettings& s) { return s.cache; }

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

    TextField* box = nullptr;
    ToggleSwitch* toggle = nullptr;
    Label* line = nullptr;
    Widget* control = nullptr;
};

MistralSettingsPage::MistralSettingsPage(ServerController* controller, Widget* parent)
    : Widget(parent)
    , m_controller(controller)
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
        else
            setupRequested.emit();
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
    const auto text = [](const char* field, const char* card, const char* name, const char* note,
                         const char* flag, std::string S::*member, Active active = always,
                         Kind kind = Kind::Text) {
        Row r { field, card, name, note, flag, kind, active };
        r.text = member;
        return r;
    };

    m_rows = {
        number("port", "Network", "Port", "The server answers here. Not the Qwen server's port.", "", &S::port),
        Row { "listen", "Network", "Local network",
              "Lets other computers on your network use the server, not only this PC.", "", Kind::Lan, always },
        text("apiKey", "Network", "API key", "Every request but /health has to carry it. Empty: none.",
             "--api-key", &S::apiKey, always, Kind::Password),
        number("ctx", "Configuration", "Context",
               "Tokens asked for; the server takes as much of it as fits the GPU's free memory.", "--ctx",
               &S::ctx),
        number("slots", "Configuration", "Requests at once", "Each one a slot of the context.", "", &S::slots),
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
        toggle("k8Tma", "Performance", "TMA prompt tiles",
               "Off: falls back to the older 8-bit prompt tiles if these misbehave; the same output, reads "
               "2-3 % slower. Only with the 8-bit trunk and prompt rows at 2.",
               "--no-k8-tma", &S::k8Tma, withPromptA8Groups),
        toggle("trunk4", "Performance", "4-bit trunk",
               "The block linears as NVFP4: faster, a little less exact. Best with a calibrated side file.",
               "--trunk4", &S::trunk4),
        text("trunk4Groups", "Performance", "4-bit groups",
             "Of gdp, dsa, dense, shared, latent and mtp, joined by commas.", "--trunk4", &S::trunk4Groups,
             withTrunk4),
        text("trunk4File", "Performance", "4-bit side file",
             "Its calibrated values (*.safetensors). Empty: rounded as the model loads.", "--trunk4-file",
             &S::trunk4File, withTrunk4),
        toggle("promptT4x2", "Performance", "Two-term FP4 prompt rows", "Only with the 4-bit trunk.",
               "--prompt-t4x2", &S::promptT4x2, withTrunk4),
        toggle("promptMoe4", "Performance", "Prompt experts on FP4",
               "The prompt's routed experts on two-term FP4 rows.", "--prompt-moe4", &S::promptMoe4),
        toggle("kv8", "Performance", "FP8 caches", "The attention caches in FP8: twice the context.", "--kv8",
               &S::kv8),
        toggle("moeSparse", "Performance", "Sparse experts", "The experts' w2 over the hidden units in use.",
               "--moe-sparse", &S::moeSparse),
        number("mtp", "Performance", "MTP drafts", "Drafts a round from the model's own MTP head; 0 off.",
               "--mtp", &S::mtp),
        number("mtpHot", "Performance", "Frequent ids", "The MTP head over this many ids; 0 the whole head.",
               "--mtp-hot", &S::mtpHot, withMtp),
        number("copy", "Performance", "Copy drafts", "Drafts a round copied from the context; 0 off.", "--copy",
               &S::copy),
        toggle("cache", "Conversation cache", "Conversation cache",
               "A conversation's next request reads only what is new.", "--no-cache", &S::cache),
        Row { "snapshots", "Conversation cache", "Snapshots", "Per request; empty: the server's choice.",
              "--snapshots", Kind::OptionalNumber, withCache },
        number("snapStride", "Conversation cache", "Snapshot stride",
               "A snapshot every this many tokens of a long read; 0 off.", "--snap-stride", &S::snapStride,
               withCache),
        number("promptBudget", "Conversation cache", "Prompt rows per round",
               "While others write; 0 a whole chunk.", "--prompt-budget", &S::promptBudget),
    };
    row("snapshots")->optionalNumber = &S::snapshots;

    const int boxWidth = settingsCardStyle().textBoxWidth;
    const int height = controlStyle().controlHeight;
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
            current = r.card;
            card = std::make_unique<CardBuilder>(cards);
            card->header(r.card);
        }
        if (r.kind == Kind::Toggle || r.kind == Kind::Lan) {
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
            const bool wide = r.kind == Kind::Text || r.kind == Kind::Password;
            r.box->setFixedSize(wide ? boxWidth : 160, height);
            r.box->setPassword(r.kind == Kind::Password);
            if (r.kind == Kind::Password)
                r.box->setPlaceholder("None");
            r.control = r.box;
            const std::string field = r.field;
            r.box->textEdited.connect(this, [this, field](const std::string& value) { typeInto(field, value); });
        }
        r.line = card->detailRow(r.name, r.control, true);
    }
    finishCard();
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
        case Kind::Lan:
            r.toggle->setOn(m_form.listen != "127.0.0.1" && m_form.listen != "localhost");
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
        case Kind::Password:
            r.box->setText(m_form.*r.text);
            break;
        }
    }
    m_filling = false;
}

void MistralSettingsPage::typeInto(const std::string& field, const std::string& text)
{
    Row* r = row(field);
    if (!r || !r->box)
        return;
    if (r->box->text() != text) {
        m_filling = true;
        r->box->setText(text);
        m_filling = false;
    }
    m_justSaved = false;
    m_error.clear();
    if (r->kind == Kind::Text || r->kind == Kind::Password) {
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
    if (r->kind == Kind::Lan)
        m_form.listen = on ? "0.0.0.0" : "127.0.0.1";
    else
        m_form.*r->flagMember = on;
    refresh();
}

bool MistralSettingsPage::canSave() const
{
    return m_typed.empty() && mistralProblems(m_form, m_controller->qwenPort()).empty()
        && !(m_form == m_saved);
}

bool MistralSettingsPage::save()
{
    if (!canSave())
        return false;
    std::string error;
    if (!m_controller->saveMistralSettings(m_form, &error)) {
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
    m_form = defaults;
    m_typed.clear();
    m_justSaved = false;
    m_error.clear();
    fill();
    refresh();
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

void MistralSettingsPage::showEvent()
{
    Widget::showEvent();
    if (m_form == m_saved && m_typed.empty())
        reload();
}

void MistralSettingsPage::refresh()
{
    const ServerController::Installation& installation = m_controller->installation();
    m_folders->setText(installation.isMistral()
                           ? "Server: " + Paths::toNative(installation.mistral.serverFolder) + "\nModel: "
                                 + Paths::toNative(installation.mistral.modelFolder)
                                 + "\nKept in Nibbler's own settings, read as the server starts."
                           : std::string("Kept in Nibbler's own settings, read as the server starts."));

    const std::vector<MistralProblem> problems = mistralProblems(m_form, m_controller->qwenPort());
    const ServerOptions& options = m_controller->serverOptions();
    for (Row& r : m_rows) {
        std::string problem;
        if (m_typed.count(r.field))
            problem = "A whole number.";
        for (const MistralProblem& p : problems)
            if (problem.empty() && p.field == r.field)
                problem = p.message;
        const bool listed = !options.known || !*r.flag || options.supports(r.flag);
        const bool active = r.active(m_form);
        r.control->setEnabled(listed && active);
        if (r.box)
            r.box->setInvalid(!problem.empty());
        if (!problem.empty()) {
            r.line->setTextRole(TextRole::Critical);
            r.line->setText(problem);
        } else if (!listed) {
            r.line->setTextRole(TextRole::Caution);
            r.line->setText(std::string("This server does not take ") + r.flag + ".");
        } else if (std::string(r.field) == "port") {
            r.line->setTextRole(TextRole::Secondary);
            r.line->setText("The server answers on http://127.0.0.1:" + std::to_string(m_form.port)
                            + ". Not the Qwen server's port.");
        } else {
            r.line->setTextRole(TextRole::Secondary);
            r.line->setText(r.note);
        }
    }

    const bool changed = !(m_form == m_saved) || !m_typed.empty();
    m_save->setEnabled(canSave());
    m_discard->setEnabled(changed);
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
        m_info->setSeverity(InfoBar::Severity::Warning);
        m_info->setTitle("Saved");
        m_info->setMessage("The server goes on with its old settings until it is restarted.");
        m_info->setAction("Restart now");
        m_info->show();
    } else if (m_justSaved) {
        m_info->setSeverity(InfoBar::Severity::Success);
        m_info->setTitle("Saved");
        m_info->setMessage("Read by the server as it starts.");
        m_info->setAction("Change folders");
        m_info->show();
    } else {
        m_info->setSeverity(InfoBar::Severity::Informational);
        m_info->setTitle("Mistral 5 Nano");
        m_info->setMessage("Its folder and its model's folder are the setup's.");
        m_info->setAction("Change folders");
        m_info->show();
    }
    updateGeometry();
}

} // namespace nibbler
