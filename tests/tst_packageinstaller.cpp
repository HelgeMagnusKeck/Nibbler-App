#define NIBBLER_TEST_SUITE "TestPackageInstaller"
// Before anything that brings in windows.h: winsock2 has to come first.
#include "LoopbackHttpServer.h"

#include "NibblerTest.h"
#include "TempDir.h"

#include "core/MainThread.h"
#include "core/utils/Paths.h"
#include "core/utils/Sha256.h"
#include "core/utils/WideString.h"
#include "server/ConsoleProgram.h"
#include "server/ServerInstallation.h"
#include "server/ServerPackageInstaller.h"

#include <nlohmann/json.hpp>

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <random>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace nibbler;
using nibbler::test::LoopbackHttpServer;
using nibbler::test::TempDir;
using Phase = PackageProgress::Phase;
namespace fs = std::filesystem;

namespace {

// The files the server's installer requires in a package and copies.
const char* kRequired[] = {
    "start-nibbler.ps1", "stop-nibbler.ps1", "banner.ps1", "Start Nibbler.cmd",
    "Stop Nibbler.cmd", "uninstall.ps1", "Uninstall Nibbler.cmd", "models.json",
    "LICENSE", "THIRD-PARTY-NOTICES.md",
};
// In a package, and not copied: the server's own installer and the
// package's checksums.
const char* kNotCopied[] = { "Install Nibbler.cmd", "install.ps1", "SHA256SUMS" };

// The run's temporary folder: TMP and TEMP point here, so the folders the
// installer makes for its work land where a case can look for them.
std::unique_ptr<TempDir>& tempRoot()
{
    static std::unique_ptr<TempDir> dir;
    return dir;
}

std::string utf8(const TempDir& dir)
{
    return Paths::fromFsPath(fs::path(dir.path()));
}

// The installer's work folders still in the temporary folder.
int workFoldersLeft()
{
    int count = 0;
    std::error_code error;
    for (fs::directory_iterator it(fs::path(tempRoot()->path()), error);
         !error && it != fs::directory_iterator(); it.increment(error)) {
        if (it->path().filename().string().rfind("nibbler-package-", 0) == 0)
            ++count;
    }
    return count;
}

std::string fileText(const std::string& path)
{
    std::string out;
    Paths::readFile(path, &out);
    return out;
}

bool writeText(const std::string& path, const std::string& text)
{
    return Paths::makePath(Paths::parentDir(path)) && Paths::writeFileAtomically(path, text);
}

// Bytes that do not compress, so a zip of them is as large as asked.
std::string noise(size_t size, unsigned seed)
{
    std::mt19937 generator(seed);
    std::string bytes(size, '\0');
    for (char& c : bytes)
        c = static_cast<char>(generator() & 0xff);
    return bytes;
}

struct PackageSpec {
    std::string version = "0.2.0";
    // The zip's one top folder, as the release script makes it; false
    // puts the package's files at the top of the zip.
    bool withTopFolder = true;
    // Files of the package, by their path in it, left out.
    std::vector<std::string> leaveOut;
    size_t exeSize = 4096;
    // Files under the package's models folder: path, content.
    std::vector<std::pair<std::string, std::string>> models;
    std::string modelsJson = "{\r\n  \"format\": 1,\r\n  \"files\": []\r\n}\r\n";
    // The libraries in bin\ besides nibbler.exe, by name, each holding
    // contentOf(name, version). package.json's bin lists them with
    // nibbler.exe, unless `listBin` is false, as in a package made before
    // the list was.
    std::vector<std::string> libraries = { "helper.dll" };
    bool listBin = true;
};

std::string exeBytes(const PackageSpec& spec)
{
    return "MZ" + spec.version + noise(spec.exeSize, 7);
}

std::string contentOf(const std::string& name, const std::string& version)
{
    return name + " of " + version + "\r\n";
}

// Makes a package as the server's release script lays it out and zips it
// with Windows' tar, as the release's zip is made and read. The zip's
// path, empty when tar failed.
std::string makePackageZip(const TempDir& dir, const PackageSpec& spec)
{
    static int made = 0;
    const std::string base = utf8(dir) + "/src-" + std::to_string(++made);
    const std::string topName = "Nibbler-" + spec.version + "-win-arm64";
    const std::string top = spec.withTopFolder ? base + "/" + topName : base;
    const auto leftOut = [&spec](const std::string& name) {
        for (const std::string& out : spec.leaveOut)
            if (out == name)
                return true;
        return false;
    };
    const auto put = [&](const std::string& name, const std::string& content) {
        return leftOut(name) || writeText(top + "/" + name, content);
    };

    bool ok = true;
    for (const char* name : kRequired)
        ok = ok && put(name, std::string(name) == "models.json" ? spec.modelsJson : contentOf(name, spec.version));
    for (const char* name : kNotCopied)
        ok = ok && put(name, contentOf(name, spec.version));
    ok = ok && put("INSTALL.txt", contentOf("INSTALL.txt", spec.version));
    ok = ok && put("nibbler.ico", noise(300, 3));
    // As the release script writes it: the libraries first, nibbler.exe last.
    std::string bin;
    for (const std::string& name : spec.libraries)
        bin += "\r\n        \"" + name + "\",";
    const std::string binList = spec.listBin ? ",\r\n    \"bin\":  [" + bin + "\r\n        \"nibbler.exe\"\r\n    ]" : "";
    ok = ok && put("package.json", "{\r\n    \"name\":  \"Nibbler\",\r\n    \"version\":  \"" + spec.version
                                       + "\",\r\n    \"commit\":  \"abc1234\",\r\n    \"vcRuntime\":  \"\"" + binList
                                       + "\r\n}\r\n");
    ok = ok && put("bin/nibbler.exe", exeBytes(spec));
    for (const std::string& name : spec.libraries)
        ok = ok && put("bin/" + name, contentOf(name, spec.version));
    for (const auto& [path, content] : spec.models)
        ok = ok && put("models/" + path, content);
    if (!ok)
        return {};

    // Run in `base`, beside the zip's one top folder or, without one, among
    // the package's files themselves; the zip goes beside `base`.
    const std::string zipName = "Nibbler-" + spec.version + "-" + std::to_string(made) + ".zip";
    ConsoleProgram::Options options;
    options.captureErrors = true;
    options.workingDir = base;
    const ConsoleProgram::Result tar = ConsoleProgram::run(
        ConsoleProgram::systemProgram("tar.exe"),
        { "-a", "-cf", "../" + zipName, spec.withTopFolder ? topName : "." }, options);
    if (!tar.ok()) {
        std::cout << "tar failed: " << tar.error << tar.output << '\n';
        return {};
    }
    return utf8(dir) + "/" + zipName;
}

// A release served by `server` at /download/<name>, which redirects to
// where the bytes are, as GitHub's download address does.
ServerReleaseInfo releaseFor(const LoopbackHttpServer& server, const std::string& zip,
                             const std::string& version)
{
    std::string bytes;
    Paths::readFile(zip, &bytes);
    ServerReleaseInfo release;
    release.version = version;
    release.tag = "v" + version;
    release.name = "Nibbler " + version;
    release.zipName = "Nibbler-" + version + "-win-arm64.zip";
    release.zipUrl = server.url("/download/" + release.zipName);
    release.zipSize = static_cast<int64_t>(bytes.size());
    release.zipSha256 = Sha256::hex(bytes.data(), bytes.size());
    return release;
}

// The size of a package that is downloaded slowly. The download reads a
// megabyte at a time and asks whether it is cancelled between reads, so
// a body of several megabytes is one that a cancel can stop part-way.
constexpr size_t kLargeExe = 4u << 20;

// Serves the zip's bytes behind a redirect; `slow` sends them in pieces
// with a pause between, some 0.3 s a megabyte.
LoopbackHttpServer::Handler serving(const std::string& zip, bool slow = false)
{
    auto bytes = std::make_shared<std::string>();
    Paths::readFile(zip, bytes.get());
    return [bytes, slow](const LoopbackHttpServer::Request& request) {
        LoopbackHttpServer::Reply reply;
        if (request.path.rfind("/download/", 0) == 0) {
            reply.status = 302;
            reply.redirectTo = "/objects" + request.path.substr(9);
            return reply;
        }
        reply.contentType = "application/zip";
        reply.body = *bytes;
        if (slow) {
            reply.chunkSize = 64 * 1024;
            reply.delayMs = 20;
        }
        return reply;
    };
}

// The phases come in order, never back.
bool phasesInOrder(const std::vector<PackageProgress>& seen)
{
    int last = -1;
    for (const PackageProgress& p : seen) {
        if (static_cast<int>(p.phase) < last)
            return false;
        last = static_cast<int>(p.phase);
    }
    return true;
}

bool sawPhase(const std::vector<PackageProgress>& seen, Phase phase)
{
    for (const PackageProgress& p : seen)
        if (p.phase == phase)
            return true;
    return false;
}

// A program running from a path of the test's choosing, ended with the
// object.
class RunningProgram
{
public:
    bool start(const std::string& exe, const std::string& arguments)
    {
        const std::wstring program = toWide(Paths::toNative(exe));
        std::wstring commandLine = L"\"" + program + L"\" " + toWide(arguments);
        STARTUPINFOW startup = {};
        startup.cb = sizeof(startup);
        return CreateProcessW(program.c_str(), commandLine.data(), nullptr, nullptr, FALSE,
                              CREATE_NO_WINDOW, nullptr, nullptr, &startup, &m_process);
    }
    ~RunningProgram()
    {
        if (!m_process.hProcess)
            return;
        TerminateProcess(m_process.hProcess, 1);
        WaitForSingleObject(m_process.hProcess, 5000);
        CloseHandle(m_process.hProcess);
        CloseHandle(m_process.hThread);
    }
    unsigned long id() const { return m_process.dwProcessId; }
    bool isRunning() const { return WaitForSingleObject(m_process.hProcess, 0) == WAIT_TIMEOUT; }

private:
    PROCESS_INFORMATION m_process = {};
};

// A file held open as a virus scanner holds one: others may read it, not
// write or delete it. Let go with the object, or by release().
class HeldOpen
{
public:
    explicit HeldOpen(const std::string& path)
        : m_file(CreateFileW(toWide(Paths::toNative(path)).c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                             OPEN_EXISTING, 0, nullptr))
    {
    }
    ~HeldOpen() { release(); }
    HeldOpen(const HeldOpen&) = delete;
    HeldOpen& operator=(const HeldOpen&) = delete;

    bool isOpen() const { return m_file != INVALID_HANDLE_VALUE; }
    void release()
    {
        if (m_file != INVALID_HANDLE_VALUE)
            CloseHandle(m_file);
        m_file = INVALID_HANDLE_VALUE;
    }

private:
    HANDLE m_file;
};

const auto kNoProgress = std::function<void(const PackageProgress&)>();
const auto kNeverCancelled = std::function<bool()>();

} // namespace

NIBBLER_INIT_TEST_CASE()
{
    MainThread::adopt();
    tempRoot() = std::make_unique<TempDir>("nibbler-pkgtest-tmp");
    NIBBLER_VERIFY(tempRoot()->isValid());
    const std::wstring folder = fs::path(tempRoot()->path()).wstring();
    NIBBLER_VERIFY(_wputenv_s(L"TMP", folder.c_str()) == 0);
    NIBBLER_VERIFY(_wputenv_s(L"TEMP", folder.c_str()) == 0);
    std::error_code error;
    NIBBLER_VERIFY(fs::equivalent(fs::temp_directory_path(error), fs::path(tempRoot()->path()), error));
}

NIBBLER_CLEANUP()
{
    // Whatever a case did, it left no work folder behind.
    NIBBLER_COMPARE(workFoldersLeft(), 0);
}

// ---------------------------------------------------------------------
// From a zip on disk
// ---------------------------------------------------------------------

// The whole package installed as the server's installer installs it: the
// program, the scripts and files it copies (and not those it does not),
// the folders, the default settings, package.json; the work folder
// gone.
NIBBLER_TEST_CASE(installsAZip)
{
    TempDir dir("nibbler-pkgtest");
    NIBBLER_VERIFY(dir.isValid());
    PackageSpec spec;
    spec.models = { { "side/extra.bin", noise(1000, 5) } };
    const std::string zip = makePackageZip(dir, spec);
    NIBBLER_VERIFY(!zip.empty());
    const ServerLayout layout(utf8(dir) + "/Nibbler J\xc3\xb6rg");

    std::vector<PackageProgress> seen;
    bool workFolderSeen = false;
    const PackageResult result = ServerPackageInstaller::installZip(
        zip, layout,
        [&](const PackageProgress& p) {
            seen.push_back(p);
            if (p.phase == Phase::Installing)
                workFolderSeen = workFolderSeen || workFoldersLeft() == 1;
        },
        kNeverCancelled);
    NIBBLER_COMPARE(result.error, std::string());
    NIBBLER_VERIFY(result.ok);
    NIBBLER_VERIFY(!result.cancelled);
    NIBBLER_COMPARE(result.version, std::string("0.2.0"));
    NIBBLER_VERIFY(workFolderSeen);

    for (const char* name : kRequired) {
        NIBBLER_DATA_ROW(name);
        if (std::string(name) != "models.json")
            NIBBLER_COMPARE(fileText(layout.root + "/" + name), contentOf(name, "0.2.0"));
    }
    NIBBLER_COMPARE(fileText(layout.manifestFile()), spec.modelsJson);
    for (const char* name : kNotCopied) {
        NIBBLER_DATA_ROW(name);
        NIBBLER_VERIFY(!Paths::isFile(layout.root + "/" + name));
    }
    NIBBLER_COMPARE(fileText(layout.root + "/INSTALL.txt"), contentOf("INSTALL.txt", "0.2.0"));
    NIBBLER_COMPARE(fileText(layout.root + "/nibbler.ico"), noise(300, 3));
    NIBBLER_COMPARE(fileText(layout.exe()), exeBytes(spec));
    NIBBLER_COMPARE(fileText(layout.binDir() + "/helper.dll"), contentOf("helper.dll", "0.2.0"));
    NIBBLER_COMPARE(fileText(layout.modelsDir() + "/side/extra.bin"), noise(1000, 5));
    NIBBLER_VERIFY(fs::is_directory(Paths::toFsPath(layout.logsDir())));

    const InstalledServer installed = ServerInstallation::inspect(layout);
    NIBBLER_VERIFY(installed.present);
    NIBBLER_VERIFY(installed.hasManifest);
    NIBBLER_COMPARE(installed.version, std::string("0.2.0"));
    NIBBLER_COMPARE(installed.commit, std::string("abc1234"));

    std::string warning;
    NIBBLER_VERIFY(ServerInstallation::readSettings(layout, &warning) == ServerSettings());
    NIBBLER_COMPARE(warning, std::string());

    // Unpacking, then the files one by one, then done.
    NIBBLER_VERIFY(phasesInOrder(seen));
    NIBBLER_VERIFY(sawPhase(seen, Phase::Unpacking));
    NIBBLER_VERIFY(!sawPhase(seen, Phase::Downloading));
    NIBBLER_COMPARE(static_cast<int>(seen.back().phase), static_cast<int>(Phase::Done));
    NIBBLER_VERIFY(seen.back().total > 10);
    NIBBLER_COMPARE(seen.back().done, seen.back().total);
    int64_t lastDone = -1;
    for (const PackageProgress& p : seen) {
        if (p.phase != Phase::Installing)
            continue;
        NIBBLER_VERIFY(p.done > lastDone);
        NIBBLER_VERIFY(p.done <= p.total);
        lastDone = p.done;
    }
}

// A zip made without a top folder has the package's files at its top.
NIBBLER_TEST_CASE(installsAZipWithoutTopFolder)
{
    TempDir dir("nibbler-pkgtest");
    NIBBLER_VERIFY(dir.isValid());
    PackageSpec spec;
    spec.withTopFolder = false;
    const std::string zip = makePackageZip(dir, spec);
    NIBBLER_VERIFY(!zip.empty());
    const ServerLayout layout(utf8(dir) + "/root");
    const PackageResult result = ServerPackageInstaller::installZip(zip, layout, kNoProgress, kNeverCancelled);
    NIBBLER_COMPARE(result.error, std::string());
    NIBBLER_VERIFY(result.ok);
    NIBBLER_COMPARE(fileText(layout.exe()), exeBytes(spec));
}

// The Mistral 5 Nano server's package is the program, its licenses,
// INSTALL.txt and package.json: installed as program-only, refused as a
// Qwen package (which needs the scripts and models.json).
NIBBLER_TEST_CASE(installsAProgramOnlyPackage)
{
    TempDir dir("nibbler-pkgtest");
    NIBBLER_VERIFY(dir.isValid());
    PackageSpec spec;
#ifdef _WIN32
    spec.leaveOut = { "start-nibbler.ps1", "stop-nibbler.ps1", "banner.ps1", "Start Nibbler.cmd", "Stop Nibbler.cmd",
                      "uninstall.ps1", "Uninstall Nibbler.cmd", "models.json" };
#else
    spec.leaveOut = { "start-nibbler.sh", "stop-nibbler.sh", "uninstall.sh", "models.json" };
#endif
    const std::string zip = makePackageZip(dir, spec);
    NIBBLER_VERIFY(!zip.empty());
    const ServerLayout qwen(utf8(dir) + "/qwen");
    const PackageResult refused = ServerPackageInstaller::installZip(zip, qwen, kNoProgress, kNeverCancelled);
    NIBBLER_VERIFY(!refused.ok);
    NIBBLER_VERIFY(refused.error.find("models.json") != std::string::npos);
    const ServerLayout mistral(utf8(dir) + "/mistral");
    const PackageResult result =
        ServerPackageInstaller::installZip(zip, mistral, kNoProgress, kNeverCancelled, /*programOnly=*/true);
    NIBBLER_COMPARE(result.error, std::string());
    NIBBLER_VERIFY(result.ok);
    NIBBLER_COMPARE(fileText(mistral.exe()), exeBytes(spec));
    NIBBLER_VERIFY(Paths::isFile(mistral.root + "/LICENSE"));
    NIBBLER_VERIFY(!Paths::isFile(mistral.root + "/models.json"));
}

// A package without a file the server's installer requires is refused,
// every missing file named, and nothing is written.
NIBBLER_TEST_CASE(refusesAnIncompletePackage)
{
    TempDir dir("nibbler-pkgtest");
    NIBBLER_VERIFY(dir.isValid());
    PackageSpec spec;
    spec.leaveOut = { "models.json", "LICENSE" };
    const std::string zip = makePackageZip(dir, spec);
    NIBBLER_VERIFY(!zip.empty());
    const ServerLayout layout(utf8(dir) + "/root");
    const PackageResult result = ServerPackageInstaller::installZip(zip, layout, kNoProgress, kNeverCancelled);
    NIBBLER_VERIFY(!result.ok);
    NIBBLER_VERIFY(!result.cancelled);
    NIBBLER_VERIFY(result.error.find("models.json") != std::string::npos);
    NIBBLER_VERIFY(result.error.find("LICENSE") != std::string::npos);
    NIBBLER_VERIFY(result.error.find("Nothing was changed") != std::string::npos);
    NIBBLER_VERIFY(!fs::exists(Paths::toFsPath(layout.root)));
}

NIBBLER_TEST_CASE(refusesAPackageWithoutTheServer)
{
    TempDir dir("nibbler-pkgtest");
    NIBBLER_VERIFY(dir.isValid());
    PackageSpec spec;
    spec.leaveOut = { "bin/nibbler.exe" };
    const std::string zip = makePackageZip(dir, spec);
    NIBBLER_VERIFY(!zip.empty());
    const ServerLayout layout(utf8(dir) + "/root");
    const PackageResult result = ServerPackageInstaller::installZip(zip, layout, kNoProgress, kNeverCancelled);
    NIBBLER_VERIFY(!result.ok);
    NIBBLER_VERIFY(result.error.find("bin\\nibbler.exe") != std::string::npos);
    NIBBLER_VERIFY(!fs::exists(Paths::toFsPath(layout.root)));
}

// The server needs models.json to find its model files; the server's
// installer stops at one it cannot read.
NIBBLER_TEST_CASE(refusesABrokenModelsJson)
{
    TempDir dir("nibbler-pkgtest");
    NIBBLER_VERIFY(dir.isValid());
    PackageSpec spec;
    spec.modelsJson = "{ \"files\": [ ";
    const std::string zip = makePackageZip(dir, spec);
    NIBBLER_VERIFY(!zip.empty());
    const ServerLayout layout(utf8(dir) + "/root");
    const PackageResult result = ServerPackageInstaller::installZip(zip, layout, kNoProgress, kNeverCancelled);
    NIBBLER_VERIFY(!result.ok);
    NIBBLER_VERIFY(result.error.find("models.json") != std::string::npos);
    NIBBLER_VERIFY(!fs::exists(Paths::toFsPath(layout.root)));
}

// A file that is no zip at all, and a zip that is no package.
NIBBLER_TEST_CASE(refusesWhatIsNoPackage)
{
    TempDir dir("nibbler-pkgtest");
    NIBBLER_VERIFY(dir.isValid());
    const ServerLayout layout(utf8(dir) + "/root");

    const std::string notZip = utf8(dir) + "/not-a.zip";
    NIBBLER_VERIFY(writeText(notZip, "this is not a zip file at all"));
    PackageResult result = ServerPackageInstaller::installZip(notZip, layout, kNoProgress, kNeverCancelled);
    NIBBLER_VERIFY(!result.ok);
    NIBBLER_VERIFY(result.error.find("could not be unpacked") != std::string::npos);

    // Two folders, neither of them with a server in it.
    NIBBLER_VERIFY(writeText(utf8(dir) + "/other/a/readme.txt", "a"));
    NIBBLER_VERIFY(writeText(utf8(dir) + "/other/b/readme.txt", "b"));
    ConsoleProgram::Options options;
    options.workingDir = utf8(dir) + "/other";
    NIBBLER_VERIFY(ConsoleProgram::run(ConsoleProgram::systemProgram("tar.exe"),
                                       { "-a", "-cf", "../other.zip", "a", "b" }, options)
                       .ok());
    result = ServerPackageInstaller::installZip(utf8(dir) + "/other.zip", layout, kNoProgress, kNeverCancelled);
    NIBBLER_VERIFY(!result.ok);
    NIBBLER_VERIFY(result.error.find("not a Nibbler server package") != std::string::npos);

    result = ServerPackageInstaller::installZip(utf8(dir) + "/missing.zip", layout, kNoProgress, kNeverCancelled);
    NIBBLER_VERIFY(!result.ok);
    NIBBLER_VERIFY(!result.error.empty());
    NIBBLER_VERIFY(!fs::exists(Paths::toFsPath(layout.root)));
}

// An update over an installation keeps settings.json's values and the
// keys this application does not know, and brings every file up to the
// new version.
NIBBLER_TEST_CASE(secondInstallKeepsTheSettings)
{
    TempDir dir("nibbler-pkgtest");
    NIBBLER_VERIFY(dir.isValid());
    const ServerLayout layout(utf8(dir) + "/root");
    PackageSpec first;
    const std::string firstZip = makePackageZip(dir, first);
    NIBBLER_VERIFY(!firstZip.empty());
    NIBBLER_VERIFY(ServerPackageInstaller::installZip(firstZip, layout, kNoProgress, kNeverCancelled).ok);

    NIBBLER_VERIFY(writeText(layout.settingsFile(),
                             "{\r\n  \"port\": 9000,\r\n  \"apiKey\": \"abc\",\r\n  \"custom\": {\"keep\": true}\r\n}\r\n"));
    // A log the server wrote stays too.
    NIBBLER_VERIFY(writeText(layout.logFile(9000), "old log"));

    PackageSpec second;
    second.version = "0.3.0";
    second.exeSize = 5000;
    const std::string secondZip = makePackageZip(dir, second);
    NIBBLER_VERIFY(!secondZip.empty());
    const PackageResult result = ServerPackageInstaller::installZip(secondZip, layout, kNoProgress, kNeverCancelled);
    NIBBLER_COMPARE(result.error, std::string());
    NIBBLER_VERIFY(result.ok);
    NIBBLER_COMPARE(result.version, std::string("0.3.0"));

    NIBBLER_COMPARE(ServerInstallation::inspect(layout).version, std::string("0.3.0"));
    NIBBLER_COMPARE(fileText(layout.exe()), exeBytes(second));
    NIBBLER_COMPARE(fileText(layout.root + "/LICENSE"), contentOf("LICENSE", "0.3.0"));
    NIBBLER_COMPARE(fileText(layout.logFile(9000)), std::string("old log"));

    const ServerSettings settings = ServerInstallation::readSettings(layout);
    NIBBLER_COMPARE(settings.port, 9000);
    NIBBLER_COMPARE(settings.apiKey, std::string("abc"));
    NIBBLER_COMPARE(settings.ctx, 196608);
    const nlohmann::json json = nlohmann::json::parse(fileText(layout.settingsFile()));
    NIBBLER_VERIFY(json["custom"]["keep"].get<bool>());
    NIBBLER_COMPARE(json["slots"].get<int>(), 8);
}

// A settings.json that is not JSON is kept as settings.json.bad, and the
// defaults are written.
NIBBLER_TEST_CASE(brokenSettingsAreKeptAsBad)
{
    TempDir dir("nibbler-pkgtest");
    NIBBLER_VERIFY(dir.isValid());
    const ServerLayout layout(utf8(dir) + "/root");
    const std::string zip = makePackageZip(dir, PackageSpec());
    NIBBLER_VERIFY(!zip.empty());
    NIBBLER_VERIFY(writeText(layout.settingsFile(), "port: 9000"));
    const PackageResult result = ServerPackageInstaller::installZip(zip, layout, kNoProgress, kNeverCancelled);
    NIBBLER_VERIFY(result.ok);
    NIBBLER_COMPARE(fileText(layout.settingsFile() + ".bad"), std::string("port: 9000"));
    std::string warning;
    NIBBLER_VERIFY(ServerInstallation::readSettings(layout, &warning) == ServerSettings());
    NIBBLER_COMPARE(warning, std::string());
}

// A file under the package's models folder is copied unless the same one
// is there already; one that differs is replaced.
NIBBLER_TEST_CASE(modelFilesAreCopiedUnlessIdentical)
{
    TempDir dir("nibbler-pkgtest");
    NIBBLER_VERIFY(dir.isValid());
    const ServerLayout layout(utf8(dir) + "/root");
    PackageSpec spec;
    spec.models = { { "w4/same.bin", noise(2000, 11) }, { "w4/other.bin", noise(2000, 12) } };
    const std::string zip = makePackageZip(dir, spec);
    NIBBLER_VERIFY(!zip.empty());

    const std::string same = layout.modelsDir() + "/w4/same.bin";
    const std::string other = layout.modelsDir() + "/w4/other.bin";
    NIBBLER_VERIFY(writeText(same, noise(2000, 11)));
    NIBBLER_VERIFY(writeText(other, noise(2000, 13)));
    // An hour ago: a copy would make it now.
    std::error_code error;
    const auto anHourAgo = fs::file_time_type::clock::now() - std::chrono::hours(1);
    fs::last_write_time(Paths::toFsPath(same), anHourAgo, error);
    NIBBLER_VERIFY(!error);
    const auto before = fs::last_write_time(Paths::toFsPath(same), error);

    const PackageResult result = ServerPackageInstaller::installZip(zip, layout, kNoProgress, kNeverCancelled);
    NIBBLER_VERIFY(result.ok);
    NIBBLER_VERIFY(fs::last_write_time(Paths::toFsPath(same), error) == before);
    NIBBLER_COMPARE(fileText(same), noise(2000, 11));
    NIBBLER_COMPARE(fileText(other), noise(2000, 12));
}

// ---------------------------------------------------------------------
// The libraries beside nibbler.exe
// ---------------------------------------------------------------------

// package.json's bin names the libraries nibbler.exe needs, without which
// it does not start: a package that lacks one is refused, naming it, and
// nothing is written.
NIBBLER_TEST_CASE(refusesAPackageWithoutALibraryItLists)
{
    TempDir dir("nibbler-pkgtest");
    NIBBLER_VERIFY(dir.isValid());
    PackageSpec spec;
    spec.libraries = { "helper.dll", "runtime64_1.dll" };
    spec.leaveOut = { "bin/runtime64_1.dll" };
    const std::string zip = makePackageZip(dir, spec);
    NIBBLER_VERIFY(!zip.empty());
    const ServerLayout layout(utf8(dir) + "/root");
    const PackageResult result = ServerPackageInstaller::installZip(zip, layout, kNoProgress, kNeverCancelled);
    NIBBLER_VERIFY(!result.ok);
    NIBBLER_VERIFY(!result.cancelled);
    NIBBLER_VERIFY(result.error.find("bin\\runtime64_1.dll") != std::string::npos);
    NIBBLER_VERIFY(result.error.find("helper.dll") == std::string::npos);
    NIBBLER_VERIFY(result.error.find("Nothing was changed") != std::string::npos);
    NIBBLER_VERIFY(!fs::exists(Paths::toFsPath(layout.root)));
}

// A package made before package.json had the list installs what its bin
// folder holds.
NIBBLER_TEST_CASE(installsAPackageWithoutTheList)
{
    TempDir dir("nibbler-pkgtest");
    NIBBLER_VERIFY(dir.isValid());
    PackageSpec spec;
    spec.listBin = false;
    spec.libraries = {};
    const std::string zip = makePackageZip(dir, spec);
    NIBBLER_VERIFY(!zip.empty());
    const ServerLayout layout(utf8(dir) + "/root");
    const PackageResult result = ServerPackageInstaller::installZip(zip, layout, kNoProgress, kNeverCancelled);
    NIBBLER_COMPARE(result.error, std::string());
    NIBBLER_VERIFY(result.ok);
    NIBBLER_COMPARE(fileText(layout.exe()), exeBytes(spec));
    NIBBLER_VERIFY(!Paths::isFile(layout.binDir() + "/helper.dll"));
}

// The libraries are in place before nibbler.exe is, whatever their names
// sort as: a server started while the copying goes on finds all it needs.
NIBBLER_TEST_CASE(librariesComeBeforeTheServer)
{
    TempDir dir("nibbler-pkgtest");
    NIBBLER_VERIFY(dir.isValid());
    PackageSpec spec;
    spec.libraries = { "alpha.dll", "zulu.dll" };
    const std::string zip = makePackageZip(dir, spec);
    NIBBLER_VERIFY(!zip.empty());
    const ServerLayout layout(utf8(dir) + "/root");

    bool exeSeen = false;
    bool exeBeforeALibrary = false;
    const PackageResult result = ServerPackageInstaller::installZip(
        zip, layout,
        [&](const PackageProgress& p) {
            if (p.phase != Phase::Installing || !Paths::isFile(layout.exe()))
                return;
            exeSeen = true;
            for (const std::string& name : spec.libraries)
                exeBeforeALibrary = exeBeforeALibrary || !Paths::isFile(layout.binDir() + "/" + name);
        },
        kNeverCancelled);
    NIBBLER_COMPARE(result.error, std::string());
    NIBBLER_VERIFY(result.ok);
    NIBBLER_VERIFY(exeSeen);
    NIBBLER_VERIFY(!exeBeforeALibrary);
    for (const std::string& name : spec.libraries) {
        NIBBLER_DATA_ROW(name);
        NIBBLER_COMPARE(fileText(layout.binDir() + "/" + name), contentOf(name, "0.2.0"));
    }
}

// An update brings every library up to the new version, a read-only one
// too, adds the new ones, and removes those the new version does not
// have.
NIBBLER_TEST_CASE(anUpdateReplacesTheLibraries)
{
    TempDir dir("nibbler-pkgtest");
    NIBBLER_VERIFY(dir.isValid());
    const ServerLayout layout(utf8(dir) + "/root");
    PackageSpec first;
    first.libraries = { "helper.dll", "old.dll" };
    const std::string firstZip = makePackageZip(dir, first);
    NIBBLER_VERIFY(!firstZip.empty());
    NIBBLER_VERIFY(ServerPackageInstaller::installZip(firstZip, layout, kNoProgress, kNeverCancelled).ok);
    const std::wstring helper = toWide(Paths::toNative(layout.binDir() + "/helper.dll"));
    NIBBLER_VERIFY(SetFileAttributesW(helper.c_str(), FILE_ATTRIBUTE_READONLY));

    PackageSpec second;
    second.version = "0.3.0";
    second.libraries = { "helper.dll", "new.dll" };
    const std::string secondZip = makePackageZip(dir, second);
    NIBBLER_VERIFY(!secondZip.empty());
    const PackageResult result = ServerPackageInstaller::installZip(secondZip, layout, kNoProgress, kNeverCancelled);
    NIBBLER_COMPARE(result.error, std::string());
    NIBBLER_VERIFY(result.ok);
    NIBBLER_COMPARE(fileText(layout.binDir() + "/helper.dll"), contentOf("helper.dll", "0.3.0"));
    NIBBLER_COMPARE(fileText(layout.binDir() + "/new.dll"), contentOf("new.dll", "0.3.0"));
    NIBBLER_VERIFY(!Paths::isFile(layout.binDir() + "/old.dll"));
    NIBBLER_COMPARE(fileText(layout.exe()), exeBytes(second));
    NIBBLER_COMPARE(ServerInstallation::inspect(layout).version, std::string("0.3.0"));
}

// A library another program holds open for a moment, as a virus scanner
// does, is waited for. One held open for good fails the update, naming
// it and why, before nibbler.exe is touched: the version that was there
// is still named, and offered again.
NIBBLER_TEST_CASE(anUpdateWaitsForALibraryHeldOpen)
{
    TempDir dir("nibbler-pkgtest");
    NIBBLER_VERIFY(dir.isValid());
    const ServerLayout layout(utf8(dir) + "/root");
    const std::string firstZip = makePackageZip(dir, PackageSpec());
    NIBBLER_VERIFY(!firstZip.empty());
    NIBBLER_VERIFY(ServerPackageInstaller::installZip(firstZip, layout, kNoProgress, kNeverCancelled).ok);
    const std::string helper = layout.binDir() + "/helper.dll";

    PackageSpec second;
    second.version = "0.3.0";
    const std::string secondZip = makePackageZip(dir, second);
    NIBBLER_VERIFY(!secondZip.empty());
    {
        HeldOpen held(helper);
        NIBBLER_VERIFY(held.isOpen());
        std::thread letGo([&held] {
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
            held.release();
        });
        const PackageResult result =
            ServerPackageInstaller::installZip(secondZip, layout, kNoProgress, kNeverCancelled);
        letGo.join();
        NIBBLER_COMPARE(result.error, std::string());
        NIBBLER_VERIFY(result.ok);
    }
    NIBBLER_COMPARE(fileText(helper), contentOf("helper.dll", "0.3.0"));

    PackageSpec third;
    third.version = "0.4.0";
    const std::string thirdZip = makePackageZip(dir, third);
    NIBBLER_VERIFY(!thirdZip.empty());
    HeldOpen held(helper);
    NIBBLER_VERIFY(held.isOpen());
    const PackageResult result = ServerPackageInstaller::installZip(thirdZip, layout, kNoProgress, kNeverCancelled);
    NIBBLER_VERIFY(!result.ok);
    NIBBLER_VERIFY(result.error.find("bin\\helper.dll") != std::string::npos);
    NIBBLER_VERIFY(result.error.find("another program has it open") != std::string::npos);
    held.release();
    NIBBLER_COMPARE(fileText(helper), contentOf("helper.dll", "0.3.0"));
    NIBBLER_COMPARE(fileText(layout.exe()), exeBytes(second));
    NIBBLER_COMPARE(ServerInstallation::inspect(layout).version, std::string("0.3.0"));
}

// A library of the old version that another program holds open stays,
// and the update goes on without it.
NIBBLER_TEST_CASE(anOldLibraryHeldOpenStays)
{
    TempDir dir("nibbler-pkgtest");
    NIBBLER_VERIFY(dir.isValid());
    const ServerLayout layout(utf8(dir) + "/root");
    PackageSpec first;
    first.libraries = { "helper.dll", "old.dll" };
    const std::string firstZip = makePackageZip(dir, first);
    NIBBLER_VERIFY(!firstZip.empty());
    NIBBLER_VERIFY(ServerPackageInstaller::installZip(firstZip, layout, kNoProgress, kNeverCancelled).ok);

    PackageSpec second;
    second.version = "0.3.0";
    const std::string secondZip = makePackageZip(dir, second);
    NIBBLER_VERIFY(!secondZip.empty());
    HeldOpen held(layout.binDir() + "/old.dll");
    NIBBLER_VERIFY(held.isOpen());
    const PackageResult result = ServerPackageInstaller::installZip(secondZip, layout, kNoProgress, kNeverCancelled);
    NIBBLER_COMPARE(result.error, std::string());
    NIBBLER_VERIFY(result.ok);
    NIBBLER_VERIFY(Paths::isFile(layout.binDir() + "/old.dll"));
    NIBBLER_COMPARE(fileText(layout.exe()), exeBytes(second));
    NIBBLER_COMPARE(ServerInstallation::inspect(layout).version, std::string("0.3.0"));
}

// A nibbler.exe running from the installation's bin folder is not
// overwritten: the installation is refused, saying so, and nothing
// changes. A copy of ping stands in for the server.
NIBBLER_TEST_CASE(refusesWhileTheServerRuns)
{
    TempDir dir("nibbler-pkgtest");
    NIBBLER_VERIFY(dir.isValid());
    const ServerLayout layout(utf8(dir) + "/root");
    const std::string firstZip = makePackageZip(dir, PackageSpec());
    NIBBLER_VERIFY(!firstZip.empty());
    NIBBLER_VERIFY(ServerPackageInstaller::installZip(firstZip, layout, kNoProgress, kNeverCancelled).ok);

    std::error_code error;
    fs::copy_file(Paths::toFsPath(ConsoleProgram::systemProgram("PING.EXE")), Paths::toFsPath(layout.exe()),
                  fs::copy_options::overwrite_existing, error);
    NIBBLER_VERIFY(!error);
    RunningProgram server;
    NIBBLER_VERIFY(server.start(layout.exe(), "-n 60 127.0.0.1"));
    NIBBLER_VERIFY(server.isRunning());

    PackageSpec update;
    update.version = "0.3.0";
    const std::string secondZip = makePackageZip(dir, update);
    NIBBLER_VERIFY(!secondZip.empty());
    const PackageResult result = ServerPackageInstaller::installZip(secondZip, layout, kNoProgress, kNeverCancelled);
    NIBBLER_VERIFY(!result.ok);
    NIBBLER_VERIFY(result.error.find("running") != std::string::npos);
    NIBBLER_VERIFY(result.error.find(std::to_string(server.id())) != std::string::npos);
    NIBBLER_VERIFY(server.isRunning());
    NIBBLER_COMPARE(ServerInstallation::inspect(layout).version, std::string("0.2.0"));
    NIBBLER_COMPARE(fileText(layout.root + "/LICENSE"), contentOf("LICENSE", "0.2.0"));
}

NIBBLER_TEST_CASE(cancelledBeforeUnpackingChangesNothing)
{
    TempDir dir("nibbler-pkgtest");
    NIBBLER_VERIFY(dir.isValid());
    const std::string zip = makePackageZip(dir, PackageSpec());
    NIBBLER_VERIFY(!zip.empty());
    const ServerLayout layout(utf8(dir) + "/root");
    const PackageResult result =
        ServerPackageInstaller::installZip(zip, layout, kNoProgress, [] { return true; });
    NIBBLER_VERIFY(!result.ok);
    NIBBLER_VERIFY(result.cancelled);
    NIBBLER_VERIFY(!fs::exists(Paths::toFsPath(layout.root)));
}

// ---------------------------------------------------------------------
// Downloaded
// ---------------------------------------------------------------------

// Downloaded behind a redirect, checked against the release's size and
// SHA-256, and installed; the progress goes through every phase in order.
NIBBLER_TEST_CASE(downloadsChecksAndInstalls)
{
    TempDir dir("nibbler-pkgtest");
    NIBBLER_VERIFY(dir.isValid());
    PackageSpec spec;
    spec.exeSize = 300000;
    const std::string zip = makePackageZip(dir, spec);
    NIBBLER_VERIFY(!zip.empty());
    LoopbackHttpServer server(serving(zip));
    NIBBLER_VERIFY(server.isListening());
    const ServerReleaseInfo release = releaseFor(server, zip, "0.2.0");
    const ServerLayout layout(utf8(dir) + "/root");

    std::vector<PackageProgress> seen;
    const PackageResult result = ServerPackageInstaller::run(
        release, layout, [&seen](const PackageProgress& p) { seen.push_back(p); }, kNeverCancelled);
    NIBBLER_COMPARE(result.error, std::string());
    NIBBLER_VERIFY(result.ok);
    NIBBLER_COMPARE(result.version, std::string("0.2.0"));
    NIBBLER_COMPARE(fileText(layout.exe()), exeBytes(spec));

    NIBBLER_VERIFY(phasesInOrder(seen));
    for (Phase phase : { Phase::Downloading, Phase::Checking, Phase::Unpacking, Phase::Installing, Phase::Done }) {
        NIBBLER_DATA_ROW(std::to_string(static_cast<int>(phase)));
        NIBBLER_VERIFY(sawPhase(seen, phase));
    }
    // The download's bytes, up to the whole size.
    int64_t downloaded = 0;
    for (const PackageProgress& p : seen) {
        if (p.phase != Phase::Downloading)
            continue;
        NIBBLER_COMPARE(p.total, release.zipSize);
        NIBBLER_VERIFY(p.done >= downloaded);
        NIBBLER_VERIFY(p.bytesPerSecond >= 0);
        downloaded = p.done;
    }
    NIBBLER_COMPARE(downloaded, release.zipSize);
    // Asked for at the release's address, then where it led.
    NIBBLER_COMPARE(server.requestCount(), 2);
}

// A download whose SHA-256 is not the release's is not installed.
NIBBLER_TEST_CASE(refusesAChecksumMismatch)
{
    TempDir dir("nibbler-pkgtest");
    NIBBLER_VERIFY(dir.isValid());
    const std::string zip = makePackageZip(dir, PackageSpec());
    NIBBLER_VERIFY(!zip.empty());
    LoopbackHttpServer server(serving(zip));
    ServerReleaseInfo release = releaseFor(server, zip, "0.2.0");
    release.zipSha256 = std::string(64, '0');
    const ServerLayout layout(utf8(dir) + "/root");

    const PackageResult result = ServerPackageInstaller::run(release, layout, kNoProgress, kNeverCancelled);
    NIBBLER_VERIFY(!result.ok);
    NIBBLER_VERIFY(!result.cancelled);
    NIBBLER_VERIFY(result.error.find("SHA-256") != std::string::npos);
    NIBBLER_VERIFY(!fs::exists(Paths::toFsPath(layout.root)));
}

// The release's size, too, where the server sends something else whole.
NIBBLER_TEST_CASE(refusesASizeMismatch)
{
    TempDir dir("nibbler-pkgtest");
    NIBBLER_VERIFY(dir.isValid());
    const std::string zip = makePackageZip(dir, PackageSpec());
    NIBBLER_VERIFY(!zip.empty());
    LoopbackHttpServer server(serving(zip));
    ServerReleaseInfo release = releaseFor(server, zip, "0.2.0");
    release.zipSize += 1;
    release.zipSha256.clear();
    const ServerLayout layout(utf8(dir) + "/root");

    const PackageResult result = ServerPackageInstaller::run(release, layout, kNoProgress, kNeverCancelled);
    NIBBLER_VERIFY(!result.ok);
    NIBBLER_VERIFY(result.error.find("bytes") != std::string::npos);
    NIBBLER_VERIFY(!fs::exists(Paths::toFsPath(layout.root)));
}

// Without a digest in the release there is nothing to check it against;
// it installs.
NIBBLER_TEST_CASE(installsWithoutADigest)
{
    TempDir dir("nibbler-pkgtest");
    NIBBLER_VERIFY(dir.isValid());
    const std::string zip = makePackageZip(dir, PackageSpec());
    NIBBLER_VERIFY(!zip.empty());
    LoopbackHttpServer server(serving(zip));
    ServerReleaseInfo release = releaseFor(server, zip, "0.2.0");
    release.zipSha256.clear();
    const ServerLayout layout(utf8(dir) + "/root");
    const PackageResult result = ServerPackageInstaller::run(release, layout, kNoProgress, kNeverCancelled);
    NIBBLER_COMPARE(result.error, std::string());
    NIBBLER_VERIFY(result.ok);
}

NIBBLER_TEST_CASE(failedDownloadSaysWhy)
{
    TempDir dir("nibbler-pkgtest");
    NIBBLER_VERIFY(dir.isValid());
    LoopbackHttpServer server([](const LoopbackHttpServer::Request&) {
        LoopbackHttpServer::Reply reply;
        reply.status = 404;
        return reply;
    });
    ServerReleaseInfo release;
    release.version = "0.2.0";
    release.zipName = "Nibbler-0.2.0-win-arm64.zip";
    release.zipUrl = server.url("/download/x.zip");
    const ServerLayout layout(utf8(dir) + "/root");
    const PackageResult result = ServerPackageInstaller::run(release, layout, kNoProgress, kNeverCancelled);
    NIBBLER_VERIFY(!result.ok);
    NIBBLER_VERIFY(result.error.find("404") != std::string::npos);
    NIBBLER_VERIFY(!fs::exists(Paths::toFsPath(layout.root)));

    release.zipUrl.clear();
    NIBBLER_VERIFY(!ServerPackageInstaller::run(release, layout, kNoProgress, kNeverCancelled).ok);
}

// Cancelled part-way through the download: it stops, says so, and
// changes nothing.
NIBBLER_TEST_CASE(cancelDuringTheDownload)
{
    TempDir dir("nibbler-pkgtest");
    NIBBLER_VERIFY(dir.isValid());
    PackageSpec spec;
    spec.exeSize = kLargeExe;
    const std::string zip = makePackageZip(dir, spec);
    NIBBLER_VERIFY(!zip.empty());
    LoopbackHttpServer server(serving(zip, true));
    const ServerReleaseInfo release = releaseFor(server, zip, "0.2.0");
    const ServerLayout layout(utf8(dir) + "/root");

    std::atomic<bool> cancel { false };
    int64_t downloaded = 0;
    const PackageResult result = ServerPackageInstaller::run(
        release, layout,
        [&cancel, &downloaded](const PackageProgress& p) {
            if (p.phase == Phase::Downloading && p.done > 0) {
                downloaded = std::max(downloaded, p.done);
                cancel = true;
            }
        },
        [&cancel] { return cancel.load(); });
    NIBBLER_VERIFY(!result.ok);
    NIBBLER_VERIFY(result.cancelled);
    // It stopped part-way, not at the end.
    NIBBLER_VERIFY(downloaded > 0);
    NIBBLER_VERIFY(downloaded < release.zipSize);
    NIBBLER_VERIFY(!fs::exists(Paths::toFsPath(layout.root)));
}

// ---------------------------------------------------------------------
// The object, on its own thread
// ---------------------------------------------------------------------

// start() runs the job on a thread; progress and the result arrive on the
// main thread, the result once.
NIBBLER_TEST_CASE(installerReportsOnTheMainThread)
{
    TempDir dir("nibbler-pkgtest");
    NIBBLER_VERIFY(dir.isValid());
    PackageSpec spec;
    spec.exeSize = 200000;
    const std::string zip = makePackageZip(dir, spec);
    NIBBLER_VERIFY(!zip.empty());
    LoopbackHttpServer server(serving(zip));
    const ServerLayout layout(utf8(dir) + "/root");

    ServerPackageInstaller installer(releaseFor(server, zip, "0.2.0"), layout);
    int progressCount = 0;
    bool offMainThread = false;
    std::vector<PackageResult> results;
    Object receiver;
    installer.progress.connect(&receiver, [&](const PackageProgress&) {
        ++progressCount;
        offMainThread = offMainThread || !MainThread::isMainThread();
    });
    installer.finished.connect(&receiver, [&](const PackageResult& result) {
        offMainThread = offMainThread || !MainThread::isMainThread();
        results.push_back(result);
    });

    NIBBLER_VERIFY(!installer.isRunning());
    installer.start();
    NIBBLER_VERIFY(installer.isRunning());
    // A second start while it runs is nothing.
    installer.start();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(60);
    while (results.empty() && std::chrono::steady_clock::now() < deadline) {
        MainThread::drain();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    // Anything still queued is drained too: no second result follows.
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    MainThread::drain();

    NIBBLER_COMPARE(results.size(), size_t(1));
    NIBBLER_COMPARE(results.front().error, std::string());
    NIBBLER_VERIFY(results.front().ok);
    NIBBLER_VERIFY(progressCount > 0);
    NIBBLER_VERIFY(!offMainThread);
    NIBBLER_VERIFY(!installer.isRunning());
    NIBBLER_COMPARE(ServerInstallation::inspect(layout).version, std::string("0.2.0"));
}

// Destroyed while it downloads: the job is cancelled, the thread joined,
// and nothing is emitted afterwards.
NIBBLER_TEST_CASE(destroyingTheInstallerCancelsIt)
{
    TempDir dir("nibbler-pkgtest");
    NIBBLER_VERIFY(dir.isValid());
    PackageSpec spec;
    spec.exeSize = kLargeExe;
    const std::string zip = makePackageZip(dir, spec);
    NIBBLER_VERIFY(!zip.empty());
    LoopbackHttpServer server(serving(zip, true));
    const ServerLayout layout(utf8(dir) + "/root");

    bool finished = false;
    Object receiver;
    auto installer = std::make_unique<ServerPackageInstaller>(releaseFor(server, zip, "0.2.0"), layout);
    installer->finished.connect(&receiver, [&finished](const PackageResult&) { finished = true; });
    installer->start();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (server.requestCount() < 2 && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    NIBBLER_COMPARE(server.requestCount(), 2);

    const auto start = std::chrono::steady_clock::now();
    installer.reset();
    NIBBLER_VERIFY(std::chrono::steady_clock::now() - start < std::chrono::seconds(5));
    MainThread::drain();
    NIBBLER_VERIFY(!finished);
    NIBBLER_VERIFY(!Paths::isFile(layout.exe()));
}

// cancel() ends a running job, which then finishes as cancelled.
NIBBLER_TEST_CASE(cancelEndsTheJob)
{
    TempDir dir("nibbler-pkgtest");
    NIBBLER_VERIFY(dir.isValid());
    PackageSpec spec;
    spec.exeSize = kLargeExe;
    const std::string zip = makePackageZip(dir, spec);
    NIBBLER_VERIFY(!zip.empty());
    LoopbackHttpServer server(serving(zip, true));
    const ServerLayout layout(utf8(dir) + "/root");

    ServerPackageInstaller installer(releaseFor(server, zip, "0.2.0"), layout);
    std::vector<PackageResult> results;
    Object receiver;
    installer.progress.connect(&receiver, [&installer](const PackageProgress& p) {
        if (p.phase == Phase::Downloading && p.done > 0)
            installer.cancel();
    });
    installer.finished.connect(&receiver, [&results](const PackageResult& r) { results.push_back(r); });
    installer.start();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
    while (results.empty() && std::chrono::steady_clock::now() < deadline) {
        MainThread::drain();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    NIBBLER_COMPARE(results.size(), size_t(1));
    NIBBLER_VERIFY(results.front().cancelled);
    NIBBLER_VERIFY(!results.front().ok);
    NIBBLER_VERIFY(!fs::exists(Paths::toFsPath(layout.root)));
}
