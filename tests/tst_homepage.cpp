#define NIBBLER_TEST_SUITE "TestHomePage"
// Before anything that brings in windows.h: winsock2 has to come first.
#include "LoopbackHttpServer.h"

#include "NibblerTest.h"
#include "TempDir.h"

#include "app/AppUpdater.h"
#include "app/BuildInfo.h"
#include "app/CardBuilder.h"
#include "app/DisplayText.h"
#include "app/HomePage.h"
#include "app/PageKit.h"
#include "app/ServerController.h"
#include "core/MainThread.h"
#include "core/settings/SettingsManager.h"
#include "core/utils/Paths.h"
#include "server/ServerProcess.h"
#include "ui/Application.h"
#include "widgets/InfoBar.h"
#include "widgets/Label.h"
#include "widgets/ProgressBar.h"
#include "widgets/PushButton.h"
#include "widgets/ToggleSwitch.h"

#include <algorithm>
#include <chrono>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using namespace nibbler;
using nibbler::test::LoopbackHttpServer;
using nibbler::test::TempDir;

// Home: no hero at the top, the info bar over the cards; the App card
// first -- the application's version and build, its update (checked from
// here, its state in words, Update once a newer version is out), the
// setting to check at the start, where the program and what it keeps are,
// its code -- then the Server card, whose header carries the server's
// state and the load button and fills as the model loads. GitHub is a
// loopback server; nothing is downloaded, installed or started.

namespace {

std::unique_ptr<Application> application;

template <typename T>
void collect(Widget* root, std::vector<T*>& found)
{
    for (Widget* child : root->children()) {
        if (auto* match = dynamic_cast<T*>(child))
            found.push_back(match);
        collect(child, found);
    }
}

// The labels under `root`, depth first: the page's order, top to bottom.
std::vector<std::string> labelTexts(Widget* root)
{
    std::vector<Label*> labels;
    collect(root, labels);
    std::vector<std::string> texts;
    for (const Label* label : labels)
        texts.push_back(label->text());
    return texts;
}

ptrdiff_t indexOf(const std::vector<std::string>& texts, const std::string& text)
{
    const auto it = std::find(texts.begin(), texts.end(), text);
    return it == texts.end() ? -1 : it - texts.begin();
}

PushButton* button(Widget* root, const std::string& text)
{
    std::vector<PushButton*> buttons;
    collect(root, buttons);
    for (PushButton* b : buttons)
        if (b->text() == text)
            return b;
    return nullptr;
}

Label* labelSaying(Widget* root, const std::string& text)
{
    std::vector<Label*> labels;
    collect(root, labels);
    for (Label* label : labels)
        if (label->text() == text)
            return label;
    return nullptr;
}

bool waitFor(const std::function<bool()>& done, int seconds = 20)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(seconds);
    while (!done()) {
        if (std::chrono::steady_clock::now() > deadline)
            return false;
        MainThread::drain();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return true;
}

// A Home with its settings, server and updater, the latest release from
// `server` at /latest.
struct Fixture {
    TempDir dir { "nibbler-home" };
    std::unique_ptr<SettingsManager> settings;
    std::unique_ptr<ServerController> controller;
    std::unique_ptr<AppUpdater> updater;
    std::unique_ptr<HomePage> page;

    explicit Fixture(const LoopbackHttpServer* server, bool withUpdater = true, bool withUi = true)
    {
        settings = std::make_unique<SettingsManager>(dir.path() + "/settings.db");
        settings->server()->setInstallFolder(dir.path() + "/Nibbler");
        controller = std::make_unique<ServerController>(settings->server());
        if (withUpdater) {
            AppUpdater::Config config;
            config.latestUrl = server ? server->url("/latest") : std::string("http://127.0.0.1:1/latest");
            config.currentVersion = "0.1.0";
            config.folder = dir.path() + "/update";
            config.launch = [](const std::string&, const std::string&) {
                AppUpdater::Launch launch;
                launch.error = "no launcher in this test";
                return launch;
            };
            updater = std::make_unique<AppUpdater>(config);
        }
        page = std::make_unique<HomePage>(controller.get(), settings->server(), updater.get(),
                                          withUi ? settings->uiInterface() : nullptr);
    }
    ~Fixture()
    {
        page.reset();
        updater.reset();
    }
};

std::string releaseJson(const LoopbackHttpServer& server, const std::string& tag)
{
    return "{\"tag_name\":\"" + tag
           + "\",\"html_url\":\"https://github.com/HelgeMagnusKeck/Nibbler-App/releases/tag/" + tag
           + "\",\"published_at\":\"2026-12-20T10:00:00Z\",\"assets\":[{\"name\":\"Nibbler-"
           + tag.substr(1) + ".0-arm64.exe\",\"size\":10,\"browser_download_url\":\""
           + server.url("/installer.exe") + "\",\"digest\":\"sha256:" + std::string(64, 'a') + "\"}]}";
}

} // namespace

NIBBLER_INIT_TEST_CASE()
{
    MainThread::adopt();
    application = std::make_unique<Application>("Nibbler test", Size(1000, 800));
}

NIBBLER_CLEANUP_TEST_CASE()
{
    application.reset();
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
    for (const char* name : { "Version", "Updates", "Check for updates when Nibbler starts", "Location",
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
    NIBBLER_VERIFY(version.starts_with(std::string(APP_VERSION) + " (arm64)"));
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
    Fixture home(nullptr);
    std::vector<ToggleSwitch*> toggles;
    collect(home.page.get(), toggles);
    // The App card's comes first, the Setup card's (load the model at
    // start) after it.
    NIBBLER_COMPARE(toggles.size(), size_t(2));
    home.page->show();
    NIBBLER_VERIFY(toggles[0]->isOn());
    const bool loadOnStart = home.settings->server()->startOnLaunch();
    toggles[0]->setOn(false);
    NIBBLER_VERIFY(!home.settings->uiInterface()->checkUpdatesOnStart());
    NIBBLER_COMPARE(home.settings->server()->startOnLaunch(), loadOnStart);
    toggles[0]->setOn(true);
    NIBBLER_VERIFY(home.settings->uiInterface()->checkUpdatesOnStart());
}

NIBBLER_TEST_CASE(withoutAnUpdaterThereIsNoUpdateRow)
{
    Fixture home(nullptr, /*withUpdater=*/false, /*withUi=*/false);
    const std::vector<std::string> texts = labelTexts(home.page.get());
    NIBBLER_VERIFY(indexOf(texts, "App") >= 0);
    NIBBLER_VERIFY(indexOf(texts, "Version") >= 0);
    NIBBLER_COMPARE(indexOf(texts, "Updates"), ptrdiff_t(-1));
    NIBBLER_COMPARE(indexOf(texts, "Check for updates when Nibbler starts"), ptrdiff_t(-1));
    // The server's own update button is the only one left of that name.
    std::vector<PushButton*> buttons;
    collect(home.page.get(), buttons);
    NIBBLER_COMPARE(std::count_if(buttons.begin(), buttons.end(),
                                  [](const PushButton* b) { return b->text() == "Check for updates"; }),
                    ptrdiff_t(1));
    NIBBLER_VERIFY(button(home.page.get(), "Update") == nullptr);
}

namespace {

// The Server card's header: the part that holds the "Server" title.
CardPart* serverHeader(Widget* page)
{
    std::vector<Label*> labels;
    collect(page, labels);
    for (Label* label : labels)
        if (label->text() == "Server")
            if (auto* part = dynamic_cast<CardPart*>(label->parentWidget()))
                return part;
    return nullptr;
}

ServerStatus starting(double progress)
{
    ServerStatus status;
    status.state = ServerState::Starting;
    status.phase = progress >= 0 ? "Loading the model" : "Starting the server";
    status.loadProgress = progress;
    return status;
}

// Where a widget ends at the right, in its parent.
int endOf(const Widget* widget)
{
    return widget->geometry().x + widget->geometry().width;
}

// Lays the page out at `width`, as a window that wide would.
void layOut(HomePage& page, int width)
{
    page.setGeometry(Rect(0, 0, width, 2400));
    page.activateLayout();
}

} // namespace

NIBBLER_TEST_CASE(noHeroAtTheTopAndTheInfoBarOverTheCards)
{
    Fixture home(nullptr);
    Widget* page = home.page.get();
    // Neither the mark, nor the name under it, nor a progress bar.
    std::vector<AppMark*> marks;
    collect(page, marks);
    NIBBLER_COMPARE(marks.size(), size_t(0));
    NIBBLER_COMPARE(indexOf(labelTexts(page), "Nibbler"), ptrdiff_t(-1));
    std::vector<ProgressBar*> bars;
    collect(page, bars);
    NIBBLER_COMPARE(bars.size(), size_t(0));
    // The info bar stays, above the cards: with no server installed it
    // asks for the repair.
    std::vector<InfoBar*> infos;
    collect(page, infos);
    NIBBLER_COMPARE(infos.size(), size_t(1));
    NIBBLER_VERIFY(!infos.front()->isHidden());
    NIBBLER_COMPARE(infos.front()->action(), std::string("Repair"));
    std::vector<Widget*> all;
    collect(page, all);
    const auto at = [&all](const Widget* w) { return std::find(all.begin(), all.end(), w) - all.begin(); };
    NIBBLER_VERIFY(at(infos.front()) < at(labelSaying(page, "App")));
}

NIBBLER_TEST_CASE(theServerHeaderHoldsTheStateAndTheLoadButton)
{
    Fixture home(nullptr);
    Widget* page = home.page.get();
    CardPart* header = serverHeader(page);
    NIBBLER_VERIFY(header != nullptr);
    // The title, the state after it, the button at the right: in that
    // order, and nothing else.
    const std::vector<Widget*> children = header->children();
    NIBBLER_COMPARE(children.size(), size_t(3));
    auto* title = dynamic_cast<Label*>(children[0]);
    auto* status = dynamic_cast<Label*>(children[1]);
    auto* toggle = dynamic_cast<PushButton*>(children[2]);
    NIBBLER_VERIFY(title && status && toggle);
    NIBBLER_COMPARE(title->text(), std::string("Server"));
    NIBBLER_COMPARE(status->text(),
                    DisplayText::statusLine(home.controller->status(), home.controller->servingPort()));
    NIBBLER_COMPARE(status->textRole(), TextRole::Secondary);
    NIBBLER_VERIFY(!status->wordWrap());
    NIBBLER_COMPARE(toggle->text(), std::string("Load the model"));
    NIBBLER_COMPARE(toggle->kind(), PushButton::Kind::Accent);
    // Nothing installed: nothing to load.
    NIBBLER_VERIFY(!toggle->isEnabled());

    // Laid out: the title and the state on one line, the button at the
    // right edge, all three centred on it.
    layOut(*home.page, 1000);
    NIBBLER_VERIFY(header->width() > 0);
    NIBBLER_VERIFY(status->geometry().x >= endOf(title));
    NIBBLER_VERIFY(toggle->geometry().x >= endOf(status));
    NIBBLER_COMPARE(header->width() - endOf(toggle), CardBuilder::kSide);
    const auto middle = [](const Widget* w) { return w->geometry().y + w->geometry().height / 2; };
    NIBBLER_VERIFY(std::abs(middle(title) - middle(toggle)) <= 1);
    NIBBLER_VERIFY(std::abs(middle(status) - middle(toggle)) <= 1);
    // The state on the title's baseline: its text at the bottom of a box
    // that ends 2 px above the title's, as the benchmark headers' figures.
    const auto bottom = [](const Widget* w) { return w->geometry().y + w->geometry().height; };
    NIBBLER_COMPARE(bottom(title) - bottom(status), 2);
    NIBBLER_VERIFY((status->alignment() & AlignBottom) != 0);
}

NIBBLER_TEST_CASE(theHeaderFillsAsTheModelLoads)
{
    Fixture home(nullptr);
    layOut(*home.page, 1000);
    CardPart* header = serverHeader(home.page.get());
    NIBBLER_VERIFY(header != nullptr);
    NIBBLER_COMPARE(header->progress(), -1.0);
    PushButton* toggle = button(home.page.get(), "Load the model");
    NIBBLER_VERIFY(toggle != nullptr);

    // A start that knows how far it is: the fill follows it, and the
    // button unloads.
    for (const double progress : { 0.1, 0.45, 0.9 }) {
        NIBBLER_DATA_ROW(std::to_string(progress));
        home.controller->statusChanged.emit(starting(progress));
        NIBBLER_COMPARE(header->progress(), progress);
        NIBBLER_COMPARE(toggle->text(), std::string("Unload the model"));
        NIBBLER_VERIFY(labelSaying(home.page.get(), DisplayText::statusLine(starting(progress), 8085)));
    }
    // One that cannot say yet, a stop, running, stopped, failed: no fill.
    ServerStatus stopping;
    stopping.state = ServerState::Stopping;
    stopping.phase = "Stopping";
    ServerStatus running;
    running.state = ServerState::Running;
    ServerStatus failed;
    failed.state = ServerState::Failed;
    failed.error = "The server stopped.";
    for (const ServerStatus& status : { starting(-1.0), stopping, running, ServerStatus(), failed }) {
        NIBBLER_DATA_ROW(DisplayText::statusTitle(status));
        home.controller->statusChanged.emit(starting(0.5));
        home.controller->statusChanged.emit(status);
        NIBBLER_COMPARE(header->progress(), -1.0);
    }
}

NIBBLER_TEST_CASE(aLongStateDoesNotPushTheButtonOff)
{
    Fixture home(nullptr);
    CardPart* header = serverHeader(home.page.get());
    NIBBLER_VERIFY(header != nullptr);
    ServerStatus failed;
    failed.state = ServerState::Failed;
    failed.error = "The server could not be started: the NVIDIA driver is older than the one it needs, "
                   "and its log says a great deal more than fits on one line of any window";
    home.controller->statusChanged.emit(failed);
    const std::vector<Widget*> children = header->children();
    auto* status = dynamic_cast<Label*>(children[1]);
    auto* toggle = dynamic_cast<PushButton*>(children[2]);
    NIBBLER_VERIFY(status && toggle);
    for (const int width : { 1000, 700, 520 }) {
        NIBBLER_DATA_ROW(std::to_string(width));
        layOut(*home.page, width);
        // The button whole, at the right edge; the state cut short on one
        // line before it.
        NIBBLER_COMPARE(toggle->geometry().width, toggle->sizeHint().width);
        NIBBLER_COMPARE(header->width() - endOf(toggle), CardBuilder::kSide);
        NIBBLER_VERIFY(endOf(status) <= toggle->geometry().x);
        NIBBLER_VERIFY(status->geometry().width < status->sizeHint().width);
        NIBBLER_COMPARE(status->visibleLines().size(), size_t(1));
        // The title is never the one cut short.
        auto* title = dynamic_cast<Label*>(children[0]);
        NIBBLER_COMPARE(title->geometry().width, title->sizeHint().width);
    }
}
