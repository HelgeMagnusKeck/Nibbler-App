#define NIBBLER_TEST_SUITE "TestAppUpdater"
// Before anything that brings in windows.h: winsock2 has to come first.
#include "LoopbackHttpServer.h"

#include "NibblerTest.h"
#include "TempDir.h"

#include "app/AppUpdater.h"
#include "core/Machine.h"
#include "core/MainThread.h"
#include "core/utils/Paths.h"
#include "core/utils/Sha256.h"
#include "core/utils/StringUtils.h"
#include "core/utils/WideString.h"
#include "net/GitHubRelease.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

using namespace nibbler;
using nibbler::test::LoopbackHttpServer;
using nibbler::test::TempDir;
using State = AppUpdateStatus::State;

// The application's own update from its GitHub releases: the latest
// release read, a newer version offered and only a newer one, its
// installer downloaded, checked against the size and the SHA-256 the
// release gives, held, and started -- or refused. GitHub is a loopback
// server here, and the installer a stand-in that the tests start in its
// place (cmd.exe ending with a code, or ping running on): nothing comes
// from the internet and nothing is installed.

namespace {

// What the installer for this copy's processor ends with, and the other's.
const std::string kExe = std::string("-") + Machine::kArchitecture + ".exe";
const std::string kOtherExe = Machine::kX64 ? "-arm64.exe" : "-x64.exe";

// GitHub's answer for the application's latest release as it came on
// 2026-12-14, trimmed of the uploader's details; the digests are made up.
// Its installer is this processor's.
const std::string kLatestRelease = replaceAll(R"json({
  "url": "https://api.github.com/repos/HelgeMagnusKeck/Nibbler-App/releases/1",
  "html_url": "https://github.com/HelgeMagnusKeck/Nibbler-App/releases/tag/v0.1.0",
  "id": 1,
  "tag_name": "v0.1.0",
  "target_commitish": "master",
  "name": "Nibbler 0.1.0",
  "draft": false,
  "prerelease": false,
  "created_at": "2026-12-12T09:00:00Z",
  "published_at": "2026-12-12T09:10:00Z",
  "assets": [
    {
      "name": "Nibbler-0.1.0.0-arm64.exe",
      "content_type": "application/x-msdownload",
      "state": "uploaded",
      "size": 4710809,
      "digest": "sha256:c9c3a1b2c3d4e5f60718293a4b5c6d7e8f9011223344556677889900aabbccdd",
      "browser_download_url": "https://github.com/HelgeMagnusKeck/Nibbler-App/releases/download/v0.1.0/Nibbler-0.1.0.0-arm64.exe"
    },
    {
      "name": "SHA256SUMS",
      "content_type": "text/plain",
      "state": "uploaded",
      "size": 92,
      "digest": "sha256:00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff",
      "browser_download_url": "https://github.com/HelgeMagnusKeck/Nibbler-App/releases/download/v0.1.0/SHA256SUMS"
    }
  ],
  "body": "First release."
})json", "-arm64.exe", kExe);

std::string sha256Of(const std::string& data)
{
    Sha256 hash;
    hash.update(data.data(), data.size());
    return hash.finishHex();
}

std::string toUpper(std::string text)
{
    std::transform(text.begin(), text.end(), text.begin(),
                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    return text;
}

// `size` bytes standing for an installer.
std::string installerBytes(size_t size)
{
    std::string data(size, '\0');
    for (size_t i = 0; i < size; ++i)
        data[i] = static_cast<char>((i * 131 + 7) & 0xff);
    return data;
}

struct FakeAsset {
    std::string name;
    std::string url;
    long long size = 0;
    // "sha256:<hex>", or empty for none.
    std::string digest;
};

std::string releaseJson(const std::string& tag, const std::vector<FakeAsset>& assets,
                        const std::string& published = "2026-12-20T10:00:00Z")
{
    std::string json = "{\"tag_name\":\"" + tag + "\",\"name\":\"Nibbler " + tag
                       + "\",\"html_url\":\"https://github.com/HelgeMagnusKeck/Nibbler-App/releases/tag/"
                       + tag + "\",\"published_at\":\"" + published + "\",\"assets\":[";
    for (size_t i = 0; i < assets.size(); ++i) {
        const FakeAsset& a = assets[i];
        json += (i ? "," : "") + std::string("{\"name\":\"") + a.name + "\",\"size\":"
                + std::to_string(a.size) + ",\"browser_download_url\":\"" + a.url + "\"";
        if (!a.digest.empty())
            json += ",\"digest\":\"" + a.digest + "\"";
        json += "}";
    }
    return json + "]}";
}

// What the loopback GitHub serves: the latest release's JSON at /latest,
// the installer at /installer.exe, SHA256SUMS at /SHA256SUMS.
struct FakeGitHub {
    int latestStatus = 200;
    std::string latest;
    std::string installer;
    std::string sums;
    // The installer's body slow: this many bytes, then a pause.
    size_t chunkSize = 64 * 1024;
    int delayMs = 0;
};

LoopbackHttpServer::Handler serving(const std::shared_ptr<FakeGitHub>& github)
{
    return [github](const LoopbackHttpServer::Request& request) {
        LoopbackHttpServer::Reply reply;
        if (request.path == "/latest") {
            reply.status = github->latestStatus;
            reply.contentType = "application/json";
            reply.body = github->latest;
        } else if (request.path == "/installer.exe") {
            reply.body = github->installer;
            reply.chunkSize = github->chunkSize;
            reply.delayMs = github->delayMs;
        } else if (request.path == "/SHA256SUMS" && !github->sums.empty()) {
            reply.contentType = "text/plain";
            reply.body = github->sums;
        } else {
            reply.status = 404;
            reply.body = "Not Found";
        }
        return reply;
    };
}

// A newer release, 9.0.0, with `installer` as its installer: its size
// and digest as given, the real ones where left out ("x" for the digest);
// a SHA256SUMS asset beside it where `sums`.
std::string newerRelease(const LoopbackHttpServer& server, const std::string& installer,
                         long long size = -1, std::string digest = "x", bool sums = false)
{
    if (digest == "x")
        digest = "sha256:" + sha256Of(installer);
    std::vector<FakeAsset> assets = {
        { "Nibbler-9.0.0.0" + kExe, server.url("/installer.exe"),
          size >= 0 ? size : static_cast<long long>(installer.size()), digest },
    };
    if (sums)
        assets.push_back({ "SHA256SUMS", server.url("/SHA256SUMS"), 100, "" });
    return releaseJson("v9.0.0", assets);
}

std::wstring systemProgram(const wchar_t* name)
{
    wchar_t folder[MAX_PATH] = {};
    GetSystemDirectoryW(folder, MAX_PATH);
    return std::wstring(folder) + L"\\" + name;
}

// A process standing for the installer: `arguments` to cmd.exe.
HANDLE startStandIn(const std::wstring& arguments)
{
    std::wstring line = L"\"" + systemProgram(L"cmd.exe") + L"\" " + arguments;
    STARTUPINFOW startup = {};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION info = {};
    if (!CreateProcessW(nullptr, line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr,
                        nullptr, &startup, &info))
        return nullptr;
    CloseHandle(info.hThread);
    return info.hProcess;
}

// What the updater handed the launcher, from the worker thread.
struct Launched {
    std::mutex mutex;
    int calls = 0;
    std::string installer;
    std::string arguments;
    std::string content;
    // Whether the installer could be opened for writing while the
    // updater held it.
    bool writable = true;
};

std::string readFile(const std::string& path)
{
    std::ifstream in(Paths::toFsPath(path), std::ios::binary);
    std::ostringstream out;
    out << in.rdbuf();
    return out.str();
}

// A launcher that records what it was given and starts cmd.exe with
// `standIn` in the installer's place; a copy of the process handle for
// the test where `keep` is given.
AppUpdater::Launcher recordingLauncher(const std::shared_ptr<Launched>& launched, std::wstring standIn,
                                       HANDLE* keep = nullptr)
{
    return [launched, standIn, keep](const std::string& installer, const std::string& arguments) {
        std::lock_guard lock(launched->mutex);
        ++launched->calls;
        launched->installer = installer;
        launched->arguments = arguments;
        launched->content = readFile(installer);
        HANDLE writer = CreateFileW(Paths::toFsPath(installer).wstring().c_str(), GENERIC_WRITE,
                                    FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        launched->writable = writer != INVALID_HANDLE_VALUE;
        if (writer != INVALID_HANDLE_VALUE)
            CloseHandle(writer);
        AppUpdater::Launch launch;
        launch.process = startStandIn(standIn);
        if (keep && launch.process)
            DuplicateHandle(GetCurrentProcess(), launch.process, GetCurrentProcess(), keep, 0, FALSE,
                            DUPLICATE_SAME_ACCESS);
        if (!launch.process)
            launch.error = "the stand-in did not start";
        return launch;
    };
}

int launchCalls(const std::shared_ptr<Launched>& launched)
{
    std::lock_guard lock(launched->mutex);
    return launched->calls;
}

AppUpdater::Config configFor(const LoopbackHttpServer& server, const TempDir& dir,
                             const std::string& current = "0.1.0")
{
    AppUpdater::Config config;
    config.latestUrl = server.url("/latest");
    config.currentVersion = current;
    config.folder = dir.path() + "/update";
    // Never the real installer's start: a test that forgets its own
    // launcher sees it refused.
    config.launch = [](const std::string&, const std::string&) {
        AppUpdater::Launch launch;
        launch.error = "no launcher in this test";
        return launch;
    };
    return config;
}

// Drains the main thread until `done`, for at most `seconds`.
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

// Checks, and waits for the answer.
void checkAndWait(AppUpdater& updater)
{
    updater.check();
    waitFor([&updater] { return !updater.busy(); });
}

} // namespace

NIBBLER_INIT_TEST_CASE()
{
    MainThread::adopt();
}

// ---------------------------------------------------------------------
// The release
// ---------------------------------------------------------------------

NIBBLER_TEST_CASE(theReleaseIsReadAsGitHubGivesIt)
{
    std::string error = "stale";
    const std::optional<AppReleaseInfo> release = AppUpdate::parse(kLatestRelease, &error);
    NIBBLER_VERIFY(release.has_value());
    NIBBLER_COMPARE(error, std::string());
    NIBBLER_COMPARE(release->version, std::string("0.1.0"));
    NIBBLER_COMPARE(release->tag, std::string("v0.1.0"));
    NIBBLER_COMPARE(release->pageUrl,
                    std::string("https://github.com/HelgeMagnusKeck/Nibbler-App/releases/tag/v0.1.0"));
    NIBBLER_COMPARE(release->publishedAt, std::string("2026-12-12T09:10:00Z"));
    NIBBLER_COMPARE(release->installerName, "Nibbler-0.1.0.0" + kExe);
    NIBBLER_COMPARE(release->installerUrl,
                    "https://github.com/HelgeMagnusKeck/Nibbler-App/releases/download/v0.1.0/Nibbler-0.1.0.0"
                        + kExe);
    NIBBLER_COMPARE(release->installerSize, int64_t(4710809));
    NIBBLER_COMPARE(release->installerSha256,
                    std::string("c9c3a1b2c3d4e5f60718293a4b5c6d7e8f9011223344556677889900aabbccdd"));
    NIBBLER_COMPARE(release->sumsUrl,
                    std::string("https://github.com/HelgeMagnusKeck/Nibbler-App/releases/download/v0.1.0/"
                                "SHA256SUMS"));
}

NIBBLER_TEST_CASE(anInstallerWithoutADigestLeavesItToTheSums)
{
    const std::string json = replaceAll(
        kLatestRelease,
        "\"digest\": \"sha256:c9c3a1b2c3d4e5f60718293a4b5c6d7e8f9011223344556677889900aabbccdd\",", "");
    const std::optional<AppReleaseInfo> release = AppUpdate::parse(json, nullptr);
    NIBBLER_VERIFY(release.has_value());
    NIBBLER_COMPARE(release->installerSha256, std::string());
    NIBBLER_VERIFY(!release->sumsUrl.empty());
}

// A release with an installer for each processor: this copy takes its own,
// wherever it stands among them.
NIBBLER_TEST_CASE(eachProcessorTakesItsOwnInstaller)
{
    const FakeAsset mine { "Nibbler-9.0.0.0" + kExe, "https://example.invalid/mine", 10, "" };
    const FakeAsset other { "Nibbler-9.0.0.0" + kOtherExe, "https://example.invalid/other", 20, "" };
    const FakeAsset sums { "SHA256SUMS", "https://example.invalid/sums", 30, "" };
    for (const std::vector<FakeAsset>& assets :
         { std::vector<FakeAsset> { mine, other, sums }, std::vector<FakeAsset> { other, sums, mine } }) {
        const std::optional<AppReleaseInfo> release = AppUpdate::parse(releaseJson("v9.0.0", assets), nullptr);
        NIBBLER_VERIFY(release.has_value());
        NIBBLER_COMPARE(release->installerName, mine.name);
        NIBBLER_COMPARE(release->installerUrl, mine.url);
        NIBBLER_COMPARE(release->installerSize, int64_t(10));
        NIBBLER_COMPARE(release->sumsUrl, sums.url);
    }
}

NIBBLER_TEST_CASE(aReleaseWithoutTheInstallerIsRefused)
{
    // The server's package, or an installer for another processor: no
    // installer for this one.
    for (const std::string& name :
         { std::string("Nibbler-0.1.0") + Machine::kPackageSuffix, "Nibbler-0.1.0.0" + kOtherExe }) {
        NIBBLER_DATA_ROW(name);
        const std::string json = releaseJson("v0.1.0", { { name, "https://example.invalid/a", 10, "" } });
        std::string error;
        NIBBLER_VERIFY(!AppUpdate::parse(json, &error).has_value());
        NIBBLER_COMPARE(error, std::string(Machine::kX64 ? "Release v0.1.0 has no installer for Windows on x64 "
                                                           "(Nibbler-0.1.0-x64.exe)."
                                                         : "Release v0.1.0 has no installer for Windows on Arm "
                                                           "(Nibbler-0.1.0-arm64.exe)."));
    }
    // Named right, but without an address to download it from.
    std::string error;
    const std::string json = releaseJson("v0.1.0", { { "Nibbler-0.1.0.0" + kExe, "", 10, "" } });
    NIBBLER_VERIFY(!AppUpdate::parse(json, &error).has_value());
    NIBBLER_VERIFY(error.find("has no installer") != std::string::npos);
}

NIBBLER_TEST_CASE(whatIsNotAReleaseIsRefused)
{
    std::string error;
    NIBBLER_VERIFY(!AppUpdate::parse("<html>rate limited</html>", &error).has_value());
    NIBBLER_COMPARE(error, std::string("GitHub's answer is not a release (not JSON)."));
    NIBBLER_VERIFY(!AppUpdate::parse("{\"tag_name\": \"v0.1.0\", \"assets\": [", &error).has_value());
    NIBBLER_COMPARE(error, std::string("GitHub's answer is not a release (not JSON)."));
    NIBBLER_VERIFY(!AppUpdate::parse("{\"name\": \"x\"}", &error).has_value());
    NIBBLER_COMPARE(error, std::string("GitHub's answer is not a release (it has no tag)."));
}

NIBBLER_TEST_CASE(onlyThisProcessorsInstallerIsTaken)
{
    struct Row {
        std::string name;
        bool taken;
    };
    for (const Row& row : {
             Row { "Nibbler-0.1.0.0-arm64.exe", !Machine::kX64 },
             Row { "nibbler-0.2.0-ARM64.EXE", !Machine::kX64 },
             Row { "Nibbler-0.1.0.0-x64.exe", Machine::kX64 },
             Row { "nibbler-0.2.0-X64.EXE", Machine::kX64 },
             Row { "Nibbler-0.1.2-win-arm64.zip", false },
             Row { "Nibbler-0.1.2-win-x64.zip", false },
             Row { "Nibbler-" + kExe, false },
             Row { "Other-0.1.0" + kExe, false },
             Row { "Nibbler-0.1/../x" + kExe, false },
             Row { "Nibbler-0.1:x" + kExe, false },
             Row { "SHA256SUMS", false },
         }) {
        NIBBLER_DATA_ROW(row.name);
        NIBBLER_COMPARE(AppUpdate::isInstallerName(row.name), row.taken);
    }
}

NIBBLER_TEST_CASE(onlyAStrictlyNewerVersionIsOffered)
{
    struct Row {
        const char* release;
        const char* current;
        bool newer;
    };
    for (const Row& row : {
             Row { "0.1.1", "0.1.0", true },
             Row { "0.1.0", "0.1.0", false },
             Row { "v0.1.0", "0.1.0", false },
             Row { "0.1.0.0", "0.1.0", false },
             Row { "0.1.0", "0.1.0.0", false },
             Row { "0.0.9", "0.1.0", false },
             Row { "v0.2.0", "0.1.0", true },
             Row { "0.1.0.1", "0.1.0", true },
             Row { "0.10.0", "0.9.0", true },
             Row { "1.0", "0.99.99", true },
             Row { "0.9.9", "0.10.0", false },
         }) {
        NIBBLER_DATA_ROW(std::string(row.release) + " over " + row.current);
        NIBBLER_COMPARE(AppUpdate::isNewer(row.release, row.current), row.newer);
    }
}

NIBBLER_TEST_CASE(theSumsNameTheInstaller)
{
    const std::string hex(64, 'a');
    const std::string other(64, 'b');
    const std::string name = "Nibbler-9.0.0.0" + kExe;
    struct Row {
        const char* what;
        std::string sums;
        std::string expected;
    };
    for (const Row& row : {
             Row { "two spaces", hex + "  " + name + "\n", hex },
             Row { "binary mark", hex + " *" + name + "\n", hex },
             Row { "CRLF, among others", other + "  Other.zip\r\n" + hex + "  " + name + "\r\n", hex },
             Row { "upper-case hex", toUpper(hex) + "  " + name, hex },
             Row { "name in another case", hex + "  " + toUpper(name), hex },
             Row { "not listed", other + "  Other.zip\n", "" },
             Row { "short hash", std::string(63, 'a') + "  " + name, "" },
             Row { "not hex", std::string(64, 'g') + "  " + name, "" },
             Row { "empty", "", "" },
         }) {
        NIBBLER_DATA_ROW(row.what);
        NIBBLER_COMPARE(GitHubRelease::sha256FromSums(row.sums, name), row.expected);
    }
}

// ---------------------------------------------------------------------
// The installer's start, and its end
// ---------------------------------------------------------------------

NIBBLER_TEST_CASE(theInstallerRunsSilentAndStartsTheNewVersion)
{
    NIBBLER_COMPARE(AppUpdate::installerArguments("C:/Temp/nibbler-update/setup.log"),
                    std::string("/VERYSILENT /SUPPRESSMSGBOXES /NORESTART /CLOSEAPPLICATIONS "
                                "/NORESTARTAPPLICATIONS /RESTARTAPP=1 "
                                "/LOG=\"C:\\Temp\\nibbler-update\\setup.log\""));
}

NIBBLER_TEST_CASE(theInstallerScriptStartsTheNewVersionAsTheUpdateAsks)
{
    // setup.iss and the update agree: /RESTARTAPP=1 has the installer
    // start Nibbler.exe with --updated, as the user who clicked Update,
    // and not as a postinstall entry, which a silent setup would leave
    // out (skipifsilent). The Restart Manager closes what holds the files
    // the installer puts in place, which the server does not.
    const std::string script = readFile(NIBBLER_SOURCE_DIR "/publish/Windows/setup.iss");
    NIBBLER_VERIFY(!script.empty());
    NIBBLER_VERIFY(script.find("\nCloseApplications=yes") != std::string::npos);
    NIBBLER_VERIFY(script.find("Parameters: \"" + fromWide(AppUpdate::kUpdatedArgument) + "\"")
                   != std::string::npos);
    NIBBLER_VERIFY(script.find("Flags: nowait runasoriginaluser; Check: RestartAppRequested")
                   != std::string::npos);
    NIBBLER_VERIFY(script.find("ExpandConstant('{param:RESTARTAPP|0}') = '1'") != std::string::npos);
    NIBBLER_VERIFY(AppUpdate::installerArguments("x").find("/RESTARTAPP=1") != std::string::npos);
    // Nothing that would close or remove the server: no [InstallDelete],
    // no CloseApplicationsFilter widened to it.
    NIBBLER_VERIFY(toLower(script).find("[installdelete]") == std::string::npos);
    NIBBLER_VERIFY(script.find("CloseApplicationsFilter") == std::string::npos);
}

// Each architecture's setup goes by the name its own copies look for, and
// installs on its own Windows only: x64os, as x64compatible would take
// Windows on Arm too. The build scripts say which it is.
NIBBLER_TEST_CASE(theInstallerIsForOneProcessor)
{
    const std::string script = readFile(NIBBLER_SOURCE_DIR "/publish/Windows/setup.iss");
    NIBBLER_VERIFY(script.find("\nOutputBaseFilename=Nibbler-{#MyAppVer}-{#Arch}") != std::string::npos);
    NIBBLER_VERIFY(script.find("#define Arch \"arm64\"") != std::string::npos);
    NIBBLER_VERIFY(script.find("#define ArchAllowed \"arm64\"") != std::string::npos);
    NIBBLER_VERIFY(script.find("#define ArchAllowed \"x64os\"") != std::string::npos);
    NIBBLER_VERIFY(script.find("#define ArchAllowed \"x64compatible\"") == std::string::npos);
    NIBBLER_VERIFY(script.find("\nArchitecturesAllowed={#ArchAllowed}") != std::string::npos);
    NIBBLER_VERIFY(script.find("\nArchitecturesInstallIn64BitMode={#ArchAllowed}") != std::string::npos);
    const std::string build = readFile(NIBBLER_SOURCE_DIR "/publish/Windows/nibbler-windows-common.cmd");
    NIBBLER_VERIFY(build.find("/DArch=%ARCH%") != std::string::npos);
    // The names it gives them are the ones Machine.h has.
    NIBBLER_VERIFY(build.find(std::string("set \"ARCH=") + Machine::kArchitecture + "\"") != std::string::npos);
}

NIBBLER_TEST_CASE(whatTheInstallersEndSays)
{
    const std::string log = "C:/Temp/nibbler-update/setup.log";
    // Windows' prompt declined, or the setup cancelled: nothing changed.
    for (const unsigned long code : { 1ul, 2ul, 5ul, 1223ul }) {
        NIBBLER_DATA_ROW(std::to_string(code));
        NIBBLER_COMPARE(AppUpdate::installerEndedText(code, log),
                        std::string("The update was cancelled; Nibbler was not changed."));
    }
    NIBBLER_COMPARE(AppUpdate::installerEndedText(3, log),
                    std::string("The installer stopped with code 3; its log is "
                                "C:\\Temp\\nibbler-update\\setup.log."));
    // Through, but this copy was not closed: the user starts the new one.
    NIBBLER_VERIFY(AppUpdate::installerEndedText(0, log).find("start Nibbler again") != std::string::npos);
}

NIBBLER_TEST_CASE(theUpdatedArgumentIsFound)
{
    NIBBLER_VERIFY(AppUpdate::startedByUpdate(L"\"C:\\Program Files\\Nibbler\\Nibbler.exe\" --updated"));
    NIBBLER_VERIFY(AppUpdate::startedByUpdate(L"Nibbler.exe --UPDATED"));
    NIBBLER_VERIFY(!AppUpdate::startedByUpdate(L"\"C:\\Program Files\\Nibbler\\Nibbler.exe\""));
    // The program's own path is not an argument.
    NIBBLER_VERIFY(!AppUpdate::startedByUpdate(L"\"C:\\x\\--updated\" --other"));
    NIBBLER_VERIFY(!AppUpdate::startedByUpdate(L"Nibbler.exe --updatedd"));
    NIBBLER_VERIFY(!AppUpdate::startedByUpdate(L""));
}

NIBBLER_TEST_CASE(theLauncherStartsAHeldInstaller)
{
    // The updater holds the installer open against writes while it
    // starts it: the real launcher starts it all the same. A copy of
    // cmd.exe stands for the installer.
    TempDir dir("nibbler-appupdate");
    NIBBLER_VERIFY(dir.isValid());
    const std::string copy = dir.path() + "/Nibbler-9.0.0.0" + kExe;
    std::error_code error;
    std::filesystem::copy_file(systemProgram(L"cmd.exe"), Paths::toFsPath(copy), error);
    NIBBLER_VERIFY(!error);
    HANDLE hold = CreateFileW(Paths::toFsPath(copy).wstring().c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    NIBBLER_VERIFY(hold != INVALID_HANDLE_VALUE);

    const AppUpdater::Launch launch = AppUpdater::launchInstaller(copy, "/c exit 7");
    CloseHandle(hold);
    NIBBLER_COMPARE(launch.error, std::string());
    NIBBLER_VERIFY(!launch.cancelled);
    NIBBLER_VERIFY(launch.process != nullptr);
    NIBBLER_COMPARE(WaitForSingleObject(static_cast<HANDLE>(launch.process), 20000), DWORD(WAIT_OBJECT_0));
    DWORD code = 0;
    GetExitCodeProcess(static_cast<HANDLE>(launch.process), &code);
    CloseHandle(static_cast<HANDLE>(launch.process));
    NIBBLER_COMPARE(code, DWORD(7));

    // One that is not there: why, in words, and no process.
    const AppUpdater::Launch missing = AppUpdater::launchInstaller(dir.path() + "/missing.exe", "");
    NIBBLER_VERIFY(missing.process == nullptr);
    NIBBLER_VERIFY(!missing.cancelled);
    NIBBLER_VERIFY(!missing.error.empty());
}

// ---------------------------------------------------------------------
// The check
// ---------------------------------------------------------------------

NIBBLER_TEST_CASE(aCheckSaysUpToDateOrAvailable)
{
    TempDir dir("nibbler-appupdate");
    auto github = std::make_shared<FakeGitHub>();
    LoopbackHttpServer server(serving(github));
    github->latest = releaseJson("v0.2.0", { { "Nibbler-0.2.0.0" + kExe, server.url("/installer.exe"), 10,
                                               "sha256:" + std::string(64, 'a') } });
    struct Row {
        const char* current;
        State state;
    };
    for (const Row& row : {
             Row { "0.1.0", State::Available },
             Row { "0.2.0", State::UpToDate },
             Row { "0.2.0.0", State::UpToDate },
             Row { "0.3.0", State::UpToDate },
         }) {
        NIBBLER_DATA_ROW(row.current);
        AppUpdater updater(configFor(server, dir, row.current));
        NIBBLER_COMPARE(updater.status().state, State::Idle);
        std::vector<State> seen;
        Object receiver;
        updater.changed.connect(&receiver, [&] { seen.push_back(updater.status().state); });
        checkAndWait(updater);
        NIBBLER_COMPARE(updater.status().state, row.state);
        NIBBLER_VERIFY(updater.status().release.has_value());
        NIBBLER_COMPARE(updater.status().release->version, std::string("0.2.0"));
        NIBBLER_COMPARE(updater.status().message, std::string());
        NIBBLER_COMPARE(seen, (std::vector<State> { State::Checking, row.state }));
    }
    const std::vector<LoopbackHttpServer::Request> requests = server.requests();
    NIBBLER_COMPARE(requests.back().path, std::string("/latest"));
    NIBBLER_COMPARE(requests.back().header("accept"), std::string("application/vnd.github+json"));
}

NIBBLER_TEST_CASE(aFailedCheckSaysWhy)
{
    TempDir dir("nibbler-appupdate");
    auto github = std::make_shared<FakeGitHub>();
    LoopbackHttpServer server(serving(github));
    struct Row {
        const char* what;
        int status;
        std::string body;
        std::string message;
    };
    for (const Row& row : {
             Row { "no release yet", 404, "{\"message\":\"Not Found\"}",
                   "No release of Nibbler has been published yet." },
             Row { "server error", 500, "oops", "GitHub answered 500." },
             Row { "not JSON", 200, "<html>", "GitHub's answer is not a release (not JSON)." },
             Row { "no installer", 200,
                   releaseJson("v0.2.0", { { "Nibbler-0.2.0-win-arm64.zip", server.url("/x.zip"), 10, "" } }),
                   std::string("Release v0.2.0 has no installer for ") + Machine::kSystem + " (Nibbler-0.2.0" + kExe
                       + ")." },
         }) {
        NIBBLER_DATA_ROW(row.what);
        github->latestStatus = row.status;
        github->latest = row.body;
        AppUpdater updater(configFor(server, dir));
        checkAndWait(updater);
        NIBBLER_COMPARE(updater.status().state, State::CheckFailed);
        NIBBLER_COMPARE(updater.status().message, row.message);
        NIBBLER_VERIFY(!updater.status().release.has_value());
        // Nothing to update to.
        updater.update();
        NIBBLER_COMPARE(updater.status().state, State::CheckFailed);
    }
}

NIBBLER_TEST_CASE(aSecondCheckWhileOneRunsIsNothing)
{
    TempDir dir("nibbler-appupdate");
    LoopbackHttpServer server([](const LoopbackHttpServer::Request&) {
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        LoopbackHttpServer::Reply reply;
        reply.status = 404;
        return reply;
    });
    AppUpdater updater(configFor(server, dir));
    updater.check();
    NIBBLER_VERIFY(updater.busy());
    updater.check();
    updater.update();
    NIBBLER_COMPARE(updater.status().state, State::Checking);
    NIBBLER_VERIFY(waitFor([&updater] { return !updater.busy(); }));
    NIBBLER_COMPARE(server.requestCount(), 1);
}

// ---------------------------------------------------------------------
// The update
// ---------------------------------------------------------------------

NIBBLER_TEST_CASE(anUpdateDownloadsChecksHoldsAndStartsTheInstaller)
{
    TempDir dir("nibbler-appupdate");
    auto github = std::make_shared<FakeGitHub>();
    LoopbackHttpServer server(serving(github));
    github->installer = installerBytes(300 * 1024);
    github->latest = newerRelease(server, github->installer);

    auto launched = std::make_shared<Launched>();
    AppUpdater::Config config = configFor(server, dir);
    // The installer ends with 2, as Inno Setup does when it is cancelled
    // before it installs anything.
    config.launch = recordingLauncher(launched, L"/c exit 2");
    // Something from an earlier update, which goes first.
    NIBBLER_VERIFY(Paths::makePath(config.folder));
    std::ofstream(Paths::toFsPath(config.folder + "/Nibbler-0.0.1.0" + kExe)) << "old";
    AppUpdater updater(config);
    checkAndWait(updater);
    NIBBLER_COMPARE(updater.status().state, State::Available);

    std::vector<State> seen;
    int64_t lastDone = 0;
    Object receiver;
    updater.changed.connect(&receiver, [&] {
        if (seen.empty() || seen.back() != updater.status().state)
            seen.push_back(updater.status().state);
        lastDone = std::max(lastDone, updater.status().done);
    });
    updater.update();
    NIBBLER_COMPARE(updater.status().state, State::Downloading);
    NIBBLER_COMPARE(updater.status().total, int64_t(300 * 1024));
    NIBBLER_VERIFY(waitFor([&] { return !updater.busy(); }));

    NIBBLER_COMPARE(launchCalls(launched), 1);
    {
        std::lock_guard lock(launched->mutex);
        NIBBLER_COMPARE(launched->installer, config.folder + "/Nibbler-9.0.0.0" + kExe);
        NIBBLER_COMPARE(launched->arguments, AppUpdate::installerArguments(config.folder + "/setup.log"));
        NIBBLER_VERIFY(launched->content == github->installer);
        // Held against changes while it was started.
        NIBBLER_VERIFY(!launched->writable);
    }
    NIBBLER_COMPARE(seen, (std::vector<State> { State::Downloading, State::Installing, State::Available }));
    NIBBLER_COMPARE(lastDone, int64_t(300 * 1024));
    NIBBLER_COMPARE(updater.status().message, std::string("The update was cancelled; Nibbler was not changed."));
    NIBBLER_VERIFY(!Paths::isFile(config.folder + "/Nibbler-0.0.1.0" + kExe));
    // It can be tried again.
    NIBBLER_COMPARE(updater.status().state, State::Available);
}

NIBBLER_TEST_CASE(anInstallerThatFailsSaysWhereItsLogIs)
{
    TempDir dir("nibbler-appupdate");
    auto github = std::make_shared<FakeGitHub>();
    LoopbackHttpServer server(serving(github));
    github->installer = installerBytes(4096);
    github->latest = newerRelease(server, github->installer);
    auto launched = std::make_shared<Launched>();
    AppUpdater::Config config = configFor(server, dir);
    config.launch = recordingLauncher(launched, L"/c exit 3");
    AppUpdater updater(config);
    checkAndWait(updater);
    updater.update();
    NIBBLER_VERIFY(waitFor([&] { return !updater.busy(); }));
    NIBBLER_COMPARE(updater.status().state, State::Available);
    NIBBLER_COMPARE(updater.status().message, AppUpdate::installerEndedText(3, updater.logPath()));
    NIBBLER_VERIFY(updater.status().message.find(Paths::toNative(config.folder + "/setup.log"))
                   != std::string::npos);
}

NIBBLER_TEST_CASE(aDownloadThatFailsItsCheckIsNotRun)
{
    TempDir dir("nibbler-appupdate");
    auto github = std::make_shared<FakeGitHub>();
    LoopbackHttpServer server(serving(github));
    github->installer = installerBytes(64 * 1024);
    struct Row {
        const char* what;
        long long size;
        std::string digest;
        std::string message;
    };
    for (const Row& row : {
             Row { "size", 64 * 1024 + 1, "x",
                   "The download has 65536 bytes, and the release says 65537. Nothing was changed; try again." },
             Row { "digest", -1, "sha256:" + sha256Of("something else"),
                   "The download is not the file the release names: its SHA-256 differs. Nothing was "
                   "changed; try again." },
         }) {
        NIBBLER_DATA_ROW(row.what);
        github->latest = newerRelease(server, github->installer, row.size, row.digest);
        auto launched = std::make_shared<Launched>();
        AppUpdater::Config config = configFor(server, dir);
        config.launch = recordingLauncher(launched, L"/c exit 0");
        AppUpdater updater(config);
        checkAndWait(updater);
        NIBBLER_COMPARE(updater.status().state, State::Available);
        updater.update();
        NIBBLER_VERIFY(waitFor([&] { return !updater.busy(); }));
        NIBBLER_COMPARE(launchCalls(launched), 0);
        NIBBLER_COMPARE(updater.status().state, State::Available);
        NIBBLER_COMPARE(updater.status().message, row.message);
        // Not left about to be run by hand.
        NIBBLER_VERIFY(!Paths::isFile(config.folder + "/Nibbler-9.0.0.0" + kExe));
    }
}

NIBBLER_TEST_CASE(theSumsStandInForAMissingDigest)
{
    TempDir dir("nibbler-appupdate");
    auto github = std::make_shared<FakeGitHub>();
    LoopbackHttpServer server(serving(github));
    github->installer = installerBytes(32 * 1024);
    const std::string name = "Nibbler-9.0.0.0" + kExe;
    const std::string refused = "Release v9.0.0 gives no SHA-256 for " + name + ", so it was not downloaded.";
    struct Row {
        const char* what;
        bool sumsAsset;
        std::string sums;
        int launches;
        std::string message;
    };
    for (const Row& row : {
             Row { "listed", true,
                   std::string(64, 'b') + "  Other.zip\n" + sha256Of(github->installer) + "  " + name + "\n", 1,
                   "The update was cancelled; Nibbler was not changed." },
             Row { "listed wrong", true, sha256Of("other") + "  " + name + "\n", 0,
                   "The download is not the file the release names: its SHA-256 differs. Nothing was "
                   "changed; try again." },
             Row { "not listed", true, std::string(64, 'b') + "  Other.zip\n", 0, refused },
             Row { "no sums file served", true, "", 0, refused },
             Row { "no sums asset", false, "", 0, refused },
         }) {
        NIBBLER_DATA_ROW(row.what);
        github->sums = row.sums;
        github->latest = newerRelease(server, github->installer, -1, "", row.sumsAsset);
        auto launched = std::make_shared<Launched>();
        AppUpdater::Config config = configFor(server, dir);
        config.launch = recordingLauncher(launched, L"/c exit 2");
        AppUpdater updater(config);
        checkAndWait(updater);
        NIBBLER_COMPARE(updater.status().state, State::Available);
        NIBBLER_COMPARE(updater.status().release->installerSha256, std::string());
        updater.update();
        NIBBLER_VERIFY(waitFor([&] { return !updater.busy(); }));
        NIBBLER_COMPARE(launchCalls(launched), row.launches);
        NIBBLER_COMPARE(updater.status().message, row.message);
    }
}

NIBBLER_TEST_CASE(cancelEndsTheDownload)
{
    TempDir dir("nibbler-appupdate");
    auto github = std::make_shared<FakeGitHub>();
    LoopbackHttpServer server(serving(github));
    github->installer = installerBytes(2 * 1024 * 1024);
    github->chunkSize = 8 * 1024;
    github->delayMs = 10;
    github->latest = newerRelease(server, github->installer);
    auto launched = std::make_shared<Launched>();
    AppUpdater::Config config = configFor(server, dir);
    config.launch = recordingLauncher(launched, L"/c exit 0");
    AppUpdater updater(config);
    checkAndWait(updater);

    Object receiver;
    updater.changed.connect(&receiver, [&updater] {
        if (updater.status().state == State::Downloading && updater.status().done > 0)
            updater.cancel();
    });
    const auto start = std::chrono::steady_clock::now();
    updater.update();
    NIBBLER_VERIFY(waitFor([&] { return !updater.busy(); }));
    // Long before the slow download could have ended.
    NIBBLER_VERIFY(std::chrono::steady_clock::now() - start < std::chrono::seconds(10));
    NIBBLER_COMPARE(launchCalls(launched), 0);
    NIBBLER_COMPARE(updater.status().state, State::Available);
    NIBBLER_COMPARE(updater.status().message, std::string("The download was cancelled; Nibbler was not changed."));
    NIBBLER_VERIFY(!Paths::isFile(config.folder + "/Nibbler-9.0.0.0" + kExe));
}

NIBBLER_TEST_CASE(destroyedWhileItDownloadsItLetsGoAtOnce)
{
    TempDir dir("nibbler-appupdate");
    auto github = std::make_shared<FakeGitHub>();
    LoopbackHttpServer server(serving(github));
    github->installer = installerBytes(4 * 1024 * 1024);
    github->chunkSize = 8 * 1024;
    github->delayMs = 20;
    github->latest = newerRelease(server, github->installer);
    auto launched = std::make_shared<Launched>();
    AppUpdater::Config config = configFor(server, dir);
    config.launch = recordingLauncher(launched, L"/c exit 0");
    auto updater = std::make_unique<AppUpdater>(config);
    checkAndWait(*updater);
    updater->update();
    NIBBLER_VERIFY(waitFor([&server] { return server.requestCount() >= 2; }, 10));
    std::this_thread::sleep_for(std::chrono::milliseconds(100));

    const auto start = std::chrono::steady_clock::now();
    updater.reset();
    NIBBLER_VERIFY(std::chrono::steady_clock::now() - start < std::chrono::seconds(5));
    MainThread::drain();
    NIBBLER_COMPARE(launchCalls(launched), 0);
}

NIBBLER_TEST_CASE(destroyedWhileTheInstallerRunsItLetsGoAndTheInstallerGoesOn)
{
    // As when the installer closes the application: the application ends
    // at once, and the installer is not taken with it.
    TempDir dir("nibbler-appupdate");
    auto github = std::make_shared<FakeGitHub>();
    LoopbackHttpServer server(serving(github));
    github->installer = installerBytes(4096);
    github->latest = newerRelease(server, github->installer);
    auto launched = std::make_shared<Launched>();
    HANDLE installer = nullptr;
    AppUpdater::Config config = configFor(server, dir);
    config.launch = recordingLauncher(launched, L"/c ping -n 30 127.0.0.1 >nul", &installer);
    auto updater = std::make_unique<AppUpdater>(config);
    checkAndWait(*updater);
    updater->update();
    NIBBLER_VERIFY(waitFor([&] { return updater->status().state == State::Installing; }));
    NIBBLER_VERIFY(updater->busy());
    NIBBLER_VERIFY(installer != nullptr);

    const auto start = std::chrono::steady_clock::now();
    updater.reset();
    NIBBLER_VERIFY(std::chrono::steady_clock::now() - start < std::chrono::seconds(5));
    MainThread::drain();
    NIBBLER_COMPARE(WaitForSingleObject(installer, 0), DWORD(WAIT_TIMEOUT));
    TerminateProcess(installer, 0);
    WaitForSingleObject(installer, 5000);
    CloseHandle(installer);
}

NIBBLER_TEST_CASE(anInstallerThatDoesNotStartSaysWhy)
{
    TempDir dir("nibbler-appupdate");
    auto github = std::make_shared<FakeGitHub>();
    LoopbackHttpServer server(serving(github));
    github->installer = installerBytes(4096);
    github->latest = newerRelease(server, github->installer);
    struct Row {
        const char* what;
        bool cancelled;
        std::string error;
        std::string message;
    };
    for (const Row& row : {
             Row { "declined", true, "", "The update was cancelled; Nibbler was not changed." },
             Row { "failed", false, "Access is denied", "The installer could not be started: Access is denied." },
         }) {
        NIBBLER_DATA_ROW(row.what);
        AppUpdater::Config config = configFor(server, dir);
        AppUpdater::Launch launch;
        launch.cancelled = row.cancelled;
        launch.error = row.error;
        config.launch = [launch](const std::string&, const std::string&) { return launch; };
        AppUpdater updater(config);
        checkAndWait(updater);
        updater.update();
        NIBBLER_VERIFY(waitFor([&] { return !updater.busy(); }));
        NIBBLER_COMPARE(updater.status().state, State::Available);
        NIBBLER_COMPARE(updater.status().message, row.message);
    }
}

NIBBLER_TEST_CASE(itsFolderIsItsOwnInTheTemporaryFolder)
{
    AppUpdater updater;
    std::error_code error;
    const std::filesystem::path temp = std::filesystem::temp_directory_path(error);
    NIBBLER_COMPARE(updater.folder(), Paths::fromFsPath(temp / "nibbler-update"));
    NIBBLER_COMPARE(updater.logPath(), updater.folder() + "/setup.log");
    NIBBLER_COMPARE(updater.currentVersion(), std::string(APP_VERSION));
    NIBBLER_COMPARE(updater.status().state, State::Idle);
    NIBBLER_VERIFY(!updater.busy());
}
