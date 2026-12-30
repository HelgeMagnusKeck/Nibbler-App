#include "NibblerApp.h"

#include "AppUpdater.h"
#include "BenchmarkPage.h"
#include "FlyoutView.h"
#include "HomePage.h"
#include "MainWindow.h"
#include "ModelOptionsPage.h"
#include "ModelViewPage.h"
#include "ModelsPage.h"
#include "RoutesFeed.h"
#include "ServerController.h"
#include "ServerPage.h"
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
// The setup's window: a wizard's, of a fixed size.
constexpr Size kSetupWindowSize(900, 820);
// The navigation's items, top to bottom.
enum Item { kHomeItem, kModelsItem, kServerItem, kBenchmarkItem, kModelViewItem };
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
    // navigation with Home and the others.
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
    m_models = new ModelsPage(m_controller.get(), m_window, pages);
    m_options = new ModelOptionsPage(m_controller.get(), m_window, pages);
    m_server = new ServerPage(m_controller.get(), m_window, pages);
    m_benchmark = new BenchmarkPage(m_controller.get(), pages);
    m_modelView = new ModelViewPage(m_controller.get(), pages, m_routes);
    for (Widget* page : std::initializer_list<Widget*> { m_home, m_models, m_options, m_server, m_benchmark, m_modelView })
        pages->layout()->addWidget(page, 1);
    m_nav->addItem("Home", ":/nibbler/icons/home.svg");
    m_nav->addItem("Models", ":/nibbler/icons/model.svg");
    m_nav->addItem("Server", ":/nibbler/icons/network.svg");
    m_nav->addItem("Benchmark", ":/nibbler/icons/benchmark.svg");
    m_nav->addItem(ModelViewPage::kTitle, ":/nibbler/icons/model-view.svg");
    m_nav->selectionChanged.connect(this, [this](int index) { showPage(index); });
    m_nav->setSelectedIndex(kHomeItem);
    showPage(kHomeItem);
    followModel();

    m_setup->finished.connect(this, [this](bool loadNow) {
        m_flyoutView->setSetupDone(true);
        showHome();
        if (loadNow)
            m_controller->load(m_controller->settings().defaultName());
        else
            m_controller->refresh();
    });
    // What the setup has through is kept from its Models step on: the
    // flyout follows.
    m_setup->progressKept.connect(this, [this] { m_flyoutView->setSetupDone(true); });
    m_setup->cancelled.connect(this, [this] {
        m_flyoutView->setSetupDone(m_settings && m_settings->setupDone());
        showHome();
    });
    m_home->setupRequested.connect(this, [this] { showSetup(); });
    m_models->setupRequested.connect(this, [this] { showSetup(); });
    m_home->modelsRequested.connect(this, [this] { m_nav->setSelectedIndex(kModelsItem); });
    m_models->optionsRequested.connect(this, [this](const std::string& model) {
        m_options->setModel(model);
        showPage(kModelsItem, /*options=*/true);
    });
    m_options->back.connect(this, [this] { showPage(kModelsItem); });
    m_controller->statsUpdated.connect(this, [this](const ServerStats&) { followModel(); });
    m_controller->statusChanged.connect(this, [this](const ServerStatus&) { followModel(); });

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
    m_controller->changed.connect(this, [this] { refreshAttention(); });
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
            m_updater->check();
            m_controller->fetchRelease();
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
    if (m_settings->startOnLaunch() && m_controller->canStart())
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
    m_nav->hide();
    m_setup->show();
    m_setup->restart();
    m_window->setFixedWindowSize(kSetupWindowSize);
    m_window->present();
}

void NibblerApp::followModel()
{
    // The Live view is of a model that reports its routes.
    const bool hidden = !m_controller->loadedModel("routes");
    if (hidden == m_nav->isItemHidden(kModelViewItem))
        return;
    if (hidden && m_nav->selectedIndex() == kModelViewItem)
        m_nav->setSelectedIndex(kHomeItem);
    m_nav->setItemHidden(kModelViewItem, hidden);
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
    // Home, wherever the window was left.
    m_nav->setSelectedIndex(kHomeItem);
    m_window->clearFixedWindowSize();
}

void NibblerApp::showPage(int index, bool options)
{
    m_home->setVisible(index <= kHomeItem);
    m_models->setVisible(index == kModelsItem && !options);
    m_options->setVisible(index == kModelsItem && options);
    m_server->setVisible(index == kServerItem);
    m_benchmark->setVisible(index == kBenchmarkItem);
    m_modelView->setVisible(index == kModelViewItem);
}

void NibblerApp::toggleFlyout()
{
    int rect[4] = {};
    const bool known = m_tray && m_tray->iconRect(rect);
    m_flyout->toggle(known ? rect : nullptr);
}

} // namespace nibbler
