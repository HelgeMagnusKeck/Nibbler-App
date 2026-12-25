// The main window's Home: the server's state, what the application is and
// its update, and what the server is, in Windows 11 Settings' Home's
// cards.

#include "HomePage.h"

#include "AppUpdater.h"
#include "BuildInfo.h"
#include "CardBuilder.h"
#include "DisplayText.h"
#include "PageKit.h"
#include "ServerController.h"
#include "core/settings/ServerAppSettings.h"
#include "core/settings/UiInterfaceSettings.h"
#include "core/utils/Paths.h"
#include "core/utils/StringUtils.h"
#include "platform/ShellOpen.h"
#include "theme/PlatformStyle.h"
#include "theme/ThemeManager.h"
#include "ui/Layout.h"
#include "ui/Painter.h"
#include "widgets/InfoBar.h"
#include "widgets/Label.h"
#include "widgets/PushButton.h"
#include "widgets/ScrollArea.h"
#include "widgets/TextField.h"
#include "widgets/ThemedWidget.h"
#include "widgets/ToggleSwitch.h"

#include <algorithm>
#include <charconv>
#include <string>
#include <vector>

namespace nibbler {

namespace {

// Between the cards.
constexpr int kCardGap = 12;

// The address answers this PC only.
bool localOnly(const std::string& listen)
{
    const std::string t = trimmed(listen);
    return t.empty() || t == "127.0.0.1" || t == "localhost" || t == "::1";
}

// The network keys of a server that keeps its options in Nibbler's own
// settings (MistralSettings, CascadeSettings) as the Network part's form
// holds them: the host names and web pages joined by commas.
template <typename Settings>
SettingsForm ownNetwork(const Settings& s)
{
    const auto joined = [](const std::vector<std::string>& items) {
        std::string out;
        for (const std::string& item : items)
            out += (out.empty() ? "" : ", ") + item;
        return out;
    };
    SettingsForm form;
    form.port = std::to_string(s.port);
    form.listen = s.listen;
    form.lan = !localOnly(s.listen);
    form.apiKey = s.apiKey;
    form.allowedHosts = joined(s.allowedHosts);
    form.trustedOrigins = joined(s.trustedOrigins);
    return form;
}

// The form's network keys over `s`; false, `s` as it was, where the port
// is no number.
template <typename Settings>
bool applyOwnNetwork(const SettingsForm& form, Settings& s)
{
    const std::string text = trimmed(form.port);
    int port = 0;
    const char* end = text.data() + text.size();
    const auto [at, error] = std::from_chars(text.data(), end, port);
    if (text.empty() || error != std::errc() || at != end)
        return false;
    const auto listOf = [](const std::string& joined) {
        std::vector<std::string> out;
        for (const std::string& part : split(joined, ','))
            if (std::string item = trimmed(part); !item.empty())
                out.push_back(std::move(item));
        return out;
    };
    s.port = port;
    // The address kept while the switch says the same of it.
    s.listen = form.lan == !localOnly(form.listen) ? form.listen : (form.lan ? "0.0.0.0" : "127.0.0.1");
    s.apiKey = form.apiKey;
    s.allowedHosts = listOf(form.allowedHosts);
    s.trustedOrigins = listOf(form.trustedOrigins);
    return true;
}

// A row's field in mistralProblems() and cascadeProblems().
const char* ownField(SettingsField field)
{
    switch (field) {
    case SettingsField::Port: return "port";
    case SettingsField::Lan: return "listen";
    case SettingsField::ApiKey: return "apiKey";
    case SettingsField::AllowedHosts: return "allowedHosts";
    case SettingsField::TrustedOrigins: return "trustedOrigins";
    default: return "";
    }
}

// The option such a server takes a row's value by; nullptr for one it
// always takes.
const char* ownFlag(SettingsField field)
{
    switch (field) {
    case SettingsField::ApiKey: return "--api-key";
    case SettingsField::AllowedHosts: return "--allowed-host";
    case SettingsField::TrustedOrigins: return "--trusted-origin";
    default: return nullptr;
    }
}

constexpr SettingsField kNetworkFields[] = { SettingsField::Port, SettingsField::Lan, SettingsField::ApiKey,
                                             SettingsField::AllowedHosts, SettingsField::TrustedOrigins };

} // namespace

HomePage::HomePage(ServerController* controller, ServerAppSettings* settings, AppUpdater* updater,
                   UiInterfaceSettings* ui, Widget* parent)
    : Widget(parent)
    , m_controller(controller)
    , m_settings(settings)
    , m_updater(updater)
    , m_ui(ui)
{
    const NavigationStyle style = navigationStyle();
    auto* layout = new VBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    // The title, which stays as the page scrolls.
    m_header = PageKit::column(this, 0);
    m_header->layout()->setContentsMargins(style.pageLeft, style.pageTop, style.pageMargin, 16);
    m_header->layout()->addWidget(PageKit::label(m_header, "Home", TextStyle::Title));
    layout->addWidget(m_header);

    m_scroll = new ScrollArea(this);
    m_page = new Widget;
    auto* page = new VBoxLayout(m_page);
    page->setContentsMargins(style.pageLeft, 0, style.pageMargin, 24);
    page->setSpacing(16);
    m_scroll->setContent(m_page);
    layout->addWidget(m_scroll, 1);

    // What needs doing -- a failure, something missing, an update -- over
    // the cards.
    m_info = new InfoBar(m_page);
    page->addWidget(m_info);

    // The cards, one under the other, each the page's width.
    Widget* cards = PageKit::column(m_page, kCardGap);
    page->addWidget(cards);

    // App: what this program is, its update, where it and what it keeps
    // are, and where its code is.
    const std::string programFolder = Paths::executableDir();
    const std::string dataFolder = Paths::appData();
    const std::string licence = programFolder + "/LICENSE.txt";
    const std::string notices = programFolder + "/THIRD-PARTY-NOTICES.md";
    PushButton* openProgram = nullptr;
    PushButton* openData = nullptr;
    PushButton* openSource = nullptr;
    PushButton* openLicence = nullptr;
    PushButton* openNotices = nullptr;
    {
        CardBuilder card(cards);
        card.setCollapsible(true);
        card.header("App");
        m_releaseNotes = new PushButton("Release notes", PushButton::Kind::Standard);
        m_releaseNotes->setIcon(":/nibbler/icons/open.svg");
        card.detailRow("Version", m_releaseNotes)
            ->setText(DisplayText::appVersion(BuildInfo::version(), BuildInfo::architecture(),
                                              BuildInfo::buildDate(), BuildInfo::commit()));
        if (m_updater) {
            Widget* buttons = PageKit::row(m_page, 8);
            m_appCheck = new PushButton("Check for updates", PushButton::Kind::Standard, buttons);
            m_appInstall = new PushButton("Update", PushButton::Kind::Accent, buttons);
#ifdef _WIN32
            m_appInstall->setIcon(":/nibbler/icons/download.svg");
#else
            // It opens the release's page in the browser, as the other
            // buttons with this glyph do.
            m_appInstall->setIcon(":/nibbler/icons/open.svg");
#endif
            m_appCancel = new PushButton("Cancel", PushButton::Kind::Standard, buttons);
            buttons->layout()->addWidget(m_appCheck);
            buttons->layout()->addWidget(m_appInstall);
            buttons->layout()->addWidget(m_appCancel);
            m_appUpdate = card.detailRow("Updates", buttons, true);
            // The row's own part, which shows the download's progress.
            m_appUpdatePart = static_cast<CardPart*>(buttons->parentWidget());
        }
        if (m_ui) {
            m_checkOnStart = new ToggleSwitch;
            m_checkOnStart->setOn(m_ui->checkUpdatesOnStart());
            card.detailRow("Look for updates when Nibbler starts", m_checkOnStart, true)
                ->setText("Asks GitHub a few seconds after the start whether a new app or server "
                          "is out, then marks the tray icon with an orange dot and colours the "
                          "Update button here. Nothing is downloaded without a click.");
        }
        openProgram = new PushButton("Open folder", PushButton::Kind::Standard);
        openProgram->setIcon(":/nibbler/icons/folder.svg");
        card.detailRow("Location", openProgram, true)->setText(Paths::toNative(programFolder));
        openData = new PushButton("Open folder", PushButton::Kind::Standard);
        openData->setIcon(":/nibbler/icons/folder.svg");
        card.detailRow("Settings and logs", openData, true)->setText(Paths::toNative(dataFolder));
        openSource = new PushButton("Open on GitHub", PushButton::Kind::Standard);
        openSource->setIcon(":/nibbler/icons/open.svg");
        card.detailRow("Source code", openSource, true)->setText(AppUpdate::kRepositoryUrl);
        // The licence and the notices of the code by others, where the
        // installer put them beside the program.
        const bool hasLicence = Paths::isFile(licence);
        const bool hasNotices = Paths::isFile(notices);
        if (hasLicence || hasNotices) {
            Widget* buttons = PageKit::row(m_page, 8);
            if (hasLicence) {
                openLicence = new PushButton("Licence", PushButton::Kind::Standard, buttons);
                buttons->layout()->addWidget(openLicence);
            }
            if (hasNotices) {
                openNotices = new PushButton("Third-party notices", PushButton::Kind::Standard, buttons);
                buttons->layout()->addWidget(openNotices);
            }
            card.detailRow("Licence", buttons, true)
                ->setText("Nibbler is free software under the MIT licence; the code by others it "
                          "uses comes under its own.");
        }
        cards->layout()->addWidget(card.finish());
    }

    // Server: its state and the load button in the header, which fills
    // as the model loads; what it is and where.
    PushButton* openFolder = nullptr;
    {
        CardBuilder card(cards);
        m_toggle = new PushButton("Load the model", PushButton::Kind::Accent);
        m_toggle->setDialogButton(true);
        card.setCollapsible(true);
        const CardBuilder::Header header = card.header("Server", { m_toggle });
        m_serverHeader = header.part;
        m_status = header.status;
        m_checkUpdates = new PushButton("Check for updates", PushButton::Kind::Standard);
        m_version = card.detailRow("Version", m_checkUpdates);
        m_dashboard = new PushButton("Open dashboard", PushButton::Kind::Standard);
        m_dashboard->setIcon(":/nibbler/icons/open.svg");
        m_address = card.detailRow("Address", m_dashboard);
        m_cache = card.detailRow("Conversation cache", nullptr, true);
        m_cachePart = static_cast<CardPart*>(m_cache->parentWidget()->parentWidget());
        auto* sideFileSetup = new PushButton("Open the setup", PushButton::Kind::Standard);
        m_sideFile = card.detailRow(DisplayText::sideFileOffTitle().c_str(), sideFileSetup, true);
        m_sideFile->setText(DisplayText::sideFileOffDetail());
        m_sideFile->setTextRole(TextRole::Caution);
        m_sideFilePart = static_cast<CardPart*>(m_sideFile->parentWidget()->parentWidget());
        sideFileSetup->clicked.connect(this, [this] { sideFileRequested.emit(); });
        // A W4 file in settings.json that is there but is not the side
        // file: as slow, put right on the settings' W4 file row.
        auto* w4Settings = new PushButton("Open the W4 settings", PushButton::Kind::Standard);
        m_w4Wrong = card.detailRow(DisplayText::w4FileWrongTitle().c_str(), w4Settings, true);
        m_w4Wrong->setText(DisplayText::w4FileWrongDetail());
        m_w4Wrong->setTextRole(TextRole::Caution);
        m_w4WrongPart = static_cast<CardPart*>(m_w4Wrong->parentWidget()->parentWidget());
        w4Settings->clicked.connect(this, [this] { w4FileRequested.emit(); });
        openFolder = new PushButton("Open folder", PushButton::Kind::Standard);
        openFolder->setIcon(":/nibbler/icons/folder.svg");
        m_location = card.detailRow("Location", openFolder, true);
        buildNetwork(card);
        cards->layout()->addWidget(card.finish());
    }

    // Models: the default one -- the one that runs, and starts with
    // Nibbler -- the switches to the others, which make one the default, and
    // the Mistral 5 Nano and Nemotron Cascade-3 servers added or taken away
    // again. A build with one server has nothing to choose.
    if (ServerKinds::kSeveral) {
        CardBuilder card(cards);
        card.setCollapsible(true);
        card.header("Models");
        Widget* switches = PageKit::column(m_page, 8);
        for (size_t i = 0; i < m_switches.size(); ++i) {
            const ServerKind kind = ServerKinds::kAll[i];
            m_switches[i] = new PushButton(std::string("Switch to ") + ServerKinds::modelName(kind),
                                           PushButton::Kind::Standard, switches);
            switches->layout()->addWidget(m_switches[i], 0, AlignRight);
            m_switches[i]->clicked.connect(this, [this, kind] {
                m_modelsError.clear();
                m_cascadeError.clear();
                m_controller->switchTo(kind);
                refresh();
            });
        }
        m_running = card.detailRow("Active model", switches, true);
        Widget* buttons = PageKit::row(m_page, 8);
        m_mistralAdd = new PushButton("Add", PushButton::Kind::Standard, buttons);
        m_mistralAdd->setIcon(":/nibbler/icons/folder.svg");
        m_mistralRemove = new PushButton("Remove", PushButton::Kind::Standard, buttons);
        buttons->layout()->addWidget(m_mistralAdd);
        buttons->layout()->addWidget(m_mistralRemove);
        m_mistralLine = card.detailRow(ServerKinds::modelName(ServerKind::Mistral), buttons, true);
        buttons = PageKit::row(m_page, 8);
        m_cascadeOpen = new PushButton("Add", PushButton::Kind::Standard, buttons);
        m_cascadeRemove = new PushButton("Remove", PushButton::Kind::Standard, buttons);
        buttons->layout()->addWidget(m_cascadeOpen);
        buttons->layout()->addWidget(m_cascadeRemove);
        m_cascadeLine = card.detailRow(ServerKinds::modelName(ServerKind::Cascade), buttons, true);
        cards->layout()->addWidget(card.finish());
    }

    // Setup: how the application starts, and the setup again.
    PushButton* setup = nullptr;
    {
        CardBuilder card(cards);
        card.setCollapsible(true);
        card.header("Setup");
        m_loadOnStart = new ToggleSwitch;
        card.detailRow("Load the model whenever Nibbler starts", m_loadOnStart)
            ->setText("Or load it from here or from the tray when it is needed.");
        setup = new PushButton("Run the setup again", PushButton::Kind::Standard);
        card.detailRow("Repair, update or move", setup, true)
            ->setText("Puts back what is missing, brings the server and the model up to date, "
                      "or moves the model to another drive.");
        cards->layout()->addWidget(card.finish());
    }

    page->addWidget(PageKit::stretch(m_page), 1);

    m_releaseNotes->clicked.connect(this, [this] {
        const AppUpdateStatus* status = m_updater ? &m_updater->status() : nullptr;
        ShellOpen::openUrl(status && status->release && !status->release->pageUrl.empty()
                               ? status->release->pageUrl
                               : std::string(AppUpdate::kReleasesUrl));
    });
    if (m_updater) {
        m_appCheck->clicked.connect(this, [this] { m_updater->check(); });
        m_appInstall->clicked.connect(this, [this] { m_updater->update(); });
        m_appCancel->clicked.connect(this, [this] { m_updater->cancel(); });
        m_updater->changed.connect(this, [this] { refreshApp(); });
    }
    if (m_checkOnStart)
        m_checkOnStart->toggled.connect(this, [this](bool on) { m_ui->setCheckUpdatesOnStart(on); });
    openProgram->clicked.connect(this, [programFolder] { ShellOpen::openFolder(programFolder); });
    openData->clicked.connect(this, [dataFolder] {
        // Made by the first write, which there was: the settings.
        ShellOpen::openFolder(dataFolder);
    });
    openSource->clicked.connect(this, [] { ShellOpen::openUrl(AppUpdate::kRepositoryUrl); });
    if (openLicence)
        openLicence->clicked.connect(this, [licence] { ShellOpen::openTextFile(licence); });
    if (openNotices)
        openNotices->clicked.connect(this, [notices] { ShellOpen::openTextFile(notices); });

    m_toggle->clicked.connect(this, [this] { m_controller->toggle(); });
    m_checkUpdates->clicked.connect(this, [this] {
        // A new server out: installed now (the setup's Server step shows
        // it, and the model is unloaded for it and loaded again); else look
        // again.
        if (m_controller->updateAvailable())
            serverUpdateRequested.emit();
        else
            m_controller->checkForUpdate();
    });
    m_dashboard->clicked.connect(this, [this] { ShellOpen::openUrl(m_controller->dashboardUrl()); });
    openFolder->clicked.connect(this, [this] { ShellOpen::openFolder(m_controller->serverFolder()); });
    if (m_running) {
        m_mistralAdd->clicked.connect(this, [this] {
            m_modelsError.clear();
            addMistralRequested.emit();
        });
        m_mistralRemove->clicked.connect(this, [this] {
            // Its folders are left as they are: only Nibbler forgets them.
            std::string error;
            m_modelsError = m_controller->forgetMistral(&error) ? std::string() : error;
            refresh();
        });
        m_cascadeOpen->clicked.connect(this, [this] {
            m_cascadeError.clear();
            if (cascadeKept())
                cascadeRequested.emit();
            else
                addCascadeRequested.emit();
        });
        m_cascadeRemove->clicked.connect(this, [this] {
            std::string error;
            m_cascadeError = m_controller->forgetCascade(&error) ? std::string() : error;
            refresh();
        });
    }
    m_controller->kindChanged.connect(this, [this] { refresh(); });
    m_loadOnStart->toggled.connect(this, [this](bool on) {
        if (m_settings)
            m_settings->setStartOnLaunch(on);
    });
    setup->clicked.connect(this, [this] { setupRequested.emit(); });
    m_info->actionClicked.connect(this, [this] {
        if (m_controller->updateAvailable() && m_controller->installation().ready())
            serverUpdateRequested.emit();
        else if (!m_controller->installation().ready() && m_controller->installation().isCascade())
            // What the application installed is put back by the setup; the
            // user's own folders are chosen on the server's page.
            cascadeFoldersGone() ? cascadeRequested.emit() : addCascadeRequested.emit();
        else if (!m_controller->installation().ready())
            setupRequested.emit();
        else
            m_controller->start();
    });

    // The state as the signal gives it, which is the controller's.
    m_controller->statusChanged.connect(this, [this](const ServerStatus& status) { refresh(status); });
    m_controller->installationChanged.connect(this, [this] {
        refresh();
        // Taken up where nothing typed would be lost.
        if (m_netForm == m_netSaved)
            reloadNetwork();
        else
            networkChanged();
    });
    m_controller->releaseChanged.connect(this, [this] { refresh(); });
    m_controller->mistralReleaseChanged.connect(this, [this] { refresh(); });
    m_controller->cascadeReleaseChanged.connect(this, [this] { refresh(); });
    m_controller->statsUpdated.connect(this, [this](const ServerStats&) { refreshCache(); });
    reloadNetwork();
    refresh();
    refreshApp();
}

void HomePage::buildNetwork(CardBuilder& card)
{
    const int boxWidth = settingsCardStyle().textBoxWidth;
    const int height = controlStyle().controlHeight;
    // Closed until asked for: the card stays as it was.
    m_netHead = card.expander(Margins { CardBuilder::kSide, 10, 8, 10 });
    m_netHead->setMinimumSize(0, CardBuilder::kTallRowHeight);
    {
        Widget* texts = PageKit::column(m_netHead, 2);
        texts->layout()->addWidget(PageKit::label(texts, "Network", TextStyle::Body));
        texts->layout()->addWidget(PageKit::label(texts, "Port, local network, API key, host names "
                                                         "and web pages the server answers",
                                                  TextStyle::Caption, TextRole::Secondary, true));
        m_netHead->layout()->addWidget(texts, 1, AlignVCenter);
    }
    m_netHead->setOpen(false);

    const auto text = [&](const char* name, int width, const std::string& placeholder, TextField** box,
                          Label** line) {
        *box = new TextField;
        (*box)->setPlaceholder(placeholder);
        (*box)->setMaxLength(ServerLimits::kTextMaxLength);
        (*box)->setFixedSize(width, height);
        *line = card.detailRow(name, *box, true);
    };
    text("Port", 160, "", &m_port, &m_portLine);
    m_lan = new ToggleSwitch;
    m_lanLine = card.detailRow("Local network", m_lan, true);
    text("API key", boxWidth, "None", &m_apiKey, &m_keyLine);
    m_apiKey->setPassword(true);
    text("Allowed host names", boxWidth, "", &m_hosts, &m_hostsLine);
    text("Trusted web pages", boxWidth, "", &m_origins, &m_originsLine);

    // Save and the like for these rows alone, the state before them.
    Widget* buttons = PageKit::row(nullptr, 8);
    m_netRestart = new PushButton("Restart now", PushButton::Kind::Standard, buttons);
    m_netDiscard = new PushButton("Discard changes", PushButton::Kind::Standard, buttons);
    m_netSave = new PushButton("Save", PushButton::Kind::Accent, buttons);
    buttons->layout()->addWidget(m_netRestart);
    buttons->layout()->addWidget(m_netDiscard);
    buttons->layout()->addWidget(m_netSave);
    m_netState = card.detailRow("", buttons, true);

    const auto edited = [this](std::string SettingsForm::*field) {
        return [this, field](const std::string& value) {
            m_netForm.*field = value;
            m_netJustSaved = false;
            m_netError.clear();
            networkChanged();
        };
    };
    m_port->textEdited.connect(this, edited(&SettingsForm::port));
    m_apiKey->textEdited.connect(this, edited(&SettingsForm::apiKey));
    m_hosts->textEdited.connect(this, edited(&SettingsForm::allowedHosts));
    m_origins->textEdited.connect(this, edited(&SettingsForm::trustedOrigins));
    m_lan->toggled.connect(this, [this](bool on) {
        if (m_netLoading)
            return;
        m_netForm.lan = on;
        m_netJustSaved = false;
        m_netError.clear();
        networkChanged();
    });
    m_netSave->clicked.connect(this, [this] { saveNetwork(); });
    m_netDiscard->clicked.connect(this, [this] {
        m_netError.clear();
        m_netJustSaved = false;
        const SettingsForm saved = m_netSaved;
        m_netForm = saved;
        reloadNetwork();
    });
    m_netRestart->clicked.connect(this, [this] {
        m_controller->restart();
        networkChanged();
    });
    m_controller->statusChanged.connect(this, [this](const ServerStatus&) { networkChanged(); });
}

void HomePage::reloadNetwork()
{
    const ServerController::Installation& installed = m_controller->installation();
    m_netKind = installed.kind;
    m_netSaved = installed.isMistral() ? ownNetwork(m_controller->mistralSettings())
               : installed.isCascade() ? ownNetwork(m_controller->cascadeSettings())
                                       : SettingsForm::fromSettings(installed.settings);
    m_netForm = m_netSaved;
    m_netLoading = true;
    m_port->setText(m_netForm.port);
    m_lan->setOn(m_netForm.lan);
    m_apiKey->setText(m_netForm.apiKey);
    m_hosts->setText(m_netForm.allowedHosts);
    m_origins->setText(m_netForm.trustedOrigins);
    m_netLoading = false;
    networkChanged();
}

void HomePage::networkChanged()
{
    if (!m_netSave)
        return;
    // Each row: what is wrong, else what is worth saying, else its note.
    bool valid = true;
    const ServerOptions& options = m_controller->serverOptions();
    const auto show = [&](SettingsField field, Label* line, TextField* box, const std::string& note) {
        const std::string problem = networkProblem(field);
        const std::string caution = m_netForm.caution(field);
        valid = valid && problem.empty();
        // An option the Mistral or Cascade server's --help does not list:
        // greyed, as on its settings page.
        const char* flag = m_netKind != ServerKind::Qwen ? ownFlag(field) : nullptr;
        const bool unlisted = flag && options.known && !options.supports(flag);
        if (box) {
            box->setInvalid(!problem.empty());
            box->setEnabled(!unlisted);
        }
        line->setTextRole(!problem.empty()               ? TextRole::Critical
                          : unlisted || !caution.empty() ? TextRole::Caution
                                                         : TextRole::Secondary);
        line->setText(!problem.empty() ? problem
                      : unlisted       ? std::string("This server does not take ") + flag + "."
                      : !caution.empty() ? caution
                                         : note);
    };
    // The port typed where it will do, the one saved until then.
    int port = 0;
    const auto portOf = [this](auto settings) {
        const int saved = settings.port;
        return networkProblem(SettingsField::Port).empty() && applyOwnNetwork(m_netForm, settings) ? settings.port
                                                                                                   : saved;
    };
    if (m_netKind == ServerKind::Mistral) {
        port = portOf(m_controller->mistralSettings());
    } else if (m_netKind == ServerKind::Cascade) {
        port = portOf(m_controller->cascadeSettings());
    } else {
        const ServerSettings saved = m_controller->installation().settings;
        SettingsForm merged = SettingsForm::fromSettings(saved);
        merged.port = m_netForm.port;
        port = merged.problem(SettingsField::Port).empty() ? merged.toSettings(saved).port : saved.port;
    }
    show(SettingsField::Port, m_portLine, m_port,
         "The server answers on http://127.0.0.1:" + std::to_string(port)
             + (m_netForm.lan ? ", and on this PC's address on the network." : "."));
    show(SettingsField::Lan, m_lanLine, nullptr,
         "Lets other computers on your network use the server, not only this PC.");
    show(SettingsField::ApiKey, m_keyLine, m_apiKey, "Every request but /health has to carry it. Empty: none.");
    show(SettingsField::AllowedHosts, m_hostsLine, m_hosts,
         "Without a key: names the server answers to besides its addresses and localhost, separated by "
         "commas; * for any.");
    show(SettingsField::TrustedOrigins, m_originsLine, m_origins,
         "Without a key: web pages that may send the server requests, such as https://example.com, "
         "separated by commas; * for any.");

    const bool changed = !(m_netForm == m_netSaved);
    m_netSave->setEnabled(valid && changed);
    m_netDiscard->setEnabled(changed);
    m_netRestart->setVisible(m_controller->restartNeeded() && !m_controller->restarting());
    std::string state = "Read by the server as it starts.";
    TextRole role = TextRole::Secondary;
    if (!m_netError.empty()) {
        state = m_netError;
        role = TextRole::Critical;
    } else if (m_controller->restarting()) {
        state = "Restarting the server.";
    } else if (m_controller->restartNeeded()) {
        state = "Saved. The server goes on with its old settings until it is restarted.";
        role = TextRole::Caution;
    } else if (m_netJustSaved) {
        state = "Saved.";
    }
    m_netState->setTextRole(role);
    m_netState->setText(state);
    updateGeometry();
}

std::string HomePage::networkProblem(SettingsField field) const
{
    const std::string problem = m_netForm.problem(field);
    if (!problem.empty() || m_netKind == ServerKind::Qwen)
        return problem;
    // The server's own checks too: its port not another server's.
    std::vector<MistralProblem> problems;
    if (m_netKind == ServerKind::Mistral) {
        MistralSettings typed = m_controller->mistralSettings();
        if (applyOwnNetwork(m_netForm, typed))
            problems = mistralProblems(typed, m_controller->qwenPort(), m_controller->cascadePort());
    } else {
        CascadeSettings typed = m_controller->cascadeSettings();
        if (applyOwnNetwork(m_netForm, typed))
            problems = cascadeProblems(typed, m_controller->qwenPort(), m_controller->mistralPort());
    }
    for (const MistralProblem& p : problems)
        if (p.field == ownField(field))
            return p.message;
    return problem;
}

void HomePage::saveNetwork()
{
    if (m_netKind != ServerKind::Qwen) {
        // The rest as Nibbler keeps it now: a save here never undoes one
        // made on the server's settings page.
        MistralSettings mistral = m_controller->mistralSettings();
        CascadeSettings cascade = m_controller->cascadeSettings();
        const bool isMistral = m_netKind == ServerKind::Mistral;
        const bool valid = std::all_of(std::begin(kNetworkFields), std::end(kNetworkFields),
                                       [this](SettingsField f) { return networkProblem(f).empty(); });
        if (!valid || !(isMistral ? applyOwnNetwork(m_netForm, mistral) : applyOwnNetwork(m_netForm, cascade))) {
            networkChanged();
            return;
        }
        std::string error;
        if (!(isMistral ? m_controller->saveMistralSettings(mistral, &error)
                        : m_controller->saveCascadeSettings(cascade, &error))) {
            m_netError = error.empty() ? std::string("The settings could not be saved.") : error;
            m_netJustSaved = false;
            networkChanged();
            return;
        }
        m_netError.clear();
        m_netJustSaved = true;
        reloadNetwork();
        return;
    }
    // The rest as the file has it now: a save here never undoes one made
    // on the settings page.
    const ServerSettings current = m_controller->installation().settings;
    SettingsForm form = SettingsForm::fromSettings(current);
    form.port = m_netForm.port;
    form.lan = m_netForm.lan;
    form.listen = m_netForm.listen;
    form.apiKey = m_netForm.apiKey;
    form.allowedHosts = m_netForm.allowedHosts;
    form.trustedOrigins = m_netForm.trustedOrigins;
    if (!form.valid()) {
        networkChanged();
        return;
    }
    std::string error;
    if (!m_controller->saveSettings(form.toSettings(current), &error)) {
        m_netError = error.empty() ? std::string("settings.json could not be written.") : error;
        m_netJustSaved = false;
        networkChanged();
        return;
    }
    m_netError.clear();
    m_netJustSaved = true;
    reloadNetwork();
}

void HomePage::showEvent()
{
    Widget::showEvent();
    if (m_settings)
        m_loadOnStart->setOn(m_settings->startOnLaunch());
    if (m_checkOnStart)
        m_checkOnStart->setOn(m_ui->checkUpdatesOnStart());
    refresh();
    refreshApp();
}

void HomePage::refreshApp()
{
    if (!m_updater)
        return;
    using State = AppUpdateStatus::State;
    const AppUpdateStatus& status = m_updater->status();
    m_appUpdate->setText(DisplayText::appUpdateState(status));
    m_appUpdatePart->setProgress(DisplayText::appUpdateFraction(status));
    // Check while nothing else runs, Update once a newer version is
    // there, Cancel while it downloads; none while the installer runs.
    const bool downloading = status.state == State::Downloading;
    const bool installing = status.state == State::Installing;
    const bool checking = status.state == State::Checking;
    m_appCheck->setVisible(!downloading && !installing);
    m_appCheck->setEnabled(!checking);
    m_appCheck->setText(checking ? "Checking" : "Check for updates");
    m_appInstall->setVisible(status.state == State::Available);
#ifdef _WIN32
    m_appInstall->setText(status.message.empty() ? "Update" : "Try again");
#else
    // No self-update on Linux: the button opens the release's page
    // (AppUpdater::update()).
    m_appInstall->setText("Open release page");
#endif
    m_appCancel->setVisible(downloading);
}

void HomePage::refresh()
{
    refresh(m_controller->status());
}

void HomePage::refresh(const ServerStatus& status)
{
    const ServerController::Installation& installed = m_controller->installation();
    const int port = m_controller->servingPort();

    m_status->setText(DisplayText::statusLine(status, port));

    const bool active = status.state == ServerState::Starting || status.state == ServerState::Running;
    m_toggle->setText(active ? "Unload the model" : "Load the model");
    m_toggle->setKind(active ? PushButton::Kind::Standard : PushButton::Kind::Accent);
    m_toggle->setIcon(active ? ":/nibbler/icons/stop.svg" : ":/nibbler/icons/play.svg");
    m_toggle->setEnabled(status.state != ServerState::Stopping
                         && (active || m_controller->canStart()));

    // The load's progress as the header's fill, as the benchmark's rows
    // show theirs; none while it cannot say how far (a stop, a start's
    // first moments), where the state's words say what goes on.
    m_serverHeader->setProgress(status.state == ServerState::Starting && status.loadProgress >= 0
                                    ? status.loadProgress
                                    : -1.0);

    if (status.state == ServerState::Failed) {
        m_info->setSeverity(InfoBar::Severity::Error);
        m_info->setTitle("Something went wrong");
        m_info->setMessage(status.error.empty() ? std::string("The server stopped.") : status.error);
        m_info->setAction("Try again");
        m_info->show();
    } else if (!installed.ready()) {
        m_info->setSeverity(InfoBar::Severity::Warning);
        m_info->setTitle("Something is missing");
        const bool folders = installed.isCascade() && cascadeFoldersGone();
        m_info->setMessage(folders ? "The server or its model's files are not where they were. "
                                     "Choose their folders again."
                                   : "The server or its model's files are not all there. The setup "
                                     "puts them back.");
        m_info->setAction(folders ? "Choose folders" : "Repair");
        m_info->show();
    } else if (m_controller->updateAvailable()) {
        m_info->setSeverity(InfoBar::Severity::Informational);
        m_info->setTitle("An update is available");
        m_info->setMessage(m_controller->serverActive()
                               ? "Nibbler server " + m_controller->updateVersion()
                                   + " is out. The update unloads the model and loads it again."
                               : "Nibbler server " + m_controller->updateVersion() + " is out.");
        m_info->setAction("Update");
        m_info->show();
    } else {
        m_info->hide();
    }

    const bool running = status.state == ServerState::Running;
    m_version->setText(installed.server.version.empty() ? std::string("Not installed")
                                                        : installed.server.version);
    // A new server out: the button says so, in the accent colour, one
    // click from the setup that brings it.
    const bool serverUpdate = m_controller->updateAvailable();
    m_checkUpdates->setEnabled(!m_controller->updateChecking());
    m_checkUpdates->setText(m_controller->updateChecking() ? "Checking"
                            : serverUpdate ? "Update to " + m_controller->updateVersion()
                                           : "Check for updates");
    m_checkUpdates->setKind(serverUpdate ? PushButton::Kind::Accent : PushButton::Kind::Standard);
    if (serverUpdate)
        m_checkUpdates->setIcon(std::string(":/nibbler/icons/download.svg"));
    else
        m_checkUpdates->setIcon(IconSpec {});
    m_address->setText(DisplayText::serverAddress(port));
    m_dashboard->setEnabled(running);
    m_location->setText(Paths::toNative(m_controller->serverFolder()));
    const bool qwen = installed.isQwen();
    // A server in a folder of the user's own is the user's to update.
    m_checkUpdates->setVisible(m_controller->updatable());
    const bool sideFileOff = qwen && installed.ready() && m_controller->sideFileOff();
    auto* serverHeader = static_cast<ExpanderHeader*>(m_serverHeader);
    serverHeader->setPartShown(m_sideFilePart, sideFileOff);
    serverHeader->setPartShown(m_w4WrongPart,
                               qwen && installed.ready() && !sideFileOff && installed.w4FileWrong());
    // The Network part is the active server's: the Qwen server's
    // settings.json, or the other servers' options in Nibbler's own
    // settings. Taken up anew after a switch, what was typed for the other
    // left behind.
    if (installed.kind != m_netKind)
        reloadNetwork();
    refreshCache();
    refreshModels();
}

void HomePage::refreshModels()
{
    if (!m_running)
        return;
    const ServerKind kind = m_controller->kind();
    // Each other one that is there has its switch.
    bool others = false;
    for (size_t i = 0; i < m_switches.size(); ++i) {
        const ServerKind other = ServerKinds::kAll[i];
        const bool shown = other != kind && m_controller->kindInstalled(other);
        m_switches[i]->setVisible(shown);
        m_switches[i]->setEnabled(m_controller->canSwitchTo(other));
        others = others || shown;
    }
    const bool activeThere = m_controller->kindInstalled(kind);
    if (m_controller->switching()) {
        m_running->setText(std::string("Switching to ") + ServerKinds::modelName(m_controller->switchTarget()) + ".");
        m_running->setTextRole(TextRole::Secondary);
    } else if (!m_controller->switchError().empty()) {
        m_running->setText(std::string(ServerKinds::modelName(kind)) + ". Could not switch: "
                           + m_controller->switchError());
        m_running->setTextRole(TextRole::Caution);
    } else {
        m_running->setText(std::string(ServerKinds::modelName(kind))
                           + (others && activeThere
                                   ? ": the one Nibbler loads. One runs at a time: a switch unloads it, loads "
                                     "the other and makes that the default."
                                   : "."));
        m_running->setTextRole(TextRole::Secondary);
    }

    const bool mistralThere = m_controller->kindInstalled(ServerKind::Mistral);
    const bool mistralRuns = kind == ServerKind::Mistral && m_controller->serverActive();
    m_mistralAdd->setVisible(!mistralThere);
    m_mistralRemove->setVisible(mistralThere);
    // Not the one that runs, and not the only one there: Nibbler would be
    // left with no server.
    m_mistralRemove->setEnabled(!mistralRuns && !m_controller->switching()
                                && (kind != ServerKind::Mistral || m_controller->kindInstalled(ServerKind::Qwen)));
    if (!m_modelsError.empty()) {
        m_mistralLine->setText(m_modelsError);
        m_mistralLine->setTextRole(TextRole::Critical);
    } else if (mistralThere) {
        m_mistralLine->setText(Paths::toNative(m_settings ? m_settings->mistralServerFolder() : std::string())
                               + (mistralRuns ? "\nUnload it to remove it." : ""));
        m_mistralLine->setTextRole(TextRole::Secondary);
    } else {
        m_mistralLine->setText("Mistral 5 Nano beside this one: its server and model installed, or folders "
                               "you already have, used where they are.");
        m_mistralLine->setTextRole(TextRole::Secondary);
    }

    const std::string cascadeFolder = m_controller->cascadeServerFolder();
    const bool cascadeRuns = kind == ServerKind::Cascade && m_controller->serverActive();
    const bool kept = cascadeKept();
    m_cascadeOpen->setText(kept ? "Settings" : "Add");
    if (kept)
        m_cascadeOpen->setIcon(IconSpec {});
    else
        m_cascadeOpen->setIcon(std::string(":/nibbler/icons/folder.svg"));
    m_cascadeRemove->setVisible(kept);
    m_cascadeRemove->setEnabled(!cascadeRuns && !m_controller->switching()
                                && (kind != ServerKind::Cascade || m_controller->kindInstalled(ServerKind::Qwen)
                                    || m_controller->kindInstalled(ServerKind::Mistral)));
    m_cascadeLine->setTextRole(m_cascadeError.empty() ? TextRole::Secondary : TextRole::Critical);
    m_cascadeLine->setText(!m_cascadeError.empty() ? m_cascadeError
                           : !cascadeFolder.empty()
                               ? Paths::toNative(cascadeFolder) + (cascadeRuns ? "\nUnload it to remove it." : "")
                           : m_controller->cascadeLeftHere()
                               ? "Its server is on this PC already, in " + Paths::toNative(m_controller->cascadeRoot())
                                   + ". Add uses it."
                               : std::string("A smaller, fast model, about 20 GB of the GPU's memory: its server and "
                                             "model installed, or folders you already have."));
}

bool HomePage::cascadeKept() const
{
    // A folder that lost its program too: it can be put right or forgotten.
    return !m_controller->cascadeServerFolder().empty() || !m_controller->cascadeModelFolder().empty();
}

bool HomePage::cascadeFoldersGone() const
{
    // None kept, where it is the build's only server: the setup's to do.
    return cascadeKept() && !m_controller->cascadeInstalledHere();
}

void HomePage::refreshCache()
{
    const ServerStats& stats = m_controller->stats();
    const bool shown = m_controller->status().state == ServerState::Running && stats.reachable && stats.cache;
    if (shown)
        m_cache->setText(DisplayText::cacheCounts(*stats.cache));
    static_cast<ExpanderHeader*>(m_serverHeader)->setPartShown(m_cachePart, shown);
}

} // namespace nibbler
