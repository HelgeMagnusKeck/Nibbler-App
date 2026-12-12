#define NIBBLER_TEST_SUITE "TestServerController"
#include "NibblerTest.h"
#include "TempDir.h"

#include "app/ServerController.h"
#include "core/MainThread.h"
#include "core/settings/SettingsManager.h"
#include "core/utils/Paths.h"
#include "core/utils/Sha256.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <thread>

using namespace nibbler;
using nibbler::test::TempDir;

// The application's hold on the server: what an installation folder
// holds, the folder chosen, and a model job that makes an installation
// ready. The server's program here is a placeholder that is never
// started; starting and stopping are ServerProcess's tests.

NIBBLER_INIT_TEST_CASE()
{
    MainThread::adopt();
}

namespace {

void writeFile(const std::string& path, const std::string& content)
{
    const std::filesystem::path fsPath = Paths::toFsPath(path);
    std::filesystem::create_directories(fsPath.parent_path());
    std::ofstream out(fsPath, std::ios::binary);
    out << content;
}

// Runs the main thread's queue until `done`, at most `timeoutMs`.
bool waitFor(const std::function<bool()>& done, int timeoutMs = 30000)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (std::chrono::steady_clock::now() < deadline) {
        MainThread::drain();
        if (done())
            return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    MainThread::drain();
    return done();
}

const std::string kWeights = [] {
    std::string text;
    for (int i = 0; i < 4096; ++i)
        text += "nibbler test weights ";
    return text;
}();

// An installation's program, as the server's package lays it out: the
// executable (a placeholder), package.json, and models.json naming one
// model file, test/weights.bin.
void writeProgram(const std::string& root)
{
    writeFile(root + "/bin/nibbler.exe", "not a program");
    writeFile(root + "/package.json", R"({"version": "0.1.2", "commit": "abc1234"})");
    const std::string sha = Sha256::hex(kWeights.data(), kWeights.size());
    writeFile(root + "/models.json",
              R"({"format": 1, "files": [{"dir": "test", "name": "weights.bin", "size": )"
                  + std::to_string(kWeights.size()) + R"(, "sha256": ")" + sha
                  + R"(", "source": {"repo": "example/test", "commit": "0123456789abcdef", )"
                    R"("path": "weights.bin"}}]})");
}

} // namespace

NIBBLER_TEST_CASE(aPickedFolderGetsAFolderOfItsOwn)
{
    // Picking D:/AI installs into D:/AI/Nibbler, not among what else is
    // there; a folder named Nibbler is taken as it is.
    NIBBLER_COMPARE(ServerController::installFolderFor("D:/AI"), std::string("D:/AI/Nibbler"));
    NIBBLER_COMPARE(ServerController::installFolderFor("D:/AI/Nibbler"), std::string("D:/AI/Nibbler"));
    NIBBLER_COMPARE(ServerController::installFolderFor("D:/AI/NIBBLER"), std::string("D:/AI/NIBBLER"));
    NIBBLER_COMPARE(ServerController::installFolderFor("D:/"), std::string("D:/Nibbler"));
    NIBBLER_COMPARE(ServerController::installFolderFor(""), std::string());

    // A folder that holds an installation already is that installation.
    TempDir dir("nibbler-controller");
    const std::string existing = dir.path() + "/Server";
    writeProgram(existing);
    NIBBLER_COMPARE(ServerController::installFolderFor(existing), existing);
}

NIBBLER_TEST_CASE(anEmptyFolderHasNothingToStart)
{
    TempDir dir("nibbler-controller");
    SettingsManager settings(dir.path() + "/settings.db");
    settings.server()->setInstallFolder(dir.path() + "/Nibbler");
    ServerController controller(settings.server());

    NIBBLER_COMPARE(controller.installFolder(), dir.path() + "/Nibbler");
    NIBBLER_VERIFY(!controller.installation().serverPresent());
    NIBBLER_VERIFY(!controller.installation().modelsComplete());
    NIBBLER_VERIFY(!controller.installation().ready());
    NIBBLER_VERIFY(!controller.canStart());
    // The server's defaults, there being no settings.json.
    NIBBLER_COMPARE(controller.installation().settings.port, 8085);
    NIBBLER_COMPARE(controller.dashboardUrl(), std::string("http://127.0.0.1:8085/dashboard"));

    controller.start();
    MainThread::drain();
    NIBBLER_VERIFY(controller.status().state == ServerState::Stopped);
    // No manifest and no release: neither job starts.
    NIBBLER_VERIFY(!controller.installModels(std::string()));
    NIBBLER_VERIFY(!controller.installServer());
    NIBBLER_VERIFY(!controller.installing());
}

NIBBLER_TEST_CASE(theChosenFolderIsKept)
{
    TempDir dir("nibbler-controller");
    SettingsManager settings(dir.path() + "/settings.db");
    ServerController controller(settings.server());

    int changes = 0;
    ScopedConnection connection = controller.installationChanged.connect([&changes] { ++changes; });
    const std::string folder = dir.path() + "/Elsewhere";
    writeProgram(folder);
    NIBBLER_VERIFY(controller.setInstallFolder(folder));
    NIBBLER_COMPARE(settings.server()->installFolder(), folder);
    NIBBLER_COMPARE(controller.installFolder(), folder);
    // Read again at once.
    NIBBLER_VERIFY(changes >= 1);
    NIBBLER_VERIFY(controller.installation().serverPresent());
    NIBBLER_COMPARE(controller.installation().server.version, std::string("0.1.2"));

    // The default is kept as no choice at all.
    NIBBLER_VERIFY(controller.setInstallFolder(ServerLayout::defaultRoot()));
    NIBBLER_COMPARE(settings.server()->installFolder(), std::string());
    NIBBLER_COMPARE(controller.installFolder(), ServerLayout::defaultRoot());
}

NIBBLER_TEST_CASE(modelFilesFromAFolderMakeItReady)
{
    TempDir dir("nibbler-controller");
    SettingsManager settings(dir.path() + "/settings.db");
    const std::string root = dir.path() + "/Nibbler";
    settings.server()->setInstallFolder(root);
    writeProgram(root);
    // Files from an earlier installation, somewhere under the folder picked.
    const std::string source = dir.path() + "/Old install";
    writeFile(source + "/models/test/weights.bin", kWeights);

    ServerController controller(settings.server());
    NIBBLER_VERIFY(controller.installation().serverPresent());
    NIBBLER_VERIFY(controller.installation().manifest.has_value());
    NIBBLER_VERIFY(!controller.installation().modelsComplete());
    NIBBLER_VERIFY(!controller.canStart());

    // What the folder holds, by name and size.
    bool scanned = false;
    ModelInstaller::SourceScan scan;
    ScopedConnection scanConnection = controller.modelSourceScanned.connect(
        [&](const std::string& folder, const ModelInstaller::SourceScan& found) {
            NIBBLER_COMPARE(folder, source);
            scan = found;
            scanned = true;
        });
    controller.scanModelSource(source);
    NIBBLER_VERIFY(waitFor([&scanned] { return scanned; }));
    NIBBLER_COMPARE(scan.found, 1);
    NIBBLER_VERIFY(scan.missing.empty());

    bool finished = false;
    ModelInstallResult result;
    ScopedConnection connection = controller.modelInstallFinished.connect(
        [&](const ModelInstallResult& r) {
            result = r;
            finished = true;
        });
    NIBBLER_VERIFY(controller.installModels(source));
    NIBBLER_VERIFY(controller.installing());
    // One job at a time.
    NIBBLER_VERIFY(!controller.installModels(source));
    NIBBLER_VERIFY(!controller.setInstallFolder(dir.path() + "/Other"));
    NIBBLER_VERIFY(waitFor([&finished] { return finished; }));

    NIBBLER_VERIFY(result.ok);
    NIBBLER_COMPARE(result.linked + result.copied, 1);
    NIBBLER_COMPARE(result.downloaded, 0);
    NIBBLER_VERIFY(!controller.installing());
    NIBBLER_VERIFY(controller.installation().modelsComplete());
    NIBBLER_VERIFY(controller.installation().ready());
    NIBBLER_VERIFY(controller.canStart());
}
