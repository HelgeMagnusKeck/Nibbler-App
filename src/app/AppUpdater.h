#pragma once

// The application's own update, from its GitHub releases: the latest
// release asked for, its installer downloaded and checked, and started --
// which closes this copy and starts the new one -- while the server runs
// on.

#include "core/Object.h"
#include "core/Signal.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <thread>

namespace nibbler {

namespace GitHubRelease {
struct Release;
}

// A release of the application, and the one file of it the update runs:
// the installer for this copy's processor.
struct AppReleaseInfo {
    // "0.2.0", the tag without its "v"; "v0.2.0".
    std::string version;
    std::string tag;
    // The release's page on GitHub, for its notes.
    std::string pageUrl;
    // "2026-12-20T10:00:00Z"; empty where GitHub did not say.
    std::string publishedAt;
    // "Nibbler-0.2.0.0-arm64.exe" (or -x64.exe), where to download it, and
    // its size.
    std::string installerName;
    std::string installerUrl;
    int64_t installerSize = 0;
    // Its SHA-256 from the asset's digest; empty where GitHub gave none,
    // when the release's SHA256SUMS (sumsUrl) has to say it.
    std::string installerSha256;
    std::string sumsUrl;
};

namespace AppUpdate {

inline constexpr const char* kLatestUrl =
    "https://api.github.com/repos/HelgeMagnusKeck/Nibbler-App/releases/latest";
inline constexpr const char* kRepositoryUrl = "https://github.com/HelgeMagnusKeck/Nibbler-App";
inline constexpr const char* kReleasesUrl = "https://github.com/HelgeMagnusKeck/Nibbler-App/releases";

// The argument the installer starts the new version with, after an
// update the application asked for (publish/Windows/setup.iss): its window
// comes up, so what was clicked is seen through.
inline constexpr const wchar_t* kUpdatedArgument = L"--updated";

// A release from the API's JSON, or from what GitHubRelease made of it.
// Nothing, and `error` in words, where it is none or has no installer
// for this copy's processor.
std::optional<AppReleaseInfo> parse(const std::string& json, std::string* error);
std::optional<AppReleaseInfo> fromRelease(const GitHubRelease::Release& release, std::string* error);

// "Nibbler-<anything>-arm64.exe", any case, a plain file name: what the
// release script names the installer; on x64 "-x64.exe".
bool isInstallerName(const std::string& name);

// Whether `release` is a later version than `current`: strictly, part by
// part as numbers, three parts or four ("0.1.0" is "0.1.0.0").
bool isNewer(const std::string& release, const std::string& current);

// The installer's arguments: silent, without message boxes or a restart
// of Windows; closing the applications that hold its files -- this one
// -- and not restarting them, as /RESTARTAPP=1 has setup.iss start the
// new version itself once it is installed; its log written to `logPath`.
std::string installerArguments(const std::string& logPath);

// What became of an update whose installer ended with `code` while this
// copy still ran, in words. Windows' prompt for an administrator
// declined ends it as cancelled.
std::string installerEndedText(unsigned long code, const std::string& logPath);

// Whether the command line carries kUpdatedArgument.
bool startedByUpdate(const std::wstring& commandLine);

} // namespace AppUpdate

struct AppUpdateStatus {
    enum class State {
        // Not asked since the application started.
        Idle,
        Checking,
        // The latest release is this version or an older one.
        UpToDate,
        // A newer release is there: `release`.
        Available,
        // Its installer is coming: `done` of `total` bytes.
        Downloading,
        // The installer runs: Windows asks for an administrator, and the
        // installer closes this copy.
        Installing,
        // The latest release could not be read: `message` says why.
        CheckFailed,
    };
    State state = State::Idle;
    // The latest release, once a check has read it.
    std::optional<AppReleaseInfo> release;
    int64_t done = 0;
    int64_t total = 0;
    // CheckFailed: why. Available: what became of the last update tried --
    // cancelled, a download that failed its check, an installer that
    // stopped -- or empty.
    std::string message;
};

// Checks for a newer release and installs it, each on a thread of its
// own; the status changes on the main thread (`changed`).
//
// The update: the installer is downloaded into a folder of its own
// (%TEMP%\nibbler-update, emptied first), checked against the size and
// the SHA-256 the release gives -- the asset's digest, else the release's
// SHA256SUMS; nothing is run that neither names -- then held open against
// changes, checked once more, and started (not elevated: Inno Setup asks
// Windows for an administrator itself, and so knows the user to start the
// new version as). It closes this copy through the Restart Manager, as it
// closes any program holding its files, and starts the new version once
// it is in place. The server is no such program, and runs on. Where the
// installer ends while this copy still runs -- Windows' prompt declined,
// or a failure -- the status says so and the update can be tried again.
class AppUpdater : public Object
{
public:
    // A started installer: its process (a HANDLE), or why it did not start.
    struct Launch {
        void* process = nullptr;
        bool cancelled = false;
        std::string error;
    };
    using Launcher = std::function<Launch(const std::string& installer, const std::string& arguments)>;

    struct Config {
        std::string latestUrl = AppUpdate::kLatestUrl;
        std::string currentVersion = APP_VERSION;
        // Where the installer is downloaded to; empty for
        // %TEMP%\nibbler-update.
        std::string folder;
        // Starts the installer; empty for launchInstaller(). The tests
        // give one of their own.
        Launcher launch;
    };

    // Two constructors rather than a default argument: GCC does not take a
    // nested struct's member initializers in a default argument of the
    // class that encloses it.
    AppUpdater();
    explicit AppUpdater(Config config);
    // Breaks off what runs and waits for its thread; an installer started
    // goes on.
    ~AppUpdater() override;

    const AppUpdateStatus& status() const { return m_status; }
    const std::string& currentVersion() const { return m_config.currentVersion; }
    // Checking, downloading or installing.
    bool busy() const;
    // The folder the installer goes to, and its log.
    std::string folder() const;
    std::string logPath() const;

    // Asks for the latest release. Nothing while busy.
    void check();
    // Downloads the newer release's installer and starts it. Nothing
    // unless one is Available.
    void update();
    // Breaks the download off.
    void cancel();

    Signal<> changed;

    // Starts `installer` with `arguments`, out of the application's job
    // where it has one, so that the installer outlives this copy.
    static Launch launchInstaller(const std::string& installer, const std::string& arguments);

private:
    void startJob(std::function<void()> job);
    void runUpdate(AppReleaseInfo release);
    // From the worker: the status as the main thread is to have it.
    void post(std::function<void(AppUpdateStatus&)> change);

    Config m_config;
    AppUpdateStatus m_status;
    std::thread m_worker;
    std::atomic<bool> m_abort { false };
    // Set by the destructor: ends a wait for the installer.
    void* m_stop = nullptr;
};

} // namespace nibbler
