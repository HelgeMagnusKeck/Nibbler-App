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
#include "platform/ShellOpen.h"
#include "theme/PlatformStyle.h"
#include "theme/ThemeManager.h"
#include "ui/Layout.h"
#include "ui/Painter.h"
#include "widgets/InfoBar.h"
#include "widgets/Label.h"
#include "widgets/PushButton.h"
#include "widgets/ScrollArea.h"
#include "widgets/ThemedWidget.h"
#include "widgets/ToggleSwitch.h"

#include <algorithm>
#include <string>

namespace nibbler {

namespace {

// Between the cards.
constexpr int kCardGap = 12;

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
            m_appInstall->setIcon(":/nibbler/icons/download.svg");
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
            card.detailRow("Check for updates when Nibbler starts", m_checkOnStart)
                ->setText("Only asks GitHub which version is the latest; nothing is downloaded "
                          "without a click.");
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
        const CardBuilder::Header header = card.header("Server", { m_toggle });
        m_serverHeader = header.part;
        m_status = header.status;
        m_checkUpdates = new PushButton("Check for updates", PushButton::Kind::Standard);
        m_version = card.detailRow("Version", m_checkUpdates);
        m_dashboard = new PushButton("Open dashboard", PushButton::Kind::Standard);
        m_dashboard->setIcon(":/nibbler/icons/open.svg");
        m_address = card.detailRow("Address", m_dashboard);
        openFolder = new PushButton("Open folder", PushButton::Kind::Standard);
        openFolder->setIcon(":/nibbler/icons/folder.svg");
        m_location = card.detailRow("Location", openFolder, true);
        cards->layout()->addWidget(card.finish());
    }

    // Setup: how the application starts, and the setup again.
    PushButton* setup = nullptr;
    {
        CardBuilder card(cards);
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
    m_checkUpdates->clicked.connect(this, [this] { m_controller->fetchRelease(); });
    m_dashboard->clicked.connect(this, [this] { ShellOpen::openUrl(m_controller->dashboardUrl()); });
    openFolder->clicked.connect(this, [this] { ShellOpen::openFolder(m_controller->installFolder()); });
    m_loadOnStart->toggled.connect(this, [this](bool on) {
        if (m_settings)
            m_settings->setStartOnLaunch(on);
    });
    setup->clicked.connect(this, [this] { setupRequested.emit(); });
    m_info->actionClicked.connect(this, [this] {
        if (m_controller->updateAvailable() && !m_controller->serverActive())
            setupRequested.emit();
        else if (!m_controller->installation().ready())
            setupRequested.emit();
        else
            m_controller->start();
    });

    // The state as the signal gives it, which is the controller's.
    m_controller->statusChanged.connect(this, [this](const ServerStatus& status) { refresh(status); });
    m_controller->installationChanged.connect(this, [this] { refresh(); });
    m_controller->releaseChanged.connect(this, [this] { refresh(); });
    refresh();
    refreshApp();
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
    m_appInstall->setText(status.message.empty() ? "Update" : "Try again");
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
        m_info->setMessage("The server or its model's files are not all there. The setup puts "
                           "them back.");
        m_info->setAction("Repair");
        m_info->show();
    } else if (m_controller->updateAvailable()) {
        m_info->setSeverity(InfoBar::Severity::Informational);
        m_info->setTitle("An update is available");
        m_info->setMessage(m_controller->serverActive()
                               ? "Nibbler server " + m_controller->release()->version
                                   + " is out. Unload the model to update."
                               : "Nibbler server " + m_controller->release()->version + " is out.");
        m_info->setAction(m_controller->serverActive() ? "" : "Update");
        m_info->show();
    } else {
        m_info->hide();
    }

    const bool running = status.state == ServerState::Running;
    m_version->setText(installed.server.version.empty() ? std::string("Not installed")
                                                        : installed.server.version);
    m_checkUpdates->setEnabled(!m_controller->releaseFetching());
    m_checkUpdates->setText(m_controller->releaseFetching() ? "Checking" : "Check for updates");
    m_address->setText(DisplayText::serverAddress(port));
    m_dashboard->setEnabled(running);
    m_location->setText(Paths::toNative(m_controller->installFolder()));
}

} // namespace nibbler
