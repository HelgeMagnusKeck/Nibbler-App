#define NIBBLER_TEST_SUITE "TestModelPages"
// Before anything that brings in windows.h: winsock2 has to come first.
#include "FakeKernelList.h"
#include "PageFixture.h"

#include "NibblerTest.h"

#include "app/CardBuilder.h"
#include "app/ModelCards.h"
#include "app/ModelOptionsPage.h"
#include "app/ModelsPage.h"
#include "ui/Window.h"
#include "widgets/Slider.h"

using namespace nibbler;
using namespace nibbler::test;
using Json = FakeInstallation::Json;

// The Models page's cards -- the models there, and those to be had -- and a
// model's options, built from the table its kernel publishes.

namespace {

struct Fixture : ServerFixture
{
    explicit Fixture(int loadMs = 0)
        : ServerFixture(true, true, loadMs)
        , host(FakeInstallation::hosted)
    {
        const Json side { { "name", "side" }, { "title", "Side file" }, { "folder", "third-side" }, { "option", "side" },
                          { "file", "side.bin" }, { "files", Json::array({ FakeInstallation::file("side.bin") }) },
                          { "recommended", true }, { "about", "Makes it faster." } };
        Json its = Json::object();
        its["options"] = Json::array({ FakeInstallation::option("side", "side", "path", "", "a file beside it") });
        fake.addKernel("third", its, FakeInstallation::card("third", "Third model", { side }));
        // Every kind of option once.
        Json many = Json::object();
        many["options"] = Json::array({
            FakeInstallation::option("snap-stride", "snapStride", "integer", "512", "tokens between two states"),
            FakeInstallation::option("some-share", "someShare", "real", "", "how much of it"),
            FakeInstallation::option("a-switch", "aSwitch", "flag", "off", "does it"),
            FakeInstallation::option("undecided", "undecided", "flag", "", "the kernel decides"),
            FakeInstallation::option("a-note", "aNote", "text", "", "what is noted"),
            FakeInstallation::option("where", "where", "path", "", "a folder"),
            FakeInstallation::option("form", "form", "choice", "wide", "how it is kept", true, { "wide", "small" }),
            // A section, and what the kernel decides about.
            FakeInstallation::option("quick", "quick", "flag", "off", "speed first", true),
            FakeInstallation::option("quick-reads", "quickReads", "flag", "on", "reads faster", true, {}, "quick"),
            FakeInstallation::option("quick-steps", "quickSteps", "integer", "4", "steps at once", true, {}, "quick"),
            FakeInstallation::option("reach", "reach", "choice", "", "how far it reaches (off with some-share)", false, { "128", "64", "off" }),
            FakeInstallation::option("piece", "piece", "integer", "", "how much at once"),
        });
        many["detail"] = { { "options", { { "undecided", "off" }, { "reach", "off" }, { "piece", "8192" } } } };
        fake.addKernel("many", many, FakeInstallation::card("many", "The model of many options"));
        controller->setModelBaseUrl(host.url(""));
        ServerSettings settings_ = controller->settings();
        settings_.models.push_back({ .name = "many", .dir = fake.addModelFolder("many files"), .kernel = "many" });
        controller->saveSettings(settings_);
        controller->reinspect();
        waitFor([this] { return controller->kernel("many") != nullptr; });
    }

    LoopbackHttpServer host;
};

// The page with what the queue still holds for it done.
void settle()
{
    waitFor([] { return false; }, 30);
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

// ---- the cards ----

NIBBLER_TEST_CASE(eachModelHasACard)
{
    Fixture f;
    f.controller->setPcFacts(passingPc());
    ModelsPage page(f.controller.get(), nullptr);
    ModelCards& cards = *page.cards();
    NIBBLER_VERIFY(waitFor([&] { return f.controller->plan("first") != nullptr; }));
    settle();
    NIBBLER_VERIFY(contains(cards.cardText("first"), "Loads first"));
    NIBBLER_VERIFY(contains(cards.cardText("first"), "Needs 2.5 GB"));
    NIBBLER_VERIFY(contains(cards.cardText("first"), "files: All there."));
    NIBBLER_VERIFY(contains(cards.cardText("second"), "Another one loads first"));
    NIBBLER_VERIFY(!cards.hasButton("first", "Make default"));
    NIBBLER_VERIFY(cards.click("second", "Make default"));
    NIBBLER_COMPARE(f.controller->settings().defaultModel, std::string("second"));
    settle();
    NIBBLER_VERIFY(cards.hasButton("first", "Make default"));
    // The one not there: what there is to fetch.
    NIBBLER_VERIFY(contains(cards.cardText("third"), "to download"));
    NIBBLER_VERIFY(contains(cards.cardText("third"), "about: A model for the tests."));
    NIBBLER_VERIFY(contains(cards.cardText("third"), "licence: MIT"));
    NIBBLER_VERIFY(!cards.hasButton("third", "Load"));

    std::string asked;
    page.optionsRequested.connect(&page, [&asked](const std::string& model) { asked = model; });
    NIBBLER_VERIFY(cards.click("second", "Options"));
    NIBBLER_COMPARE(asked, std::string("second"));
}

NIBBLER_TEST_CASE(aCardLoadsAndUnloads)
{
    Fixture f(300);
    std::filesystem::remove_all(Paths::toFsPath(f.controller->settings().model("second")->dir));
    ModelsPage page(f.controller.get(), nullptr);
    ModelCards& cards = *page.cards();
    NIBBLER_VERIFY(cards.click("first", "Load"));
    NIBBLER_VERIFY(waitFor([&] { return contains(cards.cardText("first"), "Loading"); }));
    NIBBLER_VERIFY(f.loaded("first"));
    NIBBLER_VERIFY(waitFor([&] { return cards.hasButton("first", "Unload"); }));
    NIBBLER_VERIFY(!cards.hasButton("first", "Remove"));
    NIBBLER_VERIFY(cards.click("first", "Unload"));
    NIBBLER_VERIFY(waitFor([&] { return cards.hasButton("first", "Load"); }));

    // One that cannot be loaded, in the server's words.
    NIBBLER_VERIFY(cards.click("second", "Load"));
    NIBBLER_VERIFY(waitFor([&] { return contains(cards.cardText("second"), "\nerror: "); }));
}

NIBBLER_TEST_CASE(aModelIsDownloadedFromItsCard)
{
    Fixture f;
    ModelsPage page(f.controller.get(), nullptr);
    ModelCards& cards = *page.cards();
    // Without its side file at first.
    cards.choosePart("third", "side", false);
    NIBBLER_VERIFY(cards.click("third", "Download"));
    NIBBLER_VERIFY(waitFor([&] { return !f.controller->installing(); }));
    settle();
    NIBBLER_VERIFY(f.controller->settings().model("third") != nullptr);
    NIBBLER_VERIFY(contains(cards.cardText("third"), "All there, and checked."));
    // Which is then offered on the card.
    NIBBLER_VERIFY(cards.click("third", "Download"));
    NIBBLER_VERIFY(waitFor([&] { return !f.controller->installing(); }));
    settle();
    NIBBLER_VERIFY(f.controller->settings().model("third")->options.contains("side"));
    NIBBLER_VERIFY(!cards.hasButton("third", "Download"));
    // Removed on a second click only, its files left.
    NIBBLER_VERIFY(cards.click("third", "Remove"));
    NIBBLER_VERIFY(f.controller->settings().model("third") != nullptr);
    NIBBLER_VERIFY(cards.click("third", "Cancel"));
    NIBBLER_VERIFY(!cards.hasButton("third", "Remove it"));
    NIBBLER_VERIFY(cards.click("third", "Remove"));
    NIBBLER_VERIFY(contains(cards.cardText("third"), "removeFiles: "));
    NIBBLER_VERIFY(cards.click("third", "Remove it"));
    settle();
    NIBBLER_VERIFY(!f.controller->settings().model("third"));
    // Its files are found again.
    NIBBLER_VERIFY(cards.hasButton("third", "Use it"));
}

NIBBLER_TEST_CASE(aFolderOfTheUsersIsUsedWhereItIs)
{
    Fixture f;
    ModelsPage page(f.controller.get(), nullptr);
    ModelCards& cards = *page.cards();
    cards.choosePart("third", "side", false);
    const std::string folder = f.fake.addModelFolder("my files");
    FakeInstallation::write(folder + "/config.json", FakeInstallation::weights("changed.json"));
    cards.useFolder("third", folder);
    NIBBLER_VERIFY(contains(cards.cardText("third"), "my files"));
    // A file of theirs that differs is not written over unasked.
    NIBBLER_VERIFY(cards.click("third", "Download"));
    NIBBLER_VERIFY(waitFor([&] { return !f.controller->installing(); }));
    NIBBLER_VERIFY(contains(cards.cardText("third"), "not the published version: config.json"));
    NIBBLER_VERIFY(cards.hasButton("third", "Replace the files"));
    NIBBLER_VERIFY(cards.click("third", "Use as it is"));
    settle();
    NIBBLER_COMPARE(f.controller->settings().model("third")->dir, folder);
}

// Two drafters for one option, each for a GPU of its own: which of them a
// model uses is what its folder holds, not what this PC is offered.
NIBBLER_TEST_CASE(aDrafterForAnotherGpuIsNoFault)
{
    Fixture f;
    const auto drafter = [](const char* name, const char* title, const char* gpu) {
        return Json { { "name", name }, { "title", title }, { "folder", std::string("drafted-") + name }, { "option", "drafter" },
                      { "gpus", Json::array({ gpu }) }, { "about", "Writes faster." },
                      { "files", { FakeInstallation::file("LICENSE"), FakeInstallation::file(std::string(name) + ".json"),
                                   FakeInstallation::file(std::string(name) + ".bin") } } };
    };
    Json its = Json::object();
    its["options"] = Json::array({ FakeInstallation::option("drafter", "drafter", "path", "", "a small model beside it") });
    Json card = FakeInstallation::card("drafted", "Drafted model",
                                       { drafter("trained", "The trained drafter", "nvidia:12.1"),
                                         drafter("plain", "The plain drafter", "nvidia:8.9") });
    card["gpus"] = { "nvidia:12.1", "nvidia:8.9" };
    f.fake.addKernel("drafted", its, card);
    const std::string own = f.fake.layout.modelsDir() + "/";
    const auto fill = [](const std::string& folder, const std::vector<std::string>& names) {
        for (const std::string& name : names)
            FakeInstallation::write(folder + "/" + name, FakeInstallation::weights(name));
    };
    fill(own + "drafted-plain", { "LICENSE", "plain.json", "plain.bin" });
    const auto use = [&](const std::string& path) {
        ServerSettings settings = f.controller->settings();
        if (!settings.model("drafted"))
            settings.models.push_back({ .name = "drafted", .dir = f.fake.addModelFolder("drafted files"), .kernel = "drafted" });
        settings.model("drafted")->options["drafter"] = path;
        f.controller->saveSettings(settings);
        settle();
    };
    use(own + "drafted-plain");
    f.controller->setPcFacts(passingPc());
    f.controller->reinspect();
    NIBBLER_VERIFY(waitFor([&] { return f.controller->card("drafted") != nullptr; }));
    using Names = std::vector<std::string>;
    const auto used = [&] { return f.controller->partsInUse(*f.controller->settings().model("drafted")); };
    const auto option = [&] { return f.controller->settings().model("drafted")->options.at("drafter"); };
    ModelsPage page(f.controller.get(), nullptr);
    ModelCards& cards = *page.cards();
    settle();

    // The other GPU's: all is well, it stays through a check, and this
    // PC's is offered in its place.
    NIBBLER_VERIFY((used() == Names { "plain" }));
    NIBBLER_VERIFY(contains(cards.cardText("drafted"), "files: All there."));
    NIBBLER_VERIFY(contains(cards.cardText("drafted"), "It replaces the one in use."));
    NIBBLER_VERIFY(!cards.hasButton("drafted", "Repair"));
    NIBBLER_VERIFY(cards.click("drafted", "Check"));
    NIBBLER_VERIFY(waitFor([&] { return !f.controller->installing(); }));
    settle();
    NIBBLER_VERIFY(contains(cards.cardText("drafted"), "All there, and checked."));
    NIBBLER_COMPARE(option(), own + "drafted-plain");

    // A file of it gone is missing, and comes back.
    std::filesystem::remove(Paths::toFsPath(own + "drafted-plain/plain.bin"));
    f.controller->reinspect();
    NIBBLER_VERIFY(waitFor([&] { return cards.hasButton("drafted", "Repair"); }));
    NIBBLER_VERIFY(contains(cards.cardText("drafted"), "Files are missing"));
    NIBBLER_VERIFY(cards.click("drafted", "Repair"));
    NIBBLER_VERIFY(waitFor([&] { return !f.controller->installing(); }));
    settle();
    NIBBLER_COMPARE(option(), own + "drafted-plain");
    NIBBLER_VERIFY(Paths::isFile(own + "drafted-plain/plain.bin"));

    // The one for this PC, on a click: then nothing is left to offer.
    NIBBLER_VERIFY(cards.click("drafted", "Download"));
    NIBBLER_VERIFY(waitFor([&] { return !f.controller->installing(); }));
    settle();
    NIBBLER_COMPARE(option(), own + "drafted-trained");
    NIBBLER_VERIFY((used() == Names { "trained" }));
    NIBBLER_VERIFY(!cards.hasButton("drafted", "Download"));
    NIBBLER_VERIFY(contains(cards.cardText("drafted"), "All there, and checked."));

    // One of the user's own, with the same licence, is none of them.
    fill(f.fake.dir.path() + "/mine", { "LICENSE", "mine.json", "mine.bin" });
    use(f.fake.dir.path() + "/mine");
    NIBBLER_VERIFY(used().empty());
    NIBBLER_VERIFY(!contains(cards.cardText("drafted"), "Files are missing"));
    NIBBLER_VERIFY(contains(cards.cardText("drafted"), "It replaces the one in use."));
    // A published one in the user's folder is known there, whole or not.
    std::filesystem::remove_all(Paths::toFsPath(own + "drafted-trained"));
    fill(f.fake.dir.path() + "/theirs", { "LICENSE", "trained.json" });
    use(f.fake.dir.path() + "/theirs");
    NIBBLER_VERIFY((used() == Names { "trained" }));
    NIBBLER_VERIFY(contains(cards.cardText("drafted"), "Files are missing"));
    // A folder that is not there: the one for this PC is to be fetched.
    use(own + "gone");
    NIBBLER_VERIFY((used() == Names { "trained" }));
    // None at all.
    use("");
    NIBBLER_VERIFY(used().empty());
    NIBBLER_VERIFY(cards.hasButton("drafted", "Download"));
    NIBBLER_VERIFY(!contains(cards.cardText("drafted"), "It replaces"));
}

// ---- the kernels of the list ----

NIBBLER_TEST_CASE(theListsModelsJoinTheInstalledOnes)
{
    Fixture f;
    FakeKernelList online;
    online.add("extra", Json::object(), FakeInstallation::card("extra", "Extra model"));
    f.controller->setKernelListSource(online.source());
    f.controller->setPcFacts(passingPc());
    Window window;
    ModelsPage page(f.controller.get(), nullptr, &window);
    ModelCards& cards = *page.cards();
    window.show();
    page.show();
    // Those installed do not wait for the list.
    NIBBLER_VERIFY(f.controller->kernelListReading());
    settle();
    NIBBLER_VERIFY(!cards.cardText("first").empty());
    NIBBLER_VERIFY(waitFor([&] { return cards.hasButton("extra", "Download"); }));
    NIBBLER_VERIFY(contains(cards.cardText("extra"), "to download"));
    NIBBLER_VERIFY(contains(cards.cardText("extra"), "about: A model for the tests."));
    NIBBLER_VERIFY(!cards.hasButton("extra", "Remove"));

    NIBBLER_VERIFY(cards.click("extra", "Download"));
    NIBBLER_VERIFY(waitFor([&] { return contains(cards.cardText("extra"), "job: "); }));
    NIBBLER_VERIFY(waitFor([&] { return !f.controller->installing(); }));
    settle();
    NIBBLER_VERIFY(contains(cards.cardText("extra"), "All there, and checked."));
    NIBBLER_VERIFY(cards.hasButton("extra", "Load"));

    // Removed with its kernel, and offered again with its files found.
    NIBBLER_VERIFY(cards.click("extra", "Remove"));
    NIBBLER_VERIFY(contains(cards.cardText("extra"), "Its kernel is deleted."));
    NIBBLER_VERIFY(cards.click("extra", "Remove it"));
    NIBBLER_VERIFY(waitFor([&] { return !f.controller->installing(); }));
    settle();
    NIBBLER_VERIFY(!f.controller->installedKernel("extra"));
    NIBBLER_VERIFY(cards.click("extra", "Install"));
    NIBBLER_VERIFY(waitFor([&] { return !f.controller->installing(); }));
    settle();
    // And with its files.
    NIBBLER_VERIFY(cards.click("extra", "Remove"));
    cards.setRemoveFiles(true);
    NIBBLER_VERIFY(cards.click("extra", "Remove it"));
    NIBBLER_VERIFY(waitFor([&] { return !f.controller->installing(); }));
    NIBBLER_VERIFY(waitFor([&] { return cards.hasButton("extra", "Download"); }));
}

NIBBLER_TEST_CASE(aKernelsStateStandsOnItsCard)
{
    Fixture f;
    f.controller->setPcFacts(passingPc());
    f.fake.addKernel("mine", Json::object(), FakeInstallation::card("mine", "My own model"), false);
    f.fake.addKernel("apart", { { "interface", 2 } }, FakeInstallation::card("apart", "Model for another server"), false);
    FakeKernelList online;
    online.add("first", { { "version", "1.1.0" } }, FakeInstallation::card("first", "First model"));
    online.add("apart", { { "interface", 2 } }, FakeInstallation::card("apart", "Model for another server"));
    f.controller->setKernelListSource(online.source());
    ModelsPage page(f.controller.get(), nullptr);
    ModelCards& cards = *page.cards();
    f.controller->reinspect();
    f.controller->refreshKernelList();
    NIBBLER_VERIFY(waitFor([&] { return !f.controller->kernelListReading() && !f.controller->kernelsReading(); }));
    settle();
    NIBBLER_VERIFY(contains(cards.cardText("first"), "Version 1.1.0 is available."));
    NIBBLER_VERIFY(contains(cards.cardText("first"), "Update available"));
    NIBBLER_VERIFY(!contains(cards.cardText("second"), "kernel: "));
    NIBBLER_VERIFY(contains(cards.cardText("mine"), "full access to this PC"));
    NIBBLER_VERIFY(!cards.hasButton("mine", "Update"));
    NIBBLER_VERIFY(cards.hasButton("mine", "Remove"));
    NIBBLER_VERIFY(contains(cards.cardText("apart"), "It needs an update for this server, and there is none yet."));
    NIBBLER_VERIFY(!cards.hasButton("apart", "Download"));

    NIBBLER_VERIFY(cards.click("first", "Update"));
    NIBBLER_VERIFY(waitFor([&] { return !f.controller->installing(); }));
    settle();
    NIBBLER_COMPARE(f.controller->installedKernel("first")->version, std::string("1.1.0"));
    NIBBLER_VERIFY(!cards.hasButton("first", "Update"));
}

NIBBLER_TEST_CASE(aListThatCannotBeReadIsTriedAgain)
{
    Fixture f;
    f.controller->setPcFacts(passingPc());
    FakeKernelList online;
    online.add("extra", Json::object(), FakeInstallation::card("extra", "Extra model"));
    online.setGone(true);
    f.controller->setKernelListSource(online.source());
    ModelsPage page(f.controller.get(), nullptr);
    ModelCards& cards = *page.cards();
    f.controller->refreshKernelList();
    settle();
    NIBBLER_VERIFY(waitFor([&] { return cards.hasButton("list", "Try again"); }));
    NIBBLER_VERIFY(contains(cards.cardText("list"), "could not be read"));
    online.setGone(false);
    NIBBLER_VERIFY(cards.click("list", "Try again"));
    NIBBLER_VERIFY(waitFor([&] { return cards.hasButton("extra", "Download"); }));
    NIBBLER_COMPARE(cards.cardText("list"), std::string());
}

NIBBLER_TEST_CASE(aPcThatIsTooSmallIsTold)
{
    Fixture f;
    PcFacts facts = passingPc();
    facts.gpus = { { Gpus::kNvidia, "8.9", "NVIDIA GeForce", "621.47", 8188 } };
    facts.memory.gpuBytes = 0.5 * ServerMemory::kGiB;
    f.controller->setPcFacts(facts);
    ModelsPage page(f.controller.get(), nullptr);
    NIBBLER_VERIFY(!contains(page.cards()->cardText("third"), "to download"));
}

NIBBLER_TEST_CASE(thePageSaysWhatIsMissing)
{
    ServerFixture nothing(false, false);
    ModelsPage page(nothing.controller.get(), nullptr);
    NIBBLER_VERIFY(!page.notice()->isHidden());
    bool asked = false;
    page.setupRequested.connect(&page, [&asked] { asked = true; });
    page.notice()->actionClicked.emit();
    NIBBLER_VERIFY(asked);
    Fixture f;
    ModelsPage ready(f.controller.get(), nullptr);
    NIBBLER_VERIFY(ready.notice()->isHidden());
}

// ---- the options ----

NIBBLER_TEST_CASE(everyOptionOfTheTableHasARow)
{
    Fixture f;
    ModelOptionsPage page(f.controller.get(), nullptr);
    page.setModel("many");
    for (const KernelOption& option : f.controller->kernel("many")->options) {
        NIBBLER_DATA_ROW(option.key);
        NIBBLER_VERIFY(page.hasRow(option.key));
        NIBBLER_COMPARE(page.rowLine(option.key), ModelOptionsPage::helpOf(option, *f.controller->kernel("many")));
        NIBBLER_COMPARE(page.value(option.key), std::string());
    }
    NIBBLER_COMPARE(page.rowLine("snapStride"), std::string("Tokens between two states. Default: 512."));
    NIBBLER_COMPARE(page.rowLine("undecided"), std::string("The kernel decides."));
    // An option named by its flag is called what its row is called.
    NIBBLER_COMPARE(page.rowLine("reach"), std::string("How far it reaches (off with \"Some share\")."));
    // The common ones first, those that change replies last and closed.
    const std::vector<std::string> texts = labelTexts(&page);
    NIBBLER_VERIFY(indexOf(texts, "Context length") < indexOf(texts, "Requests at once"));
    NIBBLER_VERIFY(indexOf(texts, "Requests at once") < indexOf(texts, "Snap stride"));
    NIBBLER_VERIFY(indexOf(texts, "Where") < indexOf(texts, "Options that change the replies"));
    NIBBLER_VERIFY(indexOf(texts, "Options that change the replies") < indexOf(texts, "Form"));
    NIBBLER_VERIFY(!page.outputGroupOpen());
}

NIBBLER_TEST_CASE(aSectionHasItsSwitchInItsHeader)
{
    Fixture f;
    ModelOptionsPage page(f.controller.get(), nullptr);
    page.setModel("many");
    // The last on the page, its parts together under it and in no other group.
    const std::vector<std::string> texts = labelTexts(&page);
    NIBBLER_VERIFY(indexOf(texts, "Options that change the replies") < indexOf(texts, "Form"));
    NIBBLER_VERIFY(indexOf(texts, "Form") < indexOf(texts, "Quick"));
    NIBBLER_VERIFY(indexOf(texts, "Quick") < indexOf(texts, "Quick reads"));
    NIBBLER_VERIFY(indexOf(texts, "Quick reads") < indexOf(texts, "Quick steps"));
    NIBBLER_COMPARE(std::count(texts.begin(), texts.end(), std::string("Quick")), 1);
    NIBBLER_COMPARE(std::count(texts.begin(), texts.end(), std::string("Quick reads")), 1);
    NIBBLER_COMPARE(page.rowLine("quick"), std::string("Speed first. Default: off."));
    // Closed at first, and its switch works all the same.
    NIBBLER_VERIFY(page.section("quick") && !page.section("quick")->isOpen());
    NIBBLER_VERIFY(!page.section("form"));
    NIBBLER_VERIFY(!page.rowEnabled("quickReads") && !page.rowEnabled("quickSteps") && page.rowEnabled("form"));
    page.setValue("quick", "on");
    NIBBLER_VERIFY(page.rowEnabled("quickReads") && page.rowEnabled("quickSteps"));
    page.setValue("quickReads", "off");
    NIBBLER_VERIFY(page.save());
    NIBBLER_VERIFY((f.controller->settings().model("many")->options
                    == std::map<std::string, std::string> { { "quick", "on" }, { "quickReads", "off" } }));
    // Off again, its parts keep what they were set to.
    page.setValue("quick", "off");
    NIBBLER_VERIFY(!page.rowEnabled("quickReads"));
    NIBBLER_COMPARE(page.value("quickReads"), std::string("off"));
    // Only what is set outside a section opens the group of the others.
    page.discard();
    page.setModel("many");
    NIBBLER_VERIFY(!page.outputGroupOpen());
}

NIBBLER_TEST_CASE(automaticSaysWhatItIs)
{
    Fixture f;
    Window window;
    ModelOptionsPage page(f.controller.get(), nullptr, &window);
    window.show();
    page.memoryPreview().setDelayMs(0);
    page.show();
    page.setModel("many");
    NIBBLER_COMPARE(page.automaticText("reach"), std::string("Automatic"));
    NIBBLER_VERIFY(waitFor([&] { return page.memoryPreview().plan().has_value(); }));
    NIBBLER_COMPARE(page.automaticText("reach"), std::string("Automatic (off)"));
    NIBBLER_COMPARE(page.automaticText("undecided"), std::string("Automatic (off)"));
    NIBBLER_COMPARE(page.automaticText("piece"), std::string("Automatic (8,192)"));
    // The kernel does not tell, and one with a default is not automatic.
    NIBBLER_COMPARE(page.automaticText("someShare"), std::string("Automatic"));
    NIBBLER_COMPARE(page.automaticText("snapStride"), std::string());
    page.setValue("reach", "64");
    NIBBLER_COMPARE(page.value("reach"), std::string("64"));
    page.setValue("reach", "");
    NIBBLER_COMPARE(page.value("reach"), std::string());
}

// A context without a default: the slider's left end leaves it to the
// kernel, and says what it takes then.
NIBBLER_TEST_CASE(aContextTheKernelDecides)
{
    Fixture f;
    f.fake.addKernel("open", { { "decidesContext", true }, { "context", 32768 } }, FakeInstallation::card("open", "An open model"));
    ServerSettings settings = f.controller->settings();
    settings.models.push_back({ .name = "open", .dir = f.fake.addModelFolder("open files"), .kernel = "open" });
    f.controller->saveSettings(settings);
    f.controller->reinspect();
    NIBBLER_VERIFY(waitFor([&] { return f.controller->kernel("open") != nullptr; }));
    Window window;
    ModelOptionsPage page(f.controller.get(), nullptr, &window);
    window.show();
    page.memoryPreview().setDelayMs(0);
    page.show();
    page.setModel("open");
    std::vector<Slider*> sliders;
    collect(&page, sliders);
    NIBBLER_COMPARE(sliders.size(), size_t(2));
    NIBBLER_COMPARE(sliders[0]->value(), 0);
    NIBBLER_VERIFY(labelSaying(&page, "Automatic") != nullptr);
    NIBBLER_VERIFY(waitFor([&] { return labelSaying(&page, "Automatic (32K)") != nullptr; }));
    NIBBLER_VERIFY(!page.canSave());
    sliders[0]->valueChanged.emit(1);
    NIBBLER_COMPARE(page.value("context"), std::string("4096"));
    NIBBLER_COMPARE(sliders[0]->value(), 1);
    NIBBLER_VERIFY(labelSaying(&page, "4K") != nullptr);
    sliders[0]->valueChanged.emit(0);
    NIBBLER_COMPARE(page.value("context"), std::string());
    NIBBLER_VERIFY(!page.canSave());
    // The slots have a default, and no such end.
    NIBBLER_COMPARE(page.automaticText("slots"), std::string());
    NIBBLER_COMPARE(sliders[1]->value(), 1);
}

// Options a kernel names by their flags in what it says.
NIBBLER_TEST_CASE(flagsAreCalledByTheirTitles)
{
    Fixture f;
    const Kernel& many = *f.controller->kernel("many");
    NIBBLER_COMPARE(ModelOptionsPage::withTitles("--slots takes 1 to 8, --quick-steps too; form and --unknown stay", many),
                    std::string("\"Requests at once\" takes 1 to 8, \"Quick steps\" too; form and --unknown stay"));
}

NIBBLER_TEST_CASE(onlyWhatDiffersIsSaved)
{
    Fixture f;
    ModelOptionsPage page(f.controller.get(), nullptr);
    page.setModel("many");
    NIBBLER_VERIFY(!page.canSave());
    page.setValue("context", "131072");
    page.setValue("snapStride", "512");
    page.setValue("aSwitch", "on");
    page.setValue("undecided", "off");
    page.setValue("form", "small");
    page.setValue("someShare", "0.25");
    page.setValue("keepLoaded", "on");
    page.setValue("unloadAfterS", "600");
    NIBBLER_VERIFY(page.canSave());
    NIBBLER_VERIFY(page.save());
    const ModelEntry& entry = *f.controller->settings().model("many");
    NIBBLER_VERIFY((entry.options == std::map<std::string, std::string> { { "context", "131072" }, { "aSwitch", "on" },
                                                                          { "undecided", "off" }, { "form", "small" },
                                                                          { "someShare", "0.25" } }));
    NIBBLER_VERIFY(entry.keepLoaded);
    NIBBLER_COMPARE(entry.unloadAfterS, 600);
    NIBBLER_COMPARE(page.stateText(), std::string("Saved Read by the server as it starts."));
    // Shown again with one of them set, the group is open.
    page.setModel("many");
    NIBBLER_VERIFY(page.outputGroupOpen());

    page.setValue("aSwitch", "off");
    NIBBLER_COMPARE(page.value("aSwitch"), std::string());
    page.discard();
    NIBBLER_COMPARE(page.value("aSwitch"), std::string("on"));
    page.resetToDefaults();
    NIBBLER_VERIFY(page.canSave() && page.save());
    NIBBLER_VERIFY(f.controller->settings().model("many")->options.empty());
    NIBBLER_VERIFY(!f.controller->settings().model("many")->keepLoaded);
}

NIBBLER_TEST_CASE(aWrongValueIsNotSaved)
{
    Fixture f;
    ModelOptionsPage page(f.controller.get(), nullptr);
    page.setModel("many");
    const std::pair<const char*, const char*> wrong[] = { { "snapStride", "many" },  { "someShare", "half" },
                                                          { "unloadAfterS", "soon" }, { "name", "" },
                                                          { "name", "first" },        { "dir", "Z:/not/there" } };
    for (const auto& [key, value] : wrong) {
        NIBBLER_DATA_ROW(std::string(key) + " = " + value);
        page.setValue(key, value);
        NIBBLER_VERIFY(!page.problem(key).empty());
        NIBBLER_COMPARE(page.rowLine(key), page.problem(key));
        NIBBLER_VERIFY(!page.canSave() && !page.save());
        page.discard();
        NIBBLER_VERIFY(page.problem(key).empty());
    }
}

NIBBLER_TEST_CASE(aNewNameKeepsTheDefault)
{
    Fixture f;
    ServerSettings settings = f.controller->settings();
    settings.defaultModel = "many";
    NIBBLER_VERIFY(f.controller->saveSettings(settings));
    ModelOptionsPage page(f.controller.get(), nullptr);
    page.setModel("many");
    page.setValue("name", "my model");
    NIBBLER_VERIFY(page.save());
    settle();
    NIBBLER_COMPARE(page.model(), std::string("my model"));
    NIBBLER_COMPARE(f.controller->settings().defaultModel, std::string("my model"));
    NIBBLER_VERIFY(!f.controller->settings().model("many"));
}

NIBBLER_TEST_CASE(aRunningServerIsRestartedOnTheUsersClick)
{
    Fixture f;
    NIBBLER_VERIFY(f.start());
    NIBBLER_VERIFY(f.loaded("first"));
    ModelOptionsPage page(f.controller.get(), nullptr);
    page.setModel("first");
    page.setValue("slots", "2");
    NIBBLER_VERIFY(page.save());
    NIBBLER_COMPARE(page.stateAction(), std::string("Restart now"));
    const int before = f.controller->status().pid;
    page.clickStateAction();
    NIBBLER_VERIFY(waitFor([&] { return f.controller->running() && f.controller->status().pid != before; }));
    NIBBLER_VERIFY(f.loaded("first"));
    settle();
    NIBBLER_COMPARE(page.stateAction(), std::string());
}

NIBBLER_TEST_CASE(theMemoryFollowsWhatIsEdited)
{
    // On show, in a window: a page nobody looks at asks for nothing.
    Fixture f;
    Window window;
    ModelOptionsPage page(f.controller.get(), nullptr, &window);
    window.show();
    MemoryFacts facts = passingPc().memory;
    facts.gpuBytes = 4 * ServerMemory::kGiB;
    page.setMemoryFacts(facts);
    page.memoryPreview().setDelayMs(0);
    page.show();
    page.setModel("first");
    NIBBLER_VERIFY(waitFor([&] { return page.memoryPreview().plan() && !page.memoryPreview().busy(); }));
    NIBBLER_COMPARE(page.memoryText(), std::string("Fits this PC"));
    const double before = page.memoryPreview().plan()->device();
    page.setValue("context", "262144");
    NIBBLER_VERIFY(waitFor([&] { return !page.memoryPreview().busy() && page.memoryPreview().plan()->device() > before; }));
    // Nothing of it is in the file.
    NIBBLER_VERIFY(f.controller->settings().model("first")->options.empty());
}
