#define NIBBLER_TEST_SUITE "TestHomePage"
#include "NibblerTest.h"

#include "PageFixture.h"

#include "app/AppUpdater.h"
#include "app/BuildInfo.h"
#include "app/CardBuilder.h"
#include "app/DisplayText.h"
#include "app/HomePage.h"
#include "app/PageKit.h"
#include "core/Machine.h"
#include "widgets/ComboBox.h"
#include "widgets/ToggleSwitch.h"

using namespace nibbler;
using namespace nibbler::test;

// Home: the info bar over the cards; the App card first, then the loaded
// model and how to load another, then the server. GitHub is a loopback
// server; nothing is downloaded or installed but from there.

namespace {

// Home with its server and updater, the latest release of the application
// from `latest` at /latest.
struct Fixture : ServerFixture
{
    std::unique_ptr<AppUpdater> updater;
    std::unique_ptr<HomePage> page;

    explicit Fixture(const LoopbackHttpServer* latest = nullptr, bool withUpdater = true, bool withUi = true,
                     bool models = false, bool program = false, int loadMs = 0)
        : ServerFixture(models, program, loadMs)
    {
        if (withUpdater) {
            AppUpdater::Config config;
            config.latestUrl = latest ? latest->url("/latest") : github.url("/latest");
            config.currentVersion = "0.1.0";
            config.folder = fake.dir.path() + "/update";
            config.launch = [](const std::string&, const std::string&) {
                AppUpdater::Launch launch;
                launch.error = "no launcher in this test";
                return launch;
            };
            updater = std::make_unique<AppUpdater>(config);
        }
        page = std::make_unique<HomePage>(controller.get(), settings.server(), updater.get(),
                                          withUi ? settings.uiInterface() : nullptr);
        page->setGeometry(Rect(0, 0, 1000, 2400));
        page->activateLayout();
    }
    ~Fixture()
    {
        page.reset();
        updater.reset();
    }
};

// With a server and two models.
struct Serving : Fixture
{
    explicit Serving(int loadMs = 0) : Fixture(nullptr, true, true, true, true, loadMs) {}
};

std::string releaseJson(const LoopbackHttpServer& server, const std::string& tag)
{
    return "{\"tag_name\":\"" + tag
           + "\",\"html_url\":\"https://github.com/HelgeMagnusKeck/Nibbler-App/releases/tag/" + tag
           + "\",\"published_at\":\"2026-12-20T10:00:00Z\",\"assets\":[{\"name\":\"Nibbler-"
           + tag.substr(1) + ".0-" + Machine::kArchitecture + ".exe\",\"size\":10,\"browser_download_url\":\""
           + server.url("/installer.exe") + "\",\"digest\":\"sha256:" + std::string(64, 'a') + "\"}]}";
}

} // namespace

NIBBLER_INIT_TEST_CASE()
{
    startApplication();
}

NIBBLER_CLEANUP_TEST_CASE()
{
    nibbler::test::endApplication();
}

NIBBLER_TEST_CASE(theAppCardComesFirst)
{
    Fixture home(nullptr);
    const std::vector<std::string> texts = labelTexts(home.page.get());
    const ptrdiff_t app = indexOf(texts, "App");
    const ptrdiff_t server = indexOf(texts, "Server");
    NIBBLER_VERIFY(app >= 0);
    NIBBLER_VERIFY(server > app);
    // Its rows, in order, all above the server's card.
    ptrdiff_t last = app;
    for (const char* name : { "Version", "Updates", "Look for updates when Nibbler starts", "Location",
                              "Settings and logs", "Source code" }) {
        NIBBLER_DATA_ROW(name);
        const ptrdiff_t at = indexOf(texts, name);
        NIBBLER_VERIFY(at > last);
        NIBBLER_VERIFY(at < server);
        last = at;
    }
}

NIBBLER_TEST_CASE(itSaysWhatTheApplicationIsAndWhereItLives)
{
    Fixture home(nullptr);
    Widget* page = home.page.get();
    const std::string version = DisplayText::appVersion(BuildInfo::version(), BuildInfo::architecture(),
                                                        BuildInfo::buildDate(), BuildInfo::commit());
    NIBBLER_VERIFY(version.starts_with(std::string(APP_VERSION) + " (" + Machine::kArchitecture + ")"));
    NIBBLER_VERIFY(labelSaying(page, version) != nullptr);
    NIBBLER_VERIFY(labelSaying(page, Paths::toNative(Paths::executableDir())) != nullptr);
    NIBBLER_VERIFY(labelSaying(page, Paths::toNative(Paths::appData())) != nullptr);
    NIBBLER_VERIFY(labelSaying(page, AppUpdate::kRepositoryUrl) != nullptr);
    NIBBLER_VERIFY(button(page, "Release notes") != nullptr);
    NIBBLER_VERIFY(button(page, "Open on GitHub") != nullptr);
    // Nothing asked yet.
    NIBBLER_VERIFY(labelSaying(page, "Not checked since Nibbler started.") != nullptr);
    NIBBLER_VERIFY(!button(page, "Check for updates")->isHidden());
    NIBBLER_VERIFY(button(page, "Update")->isHidden());
    NIBBLER_VERIFY(button(page, "Cancel")->isHidden());
}

NIBBLER_TEST_CASE(aCheckFromHomeShowsTheAnswer)
{
    std::string latest;
    LoopbackHttpServer server([&latest](const LoopbackHttpServer::Request&) {
        LoopbackHttpServer::Reply reply;
        reply.contentType = "application/json";
        reply.body = latest;
        return reply;
    });
    Fixture home(&server);
    Widget* page = home.page.get();

    // A newer version: said with its day, and Update offered.
    latest = releaseJson(server, "v9.0.0");
    PushButton* check = button(page, "Check for updates");
    NIBBLER_VERIFY(check != nullptr);
    check->clicked.emit();
    NIBBLER_COMPARE(check->text(), std::string("Checking"));
    NIBBLER_VERIFY(!check->isEnabled());
    NIBBLER_VERIFY(waitFor([&] { return !home.updater->busy(); }));
    NIBBLER_VERIFY(labelSaying(page, "Version 9.0.0 is available, released 20 December 2026.") != nullptr);
    NIBBLER_VERIFY(check->isEnabled());
    NIBBLER_COMPARE(check->text(), std::string("Check for updates"));
    NIBBLER_VERIFY(!button(page, "Update")->isHidden());

    // The same version as this one: up to date, no Update.
    latest = releaseJson(server, "v0.1.0");
    check->clicked.emit();
    NIBBLER_VERIFY(waitFor([&] { return !home.updater->busy(); }));
    NIBBLER_VERIFY(labelSaying(page, "Nibbler is up to date.") != nullptr);
    NIBBLER_VERIFY(button(page, "Update")->isHidden());

    // GitHub's answer no release: why, in words.
    latest = "<html>";
    check->clicked.emit();
    NIBBLER_VERIFY(waitFor([&] { return !home.updater->busy(); }));
    NIBBLER_VERIFY(labelSaying(page, "Could not check for updates: GitHub's answer is not a release (not JSON).")
                   != nullptr);
}

NIBBLER_TEST_CASE(theCheckAtStartIsASettingOfItsOwn)
{
    Fixture home;
    std::vector<ToggleSwitch*> toggles;
    collect(home.page.get(), toggles);
    // The App card's, then the Setup card's: the server's start.
    NIBBLER_COMPARE(toggles.size(), size_t(2));
    home.page->show();
    NIBBLER_VERIFY(toggles[0]->isOn());
    const bool startOnLaunch = home.settings.server()->startOnLaunch();
    toggles[0]->setOn(false);
    NIBBLER_VERIFY(!home.settings.uiInterface()->checkUpdatesOnStart());
    NIBBLER_COMPARE(home.settings.server()->startOnLaunch(), startOnLaunch);
    toggles[1]->setOn(!startOnLaunch);
    NIBBLER_COMPARE(home.settings.server()->startOnLaunch(), !startOnLaunch);
    NIBBLER_VERIFY(!home.settings.uiInterface()->checkUpdatesOnStart());
}

NIBBLER_TEST_CASE(withoutAnUpdaterThereIsNoUpdateRow)
{
    Fixture home(nullptr, /*withUpdater=*/false, /*withUi=*/false);
    const std::vector<std::string> texts = labelTexts(home.page.get());
    NIBBLER_VERIFY(indexOf(texts, "App") >= 0);
    NIBBLER_VERIFY(indexOf(texts, "Version") >= 0);
    NIBBLER_COMPARE(indexOf(texts, "Updates"), ptrdiff_t(-1));
    NIBBLER_COMPARE(indexOf(texts, "Look for updates when Nibbler starts"), ptrdiff_t(-1));
    // The server's own update button is the only one left of that name.
    std::vector<PushButton*> buttons;
    collect(home.page.get(), buttons);
    NIBBLER_COMPARE(std::count_if(buttons.begin(), buttons.end(),
                                  [](const PushButton* b) { return b->text() == "Check for updates"; }),
                    ptrdiff_t(1));
    NIBBLER_VERIFY(button(home.page.get(), "Update") == nullptr);
}

NIBBLER_TEST_CASE(withoutAServerItLeadsToTheSetup)
{
    Fixture home;
    HomePage& page = *home.page;
    NIBBLER_VERIFY(!page.notice()->isHidden());
    NIBBLER_COMPARE(page.notice()->title(), "The server is not installed");
    int asked = 0;
    page.setupRequested.connect(&page, [&] { ++asked; });
    page.notice()->actionClicked.emit();
    NIBBLER_COMPARE(asked, 1);
    NIBBLER_COMPARE(page.versionLine(), "Not installed");
    NIBBLER_VERIFY(!page.serverButton()->isEnabled() && !page.loadButton()->isEnabled());
    NIBBLER_VERIFY(page.modelChoice()->isHidden());
}

NIBBLER_TEST_CASE(withoutAModelItLeadsToTheModels)
{
    Fixture home(nullptr, true, true, false, true);
    HomePage& page = *home.page;
    NIBBLER_COMPARE(page.notice()->title(), "No model yet");
    int asked = 0;
    page.modelsRequested.connect(&page, [&] { ++asked; });
    page.notice()->actionClicked.emit();
    NIBBLER_COMPARE(asked, 1);
    NIBBLER_COMPARE(page.modelLine(), "None yet.");
}

// The state and the button of each card's header, on one line, the button
// at the right edge however narrow the window is.
NIBBLER_TEST_CASE(aHeadersButtonStaysAtTheRight)
{
    Serving home;
    PushButton* toggle = home.page->serverButton();
    auto* header = dynamic_cast<CardPart*>(toggle->parentWidget());
    NIBBLER_VERIFY(header != nullptr);
    constexpr int kHeaderEdge = CardBuilder::kSide - 8 + ExpanderHeader::kChevronRoom;
    for (const int width : { 1000, 700, 520 }) {
        NIBBLER_DATA_ROW(std::to_string(width));
        home.page->setGeometry(Rect(0, 0, width, 2400));
        home.page->activateLayout();
        NIBBLER_COMPARE(toggle->geometry().width, toggle->sizeHint().width);
        NIBBLER_COMPARE(header->width() - toggle->geometry().x - toggle->geometry().width, kHeaderEdge);
    }
}

// Start, the model's state as the server says it, another model from the
// list, Unload, Stop.
NIBBLER_TEST_CASE(aModelIsLoadedAndAnotherOne)
{
    Serving home(400);
    HomePage& page = *home.page;
    NIBBLER_VERIFY(page.notice()->isHidden());
    NIBBLER_COMPARE(page.serverButton()->text(), "Start");
    NIBBLER_COMPARE(page.modelStatus(), "Not loaded");
    NIBBLER_COMPARE(page.loadButton()->text(), "Load");
    NIBBLER_COMPARE(page.modelChoice()->items().size(), 2u);
    NIBBLER_COMPARE(page.modelChoice()->currentIndex(), 0);

    page.serverButton()->clicked.emit();
    NIBBLER_COMPARE(page.serverButton()->text(), "Stop");
    std::string seen;
    NIBBLER_VERIFY(waitFor([&] {
        if (contains(page.modelStatus(), "Loading"))
            seen = page.modelStatus();
        return page.loadButton()->text() == "Unload";
    }));
    NIBBLER_COMPARE(page.modelStatus(), "First model \xC2\xB7 Loaded");
    NIBBLER_VERIFY(seen.empty() || contains(seen, "First model"));
    NIBBLER_VERIFY(waitFor([&] { return labelSaying(&page, DisplayText::cacheCounts(*home.controller->stats().cache)); }));

    page.modelChoice()->activated.emit(1);
    NIBBLER_VERIFY(home.loaded("second"));
    NIBBLER_VERIFY(waitFor([&] { return page.modelStatus() == "Second model \xC2\xB7 Loaded"; }));
    NIBBLER_COMPARE(page.modelChoice()->currentIndex(), 1);

    page.loadButton()->clicked.emit();
    NIBBLER_VERIFY(waitFor([&] { return page.modelStatus() == "Not loaded" && page.loadButton()->text() == "Load"; }));
    NIBBLER_VERIFY(home.controller->running());
    page.serverButton()->clicked.emit();
    NIBBLER_VERIFY(waitFor([&] { return page.serverButton()->text() == "Start"; }));
}

// Several at once: both are named, and the button is about the one chosen.
NIBBLER_TEST_CASE(modelsSideBySideAreBothNamed)
{
    Serving home;
    ServerSettings settings = home.controller->settings();
    settings.sideBySide = true;
    NIBBLER_VERIFY(home.controller->saveSettings(settings));
    HomePage& page = *home.page;
    NIBBLER_VERIFY(home.start() && home.loaded("first"));
    page.modelChoice()->activated.emit(1);
    NIBBLER_VERIFY(home.loaded("second"));
    NIBBLER_VERIFY(waitFor([&] { return page.modelStatus() == "First model, Second model \xC2\xB7 Loaded"; }));
    NIBBLER_COMPARE(page.modelChoice()->currentIndex(), 1);
    // The choice of one that is loaded shows it and loads nothing.
    page.modelChoice()->activated.emit(0);
    NIBBLER_COMPARE(page.modelChoice()->currentIndex(), 0);
    NIBBLER_COMPARE(home.controller->modelBusy(), "");
    page.loadButton()->clicked.emit();
    NIBBLER_VERIFY(waitFor([&] { return page.modelStatus() == "Second model \xC2\xB7 Loaded"; }));

    // Restarted, both come back.
    home.controller->load("first");
    NIBBLER_VERIFY(home.loaded("first"));
    home.controller->restart();
    NIBBLER_VERIFY(waitFor([&] { return !home.controller->running(); }));
    NIBBLER_VERIFY(home.loaded("first") && home.loaded("second"));
}

// What the server says about a model that does not load.
NIBBLER_TEST_CASE(aModelThatDoesNotLoadSaysWhy)
{
    Serving home;
    ServerSettings settings = home.controller->settings();
    settings.models[1].options["loadFail"] = "the weights are of another model";
    NIBBLER_VERIFY(home.controller->saveSettings(settings));
    HomePage& page = *home.page;
    page.modelChoice()->activated.emit(1);
    NIBBLER_VERIFY(waitFor([&] { return page.modelLine() == "Second model: The weights are of another model."; }));
    NIBBLER_VERIFY(waitFor([&] { return page.loadButton()->isEnabled(); }));
}

// A setting saved while the server runs waits for a restart, on the user's
// click.
NIBBLER_TEST_CASE(aRestartIsOffered)
{
    Serving home;
    HomePage& page = *home.page;
    NIBBLER_VERIFY(home.start() && home.loaded("first"));
    const int pid = home.controller->status().pid;
    ServerSettings settings = home.controller->settings();
    settings.models[0].options["context"] = "2048";
    NIBBLER_VERIFY(home.controller->saveSettings(settings));
    NIBBLER_COMPARE(page.notice()->title(), "Restart needed");
    page.notice()->actionClicked.emit();
    NIBBLER_VERIFY(waitFor([&] { return home.controller->running() && home.controller->status().pid != pid; }));
    NIBBLER_VERIFY(home.loaded("first"));
    NIBBLER_COMPARE(home.controller->model("first")->context, 2048);
    NIBBLER_VERIFY(waitFor([&] { return page.notice()->isHidden(); }));
}

NIBBLER_TEST_CASE(aServerThatStopsSaysWhy)
{
    Serving home;
    setSwitch("FAKE_NIBBLER_FAIL", "no GPU here");
    home.page->serverButton()->clicked.emit();
    NIBBLER_VERIFY(waitFor([&] { return home.page->notice()->title() == "Something went wrong"; }));
    NIBBLER_VERIFY(contains(home.page->notice()->message(), "no GPU here"));
    NIBBLER_COMPARE(home.page->notice()->action(), "Try again");
    clearSwitches();
    home.page->notice()->actionClicked.emit();
    NIBBLER_VERIFY(home.loaded("first"));
}

// No release of the server yet: said in the version's row, no more.
NIBBLER_TEST_CASE(aMissingReleaseIsShownCalmly)
{
    Serving home;
    HomePage& page = *home.page;
    NIBBLER_COMPARE(page.versionLine(), "1.0.0");
    NIBBLER_COMPARE(page.updateButton()->text(), "Check for updates");
    page.updateButton()->clicked.emit();
    NIBBLER_COMPARE(page.updateButton()->text(), "Checking");
    NIBBLER_VERIFY(waitFor([&] { return page.updateButton()->text() == "Check for updates"; }));
    std::cout << "   " << page.versionLine() << '\n';
    NIBBLER_VERIFY(page.versionLine().starts_with("1.0.0\n"));
    NIBBLER_VERIFY(page.notice()->isHidden());
}
