#define NIBBLER_TEST_SUITE "TestFlyoutView"
#include "NibblerTest.h"

#include "PageFixture.h"

#include "app/FlyoutView.h"
#include "app/RoutesFeed.h"
#include "core/settings/UiInterfaceSettings.h"
#include "theme/PlatformStyle.h"
#include "widgets/ExpertGrid.h"
#include "widgets/ProgressBar.h"
#include "widgets/Readout.h"
#include "widgets/Separator.h"
#include "widgets/SpeedChart.h"

#include <cstdio>
#include <iterator>

using namespace nibbler;
using nibbler::test::clearSwitches;
using nibbler::test::contains;
using nibbler::test::freePort;
using nibbler::test::ServerFixture;
using nibbler::test::setSwitch;
using nibbler::test::waitFor;

// What the tray icon's flyout holds, framed as Windows' Quick Settings:
// the speeds as one chart above, and a footer with the glyph tile that
// loads and unloads the model, the model's state and the server's address,
// and the gear that opens the window. Its info bar, asking for the setup or a
// repair, leads to the window as well.
//
// The server is the stand-in (tests/fake_nibbler), or an empty folder with
// nothing to start.

namespace {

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

// Never the server of a user: a port nobody listens on.
ServerEndpoint closedPort()
{
    return { "127.0.0.1", freePort(), "" };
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
    nibbler::test::startApplication();
}

NIBBLER_CLEANUP_TEST_CASE()
{
    nibbler::test::endApplication();
}

NIBBLER_TEST_CASE(itsButtonsAreTheToggleAndTheGear)
{
    ServerFixture server(false, false);
    ServerController& controller = *server.controller;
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
    ServerFixture server(false, false);
    ServerController& controller = *server.controller;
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
    ServerFixture server(false, false);
    ServerController& controller = *server.controller;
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
    NIBBLER_COMPARE(footer.state, std::string("Stopped"));
    NIBBLER_COMPARE(footer.addressText, "http://127.0.0.1:" + std::to_string(controller.settings().port));
    NIBBLER_VERIFY(!footer.address);
    NIBBLER_VERIFY(view.progressBar()->isHidden());
    NIBBLER_COMPARE(controller.status().state, ServerState::Stopped);
}

NIBBLER_TEST_CASE(theSpeedsAreOneChart)
{
    ServerFixture server(false, false);
    ServerController& controller = *server.controller;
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
    NIBBLER_COMPARE(notice->title(), std::string("The server is missing"));
    NIBBLER_COMPARE(notice->message(), std::string());
    NIBBLER_COMPARE(notice->action(), std::string("Details"));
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
    ServerFixture server(false, false);
    ServerController& controller = *server.controller;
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
    // Details, to the window as well.
    view.setSetupDone(true);
    NIBBLER_VERIFY(!view.notice()->isHidden());
    NIBBLER_VERIFY(shown.front()->isHidden());
    NIBBLER_COMPARE(view.notice()->action(), std::string("Details"));
    view.notice()->actionClicked.emit();
    NIBBLER_COMPARE(opened, 2);
    NIBBLER_COMPARE(dismissed, 2);
    NIBBLER_COMPARE(controller.status().state, ServerState::Stopped);
}

NIBBLER_TEST_CASE(aClickOnTheGraphSwitchesToTheExpertsAndBack)
{
    // Loaded, a model that reports its routes.
    ServerFixture server;
    SettingsManager& settings = server.settings;
    ServerController& controller = *server.controller;
    NIBBLER_VERIFY(server.start() && server.loaded("first"));
    FlyoutView view(&controller, nullptr, nullptr, settings.uiInterface());
    // Never the user's server: a port nobody listens on.
    view.routesFeed()->setEndpoint(closedPort());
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
}

NIBBLER_TEST_CASE(theGraphChosenIsKept)
{
    const nibbler::test::TempDir dir("nibbler-flyout");
    const std::string db = dir.path() + "/settings.db";
    {
        SettingsManager settings(db);
        settings.server()->setFolder(dir.path() + "/Nibbler");
        // The speeds, where nothing was chosen.
        NIBBLER_COMPARE(settings.uiInterface()->flyoutGraph(), UiInterfaceSettings::FlyoutGraphSpeeds);
        ServerController controller(settings.server());
        FlyoutView view(&controller, nullptr, nullptr, settings.uiInterface());
        view.routesFeed()->setEndpoint(closedPort());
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
        view.routesFeed()->setEndpoint(closedPort());
        NIBBLER_VERIFY(view.graph() == FlyoutView::Graph::Experts);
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

// A start that fails: the flyout says "Something went wrong" and Details
// over the graph -- the lines or, chosen as here, the experts' grid -- in the
// place the graph takes, the flyout as high as before, the figures and the
// footer as they were. The grid's routes are not asked for meanwhile, and
// a click on the graph switches nothing. The next start takes it away.
NIBBLER_TEST_CASE(aFailureLiesOverTheGraphAndKeepsTheSize)
{
    ServerFixture server;
    ServerController& controller = *server.controller;
    FlyoutView view(&controller, nullptr, nullptr, server.settings.uiInterface());
    view.routesFeed()->setEndpoint(closedPort());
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
    const Size chartSize = chart->size();

    // The server ends at once with its reason, as one that cannot start.
    setSwitch("FAKE_NIBBLER_FAIL", "the engine did not start: out of memory");
    controller.start();
    const bool failed = waitFor([&] { return controller.status().state == ServerState::Failed; });
    clearSwitches();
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
    NIBBLER_VERIFY(waitFor([&] { return controller.status().state == ServerState::Running; }));
    NIBBLER_VERIFY(notice->isHidden());
    NIBBLER_VERIFY(!chart->plotCoverShown());
    NIBBLER_VERIFY(waitFor([&] { return !view.expertGrid()->isHidden(); }));
    NIBBLER_COMPARE(view.heightForWidth(width), height);
    controller.stop();
    NIBBLER_VERIFY(waitFor([&] { return controller.status().state == ServerState::Stopped; }));
}

// Under the title: what is loaded, else what the button would load. The
// button starts the server for it, and loads the default model where the
// server has none.
NIBBLER_TEST_CASE(theModelShowsUnderTheTitle)
{
    ServerFixture server;
    ServerController& controller = *server.controller;
    FlyoutView view(&controller);
    NIBBLER_COMPARE(view.footerShown().model, "");
    view.setSetupDone(true);
    NIBBLER_COMPARE(view.footerShown().model, "First model");
    NIBBLER_COMPARE(view.speedChart()->title(), std::string("Nibbler ") + APP_VERSION);

    NIBBLER_VERIFY(controller.canToggle());
    controller.toggle();
    NIBBLER_COMPARE(view.footerShown().toggleIcon, ":/nibbler/icons/stop.svg");
    NIBBLER_VERIFY(server.loaded("first"));
    controller.load("second");
    NIBBLER_VERIFY(server.loaded("second"));
    NIBBLER_VERIFY(waitFor([&] { return view.footerShown().model == "Second model"; }));
    NIBBLER_COMPARE(view.footerShown().state, "Loaded");
    NIBBLER_VERIFY(view.footerShown().address);
    // Without routes: the speeds, whatever is chosen.
    view.setGraph(FlyoutView::Graph::Experts);
    NIBBLER_VERIFY(!view.speedChart()->plotWidgetShown() && !view.speedChart()->plotClickable());

    controller.unload("second");
    NIBBLER_VERIFY(waitFor([&] { return view.footerShown().state == "Not loaded" && controller.canLoad(); }));
    NIBBLER_COMPARE(view.footerShown().toggleIcon, ":/nibbler/icons/play.svg");
    NIBBLER_COMPARE(view.footerShown().model, "First model");
    controller.toggle();
    NIBBLER_VERIFY(server.loaded("first"));
    controller.toggle();
    NIBBLER_VERIFY(waitFor([&] { return controller.status().state == ServerState::Stopped; }));
    NIBBLER_COMPARE(view.footerShown().state, "Stopped");
}
