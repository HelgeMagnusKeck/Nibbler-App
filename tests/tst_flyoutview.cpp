#define NIBBLER_TEST_SUITE "TestFlyoutView"
// Before anything that brings in windows.h: winsock2 has to come first.
#include "LoopbackHttpServer.h"

#include "NibblerTest.h"
#include "TempDir.h"

#include "app/FlyoutView.h"
#include "app/RoutesFeed.h"
#include "app/ServerController.h"
#include "core/MainThread.h"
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
#include <memory>
#include <string>
#include <vector>

using namespace nibbler;
using nibbler::test::LoopbackHttpServer;
using nibbler::test::TempDir;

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
    NIBBLER_COMPARE(footer.addressText, std::string("http://127.0.0.1:8085"));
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

    // Laid out at the flyout's width: the info bar the empty folder here
    // brings up (to ask for a repair) at the padding, the chart under it
    // the whole width.
    const QuickSettingsStyle style = quickSettingsStyle();
    const int width = style.flyoutWidth;
    view.setGeometry(Rect(0, 0, width, view.heightForWidth(width)));
    view.activateLayout();
    std::vector<InfoBar*> bars;
    collect(&view, bars, /*outsideInfoBars=*/false);
    NIBBLER_COMPARE(bars.size(), size_t(1));
    NIBBLER_VERIFY(!bars.front()->isHidden());
    const Point bar = bars.front()->mapTo(&view, Point(0, 0));
    NIBBLER_COMPARE(bar.x, style.padding);
    const Point top = chart->mapTo(&view, Point(0, 0));
    NIBBLER_COMPARE(top.x, 0);
    NIBBLER_COMPARE(chart->width(), width);
    NIBBLER_VERIFY(top.y >= bar.y + bars.front()->height());

    // Until the setup is through, the info bar stands in its place.
    view.setSetupDone(false);
    NIBBLER_VERIFY(chart->isHidden());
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

    std::vector<InfoBar*> bars;
    collect(&view, bars, /*outsideInfoBars=*/false);
    NIBBLER_COMPARE(bars.size(), size_t(1));
    bars.front()->actionClicked.emit();
    NIBBLER_COMPARE(opened, 1);
    NIBBLER_COMPARE(dismissed, 1);
    NIBBLER_COMPARE(controller.status().state, ServerState::Stopped);
}

NIBBLER_TEST_CASE(aClickOnTheGraphSwitchesToTheExpertsAndBack)
{
    TempDir dir("nibbler-flyout");
    SettingsManager settings(dir.path() + "/settings.db");
    settings.server()->setInstallFolder(dir.path() + "/Nibbler");
    ServerController controller(settings.server());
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
