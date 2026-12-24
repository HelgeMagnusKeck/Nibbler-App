#define NIBBLER_TEST_SUITE "TestMistralPages"
// The setup as one wizard for both servers -- the choice of models, the
// Mistral 5 Nano server's card (its release installed or a folder) and its
// model's card (downloaded or a folder) beside the Qwen server's, Back,
// Cancel, the active model -- and the Mistral server's settings page,
// against the stand-in server (tests/fake_nibbler) in its Nano mode and
// loopback stand-ins for GitHub and Hugging Face: nothing here starts a
// model or reaches the network. With NIBBLER_WIZARD_SHOTS set to a folder,
// one more case draws every step of the wizard into it, as BMP files.
#include "TwoServers.h"

#include "LoopbackHttpServer.h"
#include "NibblerTest.h"

#include "app/MainWindow.h"
#include "app/MemoryBar.h"
#include "app/MistralSettingsPage.h"
#include "app/HomePage.h"
#include "app/MistralSetupCards.h"
#include "app/NibblerApp.h"
#include "app/ServerController.h"
#include "app/Services.h"
#include "app/SettingsPage.h"
#include "app/CardBuilder.h"
#include "app/SetupPage.h"
#include "core/MainThread.h"
#include "core/settings/SettingsManager.h"
#include "core/utils/Sha256.h"
#include "core/utils/WideString.h"
#include "server/ConsoleProgram.h"
#include "server/ServerLayout.h"
#include "theme/ThemeManager.h"
#include "ui/Application.h"
#include "widgets/CheckBox.h"
#include "widgets/Label.h"
#include "widgets/NavigationView.h"
#include "widgets/PushButton.h"
#include "widgets/ScrollArea.h"
#include "widgets/StepIndicator.h"
#include "widgets/TextField.h"
#include "widgets/ToggleSwitch.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <string>
#include <thread>

#ifdef _WIN32
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")
#endif

using namespace nibbler;
using nibbler::test::LoopbackHttpServer;
using nibbler::test::TwoServers;
using nibbler::test::runUntil;
using nibbler::test::writeText;

namespace {

std::unique_ptr<Application> application;

bool contains(const std::string& text, const std::string& part)
{
    return text.find(part) != std::string::npos;
}

// GitHub without a release: what the private repository answers.
LoopbackHttpServer::Handler noRelease()
{
    return [](const LoopbackHttpServer::Request&) {
        LoopbackHttpServer::Reply reply;
        reply.status = 404;
        reply.contentType = "application/json";
        reply.body = R"({"message": "Not Found"})";
        return reply;
    };
}

// What the PC check found, all of it fine.
std::vector<PcCheckItem> passingPc()
{
    PcCheckItem item;
    item.id = "arm64";
    item.name = "Windows on Arm";
    item.status = PcCheckItem::Status::Ok;
    item.value = "ARM64";
    return { item };
}

std::string fileText(const std::string& path)
{
    std::string text;
    Paths::readFile(path, &text);
    return text;
}

// A Mistral server package as the release script lays it out: the stand-in
// as its program, told it is the Nano server by fake-nano beside it, zipped
// with Windows' tar. The zip's path; empty where tar failed.
std::string makeMistralPackage(const std::string& dir, const std::string& version)
{
    const std::string top = "Nibbler-Mistral-" + version + "-win-arm64";
    const std::string base = dir + "/package-src";
    const char* required[] = { "start-nibbler.ps1", "stop-nibbler.ps1", "banner.ps1", "Start Nibbler.cmd",
                               "Stop Nibbler.cmd", "uninstall.ps1", "Uninstall Nibbler.cmd", "LICENSE",
                               "THIRD-PARTY-NOTICES.md" };
    for (const char* name : required)
        writeText(base + "/" + top + "/" + name, std::string(name) + " of " + version + "\r\n");
    writeText(base + "/" + top + "/models.json", "{\"format\": 1, \"files\": []}");
    writeText(base + "/" + top + "/package.json",
              "{\"name\": \"Nibbler\", \"version\": \"" + version + "\", \"bin\": [\"fake-nano\", \"nibbler.exe\"]}");
    writeText(base + "/" + top + "/bin/fake-nano", "");
    std::error_code error;
    std::filesystem::copy_file(Paths::toFsPath(FAKE_NIBBLER_EXE),
                               Paths::toFsPath(base + "/" + top + "/bin/nibbler.exe"), error);
    if (error)
        return {};
    ConsoleProgram::Options options;
    options.captureErrors = true;
    options.workingDir = base;
    const ConsoleProgram::Result tar = ConsoleProgram::run(ConsoleProgram::systemProgram("tar.exe"),
                                                           { "-a", "-cf", "../package.zip", top }, options);
    return tar.ok() ? dir + "/package.zip" : std::string();
}

// GitHub with one Mistral server release: /latest its JSON, /download/...
// its files. `digest`: the asset's SHA-256 as GitHub gives it ("" for
// none, and then the release's SHA256SUMS has it).
struct MistralGitHub {
    std::string zip;
    std::string version = "0.5.0";
    std::string digest;
    // Set: the package's download waits until it is cleared.
    std::atomic<bool> held { false };
    std::unique_ptr<LoopbackHttpServer> server;

    ~MistralGitHub()
    {
        held = false;
        server.reset();
    }

    MistralGitHub(const std::string& zipPath, std::string sha256, bool withDigest)
        : zip(fileText(zipPath))
    {
        digest = withDigest ? sha256 : std::string();
        const std::string sums = sha256 + " *Nibbler-Mistral-" + version + "-win-arm64.zip\n";
        server = std::make_unique<LoopbackHttpServer>([this, sums](const LoopbackHttpServer::Request& request) {
            LoopbackHttpServer::Reply reply;
            const std::string name = "Nibbler-Mistral-" + version + "-win-arm64.zip";
            if (request.path == "/latest") {
                reply.contentType = "application/json";
                reply.body = "{\"tag_name\":\"v" + version + "\",\"html_url\":\"" + server->url("/page")
                           + "\",\"published_at\":\"2026-12-21T10:00:00Z\",\"assets\":[{\"name\":\"" + name
                           + "\",\"size\":" + std::to_string(zip.size()) + ",\"browser_download_url\":\""
                           + server->url("/download/" + name) + "\""
                           + (digest.empty() ? std::string() : ",\"digest\":\"sha256:" + digest + "\"")
                           + "},{\"name\":\"SHA256SUMS\",\"size\":" + std::to_string(sums.size())
                           + ",\"browser_download_url\":\"" + server->url("/download/SHA256SUMS") + "\"}]}";
            } else if (request.path == "/download/SHA256SUMS") {
                reply.contentType = "text/plain";
                reply.body = sums;
            } else if (request.path == "/download/" + name) {
                while (held)
                    std::this_thread::sleep_for(std::chrono::milliseconds(10));
                reply.contentType = "application/zip";
                reply.body = zip;
            } else {
                reply.status = 404;
            }
            return reply;
        });
    }
};

// Hugging Face with a small Mistral checkpoint at /<repo>/resolve/<commit>/<path>,
// and the manifest of it; beside it, at its own repository, a small 4-bit
// side file and its manifest.
struct MistralHub {
    std::map<std::string, std::string> files;
    ModelManifest manifest;
    std::string trunk4 = std::string(5000, 't');
    ModelManifest trunk4Manifest;
    // The requests for the checkpoint's files and for the side file.
    std::atomic<int> modelHits { 0 };
    std::atomic<int> trunk4Hits { 0 };
    // Set: every file waits until it is cleared.
    std::atomic<bool> held { false };
    std::unique_ptr<LoopbackHttpServer> server;

    ~MistralHub()
    {
        held = false;
        server.reset();
    }

    // `wrongHash`: the manifest's hash of the shard is not its bytes';
    // `wrongTrunk4`: nor the side file's.
    explicit MistralHub(bool wrongHash = false, bool wrongTrunk4 = false)
    {
        files["params.json"] = R"({"dim": 4096})";
        files["tekken.json"] = R"({"config": {}})";
        files["consolidated-00001-of-00001.safetensors"] = std::string(6000, 'm');
        manifest.format = 1;
        for (const auto& [name, bytes] : files) {
            ModelFile file;
            file.dir = MistralModel::kDir;
            file.name = name;
            file.size = static_cast<int64_t>(bytes.size());
            file.sha256 = wrongHash && name.find("safetensors") != std::string::npos
                            ? std::string(64, 'a')
                            : Sha256::hex(bytes.data(), bytes.size());
            file.repo = MistralModel::kRepo;
            file.commit = MistralModel::kCommit;
            file.path = name;
            manifest.files.push_back(file);
        }
        trunk4Manifest.format = 1;
        ModelFile side;
        side.dir = MistralModel::kTrunk4Dir;
        side.name = MistralModel::kTrunk4Name;
        side.size = static_cast<int64_t>(trunk4.size());
        side.sha256 = wrongTrunk4 ? std::string(64, 'a') : Sha256::hex(trunk4.data(), trunk4.size());
        side.repo = MistralModel::kTrunk4Repo;
        side.commit = MistralModel::kTrunk4Commit;
        side.path = MistralModel::kTrunk4Name;
        trunk4Manifest.files.push_back(side);
        server = std::make_unique<LoopbackHttpServer>([this](const LoopbackHttpServer::Request& request) {
            while (held)
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            LoopbackHttpServer::Reply reply;
            if (request.path == std::string("/") + MistralModel::kTrunk4Repo + "/resolve/" + MistralModel::kTrunk4Commit
                                    + "/" + MistralModel::kTrunk4Name) {
                ++trunk4Hits;
                reply.body = trunk4;
                return reply;
            }
            const std::string prefix = std::string("/") + MistralModel::kRepo + "/resolve/" + MistralModel::kCommit + "/";
            const auto found = request.path.rfind(prefix, 0) == 0 ? files.find(request.path.substr(prefix.size()))
                                                                  : files.end();
            if (found == files.end()) {
                reply.status = 404;
                return reply;
            }
            ++modelHits;
            reply.body = found->second;
            return reply;
        });
    }

    void serve(ServerController& controller) const
    {
        controller.setMistralManifest(manifest);
        controller.setMistralTrunk4Manifest(trunk4Manifest);
        controller.setMistralModelBaseUrl(server->url(""));
    }
};

template <typename T>
void collect(Widget* root, std::vector<T*>& found)
{
    for (Widget* child : root->children()) {
        if (auto* match = dynamic_cast<T*>(child))
            found.push_back(match);
        collect(child, found);
    }
}

bool shown(const Widget* widget, const Widget* root)
{
    for (const Widget* w = widget; w; w = w->parentWidget()) {
        if (w->isHidden())
            return false;
        if (w == root)
            return true;
    }
    return false;
}

// The first button saying `text` that is on show under `root`.
PushButton* shownButton(Widget* root, const std::string& text)
{
    std::vector<PushButton*> buttons;
    collect(root, buttons);
    for (PushButton* b : buttons)
        if (b->text() == text && shown(b, root))
            return b;
    return nullptr;
}

bool labelShown(Widget* root, const std::string& part)
{
    std::vector<Label*> labels;
    collect(root, labels);
    for (Label* label : labels)
        if (contains(label->text(), part) && shown(label, root))
            return true;
    return false;
}

// A NibblerApp on the two servers' settings, GitHub's releases at loopback
// stand-ins that have none (Qwen's and Mistral's).
struct App {
    MainWindow window;
    LoopbackHttpServer github { noRelease() };
    std::unique_ptr<NibblerApp> app;

    explicit App(TwoServers& two)
    {
        app = std::make_unique<NibblerApp>(&window, nullptr, two.settings.server());
        app->controller()->setReleaseUrl(github.url("/qwen"));
        app->controller()->setMistralReleaseUrl(github.url("/mistral"));
    }
    ~App() { app->shutdown(); }

    // The This PC step through: the page's own check left to end, its
    // answer made up.
    bool passPc()
    {
        ServerController* controller = app->controller();
        if (!runUntil([controller] { return !controller->pcCheckRunning(); }))
            return false;
        controller->setPcCheck(passingPc());
        return app->setup()->canGoOn();
    }
};

// A SetupPage on its own, as Home opens it, on the two servers' settings.
struct Page {
    LoopbackHttpServer github { noRelease() };
    ServerController controller;
    SetupPage page;

    explicit Page(TwoServers& two)
        : controller(two.settings.server())
        , page(&controller, two.settings.server(), nullptr)
    {
        controller.setReleaseUrl(github.url("/qwen"));
        controller.setMistralReleaseUrl(github.url("/mistral"));
        page.setGeometry(Rect(0, 0, 900, 788));
    }

    bool passPc()
    {
        if (!runUntil([this] { return !controller.pcCheckRunning(); }))
            return false;
        controller.setPcCheck(passingPc());
        return page.canGoOn();
    }
};

} // namespace

NIBBLER_INIT_TEST_CASE()
{
    MainThread::adopt();
    Services::instance().initialize();
    ThemeManager::instance().attachSettings(Services::instance().settings()->personalization());
    application = std::make_unique<Application>("Nibbler test", Size(1000, 800));
}

NIBBLER_CLEANUP_TEST_CASE()
{
    application.reset();
    Services::instance().shutdown();
}

// The first step: a card for each model, those installed ticked (Qwen where
// none is); none ticked, Next waits and says why; the steps' names follow
// what is ticked.
NIBBLER_TEST_CASE(theChooseStepTakesQwenMistralOrBothButNotNone)
{
    TwoServers two;
    NIBBLER_VERIFY(two.ready);
    Page fixture(two);
    SetupPage& page = fixture.page;
    NIBBLER_COMPARE(page.currentStep(), SetupPage::ChooseStep);
    // The Qwen server is there (its model not yet): ticked; Mistral not.
    NIBBLER_VERIFY(page.ticked(ServerKind::Qwen));
    NIBBLER_VERIFY(!page.ticked(ServerKind::Mistral));
    NIBBLER_VERIFY(page.canGoOn());
    NIBBLER_COMPARE(page.stepNames(),
                    (std::vector<std::string>{ "Choose models", "This PC", "Server", "Model", "Done" }));
    // No Back on the first step; no Cancel without an installation to go
    // back to.
    NIBBLER_VERIFY(!shownButton(&page, "Back"));
    NIBBLER_VERIFY(!shownButton(&page, "Cancel"));
    NIBBLER_VERIFY(!page.canCancel());

    // None: Next waits, and the line beside it says why.
    page.tick(ServerKind::Qwen, false);
    NIBBLER_VERIFY(!page.canGoOn());
    NIBBLER_COMPARE(page.waitingText(), std::string("Tick at least one model to go on."));
    NIBBLER_VERIFY(labelShown(&page, "Tick at least one model"));
    page.clickNext();
    NIBBLER_COMPARE(page.currentStep(), SetupPage::ChooseStep);

    // Both: the steps carry both.
    page.tick(ServerKind::Qwen, true);
    page.tick(ServerKind::Mistral, true);
    NIBBLER_VERIFY(page.canGoOn());
    NIBBLER_VERIFY(page.waitingText().empty());
    NIBBLER_COMPARE(page.stepNames(),
                    (std::vector<std::string>{ "Choose models", "This PC", "Servers", "Models", "Done" }));
    page.clickNext();
    NIBBLER_COMPARE(page.currentStep(), SetupPage::PcStep);
    // This PC: Mistral 5 Nano's own need said too.
    NIBBLER_VERIFY(fixture.passPc());
    page.activateLayout();
    NIBBLER_VERIFY(labelShown(&page, "Mistral 5 Nano needs a 64 GB GPU share"));
    // Back: the choice again, as ticked.
    page.clickBack();
    NIBBLER_COMPARE(page.currentStep(), SetupPage::ChooseStep);
    NIBBLER_VERIFY(page.ticked(ServerKind::Mistral));
    // Nothing kept by the choice itself.
    NIBBLER_VERIFY(!two.settings.server()->setupDone());
    NIBBLER_COMPARE(fixture.controller.kind(), ServerKind::Qwen);
}

// Mistral 5 Nano alone: its server card (no release in public: the folder,
// checked) and its model card (a folder, checked), each done once it is;
// the Models step's Next keeps the folders and makes it the active model;
// Finish loads it.
NIBBLER_TEST_CASE(theMistralSetupChecksBothFoldersBeforeItKeepsThem)
{
    TwoServers two;
    NIBBLER_VERIFY(two.ready);
    Page fixture(two);
    SetupPage& page = fixture.page;
    MistralSetupCards* mistral = page.mistral();
    page.tick(ServerKind::Qwen, false);
    page.tick(ServerKind::Mistral, true);
    page.clickNext();
    NIBBLER_VERIFY(fixture.passPc());
    page.clickNext();
    NIBBLER_COMPARE(page.currentStep(), SetupPage::ServerStep);
    page.activateLayout();
    // Its card alone, under the step's own title.
    NIBBLER_VERIFY(labelShown(&page, "Install the Mistral 5 Nano server"));
    NIBBLER_VERIFY(!labelShown(&page, "Install location"));

    // No release in public: said so, and the folder offered instead.
    NIBBLER_VERIFY(runUntil([&] { return fixture.controller.mistralReleaseKnown(); }));
    NIBBLER_VERIFY(fixture.controller.mistralRelease().none);
    NIBBLER_VERIFY(contains(mistral->releaseText(), "No public Mistral 5 Nano server release yet"));
    NIBBLER_COMPARE(mistral->serverSource(), MistralSetupCards::Source::Folder);
    NIBBLER_VERIFY(mistral->errorText().empty());
    NIBBLER_VERIFY(!page.canGoOn());
    NIBBLER_COMPARE(page.waitingText(), std::string("Choose a folder for the Mistral 5 Nano server."));

    // A folder without the server: said so.
    mistral->useServerFolder(two.path() + "/nothing");
    NIBBLER_VERIFY(runUntil([&] { return !mistral->probing(); }));
    NIBBLER_VERIFY(!mistral->serverOk());
    NIBBLER_VERIFY(contains(mistral->serverText(), "There is no"));
    NIBBLER_VERIFY(contains(page.waitingText(), "choose another"));
    // The Qwen server's program is not the Mistral one.
    mistral->useServerFolder(two.qwenRoot);
    NIBBLER_VERIFY(runUntil([&] { return !mistral->probing(); }));
    NIBBLER_VERIFY(!mistral->serverOk());
    // The stand-in as Nano, in its folder's bin: its version, and the card
    // done.
    mistral->useServerFolder(two.nanoFolder);
    NIBBLER_VERIFY(runUntil([&] { return !mistral->probing(); }));
    NIBBLER_VERIFY(mistral->serverOk());
    NIBBLER_VERIFY(contains(mistral->serverText(), "The Mistral 5 Nano server 0.4.8."));
    NIBBLER_VERIFY(!mistral->serverChoiceOpen());
    page.activateLayout();
    NIBBLER_VERIFY(labelShown(&page, "Mistral 5 Nano server 0.4.8 is installed"));
    NIBBLER_VERIFY(page.canGoOn());
    // Change opens the choice again; "Keep it as it is" closes it.
    mistral->changeServer(true);
    NIBBLER_VERIFY(mistral->serverChoiceOpen());
    NIBBLER_VERIFY(page.canGoOn());
    mistral->changeServer(false);
    NIBBLER_VERIFY(!mistral->serverChoiceOpen());
    page.clickNext();
    NIBBLER_COMPARE(page.currentStep(), SetupPage::ModelStep);

    // The download where it can be had, to begin with; a folder without
    // the files, then the one with them.
    NIBBLER_COMPARE(mistral->modelSource(), MistralSetupCards::Source::Download);
    NIBBLER_VERIFY(contains(page.waitingText(), "Download Mistral 5 Nano's model"));
    mistral->useModelFolder(two.path() + "/empty");
    NIBBLER_VERIFY(!mistral->modelOk());
    NIBBLER_VERIFY(!page.canGoOn());
    mistral->useModelFolder(two.nanoModel);
    NIBBLER_VERIFY(mistral->modelOk());
    NIBBLER_VERIFY(contains(mistral->modelText(), "1 file"));
    NIBBLER_VERIFY(!mistral->modelChoiceOpen());
    NIBBLER_VERIFY(page.canGoOn());
    // The 4-bit trunk is the user's to tick, its side file's size beside it.
    NIBBLER_VERIFY(!mistral->trunk4Ticked());
    NIBBLER_VERIFY(contains(mistral->trunk4Text(), "Faster writing, a little less exact. Downloads "));

    // Next: kept where they are, the setup marked done; the Qwen server has
    // no model here, so Mistral 5 Nano is the active model already.
    int kept = 0;
    ScopedConnection keptConnection = page.progressKept.connect([&kept] { ++kept; });
    page.clickNext();
    NIBBLER_COMPARE(page.currentStep(), SetupPage::DoneStep);
    NIBBLER_COMPARE(kept, 1);
    NIBBLER_VERIFY(two.settings.server()->setupDone());
    NIBBLER_COMPARE(two.settings.server()->mistralServerFolder(), two.nanoFolder);
    NIBBLER_COMPARE(two.settings.server()->mistralModelFolder(), two.nanoModel);
    NIBBLER_COMPARE(fixture.controller.kind(), ServerKind::Mistral);
    NIBBLER_VERIFY(!fixture.controller.mistralSettings().trunk4);
    NIBBLER_VERIFY(!Paths::isFile(fixture.controller.mistralTrunk4File()));
    // Done: no choice of active model (the Qwen model is not there), what
    // Mistral 5 Nano takes of the memory said instead of a check.
    page.activateLayout();
    NIBBLER_VERIFY(!page.activeModelShown());
    NIBBLER_VERIFY(labelShown(&page, "Mistral 5 Nano takes about 55 to 61 GB"));

    bool loadNow = false;
    int finished = 0;
    ScopedConnection connection = page.finished.connect([&](bool load) {
        ++finished;
        loadNow = load;
    });
    page.clickNext();
    NIBBLER_COMPARE(finished, 1);
    NIBBLER_VERIFY(loadNow);
    NIBBLER_COMPARE(fixture.controller.kind(), ServerKind::Mistral);
    NIBBLER_VERIFY(fixture.controller.installation().isMistral());
    NIBBLER_VERIFY(fixture.controller.installation().ready());
    NIBBLER_COMPARE(fixture.controller.status().state, ServerState::Stopped);
}

NIBBLER_TEST_CASE(theMistralServersReleaseIsInstalledBesideTheQwenServer)
{
    TwoServers two;
    NIBBLER_VERIFY(two.ready);
    const std::string zip = makeMistralPackage(two.path(), "0.5.0");
    NIBBLER_VERIFY(!zip.empty());
    const std::string bytes = fileText(zip);
    const std::string sha = Sha256::hex(bytes.data(), bytes.size());
    // No digest on the asset: the SHA-256 from the release's SHA256SUMS.
    MistralGitHub github(zip, sha, false);
    ServerController controller(two.settings.server());
    controller.setMistralReleaseUrl(github.server->url("/latest"));
    // The cards' widgets outlive the cards, as on the setup page.
    Widget parent;
    MistralSetupCards cards(&controller, two.settings.server(), nullptr);
    cards.buildServerCard(&parent);
    cards.reset();
    cards.enterServers();
    // The download is the choice to begin with.
    NIBBLER_COMPARE(cards.serverSource(), MistralSetupCards::Source::Download);
    NIBBLER_VERIFY(runUntil([&] { return controller.mistralReleaseKnown(); }));
    NIBBLER_VERIFY(controller.mistralRelease().release.has_value());
    NIBBLER_COMPARE(controller.mistralRelease().release->zipSha256, sha);
    NIBBLER_VERIFY(contains(cards.releaseText(), "Version 0.5.0"));
    NIBBLER_VERIFY(contains(cards.serverWaiting(), "Install the Mistral 5 Nano server"));
    NIBBLER_VERIFY(!cards.serverReady());

    int finished = 0;
    bool ok = false;
    ScopedConnection connection = controller.mistralInstallFinished.connect([&](const PackageResult& result) {
        ++finished;
        ok = result.ok;
    });
    cards.installServer();
    NIBBLER_VERIFY(runUntil([&] { return finished == 1; }));
    NIBBLER_VERIFY(ok);
    // Beside the Qwen server's folder, its program probed as the Nano one.
    const std::string root = controller.mistralRoot();
    NIBBLER_COMPARE(root, ModelFolder::normalized(two.path() + "/Nibbler-Mistral"));
    NIBBLER_VERIFY(Paths::isFile(root + "/bin/nibbler.exe"));
    NIBBLER_COMPARE(two.settings.server()->mistralServerFolder(), root);
    NIBBLER_VERIFY(runUntil([&] { return !cards.probing(); }));
    NIBBLER_VERIFY(cards.serverOk());
    NIBBLER_VERIFY(cards.serverReady());
    NIBBLER_VERIFY(!cards.serverChoiceOpen());
    // The Qwen server is untouched, and still the one that runs.
    NIBBLER_COMPARE(controller.kind(), ServerKind::Qwen);
    NIBBLER_VERIFY(Paths::isFile(two.qwenRoot + "/bin/nibbler.exe"));
}

NIBBLER_TEST_CASE(aReleaseWhosePackageFailsItsChecksumInstallsNothing)
{
    TwoServers two;
    NIBBLER_VERIFY(two.ready);
    const std::string zip = makeMistralPackage(two.path(), "0.5.0");
    NIBBLER_VERIFY(!zip.empty());
    MistralGitHub github(zip, std::string(64, 'a'), true);
    ServerController controller(two.settings.server());
    controller.setMistralReleaseUrl(github.server->url("/latest"));
    // The cards' widgets outlive the cards, as on the setup page.
    Widget parent;
    MistralSetupCards cards(&controller, two.settings.server(), nullptr);
    cards.buildServerCard(&parent);
    cards.reset();
    cards.enterServers();
    NIBBLER_VERIFY(runUntil([&] { return controller.mistralReleaseKnown(); }));
    NIBBLER_VERIFY(controller.mistralRelease().release.has_value());
    int finished = 0;
    ScopedConnection connection = controller.mistralInstallFinished.connect([&](const PackageResult&) { ++finished; });
    cards.installServer();
    NIBBLER_VERIFY(runUntil([&] { return finished == 1; }));
    NIBBLER_VERIFY(!cards.errorText().empty());
    NIBBLER_VERIFY(!cards.serverOk());
    NIBBLER_VERIFY(!cards.serverReady());
    NIBBLER_VERIFY(!Paths::isFile(controller.mistralRoot() + "/bin/nibbler.exe"));
    NIBBLER_VERIFY(two.settings.server()->mistralServerFolder().empty());
}

NIBBLER_TEST_CASE(theMistralModelIsDownloadedIntoAFolderOfItsOwn)
{
    TwoServers two;
    NIBBLER_VERIFY(two.ready);
    MistralHub hub;
    ServerController controller(two.settings.server());
    hub.serve(controller);
    LoopbackHttpServer github(noRelease());
    controller.setMistralReleaseUrl(github.url("/latest"));
    // The cards' widgets outlive the cards, as on the setup page.
    Widget parent;
    MistralSetupCards cards(&controller, two.settings.server(), nullptr);
    cards.buildModelCard(&parent);
    cards.reset();
    NIBBLER_COMPARE(cards.modelSource(), MistralSetupCards::Source::Download);
    NIBBLER_VERIFY(contains(cards.downloadText(), MistralModel::kRepo));
    NIBBLER_VERIFY(contains(cards.downloadText(), "3 files"));
    NIBBLER_VERIFY(!cards.modelReady());

    // A folder picked for it: a folder of the repository's name in it.
    cards.useDownloadFolder(two.path() + "/Models");
    const std::string target = ModelFolder::normalized(two.path() + "/Models/" + MistralModel::kFolderName);
    NIBBLER_COMPARE(cards.downloadTarget(), target);
    int finished = 0;
    bool ok = false;
    ScopedConnection connection = controller.mistralModelFinished.connect([&](const ModelInstallResult& result) {
        ++finished;
        ok = result.ok;
    });
    cards.downloadModel();
    NIBBLER_VERIFY(runUntil([&] { return finished == 1; }));
    NIBBLER_VERIFY(ok);
    NIBBLER_COMPARE(fileText(target + "/params.json"), hub.files["params.json"]);
    NIBBLER_COMPARE(two.settings.server()->mistralModelFolder(), target);
    NIBBLER_VERIFY(cards.modelOk());
    NIBBLER_VERIFY(cards.modelReady());
    NIBBLER_VERIFY(!cards.modelChoiceOpen());
    NIBBLER_VERIFY(controller.inspectMistralModel(target).complete());
    // That folder picked again: the folder itself, the files in it.
    NIBBLER_COMPARE(controller.mistralModelFolderFor(target), target);
}

// A file of the right name and size but other bytes in the folder picked
// for the download is the user's: the job leaves it as it is and says so,
// the button turns into Replace it, and only that click replaces it.
NIBBLER_TEST_CASE(aFileThatDiffersInThePickedFolderIsReplacedOnlyOnTheUsersWord)
{
    TwoServers two;
    NIBBLER_VERIFY(two.ready);
    MistralHub hub;
    ServerController controller(two.settings.server());
    hub.serve(controller);
    LoopbackHttpServer github(noRelease());
    controller.setMistralReleaseUrl(github.url("/latest"));
    // The cards' widgets outlive the cards, as on the setup page.
    Widget parent;
    MistralSetupCards cards(&controller, two.settings.server(), nullptr);
    cards.buildModelCard(&parent);
    cards.reset();
    cards.useDownloadFolder(two.path() + "/Models");
    const std::string target = cards.downloadTarget();
    const std::string theirs(hub.files["params.json"].size(), 'p');
    Paths::makePath(target);
    NIBBLER_VERIFY(Paths::writeFileAtomically(target + "/params.json", theirs));

    int finished = 0;
    ModelInstallResult last;
    ScopedConnection connection = controller.mistralModelFinished.connect([&](const ModelInstallResult& result) {
        ++finished;
        last = result;
    });
    cards.downloadModel();
    NIBBLER_VERIFY(runUntil([&] { return finished == 1; }));
    NIBBLER_VERIFY(!last.ok);
    NIBBLER_COMPARE(last.differing, std::vector<std::string> { std::string(MistralModel::kDir) + "/params.json" });
    NIBBLER_COMPARE(fileText(target + "/params.json"), theirs);
    // The other two are there, downloaded.
    NIBBLER_COMPARE(fileText(target + "/tekken.json"), hub.files["tekken.json"]);
    NIBBLER_VERIFY(contains(cards.errorText(), "params.json in "));
    NIBBLER_VERIFY(contains(cards.errorText(), "replaced only when you agree"));
    NIBBLER_COMPARE(cards.downloadButtonText(), std::string("Replace it"));
    NIBBLER_VERIFY(!cards.modelOk());
    NIBBLER_VERIFY(two.settings.server()->mistralModelFolder().empty());

    // The click on Replace it: Nibbler's version in its place.
    cards.downloadModel();
    NIBBLER_VERIFY(runUntil([&] { return finished == 2; }));
    NIBBLER_VERIFY(last.ok);
    NIBBLER_COMPARE(fileText(target + "/params.json"), hub.files["params.json"]);
    NIBBLER_COMPARE(two.settings.server()->mistralModelFolder(), target);
    NIBBLER_VERIFY(cards.modelOk());
    NIBBLER_VERIFY(cards.downloadButtonText() != "Replace it");
}

NIBBLER_TEST_CASE(aDownloadedShardWithTheWrongHashIsNotKept)
{
    TwoServers two;
    NIBBLER_VERIFY(two.ready);
    MistralHub hub(true);
    ServerController controller(two.settings.server());
    hub.serve(controller);
    // The cards' widgets outlive the cards, as on the setup page.
    Widget parent;
    MistralSetupCards cards(&controller, two.settings.server(), nullptr);
    cards.buildModelCard(&parent);
    cards.reset();
    int finished = 0;
    ScopedConnection connection = controller.mistralModelFinished.connect([&](const ModelInstallResult&) { ++finished; });
    cards.downloadModel();
    NIBBLER_VERIFY(runUntil([&] { return finished == 1; }));
    NIBBLER_VERIFY(!cards.errorText().empty());
    NIBBLER_VERIFY(!cards.modelOk());
    NIBBLER_VERIFY(!cards.modelReady());
    NIBBLER_VERIFY(two.settings.server()->mistralModelFolder().empty());
}

// The 4-bit trunk's tick while the model's files download: its side file
// waits for them and follows by itself, into the Mistral server's own
// folder, not the model's; the one cache vouches for both.
NIBBLER_TEST_CASE(theFourBitTicksSideFileFollowsTheModelsDownload)
{
    TwoServers two;
    NIBBLER_VERIFY(two.ready);
    MistralHub hub;
    ServerController controller(two.settings.server());
    hub.serve(controller);
    // The cards' widgets outlive the cards, as on the setup page.
    Widget parent;
    MistralSetupCards cards(&controller, two.settings.server(), nullptr);
    cards.buildModelCard(&parent);
    cards.reset();
    NIBBLER_VERIFY(!cards.trunk4Ticked());
    NIBBLER_VERIFY(!cards.trunk4Ok());
    NIBBLER_VERIFY(contains(cards.trunk4Text(), "Downloads "));
    const std::string target = cards.downloadTarget();

    hub.held = true;
    cards.downloadModel();
    NIBBLER_VERIFY(controller.mistralModelInstallRunning());
    cards.useTrunk4(true);
    NIBBLER_VERIFY(cards.trunk4Ticked());
    NIBBLER_VERIFY(cards.trunk4Queued());
    NIBBLER_VERIFY(!controller.mistralTrunk4InstallRunning());
    NIBBLER_VERIFY(contains(cards.trunk4Text(), "once the other download is done"));
    hub.held = false;
    NIBBLER_VERIFY(runUntil([&] { return cards.trunk4Ok() && !cards.trunk4Queued() && !controller.installing(); }));
    NIBBLER_VERIFY(cards.modelOk());
    NIBBLER_VERIFY(cards.modelReady());
    const std::string side = controller.mistralRoot() + "/models/trunk4/trunk-nvfp4.safetensors";
    NIBBLER_COMPARE(controller.mistralTrunk4File(), side);
    NIBBLER_COMPARE(fileText(side), hub.trunk4);
    NIBBLER_VERIFY(!Paths::isFile(target + "/" + MistralModel::kTrunk4Name));
    NIBBLER_VERIFY(controller.inspectMistralModel(target).complete());
    NIBBLER_VERIFY(contains(cards.trunk4Text(), "Its side file is downloaded."));

    // Unticked and ticked again: nothing more to fetch.
    const int hits = hub.trunk4Hits.load();
    cards.useTrunk4(false);
    cards.useTrunk4(true);
    NIBBLER_VERIFY(!controller.installing());
    NIBBLER_VERIFY(cards.modelReady());
    NIBBLER_COMPARE(hub.trunk4Hits.load(), hits);
}

// Ticked with the model's files in a folder of the user's: only the side
// file downloads, the Models step waits for it, and its Next turns the
// 4-bit trunk on with that file.
NIBBLER_TEST_CASE(theFourBitTickWithAModelFolderDownloadsOnlyTheSideFile)
{
    TwoServers two;
    NIBBLER_VERIFY(two.ready);
    MistralHub hub;
    Page fixture(two);
    SetupPage& page = fixture.page;
    ServerController& controller = fixture.controller;
    hub.serve(controller);
    MistralSetupCards* mistral = page.mistral();
    page.tick(ServerKind::Qwen, false);
    page.tick(ServerKind::Mistral, true);
    page.clickNext();
    NIBBLER_VERIFY(fixture.passPc());
    page.clickNext();
    mistral->useServerFolder(two.nanoFolder);
    NIBBLER_VERIFY(runUntil([&] { return mistral->serverReady(); }));
    page.clickNext();
    NIBBLER_COMPARE(page.currentStep(), SetupPage::ModelStep);
    mistral->useModelFolder(two.nanoModel);
    NIBBLER_VERIFY(mistral->modelOk());
    NIBBLER_VERIFY(page.canGoOn());
    NIBBLER_VERIFY(!mistral->trunk4Ticked());

    hub.held = true;
    mistral->useTrunk4(true);
    NIBBLER_VERIFY(controller.mistralTrunk4InstallRunning());
    NIBBLER_VERIFY(!page.canGoOn());
    NIBBLER_VERIFY(contains(page.waitingText(), "Wait for the 4-bit side file"));
    hub.held = false;
    NIBBLER_VERIFY(runUntil([&] { return !controller.installing() && page.canGoOn(); }));
    NIBBLER_COMPARE(hub.modelHits.load(), 0);
    NIBBLER_VERIFY(hub.trunk4Hits.load() >= 1);
    NIBBLER_VERIFY(!std::filesystem::exists(Paths::toFsPath(controller.mistralRoot() + "/models/" + MistralModel::kDir)));
    NIBBLER_COMPARE(fileText(controller.mistralTrunk4File()), hub.trunk4);

    page.clickNext();
    NIBBLER_COMPARE(page.currentStep(), SetupPage::DoneStep);
    NIBBLER_COMPARE(two.settings.server()->mistralModelFolder(), two.nanoModel);
    const MistralSettings kept = controller.mistralSettings();
    NIBBLER_VERIFY(kept.trunk4);
    NIBBLER_COMPARE(kept.trunk4File, Paths::toNative(controller.mistralTrunk4File()));
}

// A side file whose bytes are not the pinned SHA-256's is not kept: the
// tick goes off again and says why.
NIBBLER_TEST_CASE(aSideFileWithTheWrongHashUnticksTheFourBitTrunk)
{
    TwoServers two;
    NIBBLER_VERIFY(two.ready);
    MistralHub hub(false, true);
    ServerController controller(two.settings.server());
    hub.serve(controller);
    // The cards' widgets outlive the cards, as on the setup page.
    Widget parent;
    MistralSetupCards cards(&controller, two.settings.server(), nullptr);
    cards.buildModelCard(&parent);
    cards.reset();
    cards.useTrunk4(true);
    NIBBLER_VERIFY(runUntil([&] { return !controller.installing(); }));
    NIBBLER_VERIFY(!cards.trunk4Ticked());
    NIBBLER_VERIFY(!cards.trunk4Ok());
    NIBBLER_VERIFY(contains(cards.trunk4Text(), "its sha256 differs"));
    NIBBLER_VERIFY(!Paths::isFile(controller.mistralTrunk4File()));
    NIBBLER_VERIFY(!Paths::isFile(controller.mistralTrunk4File() + ".part"));
}

// One job at a time: a download asked for while another job runs waits
// for it and starts by itself -- the Mistral model's behind the Mistral
// server's install, the Qwen model's behind the Mistral model's download.
NIBBLER_TEST_CASE(aSecondJobWaitsForTheFirstAndStartsByItself)
{
    TwoServers two;
    NIBBLER_VERIFY(two.ready);
    const std::string zip = makeMistralPackage(two.path(), "0.5.0");
    NIBBLER_VERIFY(!zip.empty());
    const std::string bytes = fileText(zip);
    MistralGitHub github(zip, Sha256::hex(bytes.data(), bytes.size()), true);
    MistralHub hub;
    Page fixture(two);
    SetupPage& page = fixture.page;
    ServerController& controller = fixture.controller;
    controller.setMistralReleaseUrl(github.server->url("/latest"));
    hub.serve(controller);
    MistralSetupCards* mistral = page.mistral();
    page.tick(ServerKind::Mistral, true);
    page.clickNext();
    NIBBLER_VERIFY(fixture.passPc());
    page.clickNext();
    NIBBLER_COMPARE(page.currentStep(), SetupPage::ServerStep);
    NIBBLER_VERIFY(runUntil([&] { return controller.mistralReleaseKnown(); }));

    // The server's package held at GitHub: its model's download waits.
    github.held = true;
    mistral->installServer();
    NIBBLER_VERIFY(controller.mistralInstallRunning());
    mistral->downloadModel();
    NIBBLER_VERIFY(mistral->downloadQueued());
    NIBBLER_VERIFY(!controller.mistralModelInstallRunning());
    github.held = false;
    NIBBLER_VERIFY(runUntil([&] { return !mistral->downloadQueued() && !controller.installing(); }));
    NIBBLER_VERIFY(mistral->serverOk() || runUntil([&] { return mistral->serverOk(); }));
    NIBBLER_VERIFY(runUntil([&] { return mistral->modelOk(); }));

    // Again with the model's files held at Hugging Face, and the Qwen
    // model's folder asked for meanwhile: it waits, then goes in.
    page.clickNext();
    NIBBLER_COMPARE(page.currentStep(), SetupPage::ModelStep);
    // The first download's copy gone: the second fetches its files, and so
    // waits on the hold, rather than linking them in a moment (which ended
    // it, now and then, before the Qwen model's folder was asked for).
    std::error_code removed;
    std::filesystem::remove_all(Paths::toFsPath(controller.mistralRoot() + "/models/" + MistralModel::kDir), removed);
    NIBBLER_VERIFY(!removed);
    mistral->changeModel(true);
    mistral->useDownloadFolder(two.path() + "/Other");
    hub.held = true;
    mistral->downloadModel();
    NIBBLER_VERIFY(controller.mistralModelInstallRunning());
    page.useModelFolder(two.path() + "/source");
    NIBBLER_VERIFY(runUntil([&] { return !controller.modelSourceScanning(); }));
    page.activateLayout();
    PushButton* use = shownButton(&page, "Use these files");
    if (!use)
        use = shownButton(&page, "Use this folder");
    NIBBLER_VERIFY(use != nullptr);
    use->clicked.emit();
    NIBBLER_VERIFY(contains(page.waitingText(), "Qwen4-35B-A3B's download starts once the other one is done"));
    NIBBLER_VERIFY(!controller.installation().modelsComplete());
    hub.held = false;
    NIBBLER_VERIFY(runUntil([&] { return controller.installation().modelsComplete() && !controller.installing(); }));
    NIBBLER_VERIFY(mistral->modelOk());
    NIBBLER_VERIFY(page.canGoOn());
}

// Both: every step carries both models' cards, each step through once both
// are; Back walks every step back to the choice; the Done step asks for the
// active model, and Finish makes it the one that starts.
NIBBLER_TEST_CASE(bothModelsShareEveryStepAndDoneAsksForTheActiveModel)
{
    TwoServers two;
    NIBBLER_VERIFY(two.ready);
    App fixture(two);
    NibblerApp& app = *fixture.app;
    SetupPage* setup = app.setup();
    ServerController* controller = app.controller();
    app.start();
    // A first start: the setup, on the choice.
    NIBBLER_VERIFY(!setup->isHidden());
    NIBBLER_COMPARE(setup->currentStep(), SetupPage::ChooseStep);
    setup->tick(ServerKind::Mistral, true);
    setup->clickNext();
    NIBBLER_VERIFY(fixture.passPc());
    setup->clickNext();

    // Servers: the Qwen server (there) and the Mistral server's card, each
    // under its name; Next waits for the Mistral one.
    NIBBLER_COMPARE(setup->currentStep(), SetupPage::ServerStep);
    setup->activateLayout();
    NIBBLER_VERIFY(labelShown(setup, "Install the servers"));
    NIBBLER_VERIFY(labelShown(setup, "Nibbler server 0.4.10 is installed"));
    NIBBLER_VERIFY(runUntil([&] { return controller->mistralReleaseKnown(); }));
    setup->activateLayout();
    NIBBLER_VERIFY(labelShown(setup, "No public Mistral 5 Nano server release yet"));
    NIBBLER_VERIFY(!setup->canGoOn());
    NIBBLER_VERIFY(contains(setup->waitingText(), "Mistral 5 Nano server"));
    setup->mistral()->useServerFolder(two.nanoFolder);
    NIBBLER_VERIFY(runUntil([&] { return setup->mistral()->serverReady(); }));
    NIBBLER_VERIFY(setup->canGoOn());
    setup->clickNext();

    // Models: both cards; Next once both are in place.
    NIBBLER_COMPARE(setup->currentStep(), SetupPage::ModelStep);
    setup->activateLayout();
    NIBBLER_VERIFY(labelShown(setup, "Get the models"));
    NIBBLER_VERIFY(contains(setup->waitingText(), "Qwen4-35B-A3B"));
    NIBBLER_VERIFY(two.installQwenModel(*controller));
    NIBBLER_VERIFY(contains(setup->waitingText(), "Mistral 5 Nano"));
    setup->mistral()->useModelFolder(two.nanoModel);
    NIBBLER_VERIFY(setup->canGoOn());
    setup->clickNext();

    // Done: the active model asked for, Qwen to begin with; kept already.
    NIBBLER_COMPARE(setup->currentStep(), SetupPage::DoneStep);
    NIBBLER_VERIFY(two.settings.server()->setupDone());
    NIBBLER_COMPARE(two.settings.server()->mistralServerFolder(), two.nanoFolder);
    NIBBLER_VERIFY(setup->activeModelShown());
    NIBBLER_COMPARE(setup->activeModel(), ServerKind::Qwen);
    NIBBLER_COMPARE(controller->kind(), ServerKind::Qwen);

    // Back through every step to the choice, and on again.
    for (const SetupPage::Step step : { SetupPage::ModelStep, SetupPage::ServerStep, SetupPage::PcStep,
                                        SetupPage::ChooseStep }) {
        setup->clickBack();
        NIBBLER_COMPARE(setup->currentStep(), step);
    }
    NIBBLER_VERIFY(setup->ticked(ServerKind::Qwen) && setup->ticked(ServerKind::Mistral));
    for (int i = 0; i < 4; ++i) {
        NIBBLER_VERIFY(setup->canGoOn());
        setup->clickNext();
    }
    NIBBLER_COMPARE(setup->currentStep(), SetupPage::DoneStep);

    // Mistral as the active model, nothing loaded now: it is the one that
    // starts, now and at the next start, and nothing runs.
    setup->setActiveModel(ServerKind::Mistral);
    setup->loadNowBox()->setChecked(false);
    NIBBLER_VERIFY(setup->canGoOn());
    setup->clickNext();
    NIBBLER_VERIFY(setup->isHidden());
    NIBBLER_VERIFY(!app.navigation()->isHidden());
    NIBBLER_COMPARE(controller->kind(), ServerKind::Mistral);
    NIBBLER_VERIFY(controller->bothInstalled());
    NIBBLER_COMPARE(controller->status().state, ServerState::Stopped);
    ServerController next(two.settings.server());
    NIBBLER_COMPARE(next.kind(), ServerKind::Mistral);
}

// Qwen alone: its steps as before (one card a step), and the setup kept
// only at its Models step's Next.
NIBBLER_TEST_CASE(qwenAloneRunsItsStepsAsBefore)
{
    TwoServers two;
    NIBBLER_VERIFY(two.ready);
    App fixture(two);
    NibblerApp& app = *fixture.app;
    SetupPage* setup = app.setup();
    app.start();
    NIBBLER_VERIFY(setup->withQwen() && !setup->withMistral());
    setup->clickNext();
    NIBBLER_VERIFY(fixture.passPc());
    setup->clickNext();
    setup->activateLayout();
    NIBBLER_VERIFY(labelShown(setup, "Install the Nibbler server"));
    NIBBLER_VERIFY(!labelShown(setup, "Mistral 5 Nano"));
    setup->clickNext();
    NIBBLER_COMPARE(setup->currentStep(), SetupPage::ModelStep);
    NIBBLER_COMPARE(setup->waitingText(), std::string("Download the model, or use model files you already have."));
    NIBBLER_VERIFY(!two.settings.server()->setupDone());
    NIBBLER_VERIFY(two.installQwenModel(*app.controller()));
    setup->clickNext();
    NIBBLER_COMPARE(setup->currentStep(), SetupPage::DoneStep);
    NIBBLER_VERIFY(two.settings.server()->setupDone());
    NIBBLER_VERIFY(!setup->activeModelShown());
    setup->loadNowBox()->setChecked(false);
    setup->clickNext();
    NIBBLER_VERIFY(setup->isHidden());
    NIBBLER_COMPARE(app.controller()->kind(), ServerKind::Qwen);
}

// Stopped at Done: what is through is kept -- the next start opens on Home
// -- and Cancel, there once the setup is kept, goes back to Home.
NIBBLER_TEST_CASE(aCancelKeepsWhatIsThrough)
{
    TwoServers two;
    NIBBLER_VERIFY(two.ready);
    {
        App fixture(two);
        NibblerApp& app = *fixture.app;
        app.start();
        SetupPage* setup = app.setup();
        setup->tick(ServerKind::Mistral, true);
        // Nothing set up yet: no Cancel.
        NIBBLER_VERIFY(!setup->canCancel());
        setup->clickNext();
        NIBBLER_VERIFY(fixture.passPc());
        setup->clickNext();
        setup->mistral()->useServerFolder(two.nanoFolder);
        NIBBLER_VERIFY(runUntil([&] { return setup->mistral()->serverReady(); }));
        setup->clickNext();
        NIBBLER_VERIFY(two.installQwenModel(*app.controller()));
        setup->mistral()->useModelFolder(two.nanoModel);
        setup->clickNext();
        NIBBLER_COMPARE(setup->currentStep(), SetupPage::DoneStep);
        // Kept: Cancel now, Home on the Qwen server, Mistral there beside it.
        NIBBLER_VERIFY(setup->canCancel());
        setup->clickCancel();
        NIBBLER_VERIFY(setup->isHidden());
        NIBBLER_VERIFY(!app.navigation()->isHidden());
        NIBBLER_VERIFY(two.settings.server()->setupDone());
        NIBBLER_COMPARE(app.controller()->kind(), ServerKind::Qwen);
        NIBBLER_VERIFY(app.controller()->installation().ready());
        NIBBLER_VERIFY(app.controller()->kindInstalled(ServerKind::Mistral));
    }
    // The next start opens normally: no setup (and no model loaded here,
    // which would leave the stand-in running).
    two.settings.server()->setStartOnLaunch(false);
    App again(two);
    again.app->start();
    NIBBLER_VERIFY(again.app->setup()->isHidden());
    NIBBLER_VERIFY(!again.app->navigation()->isHidden());
}

NIBBLER_TEST_CASE(anExistingInstallationOpensOnHome)
{
    TwoServers two;
    NIBBLER_VERIFY(two.ready);
    two.settings.server()->setSetupDone(true);
    two.settings.server()->setStartOnLaunch(false);
    App fixture(two);
    fixture.app->start();
    NIBBLER_VERIFY(fixture.app->setup()->isHidden());
    NIBBLER_VERIFY(!fixture.app->navigation()->isHidden());
}

// A returning user with Qwen set up: Home's "Add" opens the same wizard on
// the choice, both ticked, Qwen marked installed; each step's Qwen cards
// say they are done, and only Mistral's ask for something.
NIBBLER_TEST_CASE(homesAddOpensTheWizardWithMistralTickedBesideTheInstalledQwen)
{
    TwoServers two;
    NIBBLER_VERIFY(two.ready);
    two.settings.server()->setSetupDone(true);
    two.settings.server()->setStartOnLaunch(false);
    App fixture(two);
    NibblerApp& app = *fixture.app;
    NIBBLER_VERIFY(two.installQwenModel(*app.controller()));
    app.start();
    NIBBLER_VERIFY(app.setup()->isHidden());
    app.home()->addMistralRequested.emit();
    SetupPage* setup = app.setup();
    NIBBLER_VERIFY(!setup->isHidden());
    NIBBLER_COMPARE(setup->currentStep(), SetupPage::ChooseStep);
    NIBBLER_VERIFY(setup->ticked(ServerKind::Qwen));
    NIBBLER_VERIFY(setup->ticked(ServerKind::Mistral));
    setup->activateLayout();
    NIBBLER_VERIFY(labelShown(setup, "Installed"));
    // An installation to go back to: Cancel from the start.
    NIBBLER_VERIFY(setup->canCancel());
    setup->clickNext();
    NIBBLER_VERIFY(fixture.passPc());
    setup->clickNext();
    // Servers: Qwen's done; the line beside Next is Mistral's.
    NIBBLER_VERIFY(runUntil([&] { return app.controller()->mistralReleaseKnown(); }));
    NIBBLER_VERIFY(contains(setup->waitingText(), "Mistral 5 Nano"));
    setup->mistral()->useServerFolder(two.nanoFolder);
    NIBBLER_VERIFY(runUntil([&] { return setup->mistral()->serverReady(); }));
    setup->clickNext();
    // Models: Qwen's in place; Mistral's asks.
    setup->activateLayout();
    NIBBLER_VERIFY(labelShown(setup, "The model is in place"));
    NIBBLER_VERIFY(contains(setup->waitingText(), "Mistral 5 Nano"));
    // Cancel: Home, nothing of Mistral kept (its model was not there).
    setup->clickCancel();
    NIBBLER_VERIFY(setup->isHidden());
    NIBBLER_VERIFY(two.settings.server()->mistralModelFolder().empty());
    NIBBLER_COMPARE(app.controller()->kind(), ServerKind::Qwen);
}

// Mistral 5 Nano the active model and Qwen ticked: the setup looks at the
// Qwen installation for its length, and Cancel makes Mistral the active
// model again.
NIBBLER_TEST_CASE(theSetupWorksOnQwenAndCancelPutsTheActiveModelBack)
{
    TwoServers two;
    NIBBLER_VERIFY(two.ready);
    two.setUpMistral();
    two.settings.server()->setSetupDone(true);
    two.settings.server()->setStartOnLaunch(false);
    {
        ServerController controller(two.settings.server());
        NIBBLER_VERIFY(two.installQwenModel(controller));
    }
    two.settings.server()->setServerKind("mistral");
    App fixture(two);
    NibblerApp& app = *fixture.app;
    app.start();
    NIBBLER_COMPARE(app.controller()->kind(), ServerKind::Mistral);
    app.home()->setupRequested.emit();
    SetupPage* setup = app.setup();
    // Both there: both ticked.
    NIBBLER_VERIFY(setup->ticked(ServerKind::Qwen));
    NIBBLER_VERIFY(setup->ticked(ServerKind::Mistral));
    setup->clickNext();
    NIBBLER_COMPARE(app.controller()->kind(), ServerKind::Qwen);
    NIBBLER_VERIFY(!app.controller()->installation().isMistral());
    NIBBLER_VERIFY(fixture.passPc());
    setup->clickNext();
    // Both servers there: Next at once.
    NIBBLER_VERIFY(runUntil([&] { return setup->canGoOn(); }));
    setup->clickCancel();
    NIBBLER_VERIFY(setup->isHidden());
    NIBBLER_COMPARE(app.controller()->kind(), ServerKind::Mistral);
}

// The fixed window: the Servers and Models steps with both models and
// nothing there yet -- their tallest -- fit the setup's window (900 x 820
// under a 32 px title bar).
NIBBLER_TEST_CASE(bothModelsStepsFitTheSetupsWindow)
{
    TwoServers two;
    NIBBLER_VERIFY(two.ready);
    Page fixture(two);
    SetupPage& page = fixture.page;
    page.tick(ServerKind::Mistral, true);
    page.clickNext();
    NIBBLER_VERIFY(fixture.passPc());
    page.activateLayout();
    std::cout << "   This PC with the Mistral note: " << page.heightForWidth(900) << " of " << 820 - 32 << " px\n";
    NIBBLER_VERIFY(page.heightForWidth(900) <= 820 - 32);
    page.clickNext();
    NIBBLER_VERIFY(runUntil([&] { return fixture.controller.mistralReleaseKnown(); }));
    page.activateLayout();
    std::cout << "   Servers with both: " << page.heightForWidth(900) << " of " << 820 - 32 << " px\n";
    NIBBLER_VERIFY(page.heightForWidth(900) <= 820 - 32);
    page.mistral()->useServerFolder(two.nanoFolder);
    NIBBLER_VERIFY(runUntil([&] { return page.mistral()->serverReady(); }));
    page.clickNext();
    page.activateLayout();
    std::cout << "   Models with both: " << page.heightForWidth(900) << " of " << 820 - 32 << " px\n";
    NIBBLER_VERIFY(page.heightForWidth(900) <= 820 - 32);
    page.mistral()->useModelFolder(two.path() + "/empty");
    page.activateLayout();
    std::cout << "   and a folder refused: " << page.heightForWidth(900) << " of " << 820 - 32 << " px\n";
    NIBBLER_VERIFY(page.heightForWidth(900) <= 820 - 32);
    NIBBLER_VERIFY(two.installQwenModel(fixture.controller));
    page.mistral()->useModelFolder(two.nanoModel);
    page.clickNext();
    page.activateLayout();
    std::cout << "   Done with the active model: " << page.heightForWidth(900) << " of " << 820 - 32 << " px\n";
    NIBBLER_VERIFY(page.heightForWidth(900) <= 820 - 32);
}

#ifdef _WIN32
namespace {

// The window's client area as the screen shows it, to a 32-bit BMP.
bool captureWindow(Window& window, const std::string& path)
{
    const auto hwnd = static_cast<HWND>(window.platformHandleRaw());
    if (!hwnd)
        return false;
    RECT client = {};
    GetClientRect(hwnd, &client);
    const int width = client.right - client.left;
    const int height = client.bottom - client.top;
    if (width <= 0 || height <= 0)
        return false;
    HDC screen = GetDC(nullptr);
    HDC memory = CreateCompatibleDC(screen);
    BITMAPINFO info = {};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP bitmap = CreateDIBSection(memory, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    HGDIOBJ old = SelectObject(memory, bitmap);
    // PW_CLIENTONLY | PW_RENDERFULLCONTENT: what DWM shows of a flip-model
    // swap chain.
    const BOOL printed = PrintWindow(hwnd, memory, 0x1 | 0x2);
    bool ok = false;
    if (printed && bits) {
        BITMAPFILEHEADER file = {};
        file.bfType = 0x4D42;
        file.bfOffBits = sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER);
        const DWORD size = static_cast<DWORD>(width) * static_cast<DWORD>(height) * 4;
        file.bfSize = file.bfOffBits + size;
        std::ofstream out(Paths::toFsPath(path), std::ios::binary);
        out.write(reinterpret_cast<const char*>(&file), sizeof(file));
        out.write(reinterpret_cast<const char*>(&info.bmiHeader), sizeof(BITMAPINFOHEADER));
        out.write(static_cast<const char*>(bits), size);
        ok = static_cast<bool>(out);
    }
    SelectObject(memory, old);
    DeleteObject(bitmap);
    DeleteDC(memory);
    ReleaseDC(nullptr, screen);
    return ok;
}

// Frames drawn and the queue run for `ms`, so that what is on show settles.
void settle(int ms = 600)
{
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (std::chrono::steady_clock::now() < end) {
        MSG message;
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        MainThread::drain();
        Application::instance().requestFrame();
        Application::instance().renderFrame();
        std::this_thread::sleep_for(std::chrono::milliseconds(16));
    }
}

} // namespace
#endif

// Not a test: with NIBBLER_WIZARD_SHOTS set to a folder, every step of the
// wizard for Qwen alone, Mistral 5 Nano alone, both, and Mistral added
// beside an installed Qwen, drawn in the setup's window and saved there as
// BMP files (<case>-<n>-<step>.bmp). Skipped otherwise.
NIBBLER_TEST_CASE(wizardScreenshots)
{
#ifndef _WIN32
    NIBBLER_SKIP("Windows only");
#else
    const char* folder = std::getenv("NIBBLER_WIZARD_SHOTS");
    if (!folder || !*folder)
        NIBBLER_SKIP("NIBBLER_WIZARD_SHOTS not set");
    const std::string out = folder;
    Paths::makePath(out);

    enum class Case { Qwen, Mistral, Both, Add };
    for (const Case which : { Case::Qwen, Case::Mistral, Case::Both, Case::Add }) {
        const std::string name = which == Case::Qwen ? "qwen" : which == Case::Mistral ? "mistral"
                               : which == Case::Both ? "both"
                                                     : "add";
        TwoServers two;
        NIBBLER_VERIFY(two.ready);
        // Both: a Mistral server release to install (the others: none in
        // public, as today).
        const std::string zip = makeMistralPackage(two.path(), "0.5.0");
        const std::string bytes = fileText(zip);
        MistralGitHub github(zip, Sha256::hex(bytes.data(), bytes.size()), true);
        MistralHub hub;
        if (which == Case::Add) {
            two.settings.server()->setSetupDone(true);
            two.settings.server()->setStartOnLaunch(false);
        }
        App fixture(two);
        NibblerApp& app = *fixture.app;
        SetupPage* setup = app.setup();
        ServerController* controller = app.controller();
        hub.serve(*controller);
        // Qwen's server release as in public: the version installed.
        LoopbackHttpServer qwenRelease([](const LoopbackHttpServer::Request&) {
            LoopbackHttpServer::Reply reply;
            reply.contentType = "application/json";
            reply.body = "{\"tag_name\":\"v0.4.10\",\"name\":\"Nibbler 0.4.10\",\"html_url\":\"https://example.com/\","
                         "\"published_at\":\"2026-12-21T10:00:00Z\",\"assets\":[{\"name\":"
                         "\"Nibbler-0.4.10-win-arm64.zip\",\"size\":1000,\"browser_download_url\":"
                         "\"https://example.com/none.zip\",\"digest\":\"sha256:"
                       + std::string(64, 'a') + "\"}]}";
            return reply;
        });
        controller->setReleaseUrl(qwenRelease.url("/latest"));
        if (which == Case::Both)
            controller->setMistralReleaseUrl(github.server->url("/latest"));
        if (which == Case::Add)
            NIBBLER_VERIFY(two.installQwenModel(*controller));
        app.start();
        if (which == Case::Add)
            app.home()->addMistralRequested.emit();
        int n = 0;
        const auto shot = [&](const std::string& step) {
            settle();
            const std::string path = out + "/" + name + "-" + std::to_string(++n) + "-" + step + ".bmp";
            const bool ok = captureWindow(fixture.window, path);
            std::cout << "   " << (ok ? "saved " : "FAILED ") << path << '\n';
            NIBBLER_VERIFY(ok);
        };

        setup->tick(ServerKind::Qwen, which != Case::Mistral);
        setup->tick(ServerKind::Mistral, which != Case::Qwen);
        shot("choose");
        setup->clickNext();
        // This PC: the machine's own check.
        NIBBLER_VERIFY(runUntil([&] { return !controller->pcCheckRunning(); }));
        shot("pc");
        if (!setup->canGoOn())
            controller->setPcCheck(passingPc());
        setup->clickNext();
        NIBBLER_VERIFY(runUntil([&] {
            return !controller->releaseFetching() && (which == Case::Qwen || controller->mistralReleaseKnown());
        }));
        shot("servers");
        if (which != Case::Qwen) {
            if (which == Case::Both) {
                setup->mistral()->installServer();
                NIBBLER_VERIFY(runUntil([&] { return setup->mistral()->serverReady(); }));
            } else {
                setup->mistral()->useServerFolder(two.nanoFolder);
                NIBBLER_VERIFY(runUntil([&] { return setup->mistral()->serverReady(); }));
            }
            shot("servers-done");
        }
        setup->clickNext();
        shot("models");
        if (which != Case::Mistral && !controller->installation().ready())
            NIBBLER_VERIFY(two.installQwenModel(*controller));
        if (which != Case::Qwen)
            setup->mistral()->useModelFolder(two.nanoModel);
        shot("models-done");
        setup->clickNext();
        NIBBLER_VERIFY(runUntil([&] { return !controller->memoryCheckRunning(); }));
        shot("done");
        setup->loadNowBox()->setChecked(false);
        setup->clickNext();
    }
#endif
}

NIBBLER_TEST_CASE(theSwitchMakesTheOtherTheDefaultForTheNextStart)
{
    TwoServers two;
    NIBBLER_VERIFY(two.ready);
    two.setUpMistral();
    two.settings.server()->setSetupDone(true);
    ServerController controller(two.settings.server());
    NIBBLER_VERIFY(two.installQwenModel(controller));
    NIBBLER_COMPARE(controller.kind(), ServerKind::Qwen);
    // Home's and the tray's switch: Mistral starts (the stand-in), and is
    // the default the next start goes by.
    NIBBLER_VERIFY(controller.switchTo(ServerKind::Mistral));
    NIBBLER_VERIFY(runUntil([&] { return controller.status().state == ServerState::Running; }));
    two.track(controller);
    NIBBLER_COMPARE(ServerController(two.settings.server()).kind(), ServerKind::Mistral);
    controller.stop();
    NIBBLER_VERIFY(runUntil([&] { return controller.status().state == ServerState::Stopped; }));
    NIBBLER_COMPARE(ServerController(two.settings.server()).kind(), ServerKind::Mistral);
}

NIBBLER_TEST_CASE(theSettingsPageChecksAndSavesTheStartOptions)
{
    TwoServers two;
    NIBBLER_VERIFY(two.ready);
    two.setUpMistral();
    two.settings.server()->setServerKind("mistral");
    ServerController controller(two.settings.server());
    MistralSettingsPage page(&controller);
    NIBBLER_COMPARE(page.form(), controller.mistralSettings());
    NIBBLER_VERIFY(!page.canSave());

    // The network is Home's: no rows of it here.
    for (const char* field : { "port", "listen", "apiKey", "allowedHosts", "trustedOrigins" })
        NIBBLER_VERIFY(!page.hasRow(field));
    // Not a number: refused, said under the row.
    page.typeInto("mtp", "2x");
    NIBBLER_VERIFY(!page.canSave());
    NIBBLER_VERIFY(page.rowInvalid("mtp"));
    NIBBLER_COMPARE(page.rowLine("mtp"), std::string("A whole number."));

    // A row that only acts with another follows it.
    NIBBLER_VERIFY(page.rowEnabled("headScreen"));
    page.switchTo("head8", false);
    NIBBLER_VERIFY(!page.rowEnabled("headScreen"));
    NIBBLER_VERIFY(!page.rowEnabled("trunk4File"));
    page.switchTo("trunk4", true);
    NIBBLER_VERIFY(page.rowEnabled("trunk4File"));
    page.switchTo("trunk4", false);
    page.typeInto("mtp", "2");

    // A key saved on Home meanwhile: this page's save keeps it.
    MistralSettings onHome = controller.mistralSettings();
    onHome.apiKey = "secret";
    NIBBLER_VERIFY(controller.saveMistralSettings(onHome));
    NIBBLER_VERIFY(page.canSave());
    NIBBLER_VERIFY(page.save());
    const MistralSettings kept = controller.mistralSettings();
    NIBBLER_VERIFY(!kept.head8);
    NIBBLER_COMPARE(kept.mtp, 2);
    NIBBLER_COMPARE(kept.port, two.nanoPort);
    NIBBLER_COMPARE(kept.apiKey, std::string("secret"));
    NIBBLER_VERIFY(contains(page.stateText(), "Saved"));

    // Reset to defaults keeps the network; Discard takes the saved back.
    page.resetToDefaults();
    NIBBLER_VERIFY(page.form().head8);
    NIBBLER_COMPARE(page.form().port, two.nanoPort);
    page.discard();
    NIBBLER_VERIFY(!page.form().head8);
}

// Home's Network part is the active server's, as the Mistral server's
// settings page has no network rows: the Qwen server's settings.json, and
// after the switch the Mistral server's port, key and host names as
// Nibbler keeps them -- its port checked against the Qwen server's, the
// host names a list joined by commas -- saved from there, settings.json
// left as it is; a save on the settings page keeps them.
NIBBLER_TEST_CASE(homesNetworkIsTheActiveServers)
{
    TwoServers two;
    NIBBLER_VERIFY(two.ready);
    two.setUpMistral();
    // As the build that takes the host names (--allowed-host).
    writeText(two.nanoFolder + "/bin/fake-nano", "current");
    two.settings.server()->setSetupDone(true);
    ServerController controller(two.settings.server());
    NIBBLER_VERIFY(two.installQwenModel(controller));
    HomePage home(&controller, two.settings.server(), nullptr, nullptr);
    std::vector<TextField*> boxes;
    collect(&home, boxes);
    // Without the App card's switch: the local network's, then the Setup
    // card's.
    std::vector<ToggleSwitch*> toggles;
    collect(&home, toggles);
    std::vector<ExpanderHeader*> heads;
    collect(&home, heads);
    ExpanderHeader* net = nullptr;
    for (ExpanderHeader* head : heads) {
        std::vector<Label*> labels;
        collect(head, labels);
        for (const Label* label : labels)
            if (label->text() == "Network")
                net = head;
    }
    NIBBLER_VERIFY(net != nullptr);
    NIBBLER_COMPARE(boxes.size(), std::size_t(4));
    NIBBLER_COMPARE(toggles.size(), std::size_t(2));
    if (!net || boxes.size() != 4 || toggles.size() != 2)
        return;
    TextField* port = boxes[0];
    TextField* key = boxes[1];
    TextField* hosts = boxes[2];
    ToggleSwitch* lan = toggles[0];
    const auto type = [](TextField* box, const std::string& text) {
        box->setText(text);
        box->textEdited.emit(text);
    };
    net->setOpen(true);
    NIBBLER_COMPARE(port->text(), std::to_string(two.qwenPort));

    // Switched: the Mistral server's, the part still on show.
    NIBBLER_VERIFY(controller.switchTo(ServerKind::Mistral));
    NIBBLER_VERIFY(runUntil([&] { return controller.status().state == ServerState::Running; }));
    two.track(controller);
    controller.stop();
    NIBBLER_VERIFY(runUntil([&] { return controller.status().state == ServerState::Stopped; }));
    NIBBLER_VERIFY(runUntil([&] { return controller.serverOptions().known; }));
    NIBBLER_VERIFY(shown(port, &home));
    NIBBLER_COMPARE(port->text(), std::to_string(two.nanoPort));
    NIBBLER_VERIFY(hosts->isEnabled());

    const std::string qwenFile = ServerLayout(two.qwenRoot).settingsFile();
    const std::string qwenBefore = fileText(qwenFile);
    // The Qwen server's port: refused, said under the row.
    type(port, std::to_string(two.qwenPort));
    NIBBLER_VERIFY(port->isInvalid());
    NIBBLER_VERIFY(labelShown(&home, "the Qwen server's"));
    PushButton* save = shownButton(&home, "Save");
    NIBBLER_VERIFY(save != nullptr);
    if (!save)
        return;
    NIBBLER_VERIFY(!save->isEnabled());
    type(port, std::to_string(two.nanoPort));
    NIBBLER_VERIFY(!port->isInvalid());
    type(hosts, " box.local, ,*");
    lan->setOn(true);
    NIBBLER_VERIFY(labelShown(&home, "Without a key, anyone on your network can use the server."));
    type(key, "secret");
    NIBBLER_VERIFY(save->isEnabled());
    save->clicked.emit();
    const MistralSettings kept = controller.mistralSettings();
    NIBBLER_COMPARE(kept.port, two.nanoPort);
    NIBBLER_COMPARE(kept.listen, std::string("0.0.0.0"));
    NIBBLER_COMPARE(kept.apiKey, std::string("secret"));
    NIBBLER_COMPARE(kept.allowedHosts, (std::vector<std::string> { "box.local", "*" }));
    NIBBLER_COMPARE(hosts->text(), std::string("box.local, *"));
    NIBBLER_VERIFY(labelShown(&home, "Saved."));
    NIBBLER_VERIFY(!save->isEnabled());
    NIBBLER_COMPARE(fileText(qwenFile), qwenBefore);

    // The settings page's save keeps them.
    MistralSettingsPage page(&controller);
    page.typeInto("mtp", "2");
    NIBBLER_VERIFY(page.save());
    NIBBLER_COMPARE(controller.mistralSettings().apiKey, std::string("secret"));
    NIBBLER_COMPARE(controller.mistralSettings().allowedHosts, kept.allowedHosts);
}

// The context and the requests at once on sliders, as the Qwen server's
// page has them: the readout names the step, a number off the steps (a
// hand-edited setting) stays until the slider moves, and Save keeps it.
NIBBLER_TEST_CASE(theContextAndTheRequestsAtOnceAreSliders)
{
    TwoServers two;
    NIBBLER_VERIFY(two.ready);
    two.setUpMistral();
    two.settings.server()->setServerKind("mistral");
    ServerController controller(two.settings.server());
    MistralSettingsPage page(&controller);

    // As kept (TwoServers: 16K, 2 at once).
    NIBBLER_COMPARE(page.sliderReadout("ctx"), std::string("16K"));
    NIBBLER_COMPARE(page.sliderValue("ctx"), 1);
    NIBBLER_COMPARE(page.sliderReadout("slots"), std::string("2"));
    NIBBLER_COMPARE(page.sliderValue("slots"), 1);
    NIBBLER_VERIFY(!page.rowInvalid("ctx"));

    // Moved: the form takes the step, Save keeps it.
    page.moveSlider("ctx", static_cast<int>(MistralLimits::kCtxSteps.size()) - 1);
    NIBBLER_COMPARE(page.form().ctx, 2097152);
    NIBBLER_COMPARE(page.sliderReadout("ctx"), std::string("2M"));
    page.moveSlider("slots", 31);
    NIBBLER_COMPARE(page.form().slots, 32);
    NIBBLER_COMPARE(page.sliderReadout("slots"), std::string("32"));
    NIBBLER_VERIFY(page.canSave());
    NIBBLER_VERIFY(page.save());
    NIBBLER_COMPARE(controller.mistralSettings().ctx, 2097152);
    NIBBLER_COMPARE(controller.mistralSettings().slots, 32);

    // Off the steps: the number itself (128,000 too, a whole number of K), the
    // thumb on the nearest step, and
    // the form as it was until the slider moves; let go on the step shown,
    // it takes that step.
    page.typeInto("ctx", "100000");
    NIBBLER_COMPARE(page.sliderReadout("ctx"), std::string("100,000"));
    NIBBLER_COMPARE(page.sliderValue("ctx"), ServerLimits::nearestStep(MistralLimits::kCtxSteps, 100000));
    NIBBLER_COMPARE(page.sliderValue("ctx"), 4);
    NIBBLER_COMPARE(page.form().ctx, 100000);
    page.moveSlider("ctx", page.sliderValue("ctx"));
    NIBBLER_COMPARE(page.form().ctx, 131072);
    NIBBLER_COMPARE(page.sliderReadout("ctx"), std::string("128K"));
    page.typeInto("ctx", "128000");
    NIBBLER_COMPARE(page.sliderReadout("ctx"), std::string("128,000"));

    // Past the ends: the first and the last step.
    page.moveSlider("slots", 99);
    NIBBLER_COMPARE(page.form().slots, 32);
    page.moveSlider("slots", -5);
    NIBBLER_COMPARE(page.form().slots, 1);
    NIBBLER_COMPARE(page.sliderReadout("slots"), std::string("1"));

    // Discard puts the saved values back on the sliders.
    page.discard();
    NIBBLER_COMPARE(page.sliderReadout("ctx"), std::string("2M"));
    NIBBLER_COMPARE(page.sliderReadout("slots"), std::string("32"));
    NIBBLER_COMPARE(page.sliderValue("slots"), 31);
}

// The TMA prompt tiles' switch is retired: no row for it, even with a
// server that lists --no-k8-tma (fake-nano saying k8tma: the build of
// 2026-12-21) and an older App's "k8Tma": false kept; that key changes
// nothing on the page and goes with the next save.
NIBBLER_TEST_CASE(thePageHasNoTmaSwitch)
{
    TwoServers two;
    NIBBLER_VERIFY(two.ready);
    two.setUpMistral();
    writeText(two.nanoFolder + "/bin/fake-nano", "k8tma");
    two.settings.server()->setServerKind("mistral");
    const std::string kept = two.settings.server()->mistralOptions();
    two.settings.server()->setMistralOptions("{\"k8Tma\":false," + kept.substr(1));
    ServerController controller(two.settings.server());
    MistralSettingsPage page(&controller);
    NIBBLER_VERIFY(runUntil([&] { return controller.serverOptions().known; }));
    NIBBLER_VERIFY(controller.serverOptions().supports("--no-k8-tma"));
    NIBBLER_VERIFY(page.hasRow("promptA8"));
    NIBBLER_VERIFY(page.rowEnabled("promptA8"));
    NIBBLER_VERIFY(!page.hasRow("k8Tma"));
    NIBBLER_COMPARE(page.form(), MistralSettings::fromJson(kept));
    NIBBLER_VERIFY(!page.canSave());

    page.switchTo("kv8", false);
    NIBBLER_VERIFY(page.canSave());
    NIBBLER_VERIFY(page.save());
    NIBBLER_VERIFY(!contains(two.settings.server()->mistralOptions(), "k8Tma"));
    NIBBLER_VERIFY(contains(two.settings.server()->mistralOptions(), "\"kv8\":false"));
}

// Every card of the page opens and closes on its header, as the Qwen
// page's do: all open at first; closed, its rows are hidden, the header
// stays; opened again, they are back.
NIBBLER_TEST_CASE(everyCardOpensAndClosesOnItsHeader)
{
    TwoServers two;
    NIBBLER_VERIFY(two.ready);
    two.setUpMistral();
    two.settings.server()->setServerKind("mistral");
    ServerController controller(two.settings.server());
    MistralSettingsPage page(&controller);
    std::vector<ExpanderHeader*> headers;
    const auto collect = [&](const auto& self, Widget* widget) -> void {
        if (auto* head = dynamic_cast<ExpanderHeader*>(widget))
            headers.push_back(head);
        for (Widget* child : widget->children())
            self(self, child);
    };
    collect(collect, &page);
    // Memory, then Configuration, Thinking, Pictures, Compatibility and
    // Performance, the Qwen server's page's order: one header each.
    std::vector<std::string> titles;
    for (ExpanderHeader* head : headers) {
        std::string title;
        const auto first = [&](const auto& self, Widget* widget) -> void {
            if (auto* label = dynamic_cast<Label*>(widget); label && title.empty())
                title = label->text();
            for (Widget* child : widget->children())
                self(self, child);
        };
        first(first, head);
        titles.push_back(title);
    }
    if (!titles.empty() && titles.front() == "Memory")
        titles.erase(titles.begin());
    NIBBLER_COMPARE(titles, (std::vector<std::string> { "Configuration", "Thinking", "Pictures", "Compatibility",
                                                        "Performance" }));
    for (ExpanderHeader* head : headers) {
        NIBBLER_VERIFY(head->isOpen());
        const std::vector<Widget*>& parts = head->parentWidget()->children();
        NIBBLER_VERIFY(parts.size() >= 2);
        head->setOpen(false);
        for (Widget* part : parts)
            NIBBLER_COMPARE(part->isHidden(), part != head);
        head->setOpen(true);
        NIBBLER_VERIFY(!parts.back()->isHidden());
    }
}

// The rows of 2026-12-23's options: each greyed where it does not act
// (wide copy rounds below 16 copy drafts, the picture options with
// pictures off, ...) and where the server's --help does not list it (the
// stand-in as 0.4.8; fake-nano saying current: as the build of that
// day).
NIBBLER_TEST_CASE(theNewerOptionsRowsFollowTheirSwitchesAndTheServer)
{
    for (const bool newer : { false, true }) {
        TwoServers two;
        NIBBLER_VERIFY(two.ready);
        two.setUpMistral();
        if (newer)
            writeText(two.nanoFolder + "/bin/fake-nano", "current");
        two.settings.server()->setServerKind("mistral");
        ServerController controller(two.settings.server());
        MistralSettingsPage page(&controller);
        NIBBLER_VERIFY(runUntil([&] { return controller.serverOptions().known; }));
        if (!newer) {
            NIBBLER_VERIFY(!page.rowEnabled("mtpAuto"));
            NIBBLER_COMPARE(page.rowLine("mtpAuto"), std::string("This server does not take --mtp-auto."));
            NIBBLER_VERIFY(!page.rowEnabled("imageSize"));
            NIBBLER_VERIFY(!page.rowEnabled("ctxStrict"));
            continue;
        }
        for (const char* field : { "copyWide", "mtpAuto", "expertS2", "ctxStrict", "unknownCallsAsText", "vision",
                                   "imageFetch", "imageFetchPrivate", "imageSize", "imageCacheMib", "thinkingLoop",
                                   "answerRoom", "alias", "buildInfo", "promptChunk" })
            NIBBLER_VERIFY(page.rowEnabled(field));
        NIBBLER_VERIFY(contains(page.rowLine("copyWide"), "128 tokens"));

        page.typeInto("copy", "15");
        NIBBLER_VERIFY(!page.rowEnabled("copyWide"));
        page.typeInto("copy", "16");
        NIBBLER_VERIFY(page.rowEnabled("copyWide"));
        page.typeInto("mtp", "0");
        NIBBLER_VERIFY(!page.rowEnabled("mtpAuto"));
        page.typeInto("mtp", "3");
        NIBBLER_VERIFY(page.rowEnabled("mtpAuto"));
        page.switchTo("moeSparse", false);
        NIBBLER_VERIFY(!page.rowEnabled("expertS2"));
        page.switchTo("moeSparse", true);
        NIBBLER_VERIFY(!page.rowEnabled("trunk4Skip"));
        page.switchTo("trunk4", true);
        NIBBLER_VERIFY(page.rowEnabled("trunk4Skip"));
        page.typeInto("trunk4Skip", "0-50");
        NIBBLER_VERIFY(page.rowInvalid("trunk4Skip"));
        NIBBLER_VERIFY(!page.canSave());
        page.typeInto("trunk4Skip", "");
        page.switchTo("trunk4", false);
        page.switchTo("imageFetch", false);
        NIBBLER_VERIFY(!page.rowEnabled("imageFetchPrivate"));
        page.switchTo("imageFetch", true);
        page.switchTo("vision", false);
        for (const char* field : { "imageFetch", "imageFetchPrivate", "imageSize", "imageCacheMib" })
            NIBBLER_VERIFY(!page.rowEnabled(field));
        page.switchTo("vision", true);
        page.typeInto("imageSize", "2000");
        NIBBLER_VERIFY(page.rowInvalid("imageSize"));
        page.typeInto("imageSize", "");
        NIBBLER_VERIFY(!page.rowInvalid("imageSize"));

        page.switchTo("copyWide", true);
        page.switchTo("mtpAuto", true);
        page.switchTo("expertS2", false);
        page.switchTo("ctxStrict", true);
        page.switchTo("unknownCallsAsText", true);
        page.switchTo("imageFetchPrivate", true);
        page.typeInto("imageCacheMib", "64");
        page.typeInto("thinkingLoop", "0");
        page.typeInto("alias", "nano");
        NIBBLER_VERIFY(page.canSave());
        NIBBLER_VERIFY(page.save());
        const MistralSettings kept = controller.mistralSettings();
        NIBBLER_VERIFY(kept.copyWide && kept.mtpAuto && !kept.expertS2 && kept.ctxStrict);
        NIBBLER_VERIFY(kept.unknownCallsAsText && kept.imageFetchPrivate);
        NIBBLER_COMPARE(kept.copy, 16);
        NIBBLER_COMPARE(kept.mtp, 3);
        NIBBLER_COMPARE(kept.imageCacheMib, std::optional<int>(64));
        NIBBLER_COMPARE(kept.imageSize, std::optional<int>());
        NIBBLER_COMPARE(kept.thinkingLoop, std::optional<int>(0));
        NIBBLER_COMPARE(kept.alias, std::string("nano"));
        // Shown again as kept.
        page.reload();
        NIBBLER_VERIFY(page.form() == kept);
        page.resetToDefaults();
        NIBBLER_VERIFY(!page.form().copyWide && page.form().expertS2 && page.form().vision);
    }
}

// The 4-bit side file's button, beside its field: off with the 4-bit
// trunk; Resume over a part of it; Cancel with a bar while it runs (the
// field as it was after a cancel); once in, the field names it in the
// Mistral server's own folder, the button says Downloaded and Save keeps
// it; the field emptied, Use downloaded fills it without a download.
NIBBLER_TEST_CASE(theSideFilesButtonDownloadsItAndFillsTheField)
{
    TwoServers two;
    NIBBLER_VERIFY(two.ready);
    two.setUpMistral();
    two.settings.server()->setServerKind("mistral");
    MistralHub hub;
    ServerController controller(two.settings.server());
    hub.serve(controller);
    {
        MistralSettingsPage fresh(&controller);
        NIBBLER_COMPARE(fresh.trunk4ButtonText(), std::string("Download"));
        NIBBLER_VERIFY(!fresh.trunk4ButtonEnabled());
    }
    // A part of it there from before.
    const std::string side = controller.mistralTrunk4File();
    NIBBLER_COMPARE(side, controller.mistralRoot() + "/models/trunk4/trunk-nvfp4.safetensors");
    writeText(side + ".part", hub.trunk4.substr(0, 1000));
    MistralSettingsPage page(&controller);
    NIBBLER_VERIFY(runUntil([&] { return controller.serverOptions().known; }));
    NIBBLER_COMPARE(page.trunk4ButtonText(), std::string("Resume"));
    NIBBLER_VERIFY(!page.trunk4ButtonEnabled());
    page.switchTo("trunk4", true);
    NIBBLER_VERIFY(page.trunk4ButtonEnabled());
    NIBBLER_VERIFY(!page.trunk4ProgressShown());
    NIBBLER_VERIFY(page.trunk4Status().empty());

    hub.held = true;
    page.clickTrunk4Button();
    NIBBLER_VERIFY(controller.mistralTrunk4InstallRunning());
    NIBBLER_COMPARE(page.trunk4ButtonText(), std::string("Cancel"));
    NIBBLER_VERIFY(page.trunk4ButtonEnabled());
    NIBBLER_VERIFY(page.trunk4ProgressShown());
    NIBBLER_VERIFY(!page.trunk4Status().empty());
    page.clickTrunk4Button();
    hub.held = false;
    NIBBLER_VERIFY(runUntil([&] { return !controller.installing(); }));
    NIBBLER_VERIFY(page.form().trunk4File.empty());
    NIBBLER_VERIFY(page.trunk4Status().empty());
    NIBBLER_VERIFY(!page.trunk4ProgressShown());
    NIBBLER_VERIFY(!Paths::isFile(side));

    page.clickTrunk4Button();
    NIBBLER_VERIFY(runUntil([&] { return !controller.installing(); }));
    NIBBLER_COMPARE(fileText(side), hub.trunk4);
    NIBBLER_VERIFY(!Paths::isFile(side + ".part"));
    NIBBLER_COMPARE(page.form().trunk4File, Paths::toNative(side));
    NIBBLER_COMPARE(page.trunk4ButtonText(), std::string("Downloaded"));
    NIBBLER_VERIFY(!page.trunk4ButtonEnabled());
    NIBBLER_VERIFY(contains(page.trunk4Status(), "Save keeps its path"));
    NIBBLER_VERIFY(page.canSave());
    NIBBLER_VERIFY(page.save());
    NIBBLER_VERIFY(controller.mistralSettings().trunk4);
    NIBBLER_COMPARE(controller.mistralSettings().trunk4File, Paths::toNative(side));
    NIBBLER_VERIFY(page.trunk4Status().empty());
    NIBBLER_COMPARE(page.trunk4ButtonText(), std::string("Downloaded"));

    const int hits = hub.trunk4Hits.load();
    page.typeInto("trunk4File", "");
    NIBBLER_COMPARE(page.trunk4ButtonText(), std::string("Use downloaded"));
    NIBBLER_VERIFY(page.trunk4ButtonEnabled());
    page.clickTrunk4Button();
    NIBBLER_COMPARE(page.form().trunk4File, Paths::toNative(side));
    NIBBLER_COMPARE(page.trunk4ButtonText(), std::string("Downloaded"));
    NIBBLER_VERIFY(!controller.installing());
    NIBBLER_COMPARE(hub.trunk4Hits.load(), hits);
}

// A downloaded side file whose SHA-256 is not the pinned one is deleted:
// nothing in place, the field as it was, why under the row.
NIBBLER_TEST_CASE(aSideFileWithTheWrongHashIsNotKept)
{
    TwoServers two;
    NIBBLER_VERIFY(two.ready);
    two.setUpMistral();
    two.settings.server()->setServerKind("mistral");
    MistralHub hub(false, true);
    ServerController controller(two.settings.server());
    hub.serve(controller);
    MistralSettingsPage page(&controller);
    NIBBLER_VERIFY(runUntil([&] { return controller.serverOptions().known; }));
    page.switchTo("trunk4", true);
    page.clickTrunk4Button();
    NIBBLER_VERIFY(runUntil([&] { return !controller.installing(); }));
    const std::string side = controller.mistralTrunk4File();
    NIBBLER_VERIFY(!Paths::isFile(side));
    NIBBLER_VERIFY(!Paths::isFile(side + ".part"));
    NIBBLER_VERIFY(page.form().trunk4File.empty());
    NIBBLER_VERIFY(contains(page.trunk4Status(), "trunk-nvfp4.safetensors could not be installed"));
    NIBBLER_VERIFY(contains(page.trunk4Status(), "its sha256 differs"));
    NIBBLER_COMPARE(page.trunk4ButtonText(), std::string("Download"));
    NIBBLER_VERIFY(page.trunk4ButtonEnabled());
}

// The field naming a file of the user's: hashed once, Downloaded where it
// is the side file, Download where it only has its size.
NIBBLER_TEST_CASE(aFieldNamingTheSideFileElsewhereSaysDownloaded)
{
    TwoServers two;
    NIBBLER_VERIFY(two.ready);
    two.setUpMistral();
    two.settings.server()->setServerKind("mistral");
    MistralHub hub;
    ServerController controller(two.settings.server());
    hub.serve(controller);
    MistralSettingsPage page(&controller);
    NIBBLER_VERIFY(runUntil([&] { return controller.serverOptions().known; }));
    page.switchTo("trunk4", true);

    const std::string mine = two.path() + "/mine/side.safetensors";
    writeText(mine, hub.trunk4);
    page.typeInto("trunk4File", Paths::toNative(mine));
    NIBBLER_COMPARE(page.trunk4ButtonText(), std::string("Checking"));
    NIBBLER_VERIFY(!page.trunk4ButtonEnabled());
    NIBBLER_VERIFY(runUntil([&] { return page.trunk4ButtonText() == "Downloaded"; }));
    NIBBLER_VERIFY(!page.trunk4ButtonEnabled());

    const std::string other = two.path() + "/mine/other.safetensors";
    writeText(other, std::string(hub.trunk4.size(), 'x'));
    page.typeInto("trunk4File", Paths::toNative(other));
    NIBBLER_VERIFY(runUntil([&] { return page.trunk4ButtonText() == "Download"; }));
    NIBBLER_VERIFY(page.trunk4ButtonEnabled());
    NIBBLER_COMPARE(hub.trunk4Hits.load(), 0);
    NIBBLER_VERIFY(!Paths::isFile(controller.mistralTrunk4File()));
}

// The Qwen server's settings page over the Nano server (the application
// hides it then): Ultra mode's rows are off, as the Nano server takes none
// of them, and the 16-bit state's stays hidden with the card open, even
// with Ultra mode on in the Qwen server's settings.json.
NIBBLER_TEST_CASE(theQwenPagesUltraRowsAreOffForTheNanoServer)
{
    TwoServers two;
    NIBBLER_VERIFY(two.ready);
    two.setUpMistral();
    writeText(ServerLayout(two.qwenRoot).settingsFile(),
              "{\"port\": " + std::to_string(two.qwenPort)
                  + ", \"ultra\": true, \"gdn16\": false, \"blockVerify\": true}");
    two.settings.server()->setServerKind("mistral");
    ServerController controller(two.settings.server());
    SettingsPage page(&controller, nullptr);
    NIBBLER_VERIFY(runUntil([&] { return controller.serverOptions().known; }));
    MainThread::drain();
    NIBBLER_VERIFY(!controller.serverOptions().supports("--ultra"));
    auto* head = page.card("Performance")
        ? dynamic_cast<ExpanderHeader*>(page.card("Performance")->children().front())
        : nullptr;
    NIBBLER_VERIFY(head != nullptr);
    if (!head)
        return;
    head->setOpen(true);
    for (const SettingsField field : { SettingsField::Ultra, SettingsField::Gdn16 }) {
        NIBBLER_DATA_ROW(std::to_string(static_cast<int>(field)));
        NIBBLER_VERIFY(!page.row(field)->isEnabled());
    }
    NIBBLER_VERIFY(!page.row(SettingsField::Ultra)->isHidden());
    NIBBLER_VERIFY(page.row(SettingsField::Gdn16)->isHidden());
}

namespace {

// The page's window, as far as it can tell: shown, so the page is too, and
// it asks for plans.
class TestRoot : public Widget
{
public:
    TestRoot() { setIsWindow(true); }
};

bool hasEntry(const std::vector<std::string>& legend, const std::string& entry)
{
    return std::find(legend.begin(), legend.end(), entry) != legend.end();
}

} // namespace

// A Mistral server whose --plan answers in the Qwen server's JSON with the
// parts (fake-nano saying plan): the page shows the Memory card -- the
// bars, the verdict, "After Save: ..." with the marks while the form
// differs -- and under the context, the requests at once, the snapshots,
// pictures and the MTP drafts what their part takes, all live.
NIBBLER_TEST_CASE(aMistralServerWithAPlanShowsTheMemory)
{
    TwoServers two;
    NIBBLER_VERIFY(two.ready);
    two.setUpMistral();
    writeText(two.nanoFolder + "/bin/fake-nano", "plan");
    two.settings.server()->setServerKind("mistral");
    ServerController controller(two.settings.server());
    TestRoot window;
    MistralSettingsPage page(&controller, &window);
    NIBBLER_VERIFY(runUntil([&] { return controller.serverOptions().known; }));
    NIBBLER_VERIFY(controller.serverOptions().supports("--plan"));
    NIBBLER_VERIFY(runUntil([&] { return page.memoryStatus() == "Fits"; }));
    NIBBLER_COMPARE(page.memoryVerdict(), std::string("Fits this PC's memory"));
    MemoryBar* gpu = page.memoryBar(0);
    MemoryBar* ram = page.memoryBar(1);
    NIBBLER_VERIFY(gpu && ram);
    if (!gpu || !ram)
        return;
    NIBBLER_COMPARE(gpu->model().title, std::string("GPU memory"));
    NIBBLER_VERIFY(hasEntry(gpu->legend(), "Conversation cache 0.5 GB"));
    NIBBLER_VERIFY(hasEntry(gpu->legend(), "Pictures 1.5 GB"));
    NIBBLER_VERIFY(hasEntry(ram->legend(), "Resume points 1.5 GB"));
    NIBBLER_COMPARE(gpu->marker(), -1.0);
    // As kept (TwoServers: 16K, 2 at once; the defaults: FP8 caches, 3
    // snapshots a request, pictures, one MTP draft).
    NIBBLER_COMPARE(page.memoryCost("ctx"), std::string("Takes 1.0 GB of GPU memory"));
    NIBBLER_COMPARE(page.memoryCost("slots"), std::string("Takes 0.5 GB of GPU memory"));
    NIBBLER_COMPARE(page.memoryCost("snapshots"), std::string("Takes 1.5 GB of RAM"));
    NIBBLER_COMPARE(page.memoryCost("vision"), std::string("Takes 1.5 GB of GPU memory and 0.5 GB of RAM"));
    NIBBLER_COMPARE(page.memoryCost("mtp"), std::string("Takes 0.3 GB of GPU memory"));
    NIBBLER_COMPARE(page.memoryCost("kv8"), std::string());

    // The context to 32K: half a GB more of the GPU's memory, after Save.
    page.moveSlider("ctx", 2);
    NIBBLER_COMPARE(page.form().ctx, 32768);
    NIBBLER_VERIFY(runUntil([&] { return page.memoryStatus() == "After Save: +0.5 GB GPU"; }));
    NIBBLER_COMPARE(page.memoryCost("ctx"), std::string("Takes 1.5 GB of GPU memory"));
    NIBBLER_VERIFY(gpu->marker() > 0);
    // Pictures off: the vision tower and its pinned weights go.
    page.switchTo("vision", false);
    NIBBLER_VERIFY(runUntil([&] {
        return page.memoryStatus() == "After Save: \xe2\x88\x92" "1.0 GB GPU, \xe2\x88\x92" "0.5 GB RAM";
    }));
    NIBBLER_COMPARE(page.memoryCost("vision"), std::string());
    // No MTP drafts: the drafter's part goes.
    page.typeInto("mtp", "0");
    NIBBLER_VERIFY(runUntil([&] { return page.memoryCost("mtp").empty(); }));
    // Saved: no difference left.
    NIBBLER_VERIFY(page.save());
    NIBBLER_VERIFY(runUntil([&] { return page.memoryStatus() == "Fits"; }));
    NIBBLER_COMPARE(gpu->marker(), -1.0);
    NIBBLER_COMPARE(page.memoryCost("ctx"), std::string("Takes 1.5 GB of GPU memory"));
}

// A Mistral server without a plan of its own: one whose --plan answers
// "no memory plan" (the 0.4.13 stand-in), and one whose --help lists no
// --plan. No card, no lines under the rows; the form works as ever.
NIBBLER_TEST_CASE(aMistralServerWithoutAPlanShowsNoMemory)
{
    for (const char* kind : { "current", "noplan" }) {
        NIBBLER_DATA_ROW(kind);
        TwoServers two;
        NIBBLER_VERIFY(two.ready);
        two.setUpMistral();
        writeText(two.nanoFolder + "/bin/fake-nano", kind);
        two.settings.server()->setServerKind("mistral");
        ServerController controller(two.settings.server());
        TestRoot window;
        MistralSettingsPage page(&controller, &window);
        NIBBLER_VERIFY(runUntil([&] { return controller.serverOptions().known; }));
        const bool lists = std::string(kind) == "current";
        NIBBLER_COMPARE(controller.serverOptions().supports("--plan"), lists);
        if (lists) {
            // It is asked, and says it has none.
            NIBBLER_VERIFY(runUntil([&] {
                return page.memoryPreview().formPlan().has_value() && !page.memoryPreview().busy();
            }));
            NIBBLER_VERIFY(!page.memoryPreview().formPlan()->hasParts);
        } else {
            runUntil([] { return false; }, 400);
            NIBBLER_COMPARE(page.memoryPreview().runs(), 0);
        }
        NIBBLER_VERIFY(!page.memoryShown());
        NIBBLER_VERIFY(page.memoryBar(0) == nullptr);
        for (const char* field : { "ctx", "slots", "snapshots", "vision", "mtp" })
            NIBBLER_COMPARE(page.memoryCost(field), std::string());
        page.moveSlider("slots", 3);
        runUntil([] { return false; }, 300);
        NIBBLER_VERIFY(!page.memoryShown());
        NIBBLER_VERIFY(page.save());
        NIBBLER_COMPARE(controller.mistralSettings().slots, 4);
        NIBBLER_COMPARE(page.contextFit(), std::string());
    }
}

namespace {

void setVariable(const char* name, const char* value)
{
#ifdef _WIN32
    SetEnvironmentVariableW(toWide(name).c_str(), value ? toWide(value).c_str() : nullptr);
#else
    if (value)
        setenv(name, value, 1);
    else
        unsetenv(name);
#endif
}

} // namespace

// The server takes of the context what fits the GPU's memory: where the
// plan of the form gives a request less than asked, a line under the
// context says how much; where all of it fits, none. It follows the form.
// The stand-in has room for 40,960 tokens, all requests together (as kept:
// 16K, 2 at once, 20,480 a request: all of it).
NIBBLER_TEST_CASE(theContextRowSaysWhatARequestGetsWhereLessFits)
{
    TwoServers two;
    NIBBLER_VERIFY(two.ready);
    two.setUpMistral();
    writeText(two.nanoFolder + "/bin/fake-nano", "plan");
    two.settings.server()->setServerKind("mistral");
    setVariable("FAKE_NIBBLER_ROOM", "40960");
    ServerController controller(two.settings.server());
    TestRoot window;
    MistralSettingsPage page(&controller, &window);
    NIBBLER_VERIFY(runUntil([&] { return controller.serverOptions().known; }));
    const auto settled = [&] { return !page.memoryPreview().busy() && page.memoryPreview().formCurrent(); };
    NIBBLER_VERIFY(runUntil([&] { return page.memoryStatus() == "Fits" && settled(); }));
    NIBBLER_COMPARE(page.memoryPreview().formPlan()->contextTokens, static_cast<int64_t>(16384));
    NIBBLER_COMPARE(page.contextFit(), std::string());

    // 32K at 2 at once: 20,480 a request.
    page.moveSlider("ctx", 2);
    NIBBLER_COMPARE(page.form().ctx, 32768);
    NIBBLER_VERIFY(runUntil([&] {
        return page.contextFit() == "With these settings: 20,480 tokens per request. Fewer requests at once leave more.";
    }));
    // One at a time: all of it fits.
    page.moveSlider("slots", 0);
    NIBBLER_COMPARE(page.form().slots, 1);
    NIBBLER_VERIFY(runUntil([&] { return settled() && page.memoryPreview().formPlan()->contextTokens == 32768; }));
    NIBBLER_COMPARE(page.contextFit(), std::string());
    // 64K at one at a time: no fewer requests to suggest.
    page.moveSlider("ctx", 3);
    NIBBLER_VERIFY(runUntil([&] { return page.contextFit() == "With these settings: 40,960 tokens per request."; }));
    setVariable("FAKE_NIBBLER_ROOM", nullptr);
}

// The shared attention cache, the experts in RAM and the drafts from
// earlier requests: off where the server does not take them (the plan
// stand-in, 0.4.13's options); with one that does, the experts follow the
// sparse experts, the drafts the copy drafts. The shared cache's plan
// names a pool for all requests, the line under the context says so; the
// experts in RAM take what the plan says of the RAM.
NIBBLER_TEST_CASE(theSharedCacheTheExpertsInRamAndTheEarlierDraftsFollowTheServer)
{
    for (const char* kind : { "plan", "pool" }) {
        NIBBLER_DATA_ROW(kind);
        TwoServers two;
        NIBBLER_VERIFY(two.ready);
        two.setUpMistral();
        writeText(two.nanoFolder + "/bin/fake-nano", kind);
        two.settings.server()->setServerKind("mistral");
        ServerController controller(two.settings.server());
        TestRoot window;
        MistralSettingsPage page(&controller, &window);
        NIBBLER_VERIFY(runUntil([&] { return controller.serverOptions().known; }));
        const auto settled = [&] { return !page.memoryPreview().busy() && page.memoryPreview().formCurrent(); };
        NIBBLER_VERIFY(runUntil([&] { return page.memoryStatus() == "Fits" && settled(); }));
        if (std::string(kind) == "plan") {
            for (const char* field : { "kvPool", "expertsHostGib", "copyCorpusMib" })
                NIBBLER_VERIFY(!page.rowEnabled(field));
            NIBBLER_COMPARE(page.rowLine("kvPool"), std::string("This server does not take --kv-pool."));
            NIBBLER_COMPARE(page.rowLine("expertsHostGib"), std::string("This server does not take --experts-host-gib."));
            NIBBLER_COMPARE(page.rowLine("copyCorpusMib"), std::string("This server does not take --copy-corpus."));
            continue;
        }
        for (const char* field : { "kvPool", "expertsHostGib", "copyCorpusMib" })
            NIBBLER_VERIFY(page.rowEnabled(field));
        NIBBLER_COMPARE(page.memoryCost("expertsHostGib"), std::string());
        NIBBLER_COMPARE(page.contextFit(), std::string());

        page.switchTo("moeSparse", false);
        NIBBLER_VERIFY(!page.rowEnabled("expertsHostGib"));
        page.switchTo("moeSparse", true);
        NIBBLER_VERIFY(page.rowEnabled("expertsHostGib"));
        page.typeInto("copy", "0");
        NIBBLER_VERIFY(!page.rowEnabled("copyCorpusMib"));
        page.typeInto("copy", "32");
        NIBBLER_VERIFY(page.rowEnabled("copyCorpusMib"));
        page.typeInto("copyCorpusMib", "5000");
        NIBBLER_VERIFY(page.rowInvalid("copyCorpusMib"));
        NIBBLER_VERIFY(!page.canSave());
        page.typeInto("copyCorpusMib", "256");
        NIBBLER_VERIFY(!page.rowInvalid("copyCorpusMib"));

        // As kept: 16K, 2 at once, a pool a quarter more than both.
        page.switchTo("kvPool", true);
        NIBBLER_VERIFY(runUntil([&] {
            return page.contextFit()
                   == "With these settings: 40,960 tokens shared by the requests, up to 16,384 for one.";
        }));
        // One at a time shares with no one.
        page.moveSlider("slots", 0);
        NIBBLER_VERIFY(runUntil([&] { return settled() && page.memoryPreview().formPlan()->slots == 1; }));
        NIBBLER_COMPARE(page.contextFit(), std::string());
        page.moveSlider("slots", 1);
        page.typeInto("expertsHostGib", "4");
        NIBBLER_VERIFY(runUntil([&] { return page.memoryCost("expertsHostGib") == "Takes 4.0 GB of RAM"; }));

        NIBBLER_VERIFY(page.canSave());
        NIBBLER_VERIFY(page.save());
        const MistralSettings kept = controller.mistralSettings();
        NIBBLER_VERIFY(kept.kvPool);
        NIBBLER_COMPARE(kept.expertsHostGib, 4);
        NIBBLER_COMPARE(kept.copyCorpusMib, 256);
        NIBBLER_COMPARE(kept.slots, 2);
        page.resetToDefaults();
        NIBBLER_VERIFY(!page.form().kvPool);
        NIBBLER_COMPARE(page.form().expertsHostGib, 0);
        NIBBLER_COMPARE(page.form().copyCorpusMib, 0);
    }
}

// The info bar at the top of the Mistral server's page: nothing while
// there is nothing to say -- no server and nothing saved, or the server
// running on what is saved -- "Saved" after a save with no server
// running, and "Restart now", its only button, while the server runs on
// older settings; a save a server has taken up is no news once it stops.
// Never "Change folders": they change through Home's setup.
NIBBLER_TEST_CASE(theMistralPagesBarOnlyEverOffersARestart)
{
    TwoServers two;
    NIBBLER_VERIFY(two.ready);
    two.setUpMistral();
    two.settings.server()->setServerKind("mistral");
    ServerController controller(two.settings.server());
    NIBBLER_VERIFY(runUntil([&] { return controller.serverOptions().known; }));
    MistralSettingsPage page(&controller);
    NIBBLER_COMPARE(page.stateText(), std::string());
    NIBBLER_COMPARE(page.stateAction(), std::string());

    page.typeInto("mtp", "2");
    NIBBLER_VERIFY(page.save());
    NIBBLER_COMPARE(page.stateText(), std::string("Saved Read by the server as it starts."));
    NIBBLER_COMPARE(page.stateAction(), std::string());

    // Running on what is saved: no bar.
    controller.start();
    NIBBLER_VERIFY(runUntil([&] { return controller.status().state == ServerState::Running; }));
    two.track(controller);
    NIBBLER_COMPARE(page.stateText(), std::string());

    // Saved while it runs: a restart.
    page.typeInto("mtp", "3");
    NIBBLER_VERIFY(page.save());
    NIBBLER_VERIFY(controller.restartNeeded());
    NIBBLER_COMPARE(page.stateText(),
                    std::string("Saved The server goes on with its old settings until it is restarted."));
    NIBBLER_COMPARE(page.stateAction(), std::string("Restart now"));
    // Saved back to what it runs with: nothing to say.
    page.typeInto("mtp", "2");
    NIBBLER_VERIFY(page.save());
    NIBBLER_VERIFY(!controller.restartNeeded());
    NIBBLER_COMPARE(page.stateText(), std::string());

    // Restart now restarts it, on the settings saved; then no bar.
    page.typeInto("mtp", "3");
    NIBBLER_VERIFY(page.save());
    NIBBLER_COMPARE(page.stateAction(), std::string("Restart now"));
    page.clickStateAction();
    NIBBLER_VERIFY(controller.restarting());
    NIBBLER_VERIFY(runUntil([&] {
        return !controller.restarting() && controller.status().state == ServerState::Running;
    }));
    two.track(controller);
    NIBBLER_VERIFY(!controller.restartNeeded());
    NIBBLER_COMPARE(page.stateText(), std::string());
    NIBBLER_VERIFY(contains(two.logOfMistral(), "--mtp [3]"));

    controller.stop();
    NIBBLER_VERIFY(runUntil([&] { return controller.status().state == ServerState::Stopped; }));
    NIBBLER_COMPARE(page.stateText(), std::string());
}

NIBBLER_TEST_CASE(theApplicationShowsTheMistralPagesForTheMistralServer)
{
    TwoServers two;
    NIBBLER_VERIFY(two.ready);
    two.setUpMistral();
    two.settings.server()->setSetupDone(true);
    MainWindow window;
    NibblerApp app(&window, nullptr, two.settings.server());
    ServerController* controller = app.controller();
    NavigationView* nav = app.navigation();
    const int count = nav->count();

    // The Qwen server: every item there.
    for (int i = 0; i < count; ++i)
        NIBBLER_VERIFY(!nav->isItemHidden(i));

    // The Mistral server: the Model view leaves the navigation, and the
    // settings' item is its page; the benchmark stays.
    NIBBLER_VERIFY(controller->setKind(ServerKind::Mistral));
    NIBBLER_VERIFY(!nav->isItemHidden(2));
    NIBBLER_VERIFY(nav->isItemHidden(count - 1));
    nav->setSelectedIndex(1);
    NIBBLER_VERIFY(!app.mistralSettings()->isHidden());
    NIBBLER_VERIFY(app.settingsPage()->isHidden());

    // Back to Qwen: all there again, its own settings page.
    NIBBLER_VERIFY(controller->setKind(ServerKind::Qwen));
    for (int i = 0; i < count; ++i)
        NIBBLER_VERIFY(!nav->isItemHidden(i));
    NIBBLER_VERIFY(app.mistralSettings()->isHidden());
    NIBBLER_VERIFY(!app.settingsPage()->isHidden());
    app.shutdown();
}

// The navigation: Home, Model -- the server's settings, one page, the W4
// side file a part of its Configuration card -- Benchmark and the Live
// view; no W4 side file item. Home's "Open the W4 settings" and the Model
// page's "Show the W4 file" lead to the Model page, from wherever the
// window is, the W4 part opened and its header at the top of the rows.
NIBBLER_TEST_CASE(theW4SettingsAreAPartOfTheModelPage)
{
    TwoServers two;
    NIBBLER_VERIFY(two.ready);
    two.settings.server()->setSetupDone(true);
    two.settings.server()->setStartOnLaunch(false);
    App fixture(two);
    NibblerApp& app = *fixture.app;
    NavigationView* nav = app.navigation();
    const std::vector<std::string> items = { "Home", "Model", "Benchmark", "Live view" };
    NIBBLER_COMPARE(nav->count(), static_cast<int>(items.size()));
    for (int i = 0; i < nav->count() && i < static_cast<int>(items.size()); ++i)
        NIBBLER_COMPARE(nav->itemText(i), items[static_cast<size_t>(i)]);
    SettingsPage* page = app.settingsPage();
    ExpanderHeader* head = page->w4Header();
    NIBBLER_VERIFY(head != nullptr);
    if (!head)
        return;
    NIBBLER_VERIFY(!head->isOpen());

    // On show, as the user has it: the page scrolls to its top as it is
    // shown, and the jump comes after.
    app.start();
    fixture.window.present();
    NIBBLER_COMPARE(nav->selectedIndex(), 0);
    ScrollArea* scroll = page->scrollArea();
    const auto atTop = [&] {
        return page->isVisible() && head->isOpen() && scroll->scrollPosition() > 0
            && head->mapTo(scroll, Point(0, 0)).y == 0 && page->row(SettingsField::W4File)->isVisible();
    };

    // Home's "Open the W4 settings".
    app.home()->w4FileRequested.emit();
    NIBBLER_COMPARE(nav->selectedIndex(), 1);
    NIBBLER_VERIFY(app.home()->isHidden());
    NIBBLER_VERIFY(atTop());

    // Closed again and left: the page's own button, from the benchmark.
    head->setOpen(false);
    nav->setSelectedIndex(2);
    NIBBLER_VERIFY(!page->isVisible());
    page->w4FileRequested.emit();
    NIBBLER_COMPARE(nav->selectedIndex(), 1);
    NIBBLER_VERIFY(atTop());

    // On the page already, scrolled to its top: the same.
    scroll->setScrollPosition(0);
    page->w4FileRequested.emit();
    NIBBLER_COMPARE(nav->selectedIndex(), 1);
    NIBBLER_VERIFY(atTop());
    fixture.window.hideWindow();
}
