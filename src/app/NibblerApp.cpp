#include "NibblerApp.h"

#include "BenchmarkPage.h"
#include "FlyoutView.h"
#include "HomePage.h"
#include "MainWindow.h"
#include "ServerController.h"
#include "SettingsPage.h"
#include "SetupPage.h"
#include "TrayFlyout.h"
#include "core/settings/ServerAppSettings.h"
#include "platform/TrayIcon.h"
#include "ui/Layout.h"
#include "widgets/NavigationView.h"

namespace nibbler {

namespace {
// The setup's window: a wizard's, of a fixed size with room for its
// tallest step.
constexpr Size kSetupWindowSize(900, 720);
} // namespace

NibblerApp::NibblerApp(MainWindow* window, TrayIcon* tray, ServerAppSettings* settings)
    : m_window(window)
    , m_tray(tray)
    , m_settings(settings)
    , m_controller(std::make_unique<ServerController>(settings))
{
    // The window's pages: the setup, the whole window to itself, or the
    // navigation with Home and the settings' sections.
    Widget* content = m_window->content();
    auto* layout = new VBoxLayout(content);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    m_setup = new SetupPage(m_controller.get(), m_settings, m_window, content);
    m_nav = new NavigationView(content);
    m_nav->hide();
    layout->addWidget(m_setup, 1);
    layout->addWidget(m_nav, 1);

    Widget* pages = m_nav->content();
    m_home = new HomePage(m_controller.get(), m_settings, pages);
    m_settingsPage = new SettingsPage(m_controller.get(), m_window, pages);
    m_settingsPage->hide();
    m_benchmark = new BenchmarkPage(m_controller.get(), pages);
    m_benchmark->hide();
    pages->layout()->addWidget(m_home, 1);
    pages->layout()->addWidget(m_settingsPage, 1);
    pages->layout()->addWidget(m_benchmark, 1);
    m_nav->addItem("Home", ":/nibbler/icons/home.svg");
    for (int i = 0; i < m_settingsPage->sectionCount(); ++i)
        m_nav->addItem(m_settingsPage->sectionTitle(i), m_settingsPage->sectionIcon(i));
    m_nav->addItem("Benchmark", ":/nibbler/icons/benchmark.svg");
    m_nav->selectionChanged.connect(this, [this](int index) { showPage(index); });
    m_nav->setSelectedIndex(0);

    m_setup->finished.connect(this, [this](bool loadNow) {
        m_flyoutView->setSetupDone(true);
        showHome();
        if (loadNow)
            m_controller->start();
    });
    m_home->setupRequested.connect(this, [this] { showSetup(); });

    // The tray icon's flyout.
    m_flyout = std::make_unique<TrayFlyout>();
    m_flyoutView = new FlyoutView(m_controller.get(), m_flyout->content());
    auto* flyoutLayout = new VBoxLayout(m_flyout->content());
    flyoutLayout->setContentsMargins(0, 0, 0, 0);
    flyoutLayout->addWidget(m_flyoutView);
    m_flyoutView->openRequested.connect(this, [this] { m_window->present(); });
    m_flyoutView->settingsRequested.connect(this, [this] {
        showSettings();
        m_window->present();
    });
    m_flyoutView->dismissRequested.connect(this, [this] { m_flyout->dismiss(); });
    m_flyoutView->sizeChanged.connect(this, [this] { m_flyout->refit(); });

    if (m_tray)
        m_tray->flyoutRequested.connect(this, [this] { toggleFlyout(); });
}

NibblerApp::~NibblerApp()
{
    // The flyout's widgets go before the controller they follow.
    m_flyout.reset();
}

void NibblerApp::start()
{
    const bool setupDone = m_settings && m_settings->setupDone();
    m_flyoutView->setSetupDone(setupDone);
    if (!setupDone) {
        showSetup();
        // A first start: the setup is what there is to do.
        m_window->present();
        return;
    }
    showHome();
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
    m_nav->hide();
    m_setup->show();
    m_setup->restart();
    m_window->setFixedWindowSize(kSetupWindowSize);
    m_window->present();
}

void NibblerApp::showHome()
{
    m_setup->hide();
    m_nav->show();
    m_nav->setSelectedIndex(0);
    // Resizable again, at the size and state the user gave it.
    m_window->clearFixedWindowSize();
}

void NibblerApp::showSettings()
{
    // The setup on show, first or again, stays: the settings are its
    // installation's.
    if (!m_setup->isHidden())
        return;
    const int selected = m_nav->selectedIndex();
    if (selected < 1 || selected > m_settingsPage->sectionCount())
        m_nav->setSelectedIndex(1);
    m_window->clearFixedWindowSize();
}

void NibblerApp::showPage(int index)
{
    // Home, the settings' sections, then the benchmark.
    const int sections = m_settingsPage->sectionCount();
    const bool settings = index >= 1 && index <= sections;
    m_home->setVisible(index <= 0);
    m_benchmark->setVisible(index > sections);
    if (settings)
        m_settingsPage->setSection(index - 1);
    m_settingsPage->setVisible(settings);
}

void NibblerApp::toggleFlyout()
{
    int rect[4] = {};
    const bool known = m_tray && m_tray->iconRect(rect);
    m_flyout->toggle(known ? rect : nullptr);
}

} // namespace nibbler
