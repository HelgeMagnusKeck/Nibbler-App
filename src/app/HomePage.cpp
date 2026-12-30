// The main window's Home: the server's state and its model, what the
// application is and its update, in Windows 11 Settings' Home's cards.

#include "HomePage.h"

#include "AppUpdater.h"
#include "BuildInfo.h"
#include "CardBuilder.h"
#include "DisplayText.h"
#include "PageKit.h"
#include "ServerController.h"
#include "ServerNotice.h"
#include "core/settings/ServerAppSettings.h"
#include "core/settings/UiInterfaceSettings.h"
#include "core/utils/Paths.h"
#include "platform/ShellOpen.h"
#include "theme/PlatformStyle.h"
#include "ui/Layout.h"
#include "widgets/ComboBox.h"
#include "widgets/InfoBar.h"
#include "widgets/Label.h"
#include "widgets/PushButton.h"
#include "widgets/ScrollArea.h"
#include "widgets/ToggleSwitch.h"

#include <algorithm>
#include <string>
#include <vector>

namespace nibbler {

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
    Widget* cards = PageKit::column(m_page, PageKit::kCardGap);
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
                ->setText("Asks GitHub whether a new app or server is out, and marks the tray icon if so. "
                          "Nothing is downloaded without a click.");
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

    // Model: the one at work, how its load goes, and another in its place.
    {
        CardBuilder card(cards);
        card.setCollapsible(true);
        m_load = new PushButton("Load", PushButton::Kind::Accent);
        m_load->setDialogButton(true);
        const CardBuilder::Header header = card.header("Model", { m_load });
        m_modelHeader = header.part;
        m_modelStatus = header.status;
        m_choice = new ComboBox;
        m_modelLine = card.detailRow("Switch model", m_choice, true);
        m_cache = card.detailRow("Conversation cache", nullptr, true);
        m_cachePart = static_cast<CardPart*>(m_cache->parentWidget()->parentWidget());
        auto* models = new PushButton("Models", PushButton::Kind::Standard);
        card.detailRow("Add models, or set their options", models, true)
            ->setText("Context length, requests at once and more, for each model.");
        models->clicked.connect(this, [this] { modelsRequested.emit(); });
        cards->layout()->addWidget(card.finish());
    }

    // Server: its state in the header; what it is and where.
    {
        CardBuilder card(cards);
        card.setCollapsible(true);
        m_toggle = new PushButton("Start", PushButton::Kind::Standard);
        m_toggle->setDialogButton(true);
        const CardBuilder::Header header = card.header("Server", { m_toggle });
        m_serverHeader = header.part;
        m_status = header.status;
        m_update = new PushButton("Check for updates", PushButton::Kind::Standard);
        m_version = card.detailRow("Version", m_update, true);
        m_dashboard = new PushButton("Open dashboard", PushButton::Kind::Standard);
        m_dashboard->setIcon(":/nibbler/icons/open.svg");
        m_address = card.detailRow("Address", m_dashboard);
        m_log = new PushButton("Open log", PushButton::Kind::Standard);
        m_log->setIcon(":/nibbler/icons/open.svg");
        card.detailRow("Log", m_log, true)->setText("What the server said since its last start.");
        auto* openFolder = new PushButton("Open folder", PushButton::Kind::Standard);
        openFolder->setIcon(":/nibbler/icons/folder.svg");
        m_location = card.detailRow("Location", openFolder, true);
        openFolder->clicked.connect(this, [this] { ShellOpen::openFolder(m_controller->installFolder()); });
        cards->layout()->addWidget(card.finish());
    }

    // Setup: how the application starts, and the setup again.
    PushButton* setup = nullptr;
    {
        CardBuilder card(cards);
        card.setCollapsible(true);
        card.header("Setup");
        m_startOnLaunch = new ToggleSwitch;
        m_startOnLaunch->setOn(m_settings && m_settings->startOnLaunch());
        card.detailRow("Start the server whenever Nibbler starts", m_startOnLaunch, true)
            ->setText("Or start it from here or from the tray when it is needed.");
        setup = new PushButton("Run the setup again", PushButton::Kind::Standard);
        card.detailRow("Repair or move", setup, true)
            ->setText("Puts back what is missing, installs a package from a file, or moves the server to another folder.");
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

    m_load->clicked.connect(this, [this] {
        const std::string name = chosen();
        const ServerModel* model = m_controller->model(name);
        if (model && model->state == ServerModel::State::Loaded)
            m_controller->unload(name);
        else
            m_controller->load(name);
    });
    m_choice->activated.connect(this, [this](int index) {
        if (index >= 0 && index < static_cast<int>(m_names.size())) {
            m_picked = m_names[static_cast<size_t>(index)];
            const ServerModel* model = m_controller->model(m_picked);
            if (!model || model->state == ServerModel::State::Unloaded)
                m_controller->load(m_picked);
        }
        refresh();
    });
    m_toggle->clicked.connect(this, [this] {
        if (m_controller->serverActive())
            m_controller->stop();
        else
            m_controller->start();
    });
    m_update->clicked.connect(this, [this] {
        if (m_controller->serverInstallRunning())
            m_controller->cancelServerInstall();
        else if (m_controller->updateAvailable())
            m_controller->installServer();
        else
            m_controller->fetchRelease();
        refresh();
    });
    m_dashboard->clicked.connect(this, [this] { ShellOpen::openUrl(m_controller->dashboardUrl()); });
    m_log->clicked.connect(this, [this] { ShellOpen::openTextFile(m_controller->layout().logFile()); });
    m_startOnLaunch->toggled.connect(this, [this](bool on) {
        if (m_settings)
            m_settings->setStartOnLaunch(on);
    });
    setup->clicked.connect(this, [this] { setupRequested.emit(); });
    m_info->actionClicked.connect(this, [this] {
        const auto notice = ServerNotice::of(*m_controller, ServerNotice::Page::Home);
        if (!notice)
            return;
        switch (notice->act) {
        case ServerNotice::Act::Setup: setupRequested.emit(); break;
        case ServerNotice::Act::Models: modelsRequested.emit(); break;
        default: notice->run(*m_controller); break;
        }
    });

    m_controller->statusChanged.connect(this, [this](const ServerStatus&) { refresh(); });
    m_controller->changed.connect(this, [this] { refresh(); });
    m_controller->modelsChanged.connect(this, [this] { refresh(); });
    m_controller->releaseChanged.connect(this, [this] { refresh(); });
    m_controller->statsUpdated.connect(this, [this](const ServerStats&) { refreshModel(); });
    m_controller->serverInstallProgress.connect(this, [this](const PackageProgress& progress) {
        m_package = progress;
        refresh();
    });
    m_controller->serverInstallFinished.connect(this, [this](const PackageResult& result) {
        m_packageError = result.ok || result.cancelled ? std::string() : result.error;
        m_package = {};
        refresh();
    });
    refresh();
    refreshApp();
}

void HomePage::showEvent()
{
    Widget::showEvent();
    if (m_settings)
        m_startOnLaunch->setOn(m_settings->startOnLaunch());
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
    const ServerStatus& status = m_controller->status();
    ServerNotice::show(ServerNotice::of(*m_controller, ServerNotice::Page::Home), m_info);

    const bool active = m_controller->serverActive();
    m_status->setText(DisplayText::statusTitle(status));
    m_toggle->setText(active ? "Stop" : "Start");
    m_toggle->setIcon(active ? ":/nibbler/icons/stop.svg" : ":/nibbler/icons/play.svg");
    m_toggle->setEnabled(active ? status.state != ServerState::Stopping : m_controller->canStart());

    // The version, and in the same row what becomes of an update.
    const bool installing = m_controller->serverInstallRunning();
    const bool update = m_controller->updateAvailable();
    const std::string version = !m_controller->installed().present       ? std::string("Not installed")
                              : m_controller->installed().version.empty() ? std::string("Unknown")
                                                                           : m_controller->installed().version;
    TextRole role = TextRole::Secondary;
    std::string line = version;
    if (installing) {
        const std::string detail = DisplayText::packageDetail(m_package);
        line = DisplayText::packagePhase(m_package) + (detail.empty() ? "" : "\n" + detail);
    } else if (!m_packageError.empty()) {
        line += "\n" + m_packageError;
        role = TextRole::Critical;
    } else if (update) {
        line += "\nVersion " + m_controller->release()->version + " is out.";
    } else if (m_controller->releaseChecked() && !m_controller->releaseFetching()) {
        line += m_controller->release() ? std::string("\nThis is the newest version.") : "\n" + m_controller->releaseError();
    }
    m_version->setTextRole(role);
    m_version->setText(line);
    m_serverHeader->setProgress(installing ? DisplayText::packageFraction(m_package) : -1.0);
    m_update->setText(installing                         ? "Cancel"
                      : m_controller->releaseFetching() ? "Checking"
                      : update                           ? "Update"
                                                         : "Check for updates");
    m_update->setKind(update && !installing ? PushButton::Kind::Accent : PushButton::Kind::Standard);
    m_update->setEnabled(installing || (!m_controller->releaseFetching() && !m_controller->installing()));

    m_address->setText(m_controller->endpoint().url());
    m_dashboard->setEnabled(m_controller->running());
    m_log->setEnabled(Paths::isFile(m_controller->layout().logFile()));
    m_location->setText(Paths::toNative(m_controller->installFolder()));
    refreshModel();
    updateGeometry();
}

std::string HomePage::chosen() const
{
    // The user's choice while it is loaded or on its way; else what the
    // server has, else what it would load first.
    const ServerModel* picked = m_controller->model(m_picked);
    if ((picked && picked->state != ServerModel::State::Unloaded)
        || (!m_picked.empty() && m_controller->modelBusy() == m_picked))
        return m_picked;
    const ServerModel* current = m_controller->currentModel();
    return current ? current->id : m_controller->settings().defaultName();
}

void HomePage::refreshModel()
{
    const ServerModel* current = m_controller->currentModel();
    const std::string name = chosen();
    const ServerModel* its = m_controller->model(name);
    const ServerSettings& settings = m_controller->settings();
    const bool loaded = its && its->state == ServerModel::State::Loaded;
    const bool loading = current && current->state == ServerModel::State::Loading;

    m_modelStatus->setText(current ? m_controller->loadedTitles() + " \xC2\xB7 " + DisplayText::modelState(current)
                                   : DisplayText::modelState(nullptr));
    m_modelHeader->setProgress(loading ? current->loadProgress() : -1.0);
    m_load->setText(loaded ? "Unload" : "Load");
    m_load->setKind(loaded ? PushButton::Kind::Standard : PushButton::Kind::Accent);
    m_load->setEnabled(m_controller->canLoad() && !loading);

    m_names.clear();
    std::vector<std::string> titles;
    for (const ModelEntry& entry : settings.models) {
        m_names.push_back(entry.name);
        titles.push_back(m_controller->modelTitle(entry.name));
    }
    if (titles != m_choice->items())
        m_choice->setItems(titles);
    const auto at = std::find(m_names.begin(), m_names.end(), name);
    m_choice->setCurrentIndex(at == m_names.end() ? -1 : static_cast<int>(at - m_names.begin()));
    m_choice->setEnabled(m_controller->canLoad() && !loading);
    m_choice->setVisible(!m_names.empty());

    // What went wrong with the one asked for here, or the one shown.
    std::string error;
    for (const std::string& one : { m_picked, name })
        if (const std::string why = m_controller->modelError(one); !why.empty() && error.empty())
            error = m_controller->modelTitle(one) + ": " + why;
    m_modelLine->setTextRole(error.empty() ? TextRole::Secondary : TextRole::Critical);
    m_modelLine->setText(!error.empty()        ? error
                         : m_names.empty()     ? "None yet."
                         : m_names.size() == 1 ? "Loads as the server starts, or at the first request."
                                               : "Choose another one to load it.");

    const std::optional<CacheCounts>& cache = m_controller->stats().cache;
    const bool shown = current && !loading && cache.has_value();
    if (shown)
        m_cache->setText(DisplayText::cacheCounts(*cache));
    static_cast<ExpanderHeader*>(m_modelHeader)->setPartShown(m_cachePart, shown);
}

std::string HomePage::modelStatus() const
{
    return m_modelStatus->text();
}

std::string HomePage::modelLine() const
{
    return m_modelLine->text();
}

std::string HomePage::versionLine() const
{
    return m_version->text();
}

} // namespace nibbler
