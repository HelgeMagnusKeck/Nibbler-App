// The main window's Home: the server's state, and what it is, in Windows
// 11 Settings' Home's cards.

#include "HomePage.h"

#include "CardBuilder.h"
#include "DisplayText.h"
#include "PageKit.h"
#include "ServerController.h"
#include "core/settings/ServerAppSettings.h"
#include "core/utils/Paths.h"
#include "platform/ShellOpen.h"
#include "theme/PlatformStyle.h"
#include "theme/ThemeManager.h"
#include "ui/Layout.h"
#include "ui/Painter.h"
#include "widgets/InfoBar.h"
#include "widgets/Label.h"
#include "widgets/ProgressBar.h"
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
constexpr int kMarkSize = 64;

} // namespace

HomePage::HomePage(ServerController* controller, ServerAppSettings* settings, Widget* parent)
    : Widget(parent)
    , m_controller(controller)
    , m_settings(settings)
{
    const NavigationStyle style = navigationStyle();
    auto* layout = new VBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    // The title, which stays as the page scrolls.
    m_header = PageKit::column(this, 0);
    m_header->layout()->setContentsMargins(style.pageMargin, style.pageTop, style.pageMargin, 16);
    m_header->layout()->addWidget(PageKit::label(m_header, "Home", TextStyle::Title));
    layout->addWidget(m_header);

    m_scroll = new ScrollArea(this);
    m_page = new Widget;
    auto* page = new VBoxLayout(m_page);
    page->setContentsMargins(style.pageMargin, 0, style.pageMargin, 24);
    page->setSpacing(16);
    m_scroll->setContent(m_page);
    layout->addWidget(m_scroll, 1);

    // The hero: the mark, the name and the state, the load button.
    Widget* hero = PageKit::row(m_page, 20);
    hero->layout()->addWidget(new AppMark(kMarkSize, hero), 0, AlignVCenter);
    Widget* names = PageKit::column(hero, 2);
    names->layout()->addWidget(PageKit::label(names, "Nibbler", TextStyle::Subtitle));
    m_status = PageKit::label(names, "", TextStyle::Body, TextRole::Secondary, true);
    names->layout()->addWidget(m_status);
    hero->layout()->addWidget(names, 1, AlignVCenter);
    m_toggle = new PushButton("Load the model", PushButton::Kind::Accent, hero);
    m_toggle->setDialogButton(true);
    hero->layout()->addWidget(m_toggle, 0, AlignVCenter);
    page->addWidget(hero);

    m_progress = new ProgressBar(m_page);
    page->addWidget(m_progress);
    m_info = new InfoBar(m_page);
    page->addWidget(m_info);

    // The cards, one under the other, each the page's width.
    Widget* cards = PageKit::column(m_page, kCardGap);
    page->addWidget(cards);

    // Server: what it is and where.
    PushButton* openFolder = nullptr;
    {
        CardBuilder card(cards);
        card.header("Server");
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

    m_controller->statusChanged.connect(this, [this](const ServerStatus&) { refresh(); });
    m_controller->installationChanged.connect(this, [this] { refresh(); });
    m_controller->releaseChanged.connect(this, [this] { refresh(); });
    refresh();
}

void HomePage::showEvent()
{
    Widget::showEvent();
    if (m_settings)
        m_loadOnStart->setOn(m_settings->startOnLaunch());
    refresh();
}

void HomePage::refresh()
{
    const ServerController::Installation& installed = m_controller->installation();
    const ServerStatus& status = m_controller->status();
    const int port = m_controller->servingPort();

    m_status->setText(DisplayText::statusLine(status, port));

    const bool active = status.state == ServerState::Starting || status.state == ServerState::Running;
    m_toggle->setText(active ? "Unload the model" : "Load the model");
    m_toggle->setKind(active ? PushButton::Kind::Standard : PushButton::Kind::Accent);
    m_toggle->setIcon(active ? ":/nibbler/icons/stop.svg" : ":/nibbler/icons/play.svg");
    m_toggle->setEnabled(status.state != ServerState::Stopping
                         && (active || m_controller->canStart()));

    const bool moving = status.state == ServerState::Starting || status.state == ServerState::Stopping;
    m_progress->setVisible(moving);
    if (status.state == ServerState::Starting && status.loadProgress >= 0) {
        m_progress->setIndeterminate(false);
        m_progress->setValue(status.loadProgress);
    } else {
        m_progress->setIndeterminate(true);
    }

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
