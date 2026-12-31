#define NIBBLER_TEST_SUITE "TestControllerKernels"
// Before anything that brings in windows.h: winsock2 has to come first.
#include "FakeKernelList.h"
#include "PageFixture.h"

#include "NibblerTest.h"

using namespace nibbler;
using namespace nibbler::test;
using Json = FakeInstallation::Json;
using Request = ServerController::ModelRequest;

// The kernels of the list in the application's hold on the server: which
// are offered, installed with a model, updated, and removed again.

namespace {

Json version(const std::string& number, int api = 1)
{
    return { { "version", number }, { "interface", api } };
}

Json cardOf(const std::string& name, const std::vector<std::string>& gpus = {})
{
    Json card = FakeInstallation::card(name, "Model " + name);
    if (!gpus.empty())
        card["gpus"] = gpus;
    return card;
}

// Large enough to see it come.
void enlarge(PackedFiles& files)
{
    std::mt19937 generator(7);
    std::string bytes(2u << 20, '\0');
    for (char& c : bytes)
        c = static_cast<char>(generator() & 0xff);
    files["NOTICES.md"] = bytes;
}

struct Fixture : ServerFixture
{
    explicit Fixture(bool models = true, bool facts = true)
        : ServerFixture(models)
        , host(FakeInstallation::hosted)
    {
        controller->setModelBaseUrl(host.url(""));
        controller->setKernelListSource(online.source());
        controller->modelInstallFinished.connect(controller.get(), [this](const ModelInstallResult& r) { result = r; });
        if (facts)
            controller->setPcFacts(passingPc());
    }
    // The list read (again), and what is installed too.
    bool read()
    {
        controller->reinspect();
        controller->refreshKernelList(true);
        return waitFor([this] { return !controller->kernelListReading() && !controller->kernelsReading(); });
    }
    bool idle()
    {
        return waitFor([this] { return !controller->installing() && !controller->kernelsReading(); });
    }
    ModelInstallResult install(const Request& request)
    {
        result = {};
        if (!controller->installModel(request))
            result.error = "not begun";
        idle();
        return result;
    }
    std::vector<std::string> offered() const
    {
        std::vector<std::string> names;
        for (const ModelCard* card : controller->offers())
            names.push_back(card->kernel);
        return names;
    }

    FakeKernelList online;
    LoopbackHttpServer host;
    ModelInstallResult result;
};

using Names = std::vector<std::string>;

} // namespace

NIBBLER_INIT_TEST_CASE()
{
    MainThread::adopt();
    endChildrenWithThisRun();
    clearSwitches();
}

NIBBLER_CLEANUP()
{
    Kernels::setPlatform({});
}

NIBBLER_TEST_CASE(whatRunsHereIsOffered)
{
    Fixture f(true, false);
    f.online.add("fits", version("1.0.0"), cardOf("fits", { "nvidia:12.1", "nvidia:8.9" }));
    f.online.add("any", version("1.0.0"), cardOf("any"));
    f.online.add("othergpu", version("1.0.0"), cardOf("othergpu", { "nvidia:8.9" }));
    f.online.add("amds", version("1.0.0"), cardOf("amds", { "amd:gfx1151" }));
    f.online.add("newserver", version("1.0.0", 2), cardOf("newserver"));
    f.online.add("first", version("1.0.0"), cardOf("first"));
    Kernels::setPlatform("amiga-68k");
    f.online.add("otherpc", version("1.0.0"), cardOf("otherpc"));
    Kernels::setPlatform({});
    // Not before the list came, nor before the GPU is known.
    NIBBLER_VERIFY(f.offered().empty());
    NIBBLER_VERIFY(f.read());
    NIBBLER_VERIFY(f.offered().empty());
    f.controller->setPcFacts(passingPc());
    NIBBLER_VERIFY((f.offered() == Names { "any", "fits" }));
    NIBBLER_COMPARE(f.controller->card("fits")->title, std::string("Model fits"));
    PcFacts none = passingPc();
    none.gpus.clear();
    f.controller->setPcFacts(none);
    NIBBLER_VERIFY((f.offered() == Names { "any" }));
    // AMD's GPU alone, one of an unknown architecture, and beside NVIDIA's.
    none.gpus = { { Gpus::kAmd, "gfx1151", "AMD Radeon", "", 0 } };
    f.controller->setPcFacts(none);
    NIBBLER_VERIFY((f.offered() == Names { "amds", "any" }));
    none.gpus.front().architecture.clear();
    f.controller->setPcFacts(none);
    NIBBLER_VERIFY((f.offered() == Names { "amds", "any" }));
    none.gpus.insert(none.gpus.begin(), { Gpus::kNvidia, "", "NVIDIA GeForce", "", 0 });
    none.gpus.back().architecture = "gfx1103";
    f.controller->setPcFacts(none);
    NIBBLER_VERIFY((f.offered() == Names { "any", "fits", "othergpu" }));
    PcFacts two = passingPc();
    two.gpus.push_back({ Gpus::kAmd, "gfx1151", "AMD Radeon", "", 512 });
    two.memory.unified = false;
    f.controller->setPcFacts(two);
    NIBBLER_VERIFY((f.offered() == Names { "amds", "any", "fits" }));
    NIBBLER_COMPARE(f.controller->memoryFor("amds").gpuBytes, 0.5 * ServerMemory::kGiB);
    NIBBLER_COMPARE(f.controller->memoryFor("fits").gpuBytes, two.memory.gpuBytes);
    // Not asked for on every visit.
    const int read = f.online.timesRead();
    f.controller->refreshKernelList();
    NIBBLER_VERIFY(!f.controller->kernelListReading());
    NIBBLER_COMPARE(f.online.timesRead(), read);
}

NIBBLER_TEST_CASE(aModelComesWithItsKernel)
{
    Fixture f;
    ServerController& c = *f.controller;
    f.online.add("extra", version("1.0.0"), cardOf("extra"), enlarge);
    NIBBLER_VERIFY(f.read());
    NIBBLER_VERIFY(f.start());
    NIBBLER_VERIFY(f.loaded("first"));
    const int before = c.status().pid;
    std::vector<ModelInstallProgress> seen;
    c.modelInstallProgress.connect(&c, [&seen](const ModelInstallProgress& p) { seen.push_back(p); });
    NIBBLER_VERIFY(c.installModel({ .kernel = "extra" }));
    // One job at a time.
    NIBBLER_VERIFY(c.modelInstallRunning() && !c.installModel({ .kernel = "first" }) && !c.installKernel("extra"));
    NIBBLER_VERIFY(f.idle());
    NIBBLER_COMPARE(f.result.error, std::string());
    NIBBLER_VERIFY(f.result.ok);
    NIBBLER_COMPARE(f.fake.kernelText("extra"), std::string("a stand-in's kernel 1.0.0"));
    NIBBLER_VERIFY(c.settings().model("extra") != nullptr);
    NIBBLER_VERIFY(f.offered().empty());

    // One progress over all of it, that never goes back.
    NIBBLER_COMPARE(seen.front().file, std::string("The kernel"));
    NIBBLER_COMPARE(seen.front().fileCount, 3);
    NIBBLER_COMPARE(seen.back().bytesDone, seen.back().bytesTotal);
    NIBBLER_VERIFY(seen.back().bytesTotal > (2 << 20));
    for (size_t i = 1; i < seen.size(); ++i)
        NIBBLER_VERIFY(seen[i].bytesDone >= seen[i - 1].bytesDone && seen[i].fileIndex >= (seen[i].fileIndex ? seen[i - 1].fileIndex : 0));

    // The server is back with its model, and takes the new one.
    NIBBLER_VERIFY(waitFor([&] { return c.running() && c.status().pid != before; }));
    NIBBLER_VERIFY(f.loaded("first"));
    c.load("extra");
    NIBBLER_VERIFY(f.loaded("extra"));
}

// A model for AMD's GPUs in files of several repositories, with a part
// beside it that an option names by its file: each comes from its own, and
// a PC without such a GPU is not offered it.
NIBBLER_TEST_CASE(aModelOfSeveralRepositories)
{
    Fixture f(false);
    ServerController& c = *f.controller;
    const auto file = [](const char* name, const char* repo) {
        Json its = FakeInstallation::file(name);
        its["repo"] = repo;
        return its;
    };
    Json card = cardOf("radeon", { "amd:gfx1030" });
    card["platforms"] = { Kernels::platform() };
    card["parts"] = Json::array({ { { "name", "model" }, { "title", "Model" }, { "folder", "radeon-model" }, { "required", true },
                                    { "files", { file("one.gguf", "example/one"), file("two.gguf", "example/two") } } },
                                  { { "name", "pictures" }, { "title", "Pictures" }, { "folder", "radeon-model" },
                                    { "recommended", true }, { "option", "picturesFile" }, { "file", "eyes.gguf" },
                                    { "files", Json::array({ file("eyes.gguf", "example/two") }) } } });
    Json its = version("0.1.0");
    its["options"] = Json::array({ FakeInstallation::option("pictures-file", "picturesFile", "path", "", "the encoder's file") });
    f.online.add("radeon", its, card);
    LoopbackHttpServer repositories([](const LoopbackHttpServer::Request& request) {
        LoopbackHttpServer::Reply reply;
        reply.status = 404;
        for (const char* at : { "/example/one/resolve/abc/one.gguf", "/example/two/resolve/abc/two.gguf", "/example/two/resolve/abc/eyes.gguf" })
            if (request.path == at) {
                reply.status = 200;
                reply.body = FakeInstallation::weights(Paths::fileName(at));
            }
        return reply;
    });
    c.setModelBaseUrl(repositories.url(""));
    NIBBLER_VERIFY(f.read());
    NIBBLER_VERIFY(f.offered().empty());
    PcFacts facts = passingPc();
    facts.gpus = { { Gpus::kAmd, "gfx1030", "AMD Radeon", "", 16368 } };
    facts.memory.unified = false;
    facts.memory.gpuBytes = 0;
    c.setPcFacts(facts);
    NIBBLER_VERIFY((f.offered() == Names { "radeon" }));
    NIBBLER_COMPARE(PcCheck::objection(*c.card("radeon"), facts), std::string());
    NIBBLER_COMPARE(f.install({ .kernel = "radeon", .parts = { "pictures" } }).error, std::string());
    const ModelEntry* entry = c.settings().model("radeon");
    NIBBLER_VERIFY(entry != nullptr);
    for (const char* name : { "one.gguf", "two.gguf", "eyes.gguf" })
        NIBBLER_VERIFY(Paths::isFile(entry->dir + "/" + name));
    NIBBLER_COMPARE(entry->options.at("picturesFile"), entry->dir + "/eyes.gguf");
}

NIBBLER_TEST_CASE(aKernelThatIsNotRightChangesNothing)
{
    Fixture f;
    ServerController& c = *f.controller;
    f.online.add("extra", version("1.0.0"), cardOf("extra"), [](PackedFiles& files) { files.erase("fake.json"); });
    f.online.add("slow", version("1.0.0"), cardOf("slow"), enlarge);
    NIBBLER_VERIFY(f.read());
    NIBBLER_VERIFY(f.start());
    const int before = c.status().pid;
    NIBBLER_VERIFY(contains(f.install({ .kernel = "extra" }).error, "could not load the kernel"));
    NIBBLER_VERIFY(!f.result.cancelled && !c.settings().model("extra") && !c.installedKernel("extra"));

    f.online.setDelay(50);
    NIBBLER_VERIFY(c.installModel({ .kernel = "slow" }));
    NIBBLER_VERIFY(waitFor([&] { return c.modelInstallState().bytesDone > 0; }));
    c.cancelModelInstall();
    NIBBLER_VERIFY(f.idle());
    NIBBLER_VERIFY(f.result.cancelled && !c.installedKernel("slow"));
    // The server was not disturbed for either.
    NIBBLER_VERIFY(c.running());
    NIBBLER_COMPARE(c.status().pid, before);
}

NIBBLER_TEST_CASE(aFolderIsUsedAsItIsOnceItsKernelIsThere)
{
    Fixture f;
    f.online.add("extra", version("1.0.0"), cardOf("extra"));
    NIBBLER_VERIFY(f.read());
    const std::string folder = f.fake.addModelFolder("mine");
    FakeInstallation::write(folder + "/config.json", "another one");
    NIBBLER_VERIFY(f.install({ .kernel = "extra", .folder = folder, .asItIs = true }).ok);
    NIBBLER_COMPARE(f.controller->settings().model("extra")->dir, folder);
}

NIBBLER_TEST_CASE(aKernelIsUpdatedAlone)
{
    Fixture f;
    ServerController& c = *f.controller;
    f.online.add("first", version("1.0.0"), cardOf("first"));
    f.online.add("second", version("1.1.0"), cardOf("second"));
    NIBBLER_VERIFY(f.read());
    NIBBLER_COMPARE(c.kernelUpdate("first"), std::string());
    NIBBLER_VERIFY(!c.installKernel("first"));
    NIBBLER_COMPARE(c.kernelUpdate("second"), std::string("1.1.0"));
    c.load("second");
    NIBBLER_VERIFY(f.loaded("second"));
    const int before = c.status().pid;
    NIBBLER_VERIFY(c.installKernel("second"));
    NIBBLER_COMPARE(c.kernelInstalling(), std::string("second"));
    NIBBLER_VERIFY(f.idle());
    NIBBLER_COMPARE(c.kernelError("second"), std::string());
    NIBBLER_COMPARE(c.kernelUpdate("second"), std::string());
    NIBBLER_COMPARE(c.installedKernel("second")->version, std::string("1.1.0"));
    NIBBLER_VERIFY(waitFor([&] { return c.running() && c.status().pid != before; }));
    NIBBLER_VERIFY(f.loaded("second"));

    // One that fails says so, and what was there stays.
    f.online.add("second", version("1.2.0"), cardOf("second"), [](PackedFiles& files) { files.erase("model.json"); });
    NIBBLER_VERIFY(f.read());
    NIBBLER_VERIFY(c.installKernel("second"));
    NIBBLER_VERIFY(f.idle());
    NIBBLER_VERIFY(contains(c.kernelError("second"), "model.json"));
    NIBBLER_COMPARE(c.installedKernel("second")->version, std::string("1.1.0"));
    NIBBLER_VERIFY(c.running());
}

NIBBLER_TEST_CASE(theServersUpdateLeavesWhatDoesNotFit)
{
    Fixture f;
    ServerController& c = *f.controller;
    f.fake.addKernel("extra", version("1.0.0"), cardOf("extra"), false);
    f.online.add("extra", version("1.0.0"), cardOf("extra"));
    NIBBLER_VERIFY(f.read());
    NIBBLER_VERIFY(c.kernelFits("extra") && c.kernelFits("first"));
    NIBBLER_VERIFY(c.installServer(f.fake.package("2.0.0", 2)));
    NIBBLER_VERIFY(f.idle());
    NIBBLER_COMPARE(c.installed().api, 2);
    NIBBLER_VERIFY(c.installedKernel("extra") && !c.kernelFits("extra"));
    NIBBLER_COMPARE(c.kernelUpdate("extra"), std::string());
    // Later there is one.
    f.online.add("extra", version("1.1.0", 2), cardOf("extra"));
    NIBBLER_VERIFY(f.read());
    NIBBLER_COMPARE(c.kernelUpdate("extra"), std::string("1.1.0"));
    NIBBLER_VERIFY(c.installKernel("extra"));
    NIBBLER_VERIFY(f.idle());
    NIBBLER_VERIFY(c.kernelFits("extra"));
}

NIBBLER_TEST_CASE(aModelIsRemovedWithItsKernelAndFiles)
{
    Fixture f;
    ServerController& c = *f.controller;
    f.online.add("extra", version("1.0.0"), cardOf("extra"));
    NIBBLER_VERIFY(f.read());
    NIBBLER_VERIFY(f.install({ .kernel = "extra" }).ok);
    ServerSettings settings = c.settings();
    settings.defaultModel = "extra";
    NIBBLER_VERIFY(c.saveSettings(settings));
    const std::string files = f.fake.layout.modelsDir() + "/extra-model";
    FakeInstallation::write(files + "/notes.txt", "the user's");
    NIBBLER_VERIFY(f.start());
    NIBBLER_VERIFY(f.loaded("extra"));
    const int before = c.status().pid;

    // The kernel goes, the files stay; the server goes on with the rest.
    const ServerController::Removal removal { .kernel = "extra", .model = "extra" };
    NIBBLER_VERIFY(c.removesKernel(removal));
    NIBBLER_COMPARE(c.ownFiles(removal).size(), 1u);
    NIBBLER_VERIFY(c.remove(removal));
    NIBBLER_VERIFY(f.idle());
    NIBBLER_VERIFY(!c.settings().model("extra") && !c.installedKernel("extra"));
    NIBBLER_VERIFY(!Paths::isDir(f.fake.layout.kernelsDir() + "/extra"));
    NIBBLER_COMPARE(c.settings().defaultName(), std::string("first"));
    NIBBLER_VERIFY(Paths::isFile(files + "/weights.bin"));
    NIBBLER_VERIFY(waitFor([&] { return c.running() && c.status().pid != before; }));
    NIBBLER_VERIFY((f.offered() == Names { "extra" }));

    // Again, with its files: only those, and what else is there stays.
    NIBBLER_VERIFY(f.install({ .kernel = "extra" }).ok);
    NIBBLER_COMPARE(f.result.downloaded, 0);
    NIBBLER_VERIFY(c.remove({ .kernel = "extra", .model = "extra", .files = true }));
    NIBBLER_VERIFY(f.idle());
    NIBBLER_VERIFY(!Paths::isFile(files + "/weights.bin") && !Paths::isFile(files + "/config.json"));
    NIBBLER_VERIFY(Paths::isFile(files + "/notes.txt"));
    std::string cache;
    Paths::readFile(f.fake.layout.verifiedCacheFile(), &cache);
    NIBBLER_VERIFY(!contains(cache, "extra-model"));
}

NIBBLER_TEST_CASE(whatIsTheUsersOrInUseIsNotDeleted)
{
    Fixture f;
    ServerController& c = *f.controller;
    // The server's own kernel stays, and a folder of the user's.
    ServerController::Removal removal { .kernel = "first", .model = "first", .files = true };
    const std::string folder = c.settings().model("first")->dir;
    NIBBLER_VERIFY(!c.removesKernel(removal));
    for (const ModelPlace& place : c.ownFiles(removal))
        NIBBLER_VERIFY(!ServerLayout::same(place.folder, folder));
    NIBBLER_VERIFY(c.remove(removal));
    NIBBLER_VERIFY(f.idle());
    NIBBLER_VERIFY(!c.settings().model("first") && c.installedKernel("first"));
    NIBBLER_VERIFY(Paths::isFile(folder + "/weights.bin"));

    // Two models with one kernel and one folder: the other keeps both.
    f.fake.addKernel("extra", version("1.0.0"), cardOf("extra"), false);
    NIBBLER_VERIFY(f.read());
    NIBBLER_VERIFY(f.install({ .kernel = "extra" }).ok);
    ServerSettings settings = c.settings();
    ModelEntry again = *settings.model("extra");
    again.name = "again";
    settings.models.push_back(again);
    NIBBLER_VERIFY(c.saveSettings(settings));
    removal = { .kernel = "extra", .model = "extra", .files = true };
    NIBBLER_VERIFY(!c.removesKernel(removal) && c.ownFiles(removal).empty());
    NIBBLER_VERIFY(c.remove(removal));
    NIBBLER_VERIFY(f.idle());
    NIBBLER_VERIFY(c.installedKernel("extra") && Paths::isFile(again.dir + "/weights.bin"));
    // The kernel with every model of it.
    NIBBLER_VERIFY(c.remove({ .kernel = "extra" }));
    NIBBLER_VERIFY(f.idle());
    NIBBLER_VERIFY(!c.settings().model("again") && !c.installedKernel("extra"));
    NIBBLER_VERIFY(Paths::isFile(again.dir + "/weights.bin"));
}

NIBBLER_TEST_CASE(aKernelFromElsewhereIsTold)
{
    Fixture f;
    ServerController& c = *f.controller;
    f.fake.addKernel("mine", version("1.0.0"), cardOf("mine"), false);
    f.fake.addKernel("listed", version("1.0.0"), cardOf("listed"), false);
    f.online.add("listed", version("1.0.0"), cardOf("listed"));
    NIBBLER_VERIFY(f.read());
    NIBBLER_VERIFY(c.kernelForeign("mine"));
    NIBBLER_VERIFY(!c.kernelForeign("listed") && !c.kernelForeign("first") && !c.kernelForeign("nowhere"));
    NIBBLER_COMPARE(c.kernelUpdate("mine"), std::string());

    // The installation's copy of the list may be older than the kernel.
    Fixture offline;
    offline.fake.addKernel("mine", version("1.0.0"), cardOf("mine"), false);
    FakeInstallation::write(offline.fake.layout.kernelListFile(), f.online.text());
    offline.online.setGone(true);
    NIBBLER_VERIFY(offline.read());
    NIBBLER_COMPARE(offline.controller->kernelList().origin, KernelList::Origin::Copy);
    NIBBLER_VERIFY(!offline.controller->kernelListError().empty());
    NIBBLER_VERIFY((offline.offered() == Names { "listed" }));
    NIBBLER_VERIFY(!offline.controller->kernelForeign("mine"));
}

// This server's package lies over an earlier one, whose settings.json is
// still there: none of it is read as this server's or written again.
NIBBLER_TEST_CASE(settingsOfAnEarlierServerInTheFolder)
{
    const auto prepare = [](Fixture& f, const Json& models) {
        const std::string folder = Paths::fileName(f.fake.layout.root);
        Json rules = Json::parse(R"({
          "installations": [ { "kernel": "first", "title": "The old server", "modelDir": "modelDir",
            "options": {"ctx": "context"}, "values": {}, "zeroIsUnset": [], "negativeIsUnset": [],
            "onlyWith": {}, "with": {}, "switched": [], "disk": null } ],
          "inPlace": {"kernel": "first", "settings": "settings.earlier.json"},
          "host": {"port": "port", "w4": "w4"}, "name": "alias" })");
        rules["installations"][0]["windows"] = folder;
        rules["installations"][0]["linux"] = folder;
        FakeInstallation::write(f.fake.layout.root + "/installer/earlier-settings.json", rules.dump());
        Json old { { "modelDir", f.fake.addModelFolder("kept files") }, { "ctx", 8192 }, { "port", freePort() }, { "w4", true } };
        if (!models.is_null())
            old["models"] = models;
        FakeInstallation::write(f.fake.layout.settingsFile(), old.dump());
        return old;
    };
    const auto textOf = [](const std::string& file) {
        std::string text;
        Paths::readFile(file, &text);
        return text;
    };
    for (const Json& models : { Json(), Json::array() }) {
        NIBBLER_DATA_ROW(models.is_null() ? "unpacked over it" : "installed, with no model");
        Fixture f(false);
        ServerController& c = *f.controller;
        f.fake.addKernel("first", version("1.0.0"), cardOf("first"), false);
        const Json old = prepare(f, models);
        NIBBLER_VERIFY(f.read());
        NIBBLER_COMPARE(c.settingsError(), std::string());
        NIBBLER_COMPARE(c.settings().port, ServerSettings::kDefaultPort);
        NIBBLER_COMPARE(c.settings().others, std::string());
        const std::string kept = f.fake.layout.root + "/settings.earlier.json";
        NIBBLER_COMPARE(textOf(f.fake.layout.settingsFile()), old.dump());

        NIBBLER_VERIFY(c.earlierFound());

        // Its model is taken over, or the user goes on without it.
        std::string error;
        if (models.is_null()) {
            c.takeOverEarlier();
            NIBBLER_VERIFY(waitFor([&] { return !c.takingOver(); }));
            NIBBLER_COMPARE(c.settings().models.size(), size_t(1));
            NIBBLER_COMPARE(c.settings().models.front().options.at("context"), std::string("8192"));
            NIBBLER_COMPARE(c.settings().port, old["port"].get<int>());
        } else {
            NIBBLER_VERIFY(c.saveSettings(c.settings(), &error));
            NIBBLER_COMPARE(error, std::string());
        }
        NIBBLER_COMPARE(textOf(kept), old.dump());
        const Json now = Json::parse(textOf(f.fake.layout.settingsFile()));
        NIBBLER_VERIFY(!now.contains("ctx") && !now.contains("w4") && !now.contains("modelDir"));
        // Once: the next time this server's own are written over.
        NIBBLER_VERIFY(c.saveSettings(c.settings(), &error));
        NIBBLER_COMPARE(textOf(kept), old.dump());
    }
}

NIBBLER_TEST_CASE(earlierModelsBringTheirKernels)
{
    Fixture f(false);
    ServerController& c = *f.controller;
    FakeInstallation::write(f.fake.layout.root + "/installer/earlier-settings.json", R"({
      "installations": [ { "kernel": "nano5", "title": "The old server", "windows": "Old", "linux": "Old",
        "modelDir": "modelDir", "options": {"ctx": "context"}, "values": {}, "zeroIsUnset": [], "negativeIsUnset": [],
        "onlyWith": {}, "with": {}, "switched": [], "disk": null } ],
      "host": {"port": "port"}, "name": "alias" })");
    const std::string model = f.fake.addModelFolder("kept files");
    FakeInstallation::write(f.fake.dir.path() + "/Old/settings.json",
                            Json { { "modelDir", model }, { "ctx", 8192 }, { "port", freePort() } }.dump());
    f.online.add("nano5", version("1.0.0"), cardOf("nano5"));
    NIBBLER_VERIFY(f.read());
    NIBBLER_VERIFY(c.earlierFound());

    // Without its kernel nothing is taken over, and it can be tried again.
    f.online.setGone(true);
    c.takeOverEarlier();
    NIBBLER_VERIFY(waitFor([&] { return !c.takingOver(); }));
    NIBBLER_VERIFY(!c.earlierError().empty() && c.earlierFound() && !c.ready());
    f.online.setGone(false);
    c.takeOverEarlier();
    NIBBLER_VERIFY(c.takingOver());
    NIBBLER_VERIFY(waitFor([&] { return !c.takingOver(); }));
    NIBBLER_COMPARE(c.earlierError(), std::string());
    NIBBLER_VERIFY(c.earlierNotes().empty());
    NIBBLER_VERIFY(c.ready() && c.installedKernel("nano5"));
    NIBBLER_COMPARE(c.settings().models.front().options.at("context"), std::string("8192"));
}
