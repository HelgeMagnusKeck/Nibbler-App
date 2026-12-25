#include "NibblerApp.h"

#include "AppUpdater.h"
#include "BenchmarkPage.h"
#include "CascadeSettingsPage.h"
#include "FlyoutView.h"
#include "HomePage.h"
#include "MainWindow.h"
#include "MistralSettingsPage.h"
#include "ModelViewPage.h"
#include "RoutesFeed.h"
#include "ServerController.h"
#include "SettingsPage.h"
#include "SetupPage.h"
#include "TrayFlyout.h"
#include "core/Timer.h"
#include "core/settings/ServerAppSettings.h"
#include "core/settings/UiInterfaceSettings.h"
#include "platform/TrayIcon.h"
#include "ui/Layout.h"
#include "widgets/NavigationView.h"
#include "widgets/WindowTitleBar.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace nibbler {

namespace {
// The setup's window: a wizard's, of a fixed size with room for its
// tallest step -- the Model step with the choice of checkpoint, a scan's
// result and an info bar (tst_homepage checks the step's height).
constexpr Size kSetupWindowSize(900, 820);
// The navigation's items, top to bottom: the server's settings are one
// page, Model, the Qwen server's or the Mistral server's.
enum Item { kHomeItem, kSettingsItem, kBenchmarkItem, kModelViewItem };
} // namespace

NibblerApp::NibblerApp(MainWindow* window, TrayIcon* tray, ServerAppSettings* settings,
                       UiInterfaceSettings* ui)
    : m_window(window)
    , m_tray(tray)
    , m_settings(settings)
    , m_ui(ui)
    , m_controller(std::make_unique<ServerController>(settings))
    , m_updater(std::make_unique<AppUpdater>())
    , m_routes(std::make_shared<RoutesFeed>(m_controller.get()))
{
    // The window's pages: the setup, the whole window to itself, or the
    // navigation with Home and the server's settings.
    Widget* content = m_window->content();
    auto* layout = new VBoxLayout(content);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    m_setup = new SetupPage(m_controller.get(), m_settings, m_window, content);
    m_nav = new NavigationView(content);
    m_nav->hide();
    // The pane's toggle in the title bar, as WinUI has it, on show with the
    // navigation: none over the setup.
    m_nav->setPaneToggle(m_window->titleBar()->paneToggle());
    layout->addWidget(m_setup, 1);
    layout->addWidget(m_nav, 1);

    Widget* pages = m_nav->content();
    m_home = new HomePage(m_controller.get(), m_settings, m_updater.get(), m_ui, pages);
    m_settingsPage = new SettingsPage(m_controller.get(), m_window, pages);
    m_settingsPage->hide();
    m_mistralSettings = new MistralSettingsPage(m_controller.get(), pages);
    m_mistralSettings->hide();
    m_cascadeSettings = new CascadeSettingsPage(m_controller.get(), m_window, pages);
    m_cascadeSettings->hide();
    m_benchmark = new BenchmarkPage(m_controller.get(), pages);
    m_benchmark->hide();
    m_modelView = new ModelViewPage(m_controller.get(), pages, m_routes);
    m_modelView->hide();
    pages->layout()->addWidget(m_home, 1);
    pages->layout()->addWidget(m_settingsPage, 1);
    pages->layout()->addWidget(m_mistralSettings, 1);
    pages->layout()->addWidget(m_cascadeSettings, 1);
    pages->layout()->addWidget(m_benchmark, 1);
    pages->layout()->addWidget(m_modelView, 1);
    m_nav->addItem("Home", ":/nibbler/icons/home.svg");
    m_nav->addItem(SettingsPage::kTitle, SettingsPage::kIcon);
    m_nav->addItem("Benchmark", ":/nibbler/icons/benchmark.svg");
    m_nav->addItem(ModelViewPage::kTitle, ":/nibbler/icons/model-view.svg");
    m_nav->selectionChanged.connect(this, [this](int index) { showPage(index); });
    m_nav->setSelectedIndex(kHomeItem);
    applyKind();

    m_setup->finished.connect(this, [this](bool loadNow) {
        m_flyoutView->setSetupDone(true);
        showHome();
        if (loadNow)
            m_controller->start();
    });
    // What the setup has through is kept from its Models step on: the
    // flyout follows.
    m_setup->progressKept.connect(this, [this] { m_flyoutView->setSetupDone(true); });
    m_setup->cancelled.connect(this, [this] {
        m_flyoutView->setSetupDone(m_settings && m_settings->setupDone());
        showHome();
    });
    m_home->setupRequested.connect(this, [this] { showSetup(); });
    // Mistral 5 Nano added: the same wizard, Mistral ticked, Qwen too where
    // it is there (its cards then say it is done).
    m_home->addMistralRequested.connect(this, [this] {
        showSetup(m_controller->kindInstalled(ServerKind::Qwen), true, false);
    });
    // Nemotron Cascade-3 the same, Qwen only where it is the active model:
    // its part of the setup would make it that, and ask for the server that
    // runs to be unloaded first.
    m_home->addCascadeRequested.connect(this, [this] {
        showSetup(m_controller->installation().isQwen() && m_controller->kindInstalled(ServerKind::Qwen), false,
                  true);
    });
    m_home->cascadeRequested.connect(this, [this] { showCascade(); });
    m_controller->kindChanged.connect(this, [this] {
        applyKind();
        // The other server's release, looked for once as the start's was.
        if (m_ui && m_ui->checkUpdatesOnStart() && m_updatesAsked && !m_controller->updateChecked())
            m_controller->checkForUpdate();
    });
    m_controller->installationChanged.connect(this, [this] { applyKind(); });
    // The side file off: the setup's Model step, where it is turned on and
    // downloaded.
    const auto showSideFile = [this] {
        m_nav->hide();
        m_setup->show();
        m_window->setFixedWindowSize(kSetupWindowSize);
        m_window->present();
        m_setup->showSideFile();
    };
    m_home->sideFileRequested.connect(this, showSideFile);
    m_settingsPage->sideFileRequested.connect(this, showSideFile);
    // A wrong W4 file: the Model page, its W4 side file part opened and in
    // sight -- after the page is shown, which scrolls it to the top.
    const auto showW4File = [this] {
        m_nav->setSelectedIndex(kSettingsItem);
        m_settingsPage->showW4File();
    };
    m_home->w4FileRequested.connect(this, showW4File);
    m_settingsPage->w4FileRequested.connect(this, showW4File);
    m_home->serverUpdateRequested.connect(this, [this] {
        // The setup's window and its Server step, the update running in it.
        m_nav->hide();
        m_setup->show();
        m_window->setFixedWindowSize(kSetupWindowSize);
        m_window->present();
        m_setup->updateServer();
    });
    m_setup->serverUpdated.connect(this, [this](bool reload) {
        showHome();
        if (reload)
            m_controller->start();
    });

    // The tray icon's flyout.
    m_flyout = std::make_unique<TrayFlyout>();
    m_flyoutView = new FlyoutView(m_controller.get(), m_flyout->content(), m_routes, m_ui);
    auto* flyoutLayout = new VBoxLayout(m_flyout->content());
    flyoutLayout->setContentsMargins(0, 0, 0, 0);
    flyoutLayout->addWidget(m_flyoutView);
    // The flyout's error says only its title: Details (or Repair, or the
    // setup's button) brings the window up on Home, whose info bar says it
    // in full, wherever the window was left.
    m_flyoutView->openRequested.connect(this, [this] {
        showHomeFromFlyout();
        m_window->present();
    });
    m_flyoutView->settingsRequested.connect(this, [this] {
        showHomeFromFlyout();
        m_window->present();
    });
    m_flyoutView->dismissRequested.connect(this, [this] { m_flyout->dismiss(); });
    m_flyoutView->sizeChanged.connect(this, [this] { m_flyout->refit(); });

    if (m_tray)
        m_tray->flyoutRequested.connect(this, [this] { toggleFlyout(); });

    m_updater->changed.connect(this, [this] { refreshAttention(); });
    m_controller->releaseChanged.connect(this, [this] { refreshAttention(); });
    m_controller->mistralReleaseChanged.connect(this, [this] { refreshAttention(); });
    m_controller->cascadeReleaseChanged.connect(this, [this] { refreshAttention(); });
    m_controller->installationChanged.connect(this, [this] { refreshAttention(); });
    m_controller->statusChanged.connect(this, [this](const ServerStatus&) { refreshAttention(); });
    if (m_ui)
        m_ui->settingChanged.connect(this, [this](const std::string&, const Variant&) { refreshAttention(); });
}

void NibblerApp::refreshAttention()
{
    if (!m_tray)
        return;
    const bool on = m_ui && m_ui->checkUpdatesOnStart();
    const bool appUpdate = m_updater->status().state == AppUpdateStatus::State::Available;
    m_tray->setAttention(on && (appUpdate || m_controller->updateAvailable()));
    // Until the next start: Try again, the flyout's play glyph, Load.
    m_tray->setError(m_controller->status().state == ServerState::Failed);
}

NibblerApp::~NibblerApp()
{
    // The flyout's widgets go before the controller they follow.
    m_flyout.reset();
}

void NibblerApp::start()
{
    // Quiet: the answer is Home's to show (and the tray icon's dot), and
    // nothing is downloaded without a click. A few seconds after the
    // start, once the window and the server have what they need first:
    // the app's own update and the server's.
    if (m_ui && m_ui->checkUpdatesOnStart()) {
        Timer::singleShot(3000, this, [this] {
            m_updatesAsked = true;
            m_updater->check();
            m_controller->checkForUpdate();
        });
    }

    const bool setupDone = m_settings && m_settings->setupDone();
    m_flyoutView->setSetupDone(setupDone);
    if (!setupDone) {
        showSetup();
        // A first start: the setup is what there is to do.
        m_window->present();
        return;
    }
    showHome();
    // Started by the update the user clicked on Home: Home again, with
    // the version it brought.
#ifdef _WIN32
    if (AppUpdate::startedByUpdate(GetCommandLineW()))
        m_window->present();
#endif
    // A start takes on a server already serving the port as well.
    if (m_settings->startOnLaunch() && m_controller->installation().ready())
        m_controller->start();
    else
        m_controller->refresh();
}

void NibblerApp::shutdown()
{
    if (m_flyout)
        m_flyout->dismiss();
    m_controller->shutdown();
}

void NibblerApp::showSetup()
{
    // Every setup starts with the choice of models (the user's wish), also
    // when it is opened again from Home: those installed ticked, Qwen where
    // none is.
    m_nav->hide();
    m_setup->show();
    m_setup->restart();
    m_window->setFixedWindowSize(kSetupWindowSize);
    m_window->present();
}

void NibblerApp::showSetup(bool qwen, bool mistral, bool cascade)
{
    m_nav->hide();
    m_setup->show();
    m_setup->restart(qwen, mistral, cascade);
    m_window->setFixedWindowSize(kSetupWindowSize);
    m_window->present();
}

void NibblerApp::applyKind()
{
    m_nav->setItemHidden(kModelViewItem, !m_controller->installation().isQwen());
    showPage(m_nav->selectedIndex());
}

void NibblerApp::showCascade()
{
    m_cascadeAsked = true;
    m_nav->setSelectedIndex(kSettingsItem);
    showPage(kSettingsItem);
}

void NibblerApp::showHome()
{
    m_setup->hide();
    m_nav->show();
    m_nav->setSelectedIndex(kHomeItem);
    // Resizable again, at the size and state the user gave it.
    m_window->clearFixedWindowSize();
}

void NibblerApp::showHomeFromFlyout()
{
    // The setup on show, first or again, stays: the settings are its
    // installation's.
    if (!m_setup->isHidden())
        return;
    // Home, wherever the window was left: the user's wish (2026-12-14);
    // the settings are one click away in its navigation.
    m_nav->setSelectedIndex(kHomeItem);
    m_window->clearFixedWindowSize();
}

void NibblerApp::showPage(int index)
{
    // The Mistral and Cascade servers' settings are pages of their own, in
    // the Qwen server's place.
    const bool settings = index == kSettingsItem;
    if (!settings)
        m_cascadeAsked = false;
    const ServerController::Installation& installed = m_controller->installation();
    const bool cascade = installed.isCascade() || m_cascadeAsked;
    m_home->setVisible(index <= kHomeItem);
    m_benchmark->setVisible(index == kBenchmarkItem);
    m_modelView->setVisible(index == kModelViewItem && installed.isQwen());
    m_settingsPage->setVisible(settings && installed.isQwen() && !cascade);
    m_mistralSettings->setVisible(settings && installed.isMistral() && !cascade);
    m_cascadeSettings->setVisible(settings && cascade);
}

void NibblerApp::toggleFlyout()
{
    int rect[4] = {};
    const bool known = m_tray && m_tray->iconRect(rect);
    m_flyout->toggle(known ? rect : nullptr);
}

} // namespace nibbler
