#pragma once

#include "core/BackgroundTask.h"
#include "core/Object.h"
#include "server/ModelInstaller.h"
#include "server/ModelManifest.h"
#include "server/PcCheck.h"
#include "server/ServerCommand.h"
#include "server/ServerInstallation.h"
#include "server/ServerLayout.h"
#include "server/ServerMonitor.h"
#include "server/ServerPackageInstaller.h"
#include "server/ServerProcess.h"
#include "server/ServerRelease.h"

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace nibbler {

class ServerAppSettings;

// The application's hold on the Nibbler server: where it is installed and
// what is there, the setup's jobs -- the PC's check, the server's package,
// the model's files -- and the server itself, started and stopped, and
// watched while it runs.
//
// Everything here lives on the main thread; the jobs run on threads of
// their own and report through the signals, on the main thread. One job
// that changes the installation runs at a time, and none while the server
// runs: Windows would not let a running server's program or model files be
// replaced.
class ServerController : public Object
{
public:
    // What is installed, as the files say.
    struct Installation {
        InstalledServer server;
        // models.json, where it is there and could be read.
        std::optional<ModelManifest> manifest;
        std::string manifestError;
        // The checkpoint the installation goes by, where the manifest
        // offers a choice ("" where not): one whose files are all there and
        // checked, where one is; else the one in place or the default, as
        // install.ps1 picks it (ModelInstaller::preferredCheckpoint).
        std::string checkpoint;
        // The model files -- `checkpoint`'s list -- taken at the cache's
        // word.
        ModelInstaller::Status models;
        // The same for each of the manifest's checkpoints, in its order.
        std::vector<ModelInstaller::Status> checkpointModels;

        // What is there of the files checkpoint `id` installs: `models`
        // for "" or an id the manifest does not offer.
        const ModelInstaller::Status& modelsFor(const std::string& id) const;
        // The server's own settings: the port it serves, its API key.
        ServerSettings settings;

        bool serverPresent() const { return server.present; }
        bool modelsComplete() const { return manifest && models.complete(); }
        bool ready() const { return serverPresent() && modelsComplete(); }
    };

    explicit ServerController(ServerAppSettings* settings);
    // Waits for the jobs' threads; the server lives on (see shutdown()).
    ~ServerController() override;

    // ---- where ----
    // The folder the server is installed in: the one chosen, or the
    // default.
    std::string installFolder() const;
    ServerLayout layout() const { return ServerLayout(installFolder()); }
    // Installs to `folder` from now on ("" for the default). Refused while
    // a job or the server runs.
    bool setInstallFolder(const std::string& folder);
    // The folder to install to for a folder the user picked: the folder
    // itself where it holds an installation already or is named Nibbler,
    // a folder Nibbler in it otherwise -- so picking D:/AI installs to
    // D:/AI/Nibbler rather than among whatever else is there.
    static std::string installFolderFor(const std::string& picked);

    // ---- what is there ----
    const Installation& installation() const { return m_installation; }
    // Reads the installation again; quick, no hashing.
    void reinspect();
    Signal<> installationChanged;

    // ---- this PC ----
    void checkPc();
    bool pcCheckRunning() const { return m_pcCheckRunning; }
    // The last check's items; empty before the first.
    const std::vector<PcCheckItem>& pcCheck() const { return m_pcCheck; }
    Signal<> pcChecked;

    // ---- the server's release ----
    // Asks GitHub for the latest release.
    void fetchRelease();
    bool releaseFetching() const { return m_releaseFetching; }
    const std::optional<ServerReleaseInfo>& release() const { return m_release; }
    const std::string& releaseError() const { return m_releaseError; }
    // A release newer than the installed server is known.
    bool updateAvailable() const;
    Signal<> releaseChanged;

    // ---- installing the server ----
    // Installs the release fetched. False, doing nothing, where there is
    // none, or a job or the server runs.
    bool installServer();
    void cancelServerInstall();
    bool serverInstallRunning() const { return m_packageInstaller && m_packageInstaller->isRunning(); }
    Signal<PackageProgress> serverInstallProgress;
    Signal<PackageResult> serverInstallFinished;

    // ---- the model ----
    // What `folder` holds of the model's files, by name and size: of the
    // files checkpoint `checkpoint` installs ("": the installation's).
    void scanModelSource(const std::string& folder, const std::string& checkpoint = {});
    bool modelSourceScanning() const { return m_scanRunning; }
    Signal<std::string, ModelInstaller::SourceScan> modelSourceScanned;
    // Puts the model's files in place: from `sourceFolder` where it has
    // them, downloaded where not; those of checkpoint `checkpoint` ("": the
    // installation's), whose job removes the other checkpoint's shards
    // once all of them are in place. False, doing nothing, without a
    // manifest, for a checkpoint it does not offer, or while a job or the
    // server runs.
    bool installModels(const std::string& sourceFolder, const std::string& checkpoint = {});
    void cancelModelInstall();
    bool modelInstallRunning() const { return m_modelInstaller && m_modelInstaller->isRunning(); }
    Signal<ModelInstallProgress> modelInstallProgress;
    Signal<ModelInstallResult> modelInstallFinished;

    // Whether a job that changes the installation runs.
    bool installing() const { return serverInstallRunning() || modelInstallRunning(); }

    // ---- the server ----
    const ServerStatus& status() const { return m_process.status(); }
    const ServerStats& stats() const { return m_monitor.stats(); }
    // Running, or on its way up or down.
    bool serverActive() const;
    // Whether start() would start it: installed, and no job running.
    bool canStart() const;
    void start();
    void stop();
    // Starts a stopped server, stops a running one.
    void toggle();
    // Looks for a server running already -- the last run's, or one
    // started by hand -- and takes it on.
    void refresh();
    // http://127.0.0.1:<port>/dashboard: the server's own page.
    std::string dashboardUrl() const;
    // The port the server answers on: the one it was started with while it
    // is up, the one saved otherwise.
    int servingPort() const;
    // Its API key, by the same rule; "" for none.
    std::string servingApiKey() const;
    Signal<ServerStatus> statusChanged;
    Signal<ServerStats> statsUpdated;

    // ---- the server's settings ----
    // The options the installed server takes, as its --help lists them:
    // asked once per program (its version, size and time), on a thread,
    // and kept in the application's settings. Not known until it has
    // answered; the server's start asks it itself where it must.
    const ServerOptions& serverOptions() const { return m_serverOptions; }
    Signal<> serverOptionsChanged;
    // Writes `settings` to settings.json, and goes by them from now on. A
    // server that is up keeps the settings it was started with -- its
    // port, its key -- until it is started again (restartNeeded()). False,
    // `error` saying why, where the file could not be written.
    bool saveSettings(const ServerSettings& settings, std::string* error = nullptr);
    // The server is up with settings other than those saved.
    bool restartNeeded() const;
    // Stops the server and starts it again with the settings saved; starts
    // it where it is not up.
    void restart();
    // A restart is under way: stopped, waiting to start again.
    bool restarting() const { return m_restartPending; }

    // For the application's end: cancels the jobs and stops watching the
    // server, which goes on running -- the one it started as well as one it
    // found -- until Unload, here or in the next start, ends it.
    void shutdown();

private:
    void onStatusChanged(const ServerStatus& status);
    void configureProcess();
    bool busy() const;
    // Finds out what the installed server takes: from the settings where
    // they know this program, from the program itself otherwise.
    void detectServerOptions();

    ServerAppSettings* m_settings;
    Installation m_installation;

    std::vector<PcCheckItem> m_pcCheck;
    bool m_pcCheckRunning = false;

    BackgroundTask m_releaseTask;
    bool m_releaseFetching = false;
    std::optional<ServerReleaseInfo> m_release;
    std::string m_releaseError;

    BackgroundTask m_scanTask;
    bool m_scanRunning = false;

    BackgroundTask m_optionsTask;
    ServerOptions m_serverOptions;
    // The program the options were read from, or are being read from.
    std::string m_serverOptionsOf;
    bool m_restartPending = false;

    std::unique_ptr<ServerPackageInstaller> m_packageInstaller;
    std::unique_ptr<ModelInstaller> m_modelInstaller;

    ServerProcess m_process;
    ServerMonitor m_monitor;
    ServerState m_lastState = ServerState::Stopped;
};

} // namespace nibbler
