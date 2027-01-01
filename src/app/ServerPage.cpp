#include "ServerPage.h"

#include "CardBuilder.h"
#include "PageKit.h"
#include "ServerController.h"
#include "core/utils/Paths.h"
#include "core/utils/StringUtils.h"
#include "platform/FolderDialog.h"
#include "server/ServerRelease.h"
#include "theme/PlatformStyle.h"
#include "ui/Layout.h"
#include "widgets/PushButton.h"
#include "widgets/TextField.h"
#include "widgets/ToggleSwitch.h"

#include <algorithm>
#include <charconv>
#include <optional>

namespace nibbler {

namespace {

constexpr int kNumberWidth = 160;
constexpr int kTextMaxLength = 1024;

std::optional<int> wholeOf(const std::string& text)
{
    const std::string t = trimmed(text);
    int value = 0;
    const auto [end, error] = std::from_chars(t.data(), t.data() + t.size(), value);
    return t.empty() || error != std::errc() || end != t.data() + t.size() ? std::nullopt : std::optional<int>(value);
}

std::string joined(const std::vector<std::string>& items)
{
    std::string out;
    for (const std::string& item : items)
        out += (out.empty() ? "" : ", ") + item;
    return out;
}

std::vector<std::string> listOf(const std::string& text)
{
    std::vector<std::string> out;
    for (const std::string& part : split(text, ','))
        if (std::string item = trimmed(part); !item.empty())
            out.push_back(std::move(item));
    return out;
}

} // namespace

ServerPage::ServerPage(ServerController* controller, Window* owner, Widget* parent)
    : FormPage(controller, "Server", false, parent)
{
    setSubtitle("For every model. The models' own options are on the Models page.");
    Widget* cards = newCards();
    const int wide = settingsCardStyle().textBoxWidth;
    const int height = controlStyle().controlHeight;

    const auto text = [&](CardBuilder& card, const char* key, const char* name, const char* note, int width,
                          const char* placeholder = "") {
        auto* box = new TextField;
        box->setMaxLength(kTextMaxLength);
        box->setPlaceholder(placeholder);
        box->setFixedSize(width, height);
        box->textEdited.connect(this, [this, key](const std::string& value) { setValue(key, value); });
        m_rows.push_back({ .key = key, .note = note, .box = box, .line = card.detailRow(name, box, true) });
        return box;
    };
    const auto toggle = [&](CardBuilder& card, const char* key, const char* name, const char* note) {
        auto* control = new ToggleSwitch;
        control->toggled.connect(this, [this, key](bool on) { setValue(key, on ? "on" : "off"); });
        m_rows.push_back({ .key = key, .note = note, .toggle = control, .line = card.detailRow(name, control, true) });
    };
    const auto card = [&](const char* title, const auto& fillCard) {
        CardBuilder builder(cards);
        builder.setCollapsible(true);
        builder.header(title);
        fillCard(builder);
        cards->layout()->addWidget(builder.finish());
    };

    card("Network", [&](CardBuilder& c) {
        text(c, "port", "Port", "The server's port on this PC.", kNumberWidth);
        toggle(c, "host", "Local network", "Lets other computers on your network use the server, not only this PC.");
        text(c, "apiKey", "API key", "Every request has to carry it. Empty: none.", wide, "None")->setPassword(true);
        text(c, "allowedHosts", "Allowed host names",
             "Without a key: other names of this PC that programs may use, separated by commas.", wide);
        text(c, "trustedOrigins", "Trusted web pages",
             "Without a key: web pages that may use the server, such as https://example.com, separated by commas; * for "
             "any.",
             wide);
    });
    card("Models", [&](CardBuilder& c) {
        toggle(c, "loadAtStart", "Load the default model when the server starts", "Off: the first request loads it.");
        toggle(c, "switchOnRequest", "Load the model a request asks for", "Off: a request for one that is not loaded fails.");
        toggle(c, "sideBySide", "Keep several models loaded",
               "As many as the memory holds. Off: a model takes the place of the one before.");
        text(c, "freeRamGib", "Memory left free", "GB of the system's memory that several models leave to other programs.",
             kNumberWidth);
        toggle(c, "unknownModel", "Refuse unknown model names", "Off: the default model answers.");
#ifdef _WIN32
        toggle(c, "keepDisplayOn", "Keep the display on while a model works",
               "And two minutes after. Off: Windows' power settings decide, which crashed some RTX Spark PCs.");
#endif
    });
    card("Thinking", [&](CardBuilder& c) {
        text(c, "thinkingLoop", "Thinking loop", "This many equal tokens in a row end the thinking; 0: never.",
             kNumberWidth);
        text(c, "answerRoom", "Answer room",
             "Tokens of a reply that thinking leaves for the answer; -1: a quarter of it.", kNumberWidth);
    });
    card("Pictures", [&](CardBuilder& c) {
        toggle(c, "imageFetch", "Get pictures from the web", "Pictures and videos that a request names by their address.");
        toggle(c, "imageFetchPrivate", "Also from the local network", "Addresses of this PC and of your network.");
    });
    card("Saved conversations", [&](CardBuilder& c) {
        auto* browse = new PushButton("Browse", PushButton::Kind::Standard);
        browse->setIcon(":/nibbler/icons/folder.svg");
        browse->clicked.connect(this, [this, owner] {
            if (const auto picked = FolderDialog::pick(owner, "Choose a folder for saved conversations", value("store")))
                setValue("store", *picked);
        });
        m_rows.push_back({ .key = "store", .line = c.detailRow("Folder", browse, true) });
    });

    m_controller->changed.connect(this, [this] {
        // Taken up where nothing typed would be lost.
        if (m_form == m_saved)
            reload();
        else
            refresh();
    });
    m_controller->statusChanged.connect(this, [this](const ServerStatus&) { refresh(); });
    reload();
}

std::map<std::string, std::string> ServerPage::valuesOf(const ServerSettings& s)
{
    const auto onOff = [](bool on) { return std::string(on ? "on" : "off"); };
    return { { "port", std::to_string(s.port) },
             { "host", onOff(s.onNetwork()) },
             { "apiKey", s.apiKey },
             { "allowedHosts", joined(s.allowedHosts) },
             { "trustedOrigins", joined(s.trustedOrigins) },
             { "loadAtStart", onOff(s.loadAtStart) },
             { "switchOnRequest", onOff(s.switchOnRequest) },
             { "sideBySide", onOff(s.sideBySide) },
             { "freeRamGib", std::to_string(s.freeRamGib) },
             { "unknownModel", onOff(s.unknownModelFails) },
             { "thinkingLoop", std::to_string(s.thinkingLoop) },
             { "answerRoom", std::to_string(s.answerRoom) },
             { "keepDisplayOn", onOff(s.keepDisplayOn) },
             { "imageFetch", onOff(s.imageFetch) },
             { "imageFetchPrivate", onOff(s.imageFetchPrivate) },
             { "store", s.store } };
}

ServerSettings ServerPage::settings() const
{
    ServerSettings s = m_controller->settings();
    const auto on = [this](const char* key) { return m_form.at(key) == "on"; };
    s.port = wholeOf(m_form.at("port")).value_or(s.port);
    // An address of the file's own stays while the switch says the same.
    if (on("host") != s.onNetwork())
        s.host = on("host") ? "0.0.0.0" : "127.0.0.1";
    s.apiKey = trimmed(m_form.at("apiKey"));
    s.allowedHosts = listOf(m_form.at("allowedHosts"));
    s.trustedOrigins = listOf(m_form.at("trustedOrigins"));
    s.loadAtStart = on("loadAtStart");
    s.switchOnRequest = on("switchOnRequest");
    s.sideBySide = on("sideBySide");
    s.freeRamGib = wholeOf(m_form.at("freeRamGib")).value_or(s.freeRamGib);
    s.unknownModelFails = on("unknownModel");
    s.thinkingLoop = wholeOf(m_form.at("thinkingLoop")).value_or(s.thinkingLoop);
    s.answerRoom = wholeOf(m_form.at("answerRoom")).value_or(s.answerRoom);
    s.keepDisplayOn = on("keepDisplayOn");
    s.imageFetch = on("imageFetch");
    s.imageFetchPrivate = on("imageFetchPrivate");
    s.store = m_form.at("store");
    return s;
}

void ServerPage::reload()
{
    m_saved = valuesOf(m_controller->settings());
    m_form = m_saved;
    fill();
    refresh();
}

void ServerPage::fill()
{
    m_filling = true;
    for (Row& row : m_rows) {
        if (row.toggle)
            row.toggle->setOn(m_form[row.key] == "on");
        else if (row.box)
            row.box->setText(m_form[row.key]);
    }
    m_filling = false;
}

std::string ServerPage::value(const std::string& key) const
{
    const auto it = m_form.find(key);
    return it == m_form.end() ? std::string() : it->second;
}

void ServerPage::setValue(const std::string& key, const std::string& value)
{
    if (m_filling || !m_form.contains(key))
        return;
    m_form[key] = value;
    clearSaved();
    m_filling = true;
    for (Row& row : m_rows) {
        if (row.key != key)
            continue;
        if (row.toggle && row.toggle->isOn() != (value == "on"))
            row.toggle->setOn(value == "on");
        if (row.box && row.box->text() != value)
            row.box->setText(value);
    }
    m_filling = false;
    refresh();
}

std::string ServerPage::problem(const std::string& key) const
{
    const std::string text = value(key);
    if (key == "port") {
        const std::optional<int> port = wholeOf(text);
        return port && *port >= 1 && *port <= 65535 ? std::string() : "A port is a number from 1 to 65535.";
    }
    if (key == "freeRamGib") {
        const std::optional<int> gib = wholeOf(text);
        return gib && *gib >= 0 ? std::string() : "A whole number.";
    }
    if (key == "thinkingLoop") {
        const std::optional<int> tokens = wholeOf(text);
        return tokens && *tokens >= 0 ? std::string() : "A whole number; 0 for never.";
    }
    if (key == "answerRoom") {
        const std::optional<int> tokens = wholeOf(text);
        return tokens && *tokens >= -1 ? std::string() : "A whole number; -1 for a quarter.";
    }
    return {};
}

std::string ServerPage::caution(const std::string& key) const
{
    if (key == "host" && value("host") == "on" && trimmed(value("apiKey")).empty())
        return "Without an API key, everyone on your network can use the server.";
    return {};
}

std::string ServerPage::rowLine(const std::string& key) const
{
    const auto it = std::find_if(m_rows.begin(), m_rows.end(), [&](const Row& r) { return r.key == key; });
    return it == m_rows.end() ? std::string() : it->line->text();
}

bool ServerPage::canSave() const
{
    return m_form != m_saved
        && std::all_of(m_rows.begin(), m_rows.end(), [this](const Row& r) { return problem(r.key).empty(); });
}

bool ServerPage::save()
{
    if (!canSave())
        return false;
    const std::map<std::string, std::string> before = std::exchange(m_saved, m_form);
    std::string error;
    const bool ok = m_controller->saveSettings(settings(), &error);
    setSaved(ok, error);
    if (ok) {
        reload();
    } else {
        m_saved = before;
        refresh();
    }
    return ok;
}

void ServerPage::discard()
{
    clearSaved();
    reload();
}

void ServerPage::resetToDefaults()
{
    ServerSettings defaults;
    // The key is no choice to undo, and the folder has none but this.
    defaults.apiKey = trimmed(m_form["apiKey"]);
    defaults.store = m_controller->layout().storeDir();
    m_form = valuesOf(defaults);
    clearSaved();
    fill();
    refresh();
}

void ServerPage::showEvent()
{
    Widget::showEvent();
    if (m_form == m_saved)
        reload();
}

bool ServerPage::isOffered(const std::string& key) const
{
    // One that is off already can be turned on again.
    return key != "keepDisplayOn" || value(key) == "off"
        || ServerRelease::compareVersions(m_controller->installed().version, ServerSettings::kLastWithoutDisplay) > 0;
}

void ServerPage::refresh()
{
    for (Row& row : m_rows) {
        const bool offered = isOffered(row.key);
        if (row.toggle)
            row.toggle->setEnabled(offered);
        const std::string wrong = problem(row.key);
        const std::string careful = caution(row.key);
        if (row.box)
            row.box->setInvalid(!wrong.empty());
        row.line->setTextRole(!wrong.empty()     ? TextRole::Critical
                              : !careful.empty() ? TextRole::Caution
                                                 : TextRole::Secondary);
        row.line->setText(!wrong.empty()     ? wrong
                          : !careful.empty() ? careful
                          : !offered         ? "Needs a newer server than the one installed."
                          : row.key == "store" ? Paths::toNative(m_form["store"])
                                               : row.note);
    }
    refreshState(m_form != m_saved);
}

} // namespace nibbler
