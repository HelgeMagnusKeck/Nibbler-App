#define NIBBLER_TEST_SUITE "TestServerController"
// Before anything that brings in windows.h: winsock2 has to come first.
#include "PageFixture.h"

#include "NibblerTest.h"

using namespace nibbler;
using namespace nibbler::test;
using Json = FakeInstallation::Json;
using Request = ServerController::ModelRequest;

// The application's hold on the server: what is installed, its settings and
// models, the jobs, the start and the stop, and the models' loading -- on a
// stand-in for the server and for the download hosts.

namespace {

std::string textOf(const std::string& path)
{
    std::string out;
    Paths::readFile(path, &out);
    return out;
}

// A kernel whose model is not there: its own files, a part it recommends,
// which is the option "side", and what goes with that.
void addThird(FakeInstallation& fake)
{
    const Json side { { "name", "side" }, { "title", "Side file" }, { "folder", "third-side" }, { "option", "side" },
                      { "file", "side.bin" }, { "files", Json::array({ FakeInstallation::file("side.bin") }) },
                      { "recommended", true }, { "with", { { "quick", true } } }, { "without", { { "plain", true } } } };
    Json its = Json::object();
    its["options"] = Json::array({ FakeInstallation::option("side", "side", "path", "", "a file beside it"),
                                   FakeInstallation::option("quick", "quick", "flag", "off", ""),
                                   FakeInstallation::option("plain", "plain", "flag", "off", "") });
    fake.addKernel("third", its, FakeInstallation::card("third", "Third model", { side }));
}

struct Fixture : ServerFixture
{
    explicit Fixture(bool models = true, bool program = true, int loadMs = 0)
        : ServerFixture(models, program, loadMs)
        , host(FakeInstallation::hosted)
    {
        controller->setModelBaseUrl(host.url(""));
        controller->modelInstallFinished.connect(controller.get(), [this](const ModelInstallResult& r) { result = r; });
        controller->serverInstallFinished.connect(controller.get(), [this](const PackageResult& r) { package = r; });
    }
    ModelInstallResult install(const Request& request)
    {
        result = {};
        if (!controller->installModel(request))
            result.error = "not begun";
        waitFor([this] { return !controller->installing(); });
        return result;
    }

    LoopbackHttpServer host;
    ModelInstallResult result;
    PackageResult package;
};

} // namespace

NIBBLER_INIT_TEST_CASE()
{
    MainThread::adopt();
    endChildrenWithThisRun();
    clearSwitches();
}

// ---- where ----

NIBBLER_TEST_CASE(aPickedFolderGetsAFolderOfItsOwn)
{
    TempDir dir;
    const std::string picked = ServerLayout::normalized(dir.path());
    const std::string inside = ServerController::installFolderFor(picked);
    NIBBLER_COMPARE(Paths::parentDir(inside), picked);
    // One that is it already, by its name or by what it holds, stays.
    NIBBLER_COMPARE(ServerController::installFolderFor(inside), inside);
    FakeInstallation fake;
    NIBBLER_COMPARE(ServerController::installFolderFor(fake.layout.root), ServerLayout::normalized(fake.layout.root));
    NIBBLER_COMPARE(ServerController::installFolderFor(""), std::string());
    // An earlier server's folder is updated, whatever its name.
    const std::string before = fake.dir.path() + "/of before";
    FakeInstallation::write(ServerLayout(before).exe(), "the server of before");
    FakeInstallation::write(before + "/settings.json", "{\"ctx\": 1}");
    NIBBLER_COMPARE(ServerController::installFolderFor(before), ServerLayout::normalized(before));
}

NIBBLER_TEST_CASE(anEmptyFolderHasNothingToStart)
{
    Fixture f(false, false);
    ServerController& c = *f.controller;
    NIBBLER_VERIFY(!c.installed().present);
    NIBBLER_VERIFY(!c.ready() && !c.canStart() && !c.canLoad() && !c.canToggle());
    c.start();
    c.load("anything");
    c.toggle();
    NIBBLER_VERIFY(c.status().state == ServerState::Stopped);
    NIBBLER_VERIFY(!c.installServer());
    NIBBLER_VERIFY(!c.installModel({ .kernel = "first" }));
}

NIBBLER_TEST_CASE(theFolderIsKeptAndNotChangedUnderTheServer)
{
    Fixture f;
    FakeInstallation other(false);
    NIBBLER_VERIFY(f.controller->setInstallFolder(other.layout.root));
    NIBBLER_COMPARE(f.settings.server()->folder(), other.layout.root);
    NIBBLER_VERIFY(!f.controller->installed().present);
    // The usual one is not written down, so that it follows the user.
    NIBBLER_VERIFY(f.controller->setInstallFolder(ServerLayout::defaultRoot()));
    NIBBLER_COMPARE(f.settings.server()->folder(), std::string());
    NIBBLER_VERIFY(f.controller->setInstallFolder(f.fake.layout.root));
    NIBBLER_VERIFY(waitFor([&] { return !f.controller->kernelsReading(); }));
    NIBBLER_VERIFY(f.start());
    NIBBLER_VERIFY(!f.controller->setInstallFolder(other.layout.root));
    NIBBLER_COMPARE(f.controller->installFolder(), f.fake.layout.root);
}

// ---- what is there ----

NIBBLER_TEST_CASE(theKernelsAndTheirModelsAreKnown)
{
    Fixture f;
    ServerController& c = *f.controller;
    NIBBLER_VERIFY(f.known && c.ready());
    NIBBLER_COMPARE(c.kernels().size(), 2u);
    NIBBLER_VERIFY(c.kernel("first") && c.kernel("first")->option("effort"));
    NIBBLER_VERIFY(!c.kernel("third"));
    NIBBLER_COMPARE(c.modelTitle("first"), std::string("First model"));
    // Two of one kind: each by its own name too.
    ServerSettings settings = c.settings();
    settings.models.push_back({ .name = "again", .dir = settings.models[0].dir, .kernel = "first" });
    NIBBLER_VERIFY(c.saveSettings(settings));
    NIBBLER_COMPARE(c.modelTitle("again"), std::string("First model (again)"));
    NIBBLER_COMPARE(c.modelTitle("unheard of"), std::string("unheard of"));
    // A kernel that comes later is read as it does.
    addThird(f.fake);
    c.reinspect();
    NIBBLER_VERIFY(waitFor([&] { return c.kernel("third") != nullptr; }));
    NIBBLER_VERIFY(c.card("third") != nullptr);
}

NIBBLER_TEST_CASE(whatEachModelTakesIsAskedOfTheServer)
{
    Fixture f;
    ServerController& c = *f.controller;
    NIBBLER_VERIFY(waitFor([&] { return c.plan("first") && c.plan("second"); }));
    const double before = c.plan("first")->device();
    NIBBLER_VERIFY(before > c.plan("second")->device());
    // Asked again with every change.
    ServerSettings settings = c.settings();
    settings.model("first")->options["context"] = "65536";
    NIBBLER_VERIFY(c.saveSettings(settings));
    NIBBLER_VERIFY(waitFor([&] { return c.plan("first") && c.plan("first")->device() > before; }));
}

NIBBLER_TEST_CASE(whatEachModelTakesIsAskedAgainWhenModelsComeAndGo)
{
    Fixture f;
    ServerController& c = *f.controller;
    NIBBLER_VERIFY(waitFor([&] { return c.plan("first") != nullptr; }));
    // Another answer each time, to tell the askings apart.
    double answer = 10;
    const auto next = [&] {
        FakeInstallation::write(f.fake.layout.kernelsDir() + "/first/fake.json",
                                Json({ { "fixedGib", ++answer }, { "poolGib", 0.0 } }).dump());
    };
    const auto asked = [&] {
        return waitFor([&] { return c.plan("first") && c.plan("first")->device() == answer * ServerMemory::kGiB; });
    };
    next();
    c.load("second");
    NIBBLER_VERIFY(f.loaded("second"));
    NIBBLER_VERIFY(asked());
    next();
    c.unload("second");
    NIBBLER_VERIFY(asked());
    next();
    c.load("second");
    NIBBLER_VERIFY(f.loaded("second"));
    NIBBLER_VERIFY(asked());
    next();
    c.stop();
    NIBBLER_VERIFY(asked());
}

// A server holds its models' memory until its process is gone: an answer from
// before that would call it taken by other programs, and stay.
NIBBLER_TEST_CASE(whatEachModelTakesIsAskedOnceTheServerHasEnded)
{
    Fixture f;
    ServerController& c = *f.controller;
    const auto takes = [&](double gib) {
        FakeInstallation::write(f.fake.layout.kernelsDir() + "/first/fake.json",
                                Json({ { "fixedGib", gib }, { "poolGib", 0.0 } }).dump());
    };
    const auto pass = [](int ms) { waitFor([] { return false; }, ms); };
    NIBBLER_VERIFY(waitFor([&] { return c.plan("first") != nullptr; }));
    setSwitch("FAKE_NIBBLER_STOP_MS", "4000");
    double answer = 10;
    for (const bool fromHere : { true, false }) {
        c.load("second");
        NIBBLER_VERIFY(f.loaded("second"));
        pass(500);
        takes(++answer);
        const int pid = c.status().pid;
        NIBBLER_VERIFY(pid != 0);
        if (fromHere) {
            c.stop();
        } else {
#ifdef _WIN32
            const HANDLE stop = OpenEventW(EVENT_MODIFY_STATE, FALSE,
                                           (L"Local\\nibbler-stop-" + std::to_wstring(pid)).c_str());
            NIBBLER_VERIFY(stop && SetEvent(stop));
            CloseHandle(stop);
#else
            NIBBLER_VERIFY(::kill(pid, SIGTERM) == 0);
#endif
            NIBBLER_VERIFY(waitFor([&] { return !c.stats().reachable; }));
        }
        pass(500);
        NIBBLER_VERIFY(c.serverActive());
        takes(++answer);
        NIBBLER_VERIFY(waitFor([&] { return !c.serverActive(); }));
        NIBBLER_VERIFY(waitFor([&] { return c.plan("first") && c.plan("first")->device() == answer * ServerMemory::kGiB; }));
    }
    clearSwitches();
}

NIBBLER_TEST_CASE(settingsThatCannotBeReadAreNotWrittenOver)
{
    Fixture f;
    ServerController& c = *f.controller;
    FakeInstallation::write(f.fake.layout.settingsFile(), "{ \"port\": ");
    c.reinspect();
    NIBBLER_VERIFY(!c.settingsError().empty());
    NIBBLER_VERIFY(!c.canStart());
    std::string error;
    NIBBLER_VERIFY(!c.saveSettings({}, &error));
    NIBBLER_VERIFY(contains(error, "settings.json"));
    NIBBLER_COMPARE(textOf(f.fake.layout.settingsFile()), std::string("{ \"port\": "));
}

// ---- a model's files ----

NIBBLER_TEST_CASE(aModelIsDownloadedAndEntered)
{
    Fixture f;
    addThird(f.fake);
    f.controller->reinspect();
    ServerController& c = *f.controller;
    const Request request { .kernel = "third", .parts = { "side" } };
    NIBBLER_COMPARE(c.placesFor(request).size(), 2u);
    NIBBLER_VERIFY(!c.inspectModel(request).complete());
    NIBBLER_VERIFY(f.install(request).ok);
    NIBBLER_COMPARE(f.result.downloaded, 3);
    NIBBLER_VERIFY(c.inspectModel(request).complete());
    const ModelEntry* entry = c.settings().model("third");
    NIBBLER_VERIFY(entry != nullptr);
    NIBBLER_COMPARE(entry->kernel, std::string("third"));
    NIBBLER_VERIFY(ServerLayout::same(entry->dir, f.fake.layout.modelsDir() + "/third-model"));
    // The part's own option names its file, and what goes with it is set.
    NIBBLER_COMPARE(entry->options.size(), 2u);
    NIBBLER_VERIFY(ServerLayout::same(entry->options.at("side"), f.fake.layout.modelsDir() + "/third-side/side.bin"));
    NIBBLER_COMPARE(entry->options.at("quick"), std::string("on"));
    NIBBLER_COMPARE(textOf(entry->options.at("side")), FakeInstallation::weights("side.bin"));
    // In the file too.
    NIBBLER_VERIFY(contains(textOf(f.fake.layout.settingsFile()), "third-model"));
}

NIBBLER_TEST_CASE(aPartIsAddedLater)
{
    Fixture f;
    addThird(f.fake);
    f.controller->reinspect();
    ServerController& c = *f.controller;
    // The user's folder, as it is.
    const std::string folder = f.fake.addModelFolder("third files");
    NIBBLER_VERIFY(f.install({ .kernel = "third", .folder = folder }).ok);
    NIBBLER_COMPARE(f.result.kept, 2);
    const auto options = [&]() -> const std::map<std::string, std::string>& { return c.settings().model("third")->options; };
    NIBBLER_COMPARE(c.settings().model("third")->dir, folder);
    NIBBLER_VERIFY((options() == std::map<std::string, std::string> { { "plain", "on" } }));
    // Its own choice stays through a check of the files.
    ServerSettings settings = c.settings();
    settings.model("third")->options["quick"] = "off";
    NIBBLER_VERIFY(c.saveSettings(settings));
    NIBBLER_VERIFY(f.install({ .kernel = "third", .model = "third" }).ok);
    NIBBLER_COMPARE(options().at("quick"), std::string("off"));
    NIBBLER_COMPARE(c.settings().models.size(), 3u);
    NIBBLER_VERIFY(f.install({ .kernel = "third", .model = "third", .parts = { "side" } }).ok);
    NIBBLER_COMPARE(options().at("quick"), std::string("on"));
    NIBBLER_VERIFY(!options().contains("plain"));
    NIBBLER_COMPARE(c.settings().models.size(), 3u);
}

NIBBLER_TEST_CASE(aUsersFileIsReplacedOnlyWithLeave)
{
    Fixture f;
    addThird(f.fake);
    f.controller->reinspect();
    const std::string folder = f.fake.addModelFolder("third files");
    FakeInstallation::write(folder + "/config.json", "another one");
    Request request { .kernel = "third", .folder = folder };
    NIBBLER_VERIFY(!f.install(request).ok);
    NIBBLER_COMPARE(f.result.differing.size(), 1u);
    NIBBLER_COMPARE(textOf(folder + "/config.json"), std::string("another one"));
    NIBBLER_VERIFY(!f.controller->settings().model("third"));
    request.mayReplace = true;
    NIBBLER_VERIFY(f.install(request).ok);
    NIBBLER_COMPARE(textOf(folder + "/config.json"), FakeInstallation::weights("config.json"));
    NIBBLER_VERIFY(f.controller->settings().model("third") != nullptr);
}

NIBBLER_TEST_CASE(aFolderIsTakenAsItIs)
{
    Fixture f;
    addThird(f.fake);
    f.controller->reinspect();
    ServerController& c = *f.controller;
    // One with a file of the model is it; another gets a folder in it.
    const std::string has = f.fake.addModelFolder("mine");
    NIBBLER_COMPARE(c.modelFolderFor(has, "third"), has);
    const std::string empty = ServerLayout::normalized(f.fake.dir.path() + "/empty");
    Paths::makePath(empty);
    NIBBLER_COMPARE(c.modelFolderFor(empty, "third"), empty + "/Third-model");
    // A part beside it is taken with it.
    FakeInstallation::write(f.fake.dir.path() + "/third-side/side.bin", FakeInstallation::weights("side.bin"));
    FakeInstallation::write(has + "/weights.bin", "of another size");
    std::string error;
    NIBBLER_VERIFY(c.addModel({ .kernel = "third", .folder = has }, &error));
    NIBBLER_COMPARE(error, std::string());
    const ModelEntry* entry = c.settings().model("third");
    NIBBLER_VERIFY(entry && entry->dir == has);
    NIBBLER_VERIFY(entry->options.contains("side"));
    NIBBLER_VERIFY(c.remove({ .kernel = "third", .model = "third" }));
    NIBBLER_VERIFY(!c.settings().model("third"));
    NIBBLER_VERIFY(Paths::isFile(has + "/config.json"));
}

NIBBLER_TEST_CASE(removingTheDefaultLeavesAnother)
{
    Fixture f;
    ServerSettings settings = f.controller->settings();
    settings.defaultModel = "second";
    NIBBLER_VERIFY(f.controller->saveSettings(settings));
    NIBBLER_VERIFY(f.controller->remove({ .kernel = "second", .model = "second" }));
    NIBBLER_COMPARE(f.controller->settings().defaultModel, std::string());
    NIBBLER_COMPARE(f.controller->settings().defaultName(), std::string("first"));
}

// ---- the server ----

NIBBLER_TEST_CASE(itStartsWithTheDefaultModel)
{
    Fixture f;
    ServerController& c = *f.controller;
    NIBBLER_VERIFY(!c.serving() && c.canToggle());
    c.toggle();
    NIBBLER_VERIFY(c.serving());
    NIBBLER_VERIFY(f.loaded("first"));
    NIBBLER_COMPARE(c.loadedTitles(), std::string("First model"));
    NIBBLER_COMPARE(c.endpoint().port, c.settings().port);
    NIBBLER_VERIFY(c.loadedModel("routes") != nullptr);
    NIBBLER_VERIFY(!c.loadedModel("pictures"));
    c.toggle();
    NIBBLER_VERIFY(waitFor([&] { return !c.serverActive(); }));
    NIBBLER_VERIFY(c.currentModel() == nullptr);
}

NIBBLER_TEST_CASE(aModelIsLoadedIntoAStoppedServer)
{
    Fixture f;
    ServerController& c = *f.controller;
    c.load("second");
    NIBBLER_VERIFY(f.loaded("second"));
    NIBBLER_COMPARE(c.loadedTitles(), std::string("Second model"));
    // Never the default one before it.
    NIBBLER_VERIFY(!contains(f.fake.logText(), "loaded first"));
    // The other takes its place.
    c.load("first");
    NIBBLER_COMPARE(c.modelBusy(), std::string("first"));
    NIBBLER_VERIFY(!c.canLoad());
    NIBBLER_VERIFY(f.loaded("first"));
    NIBBLER_COMPARE(c.loadedTitles(), std::string("First model"));
    c.unload("first");
    NIBBLER_VERIFY(waitFor([&] { return c.modelBusy().empty() && c.loadedModels().empty(); }));
    // Idle, the button loads again.
    NIBBLER_VERIFY(c.running() && !c.serving() && c.canToggle());
}

NIBBLER_TEST_CASE(severalModelsAreKeptThroughARestart)
{
    Fixture f;
    ServerController& c = *f.controller;
    ServerSettings settings = c.settings();
    settings.sideBySide = true;
    NIBBLER_VERIFY(c.saveSettings(settings));
    NIBBLER_VERIFY(f.start());
    NIBBLER_VERIFY(f.loaded("first"));
    c.load("second");
    NIBBLER_VERIFY(f.loaded("second"));
    NIBBLER_COMPARE(c.loadedModels().size(), 2u);
    NIBBLER_COMPARE(c.loadedTitles(), std::string("First model, Second model"));

    // Changed: the server is told on the user's word, and has both again.
    NIBBLER_VERIFY(!c.restartNeeded());
    settings.model("first")->options["effort"] = "high";
    NIBBLER_VERIFY(c.saveSettings(settings));
    NIBBLER_VERIFY(c.restartNeeded());
    const int before = c.status().pid;
    c.restart();
    NIBBLER_VERIFY(c.restarting());
    NIBBLER_VERIFY(waitFor([&] { return c.running() && c.status().pid != before; }));
    NIBBLER_VERIFY(!c.restartNeeded());
    NIBBLER_VERIFY(f.loaded("first"));
    NIBBLER_VERIFY(f.loaded("second"));
}

NIBBLER_TEST_CASE(aModelEnteredSinceTheStartIsLoaded)
{
    Fixture f;
    ServerController& c = *f.controller;
    NIBBLER_VERIFY(f.start());
    NIBBLER_VERIFY(f.loaded("first"));
    ServerSettings settings = c.settings();
    settings.models.push_back({ .name = "late", .dir = settings.models[1].dir, .kernel = "second" });
    NIBBLER_VERIFY(c.saveSettings(settings));
    NIBBLER_VERIFY(!c.model("late"));
    c.load("late");
    NIBBLER_VERIFY(f.loaded("late"));
}

NIBBLER_TEST_CASE(aFailureIsToldInTheServersWords)
{
    Fixture f;
    ServerController& c = *f.controller;
    ServerSettings settings = c.settings();
    std::filesystem::remove_all(Paths::toFsPath(settings.model("second")->dir));
    NIBBLER_VERIFY(f.start());
    NIBBLER_VERIFY(f.loaded("first"));
    c.load("second");
    NIBBLER_VERIFY(waitFor([&] { return c.modelBusy().empty() && !c.modelError("second").empty(); }));
    NIBBLER_VERIFY(c.anyModelError());
    // Forgotten with the next try.
    c.load("first");
    NIBBLER_COMPARE(c.modelError("first"), std::string());
}

NIBBLER_TEST_CASE(aRunningServerIsTakenOn)
{
    Fixture f;
    const int pid = f.fake.launchElsewhere();
    NIBBLER_VERIFY(pid > 0);
    NIBBLER_VERIFY(answersHealth(f.controller->settings().port));
    f.controller->refresh();
    NIBBLER_VERIFY(waitFor([&] { return f.controller->running(); }));
    NIBBLER_COMPARE(f.controller->status().pid, pid);
    NIBBLER_VERIFY(f.loaded("first"));
    // The application's end leaves it, another application takes it on.
    f.controller->shutdown();
    f.controller = std::make_unique<ServerController>(f.settings.server());
    NIBBLER_VERIFY(isAlive(pid));
    f.controller->refresh();
    NIBBLER_VERIFY(waitFor([&] { return f.controller->running(); }));
    NIBBLER_VERIFY(f.stop());
    NIBBLER_VERIFY(waitGone(pid, 10000));
}

// ---- the package ----

NIBBLER_TEST_CASE(thePackageIsInstalledFromAFile)
{
    Fixture f(false, false);
    ServerController& c = *f.controller;
    FakeInstallation source;
    source.addKernel("first", Json::object(), FakeInstallation::card("first", "First model"));
    const std::string file = source.package("1.2.0");
    NIBBLER_VERIFY(!file.empty());
    NIBBLER_VERIFY(c.installServer(file));
    NIBBLER_VERIFY(!c.installServer(file));
    NIBBLER_VERIFY(waitFor([&] { return !c.installing(); }));
    NIBBLER_COMPARE(f.package.error, std::string());
    NIBBLER_VERIFY(f.package.ok);
    NIBBLER_COMPARE(c.installed().version, std::string("1.2.0"));
    NIBBLER_VERIFY(waitFor([&] { return c.kernel("first") != nullptr; }));
    NIBBLER_VERIFY(!c.ready());
}

NIBBLER_TEST_CASE(anUpdateBringsTheModelsBack)
{
    Fixture f;
    ServerController& c = *f.controller;
    const std::string file = f.fake.package("1.1.0");
    c.load("second");
    NIBBLER_VERIFY(f.loaded("second"));
    const int before = c.status().pid;
    NIBBLER_VERIFY(c.installServer(file));
    NIBBLER_VERIFY(waitFor([&] { return !c.installing() && c.running() && c.status().pid != before; }));
    NIBBLER_COMPARE(f.package.error, std::string());
    NIBBLER_COMPARE(c.installed().version, std::string("1.1.0"));
    NIBBLER_COMPARE(c.settings().models.size(), 2u);
    NIBBLER_VERIFY(f.loaded("second"));
    NIBBLER_COMPARE(c.loadedTitles(), std::string("Second model"));
}

NIBBLER_TEST_CASE(noReleaseIsNoFailure)
{
    Fixture f;
    ServerController& c = *f.controller;
    c.fetchRelease();
    NIBBLER_VERIFY(c.releaseFetching());
    NIBBLER_VERIFY(waitFor([&] { return !c.releaseFetching(); }));
    NIBBLER_VERIFY(c.releaseChecked() && !c.release() && !c.updateAvailable());
    NIBBLER_VERIFY(!c.releaseError().empty());
}

// ---- earlier installations ----

NIBBLER_TEST_CASE(earlierModelsAreTakenOver)
{
    Fixture f(false);
    ServerController& c = *f.controller;
    f.fake.addKernel("nano5", Json::object(), FakeInstallation::card("nano5", "A model"));
    FakeInstallation::write(f.fake.layout.root + "/installer/earlier-settings.json", R"({
      "installations": [ { "kernel": "nano5", "title": "The old server", "windows": "Old", "linux": "Old",
        "modelDir": "modelDir", "options": {"ctx": "context"}, "values": {}, "zeroIsUnset": [], "negativeIsUnset": [],
        "onlyWith": {}, "with": {}, "switched": [], "disk": null } ],
      "host": {"port": "port"}, "name": "alias" })");
    const std::string model = f.fake.addModelFolder("kept files");
    const int port = freePort();
    FakeInstallation::write(f.fake.dir.path() + "/Old/settings.json",
                            Json { { "modelDir", model }, { "ctx", 8192 }, { "port", port }, { "odd", 1 } }.dump());
    c.reinspect();
    NIBBLER_VERIFY(c.earlierFound());
    NIBBLER_VERIFY(waitFor([&] { return !c.kernelsReading(); }));
    c.takeOverEarlier();
    NIBBLER_VERIFY(waitFor([&] { return !c.takingOver(); }));
    NIBBLER_VERIFY(!c.earlierFound() && c.ready());
    const ModelEntry& entry = c.settings().models.front();
    NIBBLER_COMPARE(entry.dir, model);
    NIBBLER_COMPARE(entry.options.at("context"), std::string("8192"));
    NIBBLER_COMPARE(c.settings().port, port);
    NIBBLER_COMPARE(c.earlierNotes().size(), 1u);
    NIBBLER_VERIFY(contains(c.earlierNotes().front(), "odd"));
    c.toggle();
    NIBBLER_VERIFY(f.loaded(entry.name));
}

