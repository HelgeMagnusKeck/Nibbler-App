#define NIBBLER_TEST_SUITE "TestFlyoutView"
// Before anything that brings in windows.h: winsock2 has to come first.
#include "LoopbackHttpServer.h"

#include "NibblerTest.h"
#include "TempDir.h"
#include "TwoServers.h"

#include "app/FlyoutView.h"
#include "app/RoutesFeed.h"
#include "app/ServerController.h"
#include "core/MainThread.h"
#include "net/HttpClient.h"
#include "core/settings/SettingsManager.h"
#include "core/settings/UiInterfaceSettings.h"
#include "theme/PlatformStyle.h"
#include "ui/Application.h"
#include "widgets/ExpertGrid.h"
#include "widgets/InfoBar.h"
#include "widgets/Label.h"
#include "widgets/ProgressBar.h"
#include "widgets/PushButton.h"
#include "widgets/Readout.h"
#include "widgets/Separator.h"
#include "widgets/SpeedChart.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

using namespace nibbler;
using nibbler::test::LoopbackHttpServer;
using nibbler::test::TempDir;
using nibbler::test::TwoServers;
using nibbler::test::runUntil;

static bool contains(const std::string& text, const std::string& part)
{
    return text.find(part) != std::string::npos;
}

// What the tray icon's flyout holds, framed as Windows' Quick Settings:
// the speeds as one chart above, and a footer with the glyph tile that
// loads and unloads the model, the model's state and the server's address,
// and the gear that opens the window. Its info bar, asking for the setup or a
// repair, leads to the window as well.
//
// The installation here is an empty folder: nothing to start, and nothing
// is started or stopped.

namespace {

std::unique_ptr<Application> application;

// Every widget of type T under `root`, depth first; those inside an info
// bar left out where `outsideInfoBars`.
template <typename T>
void collect(Widget* root, std::vector<T*>& found, bool outsideInfoBars)
{
    for (Widget* child : root->children()) {
        if (outsideInfoBars && dynamic_cast<InfoBar*>(child))
            continue;
        if (auto* match = dynamic_cast<T*>(child))
            found.push_back(match);
        collect(child, found, outsideInfoBars);
    }
}

// The buttons outside the info bar: play/stop and the gear, told apart by
// their glyphs.
struct FooterButtons {
    PushButton* toggle = nullptr;
    PushButton* gear = nullptr;
};

FooterButtons footerButtons(FlyoutView& view)
{
    std::vector<PushButton*> own;
    collect(&view, own, /*outsideInfoBars=*/true);
    FooterButtons buttons;
    for (PushButton* button : own) {
        if (button->icon().svg == ":/nibbler/icons/settings.svg")
            buttons.gear = button;
        else
            buttons.toggle = button;
    }
    return buttons;
}

// Whether a label under `root` says `text`, and is not hidden.
bool shows(Widget* root, const std::string& text)
{
    std::vector<Label*> labels;
    collect(root, labels, /*outsideInfoBars=*/true);
    return std::any_of(labels.begin(), labels.end(), [&text](const Label* label) {
        return label->text() == text && !label->isHidden();
    });
}

int closedPort()
{
    LoopbackHttpServer gone([](const LoopbackHttpServer::Request&) { return LoopbackHttpServer::Reply(); });
    return gone.port();
}

MouseEvent mouseAt(const Point& pos, MouseButton button = MouseButton::None)
{
    MouseEvent e;
    e.pos = pos;
    e.button = button;
    return e;
}

// A left click at `pos` in the chart, as the window delivers one: the
// press, then the release, each up the parents until taken.
void clickAt(SpeedChart* chart, const Point& pos)
{
    MouseEvent press = mouseAt(pos, MouseButton::Left);
    chart->dispatchMousePress(press);
    MouseEvent release = mouseAt(pos, MouseButton::Left);
    chart->dispatchMouseRelease(release);
}

} // namespace

NIBBLER_INIT_TEST_CASE()
{
    MainThread::adopt();
    application = std::make_unique<Application>("Nibbler test", Size(800, 600));
}

NIBBLER_CLEANUP_TEST_CASE()
{
    application.reset();
}

NIBBLER_TEST_CASE(itsButtonsAreTheToggleAndTheGear)
{
    TempDir dir("nibbler-flyout");
    SettingsManager settings(dir.path() + "/settings.db");
    settings.server()->setInstallFolder(dir.path() + "/Nibbler");
    ServerController controller(settings.server());
    FlyoutView view(&controller);

    for (const bool setupDone : { false, true }) {
        NIBBLER_DATA_ROW(setupDone ? "set up" : "not set up");
        view.setSetupDone(setupDone);

        // Neither Open Nibbler nor Dashboard, anywhere in it: no push
        // button outside the info bar at all -- the footer's ends are
        // plain glyph tiles.
        std::vector<PushButton*> all;
        collect(&view, all, /*outsideInfoBars=*/false);
        for (const PushButton* button : all) {
            NIBBLER_VERIFY(button->text() != "Open Nibbler");
            NIBBLER_VERIFY(button->text() != "Dashboard");
        }
        std::vector<PushButton*> own;
        collect(&view, own, /*outsideInfoBars=*/true);
        NIBBLER_COMPARE(own.size(), size_t(0));

        // Play/stop and the gear: square tiles as large as each other, the
        // footer's height.
        const FlyoutView::FooterShown footer = view.footerShown();
        const int size = quickSettingsStyle().footerButtonSize;
        NIBBLER_COMPARE(footer.tileSize, Size(size, size));
        NIBBLER_COMPARE(footer.gearIcon, std::string(":/nibbler/icons/settings.svg"));

        // The gear is always there; play/stop once there is a model to
        // load, its glyph a size up from the gear's: the flyout's main
        // action.
        NIBBLER_COMPARE(footer.toggle, setupDone);
        if (setupDone) {
            NIBBLER_COMPARE(footer.toggleIcon, std::string(":/nibbler/icons/play.svg"));
            NIBBLER_COMPARE(footer.toggleIconSize, quickSettingsStyle().footerToggleIconSize);
            NIBBLER_VERIFY(footer.toggleIconSize > footer.gearIconSize);
        }

        // No rule of its own: the footer's edge is painted.
        std::vector<Separator*> rules;
        collect(&view, rules, /*outsideInfoBars=*/false);
        NIBBLER_COMPARE(rules.size(), size_t(0));
    }
    NIBBLER_COMPARE(controller.status().state, ServerState::Stopped);
}

NIBBLER_TEST_CASE(theGearOpensTheSettings)
{
    TempDir dir("nibbler-flyout");
    SettingsManager settings(dir.path() + "/settings.db");
    settings.server()->setInstallFolder(dir.path() + "/Nibbler");
    ServerController controller(settings.server());
    FlyoutView view(&controller);
    view.setSetupDone(true);

    int opened = 0;
    int settingsShown = 0;
    int dismissed = 0;
    ScopedConnection openConnection = view.openRequested.connect([&opened] { ++opened; });
    ScopedConnection settingsConnection =
        view.settingsRequested.connect([&settingsShown] { ++settingsShown; });
    ScopedConnection dismissConnection =
        view.dismissRequested.connect([&dismissed] { ++dismissed; });

    view.clickGear();
    // The gear goes straight to the settings page, not just to the window.
    NIBBLER_COMPARE(settingsShown, 1);
    NIBBLER_COMPARE(opened, 0);
    NIBBLER_COMPARE(dismissed, 1);
    NIBBLER_COMPARE(controller.status().state, ServerState::Stopped);
}

NIBBLER_TEST_CASE(theFooterSaysWhatTheModelDoesAndWhereTheServerAnswers)
{
    TempDir dir("nibbler-flyout");
    SettingsManager settings(dir.path() + "/settings.db");
    settings.server()->setInstallFolder(dir.path() + "/Nibbler");
    ServerController controller(settings.server());
    FlyoutView view(&controller);

    // Before the setup: no address yet, and the state says so.
    view.setSetupDone(false);
    FlyoutView::FooterShown footer = view.footerShown();
    NIBBLER_COMPARE(footer.state, std::string("Not set up yet"));
    NIBBLER_VERIFY(!footer.address);

    // After it: the model's state; the address only while the server
    // answers (a link to its dashboard, which would not open before), and
    // the progress bar hidden while nothing loads or unloads.
    view.setSetupDone(true);
    footer = view.footerShown();
    NIBBLER_COMPARE(footer.state, std::string("Not loaded"));
    NIBBLER_COMPARE(footer.addressText, "http://127.0.0.1:" + std::to_string(controller.servingPort()));
    NIBBLER_VERIFY(!footer.address);
    NIBBLER_VERIFY(view.progressBar()->isHidden());
    NIBBLER_COMPARE(controller.status().state, ServerState::Stopped);
}

NIBBLER_TEST_CASE(theSpeedsAreOneChart)
{
    TempDir dir("nibbler-flyout");
    SettingsManager settings(dir.path() + "/settings.db");
    settings.server()->setInstallFolder(dir.path() + "/Nibbler");
    ServerController controller(settings.server());
    FlyoutView view(&controller);
    view.setSetupDone(true);

    // One chart of two lines, no Readouts; nothing runs, so both say 0.0,
    // and the version stands between their names.
    std::vector<Readout*> tiles;
    collect(&view, tiles, /*outsideInfoBars=*/false);
    NIBBLER_COMPARE(tiles.size(), size_t(0));
    SpeedChart* chart = view.speedChart();
    NIBBLER_VERIFY(!chart->isHidden());
    NIBBLER_COMPARE(chart->leftValue(), std::string("0.0"));
    NIBBLER_COMPARE(chart->rightValue(), std::string("0.0"));
    NIBBLER_COMPARE(chart->title().rfind("Nibbler ", 0), size_t(0));

    // Laid out at the flyout's width: the chart the whole width, from the
    // top -- the info bar the empty folder here brings up (to ask for a
    // repair) lies over its graph, not above it, the title and the button
    // alone.
    const QuickSettingsStyle style = quickSettingsStyle();
    const int width = style.flyoutWidth;
    view.setGeometry(Rect(0, 0, width, view.heightForWidth(width)));
    view.activateLayout();
    const Point top = chart->mapTo(&view, Point(0, 0));
    NIBBLER_COMPARE(top.x, 0);
    NIBBLER_COMPARE(top.y, 0);
    NIBBLER_COMPARE(chart->width(), width);
    InfoBar* notice = view.notice();
    NIBBLER_VERIFY(!notice->isHidden());
    NIBBLER_VERIFY(chart->plotCoverShown());
    NIBBLER_COMPARE(notice->title(), std::string("Something is missing"));
    NIBBLER_COMPARE(notice->message(), std::string());
    NIBBLER_COMPARE(notice->action(), std::string("Repair"));
    NIBBLER_COMPARE(notice->geometry(), chart->plotCoverRect());
    // The one info bar on show.
    std::vector<InfoBar*> bars;
    collect(&view, bars, /*outsideInfoBars=*/false);
    NIBBLER_COMPARE(std::count_if(bars.begin(), bars.end(), [](const InfoBar* b) { return !b->isHidden(); }), 1);

    // Until the setup is through, the setup's info bar stands in its place.
    view.setSetupDone(false);
    NIBBLER_VERIFY(chart->isHidden());
    NIBBLER_VERIFY(!chart->plotCoverShown());
}

NIBBLER_TEST_CASE(theInfoBarLeadsToTheWindow)
{
    TempDir dir("nibbler-flyout");
    SettingsManager settings(dir.path() + "/settings.db");
    settings.server()->setInstallFolder(dir.path() + "/Nibbler");
    ServerController controller(settings.server());
    FlyoutView view(&controller);
    view.setSetupDone(false);

    int opened = 0;
    int dismissed = 0;
    ScopedConnection openConnection = view.openRequested.connect([&opened] { ++opened; });
    ScopedConnection dismissConnection =
        view.dismissRequested.connect([&dismissed] { ++dismissed; });

    // The setup's, above: Set up.
    std::vector<InfoBar*> bars;
    collect(&view, bars, /*outsideInfoBars=*/false);
    std::vector<InfoBar*> shown;
    std::copy_if(bars.begin(), bars.end(), std::back_inserter(shown),
                 [](const InfoBar* b) { return !b->isHidden(); });
    NIBBLER_COMPARE(shown.size(), size_t(1));
    NIBBLER_VERIFY(shown.front() != view.notice());
    NIBBLER_COMPARE(shown.front()->action(), std::string("Set up"));
    shown.front()->actionClicked.emit();
    NIBBLER_COMPARE(opened, 1);
    NIBBLER_COMPARE(dismissed, 1);

    // The one over the graph, the setup through (the folder is empty):
    // Repair, to the window as well.
    view.setSetupDone(true);
    NIBBLER_VERIFY(!view.notice()->isHidden());
    NIBBLER_VERIFY(shown.front()->isHidden());
    NIBBLER_COMPARE(view.notice()->action(), std::string("Repair"));
    view.notice()->actionClicked.emit();
    NIBBLER_COMPARE(opened, 2);
    NIBBLER_COMPARE(dismissed, 2);
    NIBBLER_COMPARE(controller.status().state, ServerState::Stopped);
}

NIBBLER_TEST_CASE(aClickOnTheGraphSwitchesToTheExpertsAndBack)
{
    NIBBLER_NEEDS_ALL_SERVERS();
    // An installation with all its files: nothing lies over the graph.
    TwoServers two;
    NIBBLER_VERIFY(two.ready);
    SettingsManager& settings = two.settings;
    ServerController controller(settings.server());
    NIBBLER_VERIFY(two.installQwenModel(controller));
    FlyoutView view(&controller, nullptr, nullptr, settings.uiInterface());
    // Never the user's server: a port nobody listens on.
    view.routesFeed()->setEndpoint(closedPort(), "");
    view.setSetupDone(true);
    const int width = quickSettingsStyle().flyoutWidth;
    view.setGeometry(Rect(0, 0, width, view.heightForWidth(width)));
    view.activateLayout();

    SpeedChart* chart = view.speedChart();
    ExpertGrid* grid = view.expertGrid();
    NIBBLER_VERIFY(grid != nullptr);
    // The speeds first, the grid put away.
    NIBBLER_VERIFY(view.graph() == FlyoutView::Graph::Speeds);
    NIBBLER_VERIFY(grid->isHidden());
    NIBBLER_VERIFY(!chart->plotWidgetShown());
    NIBBLER_VERIFY(grid->cellsOnly());
    NIBBLER_VERIFY(chart->plotClickable());

    // The plot: the whole width, under the figures, to the chart's foot.
    const Rect plot = chart->plotRect();
    NIBBLER_COMPARE(plot.x, 0);
    NIBBLER_COMPARE(plot.width, chart->width());
    NIBBLER_VERIFY(plot.y > 30);
    NIBBLER_COMPARE(plot.y + plot.height, chart->height());
    std::printf("  the plot: %d x %d at y %d\n", plot.width, plot.height, plot.y);

    // The pointing hand over the plot, the arrow over the figures.
    MouseEvent over = mouseAt(plot.center());
    chart->dispatchMouseMove(over);
    NIBBLER_VERIFY(chart->cursor() == CursorShape::PointingHand);
    MouseEvent figures = mouseAt(Point(width / 2, 4));
    chart->dispatchMouseMove(figures);
    NIBBLER_VERIFY(chart->cursor() == CursorShape::Arrow);

    // A click on the figures switches nothing.
    clickAt(chart, Point(width / 2, 4));
    NIBBLER_VERIFY(view.graph() == FlyoutView::Graph::Speeds);

    // A click on the graph: the grid, in the lines' place; the figures
    // stay as they were.
    clickAt(chart, plot.center());
    NIBBLER_VERIFY(view.graph() == FlyoutView::Graph::Experts);
    NIBBLER_VERIFY(!grid->isHidden());
    NIBBLER_VERIFY(chart->plotWidgetShown());
    NIBBLER_COMPARE(grid->geometry(), plot);
    NIBBLER_VERIFY(!chart->isHidden());
    NIBBLER_COMPARE(chart->leftValue(), std::string("0.0"));
    NIBBLER_COMPARE(settings.uiInterface()->flyoutGraph(), UiInterfaceSettings::FlyoutGraphExperts);
    // The grid lets the mouse through: the chart takes the next click,
    // and shows the hand over the grid as well.
    NIBBLER_VERIFY(chart->childAt(plot.center()) == chart);
    chart->dispatchMouseMove(over);
    NIBBLER_VERIFY(chart->cursor() == CursorShape::PointingHand);

    // And back.
    clickAt(chart, plot.center());
    NIBBLER_VERIFY(view.graph() == FlyoutView::Graph::Speeds);
    NIBBLER_VERIFY(grid->isHidden());
    NIBBLER_COMPARE(settings.uiInterface()->flyoutGraph(), UiInterfaceSettings::FlyoutGraphSpeeds);
    // A double click is two clicks: there and back again.
    MouseEvent press = mouseAt(plot.center(), MouseButton::Left);
    chart->dispatchMousePress(press);
    MouseEvent release = mouseAt(plot.center(), MouseButton::Left);
    chart->dispatchMouseRelease(release);
    MouseEvent twice = mouseAt(plot.center(), MouseButton::Left);
    chart->dispatchMouseDoubleClick(twice);
    MouseEvent again = mouseAt(plot.center(), MouseButton::Left);
    chart->dispatchMouseRelease(again);
    NIBBLER_VERIFY(view.graph() == FlyoutView::Graph::Speeds);
    NIBBLER_COMPARE(controller.status().state, ServerState::Stopped);
}

NIBBLER_TEST_CASE(theGraphChosenIsKept)
{
    NIBBLER_NEEDS_ALL_SERVERS();
    TempDir dir("nibbler-flyout");
    const std::string db = dir.path() + "/settings.db";
    {
        SettingsManager settings(db);
        settings.server()->setInstallFolder(dir.path() + "/Nibbler");
        // The speeds, where nothing was chosen.
        NIBBLER_COMPARE(settings.uiInterface()->flyoutGraph(), UiInterfaceSettings::FlyoutGraphSpeeds);
        ServerController controller(settings.server());
        FlyoutView view(&controller, nullptr, nullptr, settings.uiInterface());
        view.routesFeed()->setEndpoint(closedPort(), "");
        NIBBLER_VERIFY(view.graph() == FlyoutView::Graph::Speeds);
        view.toggleGraph();
        NIBBLER_VERIFY(view.graph() == FlyoutView::Graph::Experts);
    }
    {
        // The next start: the grid again, in a new flyout.
        SettingsManager settings(db);
        NIBBLER_COMPARE(settings.uiInterface()->flyoutGraph(), UiInterfaceSettings::FlyoutGraphExperts);
        ServerController controller(settings.server());
        FlyoutView view(&controller, nullptr, nullptr, settings.uiInterface());
        view.routesFeed()->setEndpoint(closedPort(), "");
        NIBBLER_VERIFY(view.graph() == FlyoutView::Graph::Experts);
        NIBBLER_VERIFY(view.speedChart()->plotWidgetShown());
        view.setGraph(FlyoutView::Graph::Speeds);
    }
    {
        SettingsManager settings(db);
        NIBBLER_COMPARE(settings.uiInterface()->flyoutGraph(), UiInterfaceSettings::FlyoutGraphSpeeds);
        // A broken value is the speeds.
        settings.uiInterface()->setFlyoutGraph(7);
        NIBBLER_COMPARE(settings.uiInterface()->flyoutGraph(), UiInterfaceSettings::FlyoutGraphSpeeds);
    }
}

NIBBLER_TEST_CASE(theActiveModelShowsUnderTheTitle)
{
    NIBBLER_NEEDS_ALL_SERVERS();
    TwoServers two;
    NIBBLER_VERIFY(two.ready);
    ServerController controller(two.settings.server());
    FlyoutView view(&controller);
    view.setSetupDone(true);

    // The Qwen server alone: its model under the title.
    NIBBLER_COMPARE(view.footerShown().model, std::string("Qwen4-35B-A3B"));
    NIBBLER_COMPARE(view.speedChart()->title(), std::string("Nibbler ") + APP_VERSION);

    // The Mistral server added: still the active model only, no switch and
    // no push button anywhere outside the info bar.
    two.setUpMistral();
    controller.reinspect();
    NIBBLER_COMPARE(view.footerShown().model, std::string("Qwen4-35B-A3B"));
    std::vector<PushButton*> own;
    collect(&view, own, /*outsideInfoBars=*/true);
    NIBBLER_COMPARE(own.size(), size_t(0));

    // Not before the setup is through.
    view.setSetupDone(false);
    NIBBLER_COMPARE(view.footerShown().model, std::string());
    view.setSetupDone(true);

    // Forgotten again: Qwen's.
    NIBBLER_VERIFY(controller.forgetMistral());
    NIBBLER_COMPARE(view.footerShown().model, std::string("Qwen4-35B-A3B"));
    NIBBLER_COMPARE(controller.status().state, ServerState::Stopped);
}

NIBBLER_TEST_CASE(theSwitchStopsOneServerAndStartsTheOther)
{
    NIBBLER_NEEDS_ALL_SERVERS();
    TwoServers two;
    NIBBLER_VERIFY(two.ready);
    two.setUpMistral();
    ServerController controller(two.settings.server());
    NIBBLER_VERIFY(two.installQwenModel(controller));
    FlyoutView view(&controller);
    view.setSetupDone(true);
    // The experts' grid chosen, as for the Qwen server.
    view.setGraph(FlyoutView::Graph::Experts);

    controller.start();
    NIBBLER_VERIFY(runUntil([&] { return controller.status().state == ServerState::Running; }));
    two.track(controller);

    // A switch (from Settings or Home): the line under the title says what
    // comes, the progress bar runs.
    controller.switchTo(ServerKind::Mistral);
    NIBBLER_VERIFY(controller.switching());
    FlyoutView::FooterShown footer = view.footerShown();
    NIBBLER_COMPARE(footer.model, std::string("Switching to Mistral 5 Nano"));
    NIBBLER_VERIFY(!view.progressBar()->isHidden());
    NIBBLER_VERIFY(runUntil([&] {
        return !controller.switching() && controller.status().state == ServerState::Running
            && controller.kind() == ServerKind::Mistral;
    }));
    two.track(controller);
    footer = view.footerShown();
    NIBBLER_COMPARE(footer.model, std::string("Mistral 5 Nano"));
    NIBBLER_COMPARE(footer.addressText, "http://127.0.0.1:" + std::to_string(two.nanoPort));
    // The Mistral server has no routes: the speeds are shown, and the
    // choice made for the Qwen server is kept for it.
    NIBBLER_VERIFY(view.expertGrid()->isHidden() || !view.expertGrid()->isVisible());
    NIBBLER_VERIFY(!view.isPollingRoutes());
    NIBBLER_COMPARE(view.graph(), FlyoutView::Graph::Experts);

    // And back.
    controller.switchTo(ServerKind::Qwen);
    NIBBLER_VERIFY(runUntil([&] {
        return !controller.switching() && controller.status().state == ServerState::Running
            && controller.kind() == ServerKind::Qwen;
    }));
    two.track(controller);
    NIBBLER_COMPARE(view.footerShown().model, std::string("Qwen4-35B-A3B"));

    controller.stop();
    NIBBLER_VERIFY(runUntil([&] { return controller.status().state == ServerState::Stopped; }));
}

NIBBLER_TEST_CASE(aSwitchThatCannotStartSaysWhy)
{
    NIBBLER_NEEDS_ALL_SERVERS();
    TwoServers two;
    NIBBLER_VERIFY(two.ready);
    two.setUpMistral();
    two.settings.server()->setMistralModelFolder(two.path() + "/gone");
    ServerController controller(two.settings.server());
    NIBBLER_VERIFY(two.installQwenModel(controller));
    FlyoutView view(&controller);
    view.setSetupDone(true);
    const int width = quickSettingsStyle().flyoutWidth;
    const int height = view.heightForWidth(width);
    NIBBLER_VERIFY(view.notice()->isHidden());

    controller.switchTo(ServerKind::Mistral);
    NIBBLER_COMPARE(controller.kind(), ServerKind::Mistral);
    NIBBLER_COMPARE(view.footerShown().model, std::string("Mistral 5 Nano"));
    // Over the graph, its title alone; the why is Home's, Details' way.
    InfoBar* notice = view.notice();
    NIBBLER_VERIFY(!notice->isHidden());
    NIBBLER_COMPARE(notice->severity(), InfoBar::Severity::Warning);
    NIBBLER_COMPARE(notice->title(), std::string("Could not switch"));
    NIBBLER_COMPARE(notice->message(), std::string());
    NIBBLER_COMPARE(notice->action(), std::string("Details"));
    NIBBLER_VERIFY(contains(controller.switchError(), "model files are not all there"));
    NIBBLER_COMPARE(view.heightForWidth(width), height);
    NIBBLER_COMPARE(controller.status().state, ServerState::Stopped);
}

// A start that fails: the flyout says "Something went wrong" and Details
// over the graph -- the lines or, as here, the experts' grid -- in the
// place the graph takes, the flyout as high as before, the figures and the
// footer as they were. The grid's routes are not asked for meanwhile, and
// a click on the graph switches nothing. The next start takes it away.
NIBBLER_TEST_CASE(aFailureLiesOverTheGraphAndKeepsTheSize)
{
    NIBBLER_NEEDS_ALL_SERVERS();
    TwoServers two;
    NIBBLER_VERIFY(two.ready);
    ServerController controller(two.settings.server());
    NIBBLER_VERIFY(two.installQwenModel(controller));
    FlyoutView view(&controller, nullptr, nullptr, two.settings.uiInterface());
    view.routesFeed()->setEndpoint(closedPort(), "");
    view.setSetupDone(true);
    view.setGraph(FlyoutView::Graph::Experts);
    const int width = quickSettingsStyle().flyoutWidth;
    const int height = view.heightForWidth(width);
    view.setGeometry(Rect(0, 0, width, height));
    view.activateLayout();
    SpeedChart* chart = view.speedChart();
    InfoBar* notice = view.notice();
    NIBBLER_VERIFY(notice->isHidden());
    NIBBLER_VERIFY(!chart->plotCoverShown());
    NIBBLER_VERIFY(!view.expertGrid()->isHidden());
    const Size chartSize = chart->size();

    // The server ends at once with its reason, as one that cannot start.
#ifdef _WIN32
    SetEnvironmentVariableW(L"FAKE_NIBBLER_FAIL", L"the engine did not start: out of memory");
#else
    ::setenv("FAKE_NIBBLER_FAIL", "the engine did not start: out of memory", 1);
#endif
    controller.start();
    const bool failed = runUntil([&] { return controller.status().state == ServerState::Failed; });
#ifdef _WIN32
    SetEnvironmentVariableW(L"FAKE_NIBBLER_FAIL", nullptr);
#else
    ::unsetenv("FAKE_NIBBLER_FAIL");
#endif
    two.track(controller);
    NIBBLER_VERIFY(failed);
    NIBBLER_VERIFY(contains(controller.status().error, "out of memory"));

    // The same height, laid out again; the chart the same size.
    NIBBLER_COMPARE(view.heightForWidth(width), height);
    view.setGeometry(Rect(0, 0, width, view.heightForWidth(width)));
    view.activateLayout();
    NIBBLER_COMPARE(chart->size(), chartSize);
    NIBBLER_COMPARE(chart->mapTo(&view, Point(0, 0)), Point(0, 0));

    // The title and Details alone, over the graph's place, the grid put
    // away under it.
    NIBBLER_VERIFY(!notice->isHidden());
    NIBBLER_VERIFY(chart->plotCoverShown());
    NIBBLER_COMPARE(notice->severity(), InfoBar::Severity::Error);
    NIBBLER_COMPARE(notice->title(), std::string("Something went wrong"));
    NIBBLER_COMPARE(notice->message(), std::string());
    NIBBLER_COMPARE(notice->action(), std::string("Details"));
    NIBBLER_VERIFY(notice->isCentered());
    const Rect cover = notice->geometry();
    const Rect plot = chart->plotRect();
    NIBBLER_COMPARE(cover, chart->plotCoverRect());
    NIBBLER_COMPARE(cover.x, quickSettingsStyle().padding);
    NIBBLER_COMPARE(cover.width, width - 2 * quickSettingsStyle().padding);
    NIBBLER_COMPARE(cover.y, plot.y);
    NIBBLER_VERIFY(cover.y + cover.height < plot.y + plot.height);
    // Its button in the middle of it, whole.
    const Rect button = notice->actionButton()->geometry();
    NIBBLER_VERIFY(button.y > 8);
    NIBBLER_VERIFY(std::abs((button.y + button.height / 2) - cover.height / 2) <= 1);
    NIBBLER_VERIFY(button.x + button.width <= cover.width);
    std::printf("  the notice: %d x %d at y %d, its button at y %d\n", cover.width, cover.height, cover.y,
                button.y);
    NIBBLER_VERIFY(view.expertGrid()->isHidden() || !view.expertGrid()->isVisible());
    NIBBLER_VERIFY(!view.isPollingRoutes());
    NIBBLER_COMPARE(view.graph(), FlyoutView::Graph::Experts);
    // The figures and the footer as they were.
    NIBBLER_VERIFY(!chart->isHidden());
    NIBBLER_COMPARE(chart->leftValue(), std::string("0.0"));
    NIBBLER_COMPARE(chart->rightValue(), std::string("0.0"));
    NIBBLER_COMPARE(view.footerShown().state, std::string("Not running"));
    NIBBLER_VERIFY(view.footerShown().toggle);

    // A click on it, or beside it on the graph, switches nothing; no hand.
    Widget* under = chart->childAt(cover.center());
    NIBBLER_VERIFY(under == notice);
    MouseEvent press = mouseAt(cover.center() - cover.topLeft(), MouseButton::Left);
    under->dispatchMousePress(press);
    MouseEvent release = mouseAt(cover.center() - cover.topLeft(), MouseButton::Left);
    under->dispatchMouseRelease(release);
    clickAt(chart, Point(2, plot.y + plot.height - 2));
    NIBBLER_COMPARE(view.graph(), FlyoutView::Graph::Experts);
    MouseEvent over = mouseAt(Point(2, plot.y + plot.height - 2));
    chart->dispatchMouseMove(over);
    NIBBLER_VERIFY(chart->cursor() == CursorShape::Arrow);

    // Details: the window.
    int opened = 0;
    ScopedConnection openConnection = view.openRequested.connect([&opened] { ++opened; });
    notice->actionClicked.emit();
    NIBBLER_COMPARE(opened, 1);

    // Started again, and up: the graph is back, the grid asking again.
    controller.start();
    NIBBLER_VERIFY(runUntil([&] { return controller.status().state == ServerState::Running; }));
    two.track(controller);
    NIBBLER_VERIFY(notice->isHidden());
    NIBBLER_VERIFY(!chart->plotCoverShown());
    NIBBLER_VERIFY(!view.expertGrid()->isHidden());
    NIBBLER_COMPARE(view.heightForWidth(width), height);
    controller.stop();
    NIBBLER_VERIFY(runUntil([&] { return controller.status().state == ServerState::Stopped; }));
}

// The real Mistral 5 Nano server, by hand only: skipped unless
// NIBBLER_E2E_MISTRAL_SERVER (its folder) and NIBBLER_E2E_MISTRAL_MODEL
// (its checkpoint) are set; NIBBLER_E2E_MISTRAL_TRUNK4 (the calibrated side
// file) turns the 4-bit trunk on, as -Best has it, and
// NIBBLER_E2E_MISTRAL_ULTRA=1 Ultra mode with all its parts, which the server
// must then have been given. It loads the model on the GPU: run this program through the GPU lock, never with the suite.
NIBBLER_TEST_CASE(endToEndTheTraySwitchesBetweenTheRealMistralServerAndQwen)
{
    const char* serverFolder = std::getenv("NIBBLER_E2E_MISTRAL_SERVER");
    const char* modelFolder = std::getenv("NIBBLER_E2E_MISTRAL_MODEL");
    if (!serverFolder || !modelFolder || !*serverFolder || !*modelFolder)
        NIBBLER_SKIP("NIBBLER_E2E_MISTRAL_SERVER and NIBBLER_E2E_MISTRAL_MODEL not set");
    TwoServers two;
    NIBBLER_VERIFY(two.ready);
    two.settings.server()->setMistralServerFolder(serverFolder);
    two.settings.server()->setMistralModelFolder(modelFolder);
    MistralSettings options;
    options.port = two.nanoPort;
    if (const char* trunk4 = std::getenv("NIBBLER_E2E_MISTRAL_TRUNK4"); trunk4 && *trunk4) {
        options.trunk4 = true;
        options.trunk4File = trunk4;
    }
    if (const char* ultra = std::getenv("NIBBLER_E2E_MISTRAL_ULTRA"))
        options.ultra = std::string(ultra) == "1";
    two.settings.server()->setMistralOptions(options.toJson());
    ServerController controller(two.settings.server());
    NIBBLER_VERIFY(two.installQwenModel(controller));
    NIBBLER_VERIFY(controller.bothInstalled());
    FlyoutView view(&controller);
    view.setSetupDone(true);

    // Qwen (the stand-in) first, then the switch to the real one.
    controller.start();
    NIBBLER_VERIFY(runUntil([&] { return controller.status().state == ServerState::Running; }));
    two.track(controller);
    NIBBLER_COMPARE(view.footerShown().model, std::string("Qwen4-35B-A3B"));
    const auto t0 = std::chrono::steady_clock::now();
    controller.switchTo(ServerKind::Mistral);
    NIBBLER_VERIFY(controller.switching());
    NIBBLER_VERIFY(runUntil([&] { return controller.status().state == ServerState::Starting; }, 30000));
    two.track(controller);
    std::printf("e2e: loading the Mistral server (PID %d) on port %d\n", controller.status().pid, two.nanoPort);
    std::fflush(stdout);
    const bool up = runUntil(
        [&] {
            const ServerState s = controller.status().state;
            return s == ServerState::Running || s == ServerState::Failed || s == ServerState::Stopped;
        },
        (MistralLimits::kStartTimeoutSeconds + 30) * 1000);
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::printf("e2e: after %.0f s: %s %s\n", seconds, controller.status().state == ServerState::Running ? "running" : "not running",
                controller.status().error.c_str());
    std::fflush(stdout);
    NIBBLER_VERIFY(up);
    NIBBLER_COMPARE(controller.status().state, ServerState::Running);
    NIBBLER_COMPARE(controller.kind(), ServerKind::Mistral);
    NIBBLER_VERIFY(contains(controller.installation().server.version, "0.4"));
    // Its log does not say what it was started with: the command does.
    const std::vector<std::string> given =
        MistralCommand::arguments(controller.mistralSettings(), modelFolder, controller.serverOptions());
    for (const MistralUltraPart& part : kMistralUltraParts) {
        NIBBLER_DATA_ROW(part.option);
        NIBBLER_COMPARE(std::find(given.begin(), given.end(), part.option) != given.end(), options.ultra);
    }
    std::printf("e2e: Ultra mode %s\n", options.ultra ? "on, all its options given" : "off");
    const Http::Response health = Http::get("http://127.0.0.1:" + std::to_string(two.nanoPort) + "/health");
    NIBBLER_COMPARE(health.status, 200);
    std::printf("e2e: /health %s\n", health.body.substr(0, 300).c_str());
    NIBBLER_COMPARE(Http::get("http://127.0.0.1:" + std::to_string(two.qwenPort) + "/health").status, 0);
    // A short answer, to see it writes.
    std::string answer;
    Http::StreamOptions stream;
    stream.onData = [&answer](const char* data, size_t size) { answer.append(data, size); };
    const Http::Response chat = Http::postStream(
        "http://127.0.0.1:" + std::to_string(two.nanoPort) + "/v1/chat/completions",
        R"({"messages":[{"role":"user","content":"Say hello in five words."}],"max_tokens":32})", stream);
    std::printf("e2e: chat %d %s\n", chat.status, answer.substr(0, 400).c_str());
    NIBBLER_COMPARE(chat.status, 200);
    NIBBLER_VERIFY(runUntil([&] { return controller.stats().reachable; }, 5000));
    FlyoutView::FooterShown footer = view.footerShown();
    NIBBLER_COMPARE(footer.model, std::string("Mistral 5 Nano"));
    const int mistralPid = controller.status().pid;

    // And back: the real one stopped, Qwen up again.
    controller.switchTo(ServerKind::Qwen);
    NIBBLER_VERIFY(runUntil(
        [&] {
            return !controller.switching() && controller.status().state == ServerState::Running
                && controller.kind() == ServerKind::Qwen;
        },
        120000));
    two.track(controller);
    NIBBLER_COMPARE(Http::get("http://127.0.0.1:" + std::to_string(two.nanoPort) + "/health").status, 0);
    std::printf("e2e: Mistral server PID %d stopped, Qwen back on port %d\n", mistralPid, two.qwenPort);
    controller.stop();
    NIBBLER_VERIFY(runUntil([&] { return controller.status().state == ServerState::Stopped; }));
}
