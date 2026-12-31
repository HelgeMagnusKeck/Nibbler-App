#pragma once

#include "core/BackgroundTask.h"
#include "core/Object.h"
#include "server/InstalledServer.h"
#include "server/KernelInstaller.h"
#include "server/KernelList.h"
#include "server/Kernels.h"
#include "server/ModelInstaller.h"
#include "server/OldInstallations.h"
#include "server/PcCheck.h"
#include "server/ServerApi.h"
#include "server/ServerLayout.h"
#include "server/ServerMemory.h"
#include "server/ServerMonitor.h"
#include "server/ServerPackageInstaller.h"
#include "server/ServerProcess.h"
#include "server/ServerRelease.h"
#include "server/ServerSettings.h"

#include <chrono>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace nibbler {

class ServerAppSettings;

// The application's hold on the server: where it is installed and what is
// there, its settings with the models it has, the kernels there are to
// install, the jobs that change any of it -- its package, a kernel, a
// model's files -- and the server itself, started and stopped, watched
// while it runs, its models loaded and unloaded.
//
// Everything here lives on the main thread; what waits runs on threads of
// its own and reports through the signals. One job that writes files runs
// at a time.
class ServerController : public Object
{
public:
    explicit ServerController(ServerAppSettings* settings);
    // Waits for the jobs' threads; the server lives on (shutdown()).
    ~ServerController() override;

    // ---- where ----
    std::string installFolder() const;
    ServerLayout layout() const { return ServerLayout(installFolder()); }
    // Installs to `folder` from now on ("" for the default). Refused while
    // a job or the server runs.
    bool setInstallFolder(const std::string& folder);
    // The folder to install to for one the user picked: itself where it
    // holds an installation or has the name of one, else a folder in it.
    static std::string installFolderFor(const std::string& picked);

    // ---- what is there ----
    const InstalledServer& installed() const { return m_installed; }
    const ServerSettings& settings() const { return m_settings; }
    // Why settings.json could not be read; nothing is written over it then.
    const std::string& settingsError() const { return m_settingsError; }
    // The installed kernels, as the program describes them a moment after
    // the installation was looked at.
    const std::vector<Kernel>& kernels() const { return m_kernels; }
    bool kernelsReading() const { return m_kernelsReading; }
    const std::string& kernelsError() const { return m_kernelsError; }
    const Kernel* kernel(const std::string& name) const;
    // What each installed kernel's model.json says.
    const std::vector<ModelCard>& cards() const { return m_cards; }
    // The installed kernel's, else that of its release on the list; null
    // where there is neither.
    const ModelCard* card(const std::string& kernel) const;
    // The model's name for people: its card's title, else its own name; its
    // own name behind it where a second one has the same card.
    std::string modelTitle(const std::string& model) const;
    // Installed, with a model to serve.
    bool ready() const { return m_installed.present && !m_settings.models.empty(); }
    // Reads the installation again; quick.
    void reinspect();
    // Any of the above.
    Signal<> changed;

    // ---- the settings ----
    // Writes them, and goes by them from now on; a server that runs keeps
    // those it was started with (restartNeeded()). False, `error` saying
    // why, where the file could not be written.
    bool saveSettings(ServerSettings settings, std::string* error = nullptr);
    bool restartNeeded() const;
    // Stops the server and starts it again, with the models it had loaded.
    void restart();
    bool restarting() const { return m_restartPending; }

    // ---- the kernels there are ----
    // Reads the list of kernels (KernelList), unless that was done lately:
    // for a page to ask for on every visit. `again`: whenever it was.
    void refreshKernelList(bool again = false);
    bool kernelListReading() const { return m_kernelListReading; }
    const KernelList& kernelList() const { return m_kernelList; }
    // Why the list itself could not be read.
    const std::string& kernelListError() const { return m_kernelListError; }
    // For the tests: a list of their own.
    void setKernelListSource(KernelList::Source source) { m_kernelListSource = std::move(source); }
    // The models of the list for this PC whose kernels are not installed,
    // by title; none before this PC was looked at.
    std::vector<const ModelCard*> offers() const;

    const std::vector<Kernels::Installed>& installedKernels() const { return m_installedKernels; }
    const Kernels::Installed* installedKernel(const std::string& name) const;
    // The version there is to install or to update to; empty for none.
    std::string kernelUpdate(const std::string& name) const;
    // What there is to download of one that is not installed.
    int64_t kernelBytes(const std::string& name) const;
    // Whether the server can use the kernel installed.
    bool kernelFits(const std::string& name) const;
    // It is not from the list, as far as that can be told: the installation's
    // copy of the list may be older than the kernel.
    bool kernelForeign(const std::string& name) const;
    // The server's own kernel stays.
    bool kernelRemovable(const std::string& name) const;
    // Installs or updates it alone. A server that runs is stopped for it
    // and started again after. False, doing nothing, where there is nothing
    // to install or a job runs.
    bool installKernel(const std::string& name);
    void cancelKernelInstall();
    // The one being installed so; "" for none.
    const std::string& kernelInstalling() const { return m_kernelJob; }
    const KernelProgress& kernelInstallState() const { return m_kernelProgress; }
    // Why the last job about the kernel failed; empty where it did not.
    std::string kernelError(const std::string& name) const;
    // The job above began, went on, or ended.
    Signal<> kernelInstallChanged;

    // ---- models of earlier installations ----
    // There are some, and this server has no model yet.
    bool earlierFound() const { return m_earlierFound; }
    // Takes them over (OldInstallations), then `changed`; the kernels they
    // need are installed first, where the list has them. Where that fails
    // nothing is taken over, and earlierError() says why.
    void takeOverEarlier();
    const std::string& earlierError() const { return m_earlierError; }
    bool takingOver() const { return m_takingOver; }
    // What the last taking over left out.
    const std::vector<std::string>& earlierNotes() const { return m_earlierNotes; }

    // ---- this PC ----
    void checkPc();
    bool pcCheckRunning() const { return m_pcCheckRunning; }
    // What was found; nothing before the first check.
    const std::optional<PcFacts>& pcFacts() const { return m_pcFacts; }
    std::vector<PcCheckItem> pcCheck() const;
    // Its GPUs as the models' cards name them; empty before the first
    // check, or without one.
    std::vector<std::string> gpus() const { return m_pcFacts ? m_pcFacts->gpuTexts() : std::vector<std::string>(); }
    // Its memory as a kernel's model has it: that of the GPU it runs on.
    MemoryFacts memoryFor(const std::string& kernel) const;
    // For the tests.
    void setPcFacts(PcFacts facts);
    Signal<> pcChecked;

    // ---- the memory the models take ----
    // What the server says of each with the saved settings and the memory
    // that was free then, that of the loaded models too; asked anew whenever
    // the settings change and models come or go. Null before it has answered.
    const ModelPlan* plan(const std::string& model) const;
    void askPlans();
    Signal<> plansChanged;

    // ---- the server's release and its package ----
    void fetchRelease();
    // For the tests: a server of their own.
    void setReleaseUrl(std::string url) { m_releaseUrl = std::move(url); }
    bool releaseFetching() const { return m_releaseFetching; }
    // Asked before, whatever the answer.
    bool releaseChecked() const { return m_releaseChecked; }
    const std::optional<ServerReleaseInfo>& release() const { return m_release; }
    const std::string& releaseError() const { return m_releaseError; }
    // It is newer than the installed server.
    bool updateAvailable() const;
    Signal<> releaseChanged;

    // Installs the release found, or the package at `file`. A server that
    // runs is stopped for it and started again after. False, doing nothing,
    // where there is nothing to install or a job runs.
    bool installServer(const std::string& file = {});
    void cancelServerInstall();
    bool serverInstallRunning() const;
    Signal<PackageProgress> serverInstallProgress;
    Signal<PackageResult> serverInstallFinished;

    // ---- a model's files ----
    struct ModelRequest {
        std::string kernel;
        // The model in the settings whose files these are; "" for a new one.
        std::string model;
        // The folder of the user's for the model's own files; "" for one in
        // the installation.
        std::string folder;
        // The parts beside the required ones, by name.
        std::vector<std::string> parts;
        // Files in the user's folder that differ may be replaced.
        bool mayReplace = false;
        // The user's folder is used as it is, its files unchecked.
        bool asItIs = false;
    };
    // The parts beside the model that it uses, by name: for each option
    // the one whose files are where the option says, also one that is not
    // offered on this PC. What is none of the kernel's parts, a drafter of
    // the user's own say, is not among them. Reads the folders.
    std::vector<std::string> partsInUse(const ModelEntry& entry) const;
    // Where the request's files go: for each of its parts a folder, one
    // that has them already where there is one.
    std::vector<ModelPlace> placesFor(const ModelRequest& request) const;
    ModelInstaller::Status inspectModel(const ModelRequest& request) const;
    // Installs the model's kernel where it is not there, downloads what is
    // missing of its files and checks what is there; once all is in place
    // the model is in the settings. False, doing nothing, while a job runs
    // or without the kernel's model.json. All of it is one job with one
    // progress.
    bool installModel(const ModelRequest& request);
    void cancelModelInstall();
    bool modelInstallRunning() const { return m_modelJob; }
    const ModelRequest& modelInstallRequest() const { return m_modelRequest; }
    const ModelInstallProgress& modelInstallState() const { return m_modelProgress; }
    // Where the files come from; the tests set their own.
    void setModelBaseUrl(std::string url) { m_modelBaseUrl = std::move(url); }
    Signal<ModelInstallProgress> modelInstallProgress;
    Signal<ModelInstallResult> modelInstallFinished;
    // The folder of the user's for one picked: itself where it holds one of
    // the model's files, else a folder in it named after the model.
    std::string modelFolderFor(const std::string& picked, const std::string& kernel) const;
    // Uses a folder as it is, unchecked: another version of the model, say.
    // The server says whether it can load it.
    bool addModel(const ModelRequest& request, std::string* error = nullptr);

    // A model to take out of the settings, or, where `model` is empty, a
    // kernel with its models.
    struct Removal {
        std::string kernel;
        std::string model;
        // Its downloaded files are deleted too.
        bool files = false;
    };
    // The kernel goes as well: it can be removed, and no other model needs it.
    bool removesKernel(const Removal& removal) const;
    // The files there are to delete: those of the model in the
    // installation's own folder that no other one uses.
    std::vector<ModelPlace> ownFiles(const Removal& removal) const;
    // False, `error` saying why, where the settings could not be written or
    // a job runs. The kernel and the files go in the background, the server
    // stopped for the kernel; what goes wrong then is kernelError()'s.
    bool remove(const Removal& removal, std::string* error = nullptr);
    bool removing() const { return m_removing; }

    // Whether a job that writes files runs.
    bool installing() const
    {
        return serverInstallRunning() || m_modelJob || m_kernelInstaller || m_removing;
    }

    // ---- the server ----
    const ServerStatus& status() const { return m_process.status(); }
    const ServerStats& stats() const { return m_monitor.stats(); }
    bool running() const { return status().state == ServerState::Running; }
    // Running, or on its way up or down.
    bool serverActive() const;
    bool canStart() const;
    void start();
    void stop();
    // For one button that does it all: a model is at work or on its way --
    // the button stops the server -- or it is not, and the button loads
    // the default one, starting the server where it does not run.
    bool serving() const;
    bool canToggle() const;
    void toggle();
    // Looks for a server running already -- the last run's, or one started
    // by hand -- and takes it on.
    void refresh();
    // Where the server is: as it was started while it is up, else as saved.
    ServerEndpoint endpoint() const;
    std::string dashboardUrl() const { return endpoint().url("/dashboard"); }
    Signal<ServerStatus> statusChanged;
    // After every poll, about once a second while the server runs.
    Signal<ServerStats> statsUpdated;

    // ---- its models ----
    // As the running server has it; null where it does not run or has not
    // got the model (a change it was not started with).
    const ServerModel* model(const std::string& name) const;
    // Those loaded or being loaded, the server's order.
    std::vector<const ServerModel*> loadedModels() const;
    // The one being loaded, else the first loaded; null for none.
    const ServerModel* currentModel() const;
    // The first one loaded that has the ability; null for none.
    const ServerModel* loadedModel(std::string_view ability) const;
    // The titles of those loaded or being loaded; empty for none.
    std::string loadedTitles() const;
    // Loads a model, starting the server where it does not run; another
    // one makes room as the server sees fit. Nothing while canLoad() says
    // no.
    void load(const std::string& model);
    void unload(const std::string& model);
    // No other such request is under way, and the server can take one.
    bool canLoad() const;
    // The model a request of this application is about; "" for none.
    const std::string& modelBusy() const { return m_modelBusy; }
    // Why the last request about the model failed, in the server's words.
    std::string modelError(const std::string& model) const;
    // The last request about any of them failed.
    bool anyModelError() const { return !m_modelErrors.empty(); }
    // A request about a model began or ended.
    Signal<> modelsChanged;

    // For the application's end: cancels the jobs and stops watching the
    // server, which goes on running.
    void shutdown();

private:
    void onStatusChanged(const ServerStatus& status);
    void configureProcess();
    void describeKernels();
    // The models that are loaded; none while one comes, or the server starts
    // or ends: what they hold is not theirs to the end then.
    std::optional<std::vector<std::string>> settledModels() const;
    void askPlansWhereLoadedChanged();
    void packageFinished(const PackageResult& result);
    // The newest release of the list for the installed server and this PC.
    const KernelRelease* listedRelease(const std::string& kernel) const;
    // Gets the kernels and puts them in place, the server stopped for that
    // moment; then `done`, everything read again.
    void runKernelInstaller(const std::vector<std::string>& kernels, std::function<void(const KernelResult&)> done);
    // The model's own files, its kernel installed.
    void installFiles(const ModelRequest& request);
    void modelFinished(ModelInstallResult result);
    void takeOver();
    // Runs `then` once no server runs, and keeps it so until letGo(), which
    // starts it again, its models with it, where it ran.
    void holdServer(std::function<void()> then);
    void letGo();
    // The model of a request that is through, in the settings.
    bool enterModel(const ModelRequest& request, const std::vector<ModelPlace>& places, std::string* error);
    // The model with its folder and its other parts, each with what its
    // option says.
    using PartPaths = std::vector<std::pair<const ModelPart*, std::string>>;
    bool enter(const ModelRequest& request, const std::string& folder, const PartPaths& parts, std::string* error);
    void sendModelRequest(const std::string& model, bool load);
    // The next of m_loadWhenUp.
    void loadNext();
    // Loads those loaded now again once the server is up next.
    void keepLoaded();

    ServerAppSettings* m_app;

    InstalledServer m_installed;
    ServerSettings m_settings;
    std::string m_settingsError;
    std::vector<ModelCard> m_cards;
    std::vector<Kernels::Installed> m_installedKernels;
    std::vector<Kernel> m_kernels;
    std::string m_kernelsError;
    // The program and kernels they were read from.
    std::string m_kernelsOf;
    bool m_kernelsReading = false;
    BackgroundTask m_kernelsTask;

    KernelList::Source m_kernelListSource = KernelList::source();
    KernelList m_kernelList;
    std::string m_kernelListError;
    bool m_kernelListReading = false;
    // When it was read; nothing where it is to be read again.
    std::optional<std::chrono::steady_clock::time_point> m_kernelListTime;
    BackgroundTask m_kernelListTask;

    std::unique_ptr<KernelInstaller> m_kernelInstaller;
    std::string m_kernelJob;
    KernelProgress m_kernelProgress;
    std::map<std::string, std::string> m_kernelErrors;
    bool m_removing = false;
    BackgroundTask m_removeTask;

    // settings.json is an earlier server's: nothing of it is this one's, and
    // it gets another name before these settings are written.
    bool m_settingsEarlier = false;
    bool m_earlierFound = false;
    // Once the kernels just installed are known.
    bool m_takeOverNext = false;
    std::string m_earlierError;
    bool m_takingOver = false;
    std::vector<std::string> m_earlierNotes;
    BackgroundTask m_earlierTask;

    std::optional<PcFacts> m_pcFacts;
    bool m_pcCheckRunning = false;

    std::map<std::string, ModelPlan> m_plans;
    // Those that were loaded as it answered; none while that changes.
    std::optional<std::vector<std::string>> m_plansWith;
    BackgroundTask m_plansTask;

    std::string m_releaseUrl = ServerRelease::latestUrl();
    std::optional<ServerReleaseInfo> m_release;
    std::string m_releaseError;
    bool m_releaseFetching = false;
    bool m_releaseChecked = false;
    BackgroundTask m_releaseTask;

    std::unique_ptr<ServerPackageInstaller> m_packageInstaller;
    bool m_packageJob = false;
    // A job keeps the server down (holdServer()): what it does once that is
    // so, and whether the server starts again after it.
    bool m_held = false;
    bool m_startAgain = false;
    std::function<void()> m_whenDown;

    bool m_modelJob = false;
    // The bytes of the kernel that the job got before the model's files.
    int64_t m_modelKernelBytes = 0;
    std::unique_ptr<ModelInstaller> m_modelInstaller;
    ModelRequest m_modelRequest;
    ModelInstallProgress m_modelProgress;
    std::string m_modelBaseUrl = "https://huggingface.co";

    ServerProcess m_process;
    ServerMonitor m_monitor;
    ServerState m_lastState = ServerState::Stopped;
    // What the server that is up was started with, as far as is known.
    ServerSettings m_running;
    bool m_restartPending = false;
    // The models to load once the server is up, one after another.
    std::vector<std::string> m_loadWhenUp;

    BackgroundTask m_modelTask;
    std::string m_modelBusy;
    std::map<std::string, std::string> m_modelErrors;
};

} // namespace nibbler
