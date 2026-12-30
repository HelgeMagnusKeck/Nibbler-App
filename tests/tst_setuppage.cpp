#define NIBBLER_TEST_SUITE "TestSetupPage"
// Before anything that brings in windows.h: winsock2 has to come first.
#include "FakeKernelList.h"
#include "PageFixture.h"

#include "NibblerTest.h"

#include "app/ModelCards.h"
#include "app/SetupPage.h"
#include "widgets/CheckBox.h"

using namespace nibbler;
using namespace nibbler::test;

// The setup's four steps: this PC, the server, the models, done -- and what
// each waits for.

NIBBLER_INIT_TEST_CASE()
{
    startApplication();
}

NIBBLER_CLEANUP_TEST_CASE()
{
    nibbler::test::endApplication();
}

NIBBLER_TEST_CASE(fromNothingToAModel)
{
    ServerFixture f(false, false);
    ServerController& c = *f.controller;
    LoopbackHttpServer host(FakeInstallation::hosted);
    c.setModelBaseUrl(host.url(""));
    FakeInstallation source;
    source.addKernel("first", FakeInstallation::Json::object(), FakeInstallation::card("first", "First model"));
    SetupPage page(&c, f.settings.server(), nullptr);

    NIBBLER_VERIFY(page.currentStep() == SetupPage::PcStep);
    NIBBLER_VERIFY(!page.canGoOn());
    page.clickNext();
    NIBBLER_VERIFY(page.currentStep() == SetupPage::PcStep);
    c.setPcFacts(passingPc());
    NIBBLER_COMPARE(page.waitingText(), std::string());
    page.clickNext();

    // No release yet: said calmly, and a package's file does as well.
    NIBBLER_VERIFY(page.currentStep() == SetupPage::ServerStep);
    NIBBLER_VERIFY(waitFor([&] { return !c.releaseFetching(); }));
    NIBBLER_VERIFY(contains(page.serverText(), "No release found"));
    NIBBLER_VERIFY(!page.serverInfo()->isHidden());
    NIBBLER_VERIFY(page.serverInfo()->severity() == InfoBar::Severity::Informational);
    NIBBLER_COMPARE(page.waitingText(), std::string("Install the server first"));
    page.installFrom(source.package("1.2.0"));
    NIBBLER_COMPARE(page.waitingText(), std::string("Installing the server"));
    NIBBLER_VERIFY(waitFor([&] { return page.canGoOn(); }));
    NIBBLER_VERIFY(contains(page.serverText(), "Server 1.2.0 is installed"));
    page.clickNext();

    NIBBLER_VERIFY(page.currentStep() == SetupPage::ModelStep);
    NIBBLER_COMPARE(page.waitingText(), std::string("Add a model first"));
    NIBBLER_VERIFY(!f.settings.server()->setupDone());
    NIBBLER_VERIFY(waitFor([&] { return page.models()->hasButton("first", "Download"); }));
    NIBBLER_VERIFY(page.models()->click("first", "Download"));
    NIBBLER_VERIFY(waitFor([&] { return page.canGoOn(); }));
    page.clickNext();

    NIBBLER_VERIFY(page.currentStep() == SetupPage::DoneStep);
    NIBBLER_VERIFY(f.settings.server()->setupDone());
    NIBBLER_VERIFY(waitFor([&] { return !page.memoryText().empty(); }));
    NIBBLER_VERIFY(contains(page.memoryText(), "Fits this PC"));
    int loads = -1;
    page.finished.connect(&page, [&loads](bool load) { loads = load ? 1 : 0; });
    page.loadNowBox()->setChecked(false);
    page.clickNext();
    NIBBLER_COMPARE(loads, 0);
}

// A PC whose package brings no kernel: the setup offers those of the list
// that run on it.
NIBBLER_TEST_CASE(aPackageWithoutKernelsLeadsToTheList)
{
    Kernels::setPlatform("win-x64");
    {
        ServerFixture f(false, false);
        ServerController& c = *f.controller;
        LoopbackHttpServer host(FakeInstallation::hosted);
        FakeKernelList online;
        auto small = FakeInstallation::card("small", "Small model");
        small["gpus"] = { "nvidia:8.9", "nvidia:12.1" };
        auto large = FakeInstallation::card("large", "Large model");
        large["gpus"] = { "nvidia:12.1" };
        online.add("small", FakeInstallation::Json::object(), small);
        online.add("large", FakeInstallation::Json::object(), large);
        c.setModelBaseUrl(host.url(""));
        c.setKernelListSource(online.source());
        FakeInstallation source;
        SetupPage page(&c, f.settings.server(), nullptr);
        PcFacts facts = passingPc();
        facts.gpus = { { Gpus::kNvidia, "8.9", "NVIDIA GeForce RTX 4070 Laptop GPU", "621.47", 8188 } };
        facts.memory.unified = false;
        facts.memory.gpuBytes = 8 * ServerMemory::kGiB;
        c.setPcFacts(facts);
        page.clickNext();
        page.installFrom(source.package("1.0.0"));
        NIBBLER_VERIFY(waitFor([&] { return page.canGoOn(); }));
        NIBBLER_VERIFY(c.installedKernels().empty());
        page.clickNext();
        NIBBLER_VERIFY(page.currentStep() == SetupPage::ModelStep);
        NIBBLER_VERIFY(waitFor([&] { return page.models()->hasButton("small", "Download"); }));
        NIBBLER_COMPARE(page.models()->cardText("large"), std::string());
        NIBBLER_VERIFY(page.models()->click("small", "Download"));
        NIBBLER_COMPARE(page.waitingText(), std::string("The model is on its way"));
        NIBBLER_VERIFY(waitFor([&] { return page.canGoOn(); }));
        NIBBLER_VERIFY(c.installedKernel("small") && c.settings().model("small"));
        page.clickNext();
        NIBBLER_VERIFY(page.currentStep() == SetupPage::DoneStep);
    }
    Kernels::setPlatform({});
}

// The latest release is of the server for one model: not offered, said
// calmly, and a package's file does as well.
NIBBLER_TEST_CASE(anEarlierServersReleaseIsNotOffered)
{
    ServerFixture f(false, false);
    const std::string name = "Nibbler-0.4.16-" + Kernels::platform() + kPackageEnding;
    f.release = FakeInstallation::Json { { "tag_name", "v0.4.16" }, { "assets", { { { "name", name }, { "size", 100 },
                                         { "browser_download_url", f.github.url("/" + name) } } } } }.dump();
    SetupPage page(f.controller.get(), f.settings.server(), nullptr);
    f.controller->setPcFacts(passingPc());
    page.clickNext();
    NIBBLER_VERIFY(page.currentStep() == SetupPage::ServerStep);
    NIBBLER_VERIFY(waitFor([&] { return !f.controller->releaseFetching(); }));
    NIBBLER_VERIFY(contains(page.serverText(), "No release found"));
    NIBBLER_VERIFY(page.serverInfo()->severity() == InfoBar::Severity::Informational);
    NIBBLER_VERIFY(contains(page.serverInfo()->message(), "GitHub has the earlier version 0.4.16"));
    NIBBLER_VERIFY(!f.controller->release().has_value());
    NIBBLER_VERIFY(!page.canGoOn());
}

// A list whose models all need another GPU: said, not an empty step.
NIBBLER_TEST_CASE(aPcNoModelRunsOnIsTold)
{
    ServerFixture f(false);
    FakeKernelList online;
    auto other = FakeInstallation::card("other", "Other model");
    other["gpus"] = { "nvidia:12.1" };
    online.add("other", FakeInstallation::Json::object(), other);
    f.controller->setKernelListSource(online.source());
    SetupPage page(f.controller.get(), f.settings.server(), nullptr);
    PcFacts facts = passingPc();
    facts.gpus = { { Gpus::kAmd, "gfx1036", "AMD Radeon", "", 512 } };
    f.controller->setPcFacts(facts);
    page.showStep(SetupPage::ModelStep);
    f.controller->refreshKernelList();
    NIBBLER_VERIFY(waitFor([&] { return contains(page.models()->cardText("none"), "runs on AMD Radeon (gfx1036)."); }));
    NIBBLER_COMPARE(page.models()->cardText("other"), std::string());
    // Gone once there is one.
    facts.gpus = passingPc().gpus;
    f.controller->setPcFacts(facts);
    NIBBLER_VERIFY(waitFor([&] { return page.models()->hasButton("other", "Download"); }));
    NIBBLER_COMPARE(page.models()->cardText("none"), std::string());
}

NIBBLER_TEST_CASE(aPcWithoutAGpuGoesNoFurther)
{
    ServerFixture f(false, false);
    SetupPage page(f.controller.get(), f.settings.server(), nullptr);
    PcFacts facts = passingPc();
    facts.gpus.clear();
    f.controller->setPcFacts(facts);
    NIBBLER_COMPARE(page.waitingText(), std::string("Fix what is marked first"));
    page.clickNext();
    NIBBLER_VERIFY(page.currentStep() == SetupPage::PcStep);
}

// With AMD's alone: on to the server, as long as no model is known; then
// the models decide.
NIBBLER_TEST_CASE(aPcWithAnAmdGpuIsTold)
{
    ServerFixture f(false);
    SetupPage page(f.controller.get(), f.settings.server(), nullptr);
    PcFacts facts = passingPc();
    facts.nvidiaSmiFound = false;
    facts.cudaSupported.clear();
    facts.gpus = { { Gpus::kAmd, "gfx1151", "AMD Radeon 8060S", "", 65536 } };
    f.controller->setPcFacts(facts);
    NIBBLER_VERIFY(labelSaying(&page, "AMD Radeon 8060S was found") != nullptr);
    NIBBLER_VERIFY(page.canGoOn());

    auto card = FakeInstallation::card("first", "First model");
    card["gpus"] = { "nvidia:12.1" };
    f.fake.addKernel("first", FakeInstallation::Json::object(), card);
    f.controller->reinspect();
    NIBBLER_VERIFY(waitFor([&] { return !page.canGoOn(); }));
    NIBBLER_VERIFY(labelSaying(&page, "The server's models need a GPU of this kind: NVIDIA, compute capability 12.1. "
                                      "This PC has: AMD, gfx1151.") != nullptr);
    card["gpus"] = { "nvidia:12.1", "amd:gfx1151" };
    f.fake.addKernel("first", FakeInstallation::Json::object(), card);
    f.controller->reinspect();
    NIBBLER_VERIFY(waitFor([&] { return page.canGoOn(); }));
}

NIBBLER_TEST_CASE(aFirstStartChecksThePcBeforeItsWindowIsUp)
{
    ServerFixture f;
    SetupPage page(f.controller.get(), f.settings.server(), nullptr);
    NIBBLER_VERIFY(!page.isVisible());
    NIBBLER_VERIFY(!f.controller->pcCheckRunning());
    page.restart();
    NIBBLER_VERIFY(f.controller->pcCheckRunning());
    NIBBLER_VERIFY(waitFor([&] { return f.controller->pcFacts().has_value(); }, 30000));
}

NIBBLER_TEST_CASE(aSetupThatIsThroughCanBeLeft)
{
    ServerFixture f;
    f.settings.server()->setSetupDone(true);
    SetupPage page(f.controller.get(), f.settings.server(), nullptr);
    f.controller->setPcFacts(passingPc());
    NIBBLER_VERIFY(page.canCancel());
    bool left = false;
    page.cancelled.connect(&page, [&left] { left = true; });
    // What is there already lets the user on.
    for (int i = 0; i < 3; ++i) {
        NIBBLER_VERIFY(page.canGoOn());
        page.clickNext();
    }
    NIBBLER_VERIFY(page.currentStep() == SetupPage::DoneStep);
    page.clickBack();
    NIBBLER_VERIFY(page.currentStep() == SetupPage::ModelStep);
    page.clickCancel();
    NIBBLER_VERIFY(left);
}

NIBBLER_TEST_CASE(aPackageThatIsNoneIsRefused)
{
    ServerFixture f(false, false);
    SetupPage page(f.controller.get(), f.settings.server(), nullptr);
    page.showStep(SetupPage::ServerStep);
    const std::string file = f.fake.dir.path() + "/no package" + kPackageEnding;
    FakeInstallation::write(file, "something else");
    page.installFrom(file);
    NIBBLER_VERIFY(waitFor([&] { return !f.controller->installing(); }));
    NIBBLER_COMPARE(page.serverInfo()->title(), std::string("The server could not be installed"));
    NIBBLER_VERIFY(!page.canGoOn());
}
