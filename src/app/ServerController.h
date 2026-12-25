#pragma once

#include "core/BackgroundTask.h"
#include "core/Object.h"
#include "server/CascadeServer.h"
#include "server/MistralServer.h"
#include "server/ModelInstaller.h"
#include "server/ModelManifest.h"
#include "server/PcCheck.h"
#include "server/ServerCommand.h"
#include "server/ServerInstallation.h"
#include "server/ServerLayout.h"
#include "server/ServerMemory.h"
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

        // The manifest's folder for the checkpoint's files under models
        // ("qwen4-nvfp4"): the one a model folder stands in for. "" where
        // the manifest has none.
        std::string checkpointDir;
        // The model folder: where the checkpoint's files are when that is
        // not the installation's own models\<checkpointDir> -- a folder of
        // the user's, as settings.json's modelDir names it; absolute,
        // forward slashes. "": the installation's own. `models` and
        // `checkpointModels` are what is there, wherever that is.
        std::string modelFolder;
        // settings.json names a model folder that is not there (a drive
        // not connected, a folder renamed): the model is not in place.
        bool modelFolderMissing = false;
        // The bytes of checkpoint files in the installation's own folder:
        // the copy a job that takes a model folder into use removes at its
        // end. 0 for none.
        int64_t ownCopyBytes = 0;
        // The model folder as ModelInstaller takes it; unset for the
        // installation's own.
        ModelFolder placement() const;
        // The server's own settings: the port it serves, its API key.
        ServerSettings settings;

        // The dense W4 side file, as models.json lists it (ModelManifest::
        // sideFiles(); empty for a manifest without one), and what is
        // there of it, whether it is wanted or not. With settings.w4 off,
        // `manifest` is the one without it (ModelManifest::
        // withoutSideFile()): `models`, `checkpointModels` and every job
        // and check go by that, so the file is neither downloaded nor
        // needed.
        std::vector<ModelFile> sideFiles;
        ModelInstaller::Status sideFile;
        bool hasSideFile() const { return !sideFiles.empty(); }
        bool sideFileWanted() const { return settings.w4; }
        int64_t sideFileBytes() const;
        // settings.json's w4File names a file that is there but is not the
        // side file (another size, as a checkpoint's shard has), or a
        // folder without it: why, in a sentence (SideFileCheck); empty
        // otherwise, and with the side file off. The server, told to read
        // it, checks it and goes without the side file: slower.
        std::string w4FileProblem;
        bool w4FileWrong() const { return !w4FileProblem.empty(); }

        // Which server this is: the Qwen server, installed in its layout
        // as above, or the Mistral 5 Nano or Nemotron Cascade-3 server, a
        // folder of the user's own (`mistral`, `cascade`). For those two,
        // `server.present` says the program is there and `settings` holds
        // its port, listen address, key, context and slots (for the polls,
        // the stop and the pages); the rest above stays empty: no manifest,
        // no side file.
        ServerKind kind = ServerKind::Qwen;
        struct Mistral {
            // The folder picked, its program (in it or in its bin), and
            // the model folder picked with what it holds.
            std::string serverFolder;
            std::string exe;
            std::string modelFolder;
            MistralCheck::ModelCheck model;
            MistralSettings settings;
            // What the kept settings had wrong, read as defaults.
            std::string settingsWarning;
        } mistral;
        struct Cascade {
            std::string serverFolder;
            std::string exe;
            std::string modelFolder;
            MistralCheck::ModelCheck model;
            CascadeSettings settings;
            std::string settingsWarning;
        } cascade;
        bool isQwen() const { return kind == ServerKind::Qwen; }
        bool isMistral() const { return kind == ServerKind::Mistral; }
        bool isCascade() const { return kind == ServerKind::Cascade; }

        bool serverPresent() const { return server.present; }
        bool modelsComplete() const
        {
            return isMistral() ? mistral.model.ok : isCascade() ? cascade.model.ok : manifest && models.complete();
        }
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

    // ---- which server ----
    // The server the application runs now (ServerAppSettings::
    // serverKind()); ServerKinds::kDefault where nothing else is chosen.
    ServerKind kind() const;
    // Whether a server of `kind` is there to run: the Qwen server's program
    // in its installation folder; the Mistral or Cascade server's folder
    // chosen, with its program in it. Never one this build has not
    // (ServerKinds::has()).
    bool kindInstalled(ServerKind kind) const;
    bool bothInstalled() const
    {
        return kindInstalled(ServerKind::Qwen) && kindInstalled(ServerKind::Mistral);
    }
    // Makes `kind` the server the application runs, nothing started or
    // stopped. Refused (false) while a job or a server runs, or a switch is
    // under way.
    bool setKind(ServerKind kind);
    // The tray's and Home's switch: stops the server that runs (whichever
    // it is), makes `kind` the one the application runs, and starts it. One
    // runs at a time: Qwen's and Mistral's take nearly all of the GPU's
    // memory each.
    // False, doing nothing, where `kind` is not installed, a job runs, or a
    // switch is under way already.
    bool switchTo(ServerKind kind);
    // Whether switchTo(kind) would be taken now.
    bool canSwitchTo(ServerKind kind) const;
    // A switch is under way: the old server stopping, or the new one not
    // yet started.
    bool switching() const { return m_switching; }
    ServerKind switchTarget() const { return m_switchTarget; }
    // Why the last switch did not get as far as starting the new server;
    // "" where it did (a start that fails says why in the status).
    const std::string& switchError() const { return m_switchError; }
    // The kind, a switch begun or ended.
    Signal<> kindChanged;

    // ---- the Mistral 5 Nano server ----
    // Takes the folders the user picked for it -- used where they are,
    // never copied -- and reads them. Refused (false, `error` saying why)
    // while it runs.
    bool setMistralFolders(const std::string& serverFolder, const std::string& modelFolder,
                           std::string* error = nullptr);
    // Forgets it: its folders and settings leave the application's
    // settings, nothing on disk is touched. Where it was the server the
    // application runs, the Qwen server is from now on. Refused while it
    // runs.
    bool forgetMistral(std::string* error = nullptr);
    // Its start options, as kept; saved, and gone by from now on (a server
    // that is up keeps those it was started with: restartNeeded()).
    MistralSettings mistralSettings() const;
    bool saveMistralSettings(const MistralSettings& settings, std::string* error = nullptr);
    // Runs `--help` of the program in `folder` on a thread (no GPU) and
    // says what it is: mistralServerProbed(folder, answer).
    void probeMistralServer(const std::string& folder);
    bool mistralProbeRunning() const { return m_mistralProbing; }
    Signal<std::string, MistralCheck::ServerProbe> mistralServerProbed;
    // The Qwen server's port, as its settings.json says: the Mistral
    // server's must differ.
    int qwenPort() const;
    // The folder shown as the server's: the Qwen installation's, or the
    // Mistral server's folder.
    std::string serverFolder() const;

    // ---- the Nemotron Cascade-3 server ----
    // As setMistralFolders(), forgetMistral() and the settings above, for
    // the Cascade server. Set up on a port another server has, it takes the
    // next free of theirs. Forgotten while it was the one the application
    // runs, the Qwen server is from now on, or the Mistral server where that
    // alone is there.
    bool setCascadeFolders(const std::string& serverFolder, const std::string& modelFolder,
                           std::string* error = nullptr);
    bool forgetCascade(std::string* error = nullptr);
    CascadeSettings cascadeSettings() const;
    bool saveCascadeSettings(const CascadeSettings& settings, std::string* error = nullptr);
    // The folders as kept, whichever server runs.
    std::string cascadeServerFolder() const;
    std::string cascadeModelFolder() const;
    // What its program takes, whichever server is the active one; not known
    // where it was never asked, which this then does
    // (cascadeServerProbed).
    ServerOptions cascadeOptions();
    // No Cascade server is set up, but its program lies in its own folder
    // (cascadeRoot()): one the application installed and forgot since, or
    // installed for another user's settings.
    bool cascadeLeftHere() const;
    // Its server or its model is in the application's own folder for it,
    // where the setup can put it back.
    bool cascadeInstalledHere() const;
    // Runs `--help` of the program in `folder` on a thread and says what it
    // is: cascadeServerProbed(folder, answer).
    void probeCascadeServer(const std::string& folder);
    bool cascadeProbeRunning() const { return m_cascadeProbing; }
    Signal<std::string, CascadeCheck::ServerProbe> cascadeServerProbed;
    // Its checkpoint downloaded from Hugging Face (CascadeModel), as the
    // Mistral one below is. Its own folder: <cascadeRoot>/models/cascade-3,
    // "Nibbler-Cascade" beside the Qwen server's installation, where the
    // server's release goes too.
    std::string cascadeRoot() const;
    std::string cascadeOwnModelFolder() const;
    std::string cascadeModelFolderFor(const std::string& picked) const;
    ModelInstaller::Status inspectCascadeModel(const std::string& folder) const;
    bool installCascadeModel(const std::string& folder, const std::vector<std::string>& replace = {});
    bool cascadeModelInstallRunning() const { return m_cascadeModelJob && modelInstallRunning(); }
    Signal<ModelInstallProgress> cascadeModelProgress;
    Signal<ModelInstallResult> cascadeModelFinished;
    // For the tests: the checkpoint's files and where they come from.
    void setCascadeManifest(ModelManifest manifest) { m_cascadeManifest = std::move(manifest); }
    void setCascadeModelBaseUrl(std::string url) { m_cascadeModelBaseUrl = std::move(url); }
    // Its DFlash 2 draft model (CascadeModel::draftManifest()), downloaded
    // as the Mistral server's side file below is, into its own folder:
    // <cascadeRoot>/models/cascade-3-dflash2.
    std::string cascadeOwnDraftFolder() const;
    ModelInstaller::Status inspectCascadeDraft() const;
    // The draft model there is already: the own folder's where it is whole,
    // else one beside the checkpoint in `modelFolder`; "" for none.
    std::string cascadeDraftThere(const std::string& modelFolder) const;
    bool installCascadeDraft();
    bool cascadeDraftInstallRunning() const { return m_cascadeDraftJob && modelInstallRunning(); }
    Signal<ModelInstallProgress> cascadeDraftProgress;
    Signal<ModelInstallResult> cascadeDraftFinished;
    // For the tests: its files (the base URL is the checkpoint's).
    void setCascadeDraftManifest(ModelManifest manifest) { m_cascadeDraftManifest = std::move(manifest); }
    // Its release (CascadeRelease) looked up and installed into
    // cascadeRoot(), as the Mistral server's below.
    void fetchCascadeRelease();
    void setCascadeReleaseUrl(std::string url) { m_cascadeReleaseUrl = std::move(url); }
    bool cascadeReleaseFetching() const { return m_cascadeReleaseFetching; }
    const MistralRelease::Lookup& cascadeRelease() const { return m_cascadeRelease; }
    bool cascadeReleaseKnown() const { return m_cascadeReleaseKnown; }
    Signal<> cascadeReleaseChanged;
    bool installCascadeServer();
    bool cascadeInstallRunning() const { return m_cascadePackage; }
    Signal<PackageProgress> cascadeInstallProgress;
    Signal<PackageResult> cascadeInstallFinished;
    // The other two servers' ports, where they are set up; 0 where not.
    int mistralPort() const;
    int cascadePort() const;

    // ---- the Mistral 5 Nano server's package and model ----
    // The Mistral server's release and package: installed by the setup as
    // the Qwen server's is, into the application's own folder for it,
    // beside the Qwen server's installation ("Nibbler-Mistral" next to
    // it). None is public yet: the lookup then says so (Lookup::none) and
    // the setup asks for a folder instead.
    std::string mistralRoot() const;
    void fetchMistralRelease();
    // Where it asks (MistralRelease::kLatestUrl): the tests' own server.
    void setMistralReleaseUrl(std::string url) { m_mistralReleaseUrl = std::move(url); }
    bool mistralReleaseFetching() const { return m_mistralReleaseFetching; }
    // The last answer; asked at least once where mistralReleaseKnown().
    const MistralRelease::Lookup& mistralRelease() const { return m_mistralRelease; }
    bool mistralReleaseKnown() const { return m_mistralReleaseKnown; }
    Signal<> mistralReleaseChanged;
    // Installs the release found into mistralRoot(); once it is in, that
    // folder is the Mistral server's (its model folder kept). False, doing
    // nothing, where there is none, a job runs, or the Mistral server runs.
    bool installMistralServer();
    bool mistralInstallRunning() const { return m_mistralPackage; }
    Signal<PackageProgress> mistralInstallProgress;
    Signal<PackageResult> mistralInstallFinished;

    // Mistral 5 Nano's checkpoint downloaded from Hugging Face
    // (MistralModel), checked and resumed as the Qwen server's is. Its own
    // folder: <mistralRoot>/models/mistral-5-nano.
    std::string mistralOwnModelFolder() const;
    // The folder the files go to for a folder the user picked: the folder
    // itself where it holds one of the checkpoint's files (or the .part of
    // one) already, else a folder in it named after the repository.
    std::string mistralModelFolderFor(const std::string& picked) const;
    // What `folder` ("" its own) holds of the files, at the cache's word.
    ModelInstaller::Status inspectMistralModel(const std::string& folder) const;
    // Downloads what `folder` ("" its own) lacks; once every file is in
    // place and checked, that folder is the Mistral server's model folder.
    // A file there that is not the checkpoint's is left as it is and named
    // in the result (ModelInstallResult::differing) unless `replace` holds
    // its key, as for the Qwen model's folder. False, doing nothing, while
    // a job runs.
    bool installMistralModel(const std::string& folder, const std::vector<std::string>& replace = {});
    bool mistralModelInstallRunning() const { return m_mistralModelJob && modelInstallRunning(); }
    Signal<ModelInstallProgress> mistralModelProgress;
    Signal<ModelInstallResult> mistralModelFinished;
    // For the tests: the checkpoint's files and where they come from.
    void setMistralManifest(ModelManifest manifest) { m_mistralManifest = std::move(manifest); }
    void setMistralModelBaseUrl(std::string url) { m_mistralModelBaseUrl = std::move(url); }

    // The 4-bit trunk's calibrated side file (MistralModel::
    // trunk4Manifest()), downloaded from Hugging Face by ModelInstaller as
    // the checkpoint is -- its size and SHA-256 checked, resumed, the same
    // .verified.json -- into the Mistral server's own folder:
    // <mistralRoot>/models/trunk4/trunk-nvfp4.safetensors, never a folder of
    // the user's. Each of the two jobs keeps the cache's word on the other's
    // files.
    std::string mistralTrunk4File() const;
    // What is there of it, at the cache's word.
    ModelInstaller::Status inspectMistralTrunk4() const;
    // Downloads it, or checks a file there the cache does not vouch for; a
    // download whose SHA-256 is not the file's is deleted. False, doing
    // nothing, while a job runs.
    bool installMistralTrunk4();
    bool mistralTrunk4InstallRunning() const { return m_mistralTrunk4Job && modelInstallRunning(); }
    Signal<ModelInstallProgress> mistralTrunk4Progress;
    Signal<ModelInstallResult> mistralTrunk4Finished;
    // Whether the file at `path` is the side file, as far as is known
    // without reading it now: Yes for mistralTrunk4File() where the cache
    // vouches for it, and for a file checkMistralTrunk4File() found right
    // that nothing has written since; No for no file, one of another size,
    // or one found wrong; Unknown for a file of its size not looked at yet.
    enum class Trunk4Match { No, Yes, Unknown };
    Trunk4Match mistralTrunk4Match(const std::string& path) const;
    // Hashes the file at `path` on a thread, where it is of the side file's
    // size, and keeps the answer for mistralTrunk4Match(); then
    // mistralTrunk4Checked(path). A check under way of another file stops.
    void checkMistralTrunk4File(const std::string& path);
    bool mistralTrunk4Checking(const std::string& path) const;
    Signal<std::string> mistralTrunk4Checked;
    // For the tests: the side file (its base URL is the checkpoint's).
    void setMistralTrunk4Manifest(ModelManifest manifest) { m_mistralTrunk4Manifest = std::move(manifest); }

    // ---- what is there ----
    const Installation& installation() const { return m_installation; }
    // Reads the installation again; quick, no hashing.
    void reinspect();
    Signal<> installationChanged;

    // ---- this PC ----
    // Checked for the Qwen server's needs; `cascadeOnly`: for Nemotron
    // Cascade-3's, which are far smaller (PcCheck::cascadeLimits()); always
    // where the build has no Qwen server.
    void checkPc(bool cascadeOnly = false);
    bool pcCheckRunning() const { return m_pcCheckRunning; }
    // The last check, or the one under way, was for Cascade-3 alone.
    bool pcCheckForCascade() const { return m_pcCheckForCascade; }
    // The last check's items; empty before the first.
    const std::vector<PcCheckItem>& pcCheck() const { return m_pcCheck; }
    // Takes `items` as the last check's answer, as a check does: for the
    // tests.
    //
    // On a PC with 64 GB (PcCheck::sixtyFourGb) whose server is installed
    // and takes --plan and --tables-gpu, with the model there and the
    // server not starting or stopping, the check is through only once the
    // server's dry run of the settings it is to start with has judged the
    // row of the memory the model needs ("windowsMemory"; "memoryFree" on
    // Linux): its share range and needs rather than the application's
    // estimate. Beside a running server the dry run is asked with its port
    // and taken only where it counted that server as stopped.
    void setPcCheck(std::vector<PcCheckItem> items);
    Signal<> pcChecked;

    // ---- the memory the model takes ----
    // Asks the installed server what a start with the saved settings would
    // take of this PC's memory as it is now (its dry run, --plan), on a
    // thread, with the port of a server that runs (servingPort()). Nothing
    // -- the last answer dropped -- where the server does not take --plan
    // (0.4.2 and before) or has not said yet what it takes, where it is
    // starting or stopping, a job runs, or the model is not all there; nor
    // where it runs and the plan did not count it as stopped
    // (MemoryPlan::runningCounted: servers from 0.4.6 under Windows), as
    // its figures then hold the running server's memory.
    void checkMemory();
    bool memoryCheckRunning() const { return m_memoryChecking; }
    // The last answer; nothing before the first, or where none was had.
    const std::optional<MemoryPlan>& memoryPlan() const { return m_memoryPlan; }
    // The same of the Mistral or the Cascade server with its kept settings,
    // whichever is the active one. Its plan only where it has figures: the
    // older servers have none.
    void checkOwnMemory(ServerKind kind);
    bool ownMemoryCheckRunning() const { return m_ownMemoryChecking; }
    const std::optional<MemoryPlan>& ownMemoryPlan(ServerKind kind) const;
    // Of either.
    Signal<> memoryChecked;

    // ---- the server's release ----
    // Asks GitHub for the latest release.
    void fetchRelease();
    // Where fetchRelease asks (GitHub's API by default): the tests' own
    // loopback server.
    void setReleaseUrl(std::string url) { m_releaseUrl = std::move(url); }
    bool releaseFetching() const { return m_releaseFetching; }
    const std::optional<ServerReleaseInfo>& release() const { return m_release; }
    const std::string& releaseError() const { return m_releaseError; }
    Signal<> releaseChanged;

    // ---- the active server's update, whichever it is ----
    // Whether its program is the application's to update: the Qwen server's
    // installation, another server in its own folder (mistralRoot(),
    // cascadeRoot()), not one in a folder of the user's.
    bool updatable() const;
    // Asks for its latest release (releaseChanged, mistralReleaseChanged,
    // cascadeReleaseChanged); nothing where it is not updatable().
    void checkForUpdate();
    bool updateChecking() const;
    // Asked before, whatever the answer.
    bool updateChecked() const;
    // The latest release's version; "" before one is found.
    std::string updateVersion() const;
    // It is newer than the installed server.
    bool updateAvailable() const;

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
    // files checkpoint `checkpoint` installs ("": the installation's). The
    // answer names the model folder in it (SourceScan::modelFolder): the
    // one folder that holds the checkpoint's own files.
    void scanModelSource(const std::string& folder, const std::string& checkpoint = {});
    bool modelSourceScanning() const { return m_scanRunning; }
    Signal<std::string, ModelInstaller::SourceScan> modelSourceScanned;
    // Puts the model's files in place: from `sourceFolder` where it has
    // them, downloaded where not; those of checkpoint `checkpoint` ("": the
    // installation's), whose job removes the other checkpoint's shards
    // once all of them are in place.
    //
    // `modelFolder` says where the checkpoint's files are to be: not
    // given, where they are now (the model folder in use, or the
    // installation's own); "", the installation's own folder; a path,
    // that folder -- a model folder, whose files are checked and used where
    // they are and completed there, and which settings.json names from
    // then on (modelDir; the server is started with --model-dir).
    // settings.json is written when the job has put every file in place --
    // at once where no model is in place yet, so that a download that is
    // stopped goes on in the same folder after a restart. Going to a model
    // folder, the copy in the installation's own folder is removed at the
    // job's end; leaving one, its files stay where they are and are taken
    // from there rather than downloaded.
    //
    // A file of the model folder that is not this version's is left as it
    // is, and the job's result names it (ModelInstallResult::differing),
    // unless `replace` holds its key: the files the user agreed to have
    // replaced (ModelInstallOptions::replaceInModelFolder).
    //
    // False, doing nothing, without a manifest, for a checkpoint it does
    // not offer, for a model folder with a server that takes no
    // --model-dir, or while a job or the server runs.
    bool installModels(const std::string& sourceFolder, const std::string& checkpoint = {},
                       const std::optional<std::string>& modelFolder = std::nullopt,
                       const std::vector<std::string>& replace = {});
    // Whether the dense W4 side file is used: writes settings.json's w4
    // (as false, or the key left out for on) and goes by it at once -- off,
    // the file is no longer needed for the model to be in place (one that
    // is there stays where it is); on, it is needed again, and the setup's
    // download fetches it. False, `error` saying why, while a model job
    // runs or where the file could not be written.
    bool setSideFileWanted(bool on, std::string* error = nullptr);
    // Whether the installed server can be told to leave the side file
    // unused (--no-w4, servers after 0.4.8); one that cannot uses the file
    // wherever it is there. True until the server has said what it takes.
    bool sideFileSwitchSupported() const;
    // Whether the server goes without the side file by the settings saved:
    // its manifest has one, settings.json turns it off, and the server can
    // be told so or has no file to use anyway. What the App warns of as
    // slower writing and reading.
    bool sideFileOff() const;

    // The installation's own folder for the checkpoint's files
    // (<root>/models/<checkpointDir>).
    std::string ownModelFolder() const;
    // Whether the installed server can be given a model folder: it takes
    // --model-dir (0.2.1 and later), or has not said yet what it takes.
    bool modelFolderSupported() const;
    // The model folder for a folder the user picked for the files of
    // `checkpoint` ("": the installation's): the folder itself where it
    // holds one of the checkpoint's files already (or the .part of one of
    // its shards); else a folder in it named after the checkpoint's
    // Hugging Face repository, '/' as '-' ("nvidia-Qwen4-35B-A3B-NVFP4";
    // "<dir>-<id>" where the manifest names no repository) -- so picking
    // D:/Models downloads to a folder of the checkpoint's own rather than
    // among whatever else is there. "" -- the installation's own -- for a
    // folder in the installation's models folder.
    std::string modelFolderFor(const std::string& picked, const std::string& checkpoint = {}) const;
    // What is there of the files `checkpoint` installs, with the
    // checkpoint's own in `modelFolder` ("": the installation's own).
    ModelInstaller::Status inspectModels(const std::string& checkpoint,
                                         const std::string& modelFolder) const;
    // The name of a *.safetensors in `folder` that is not one of
    // `checkpoint`'s files, which rules the folder out as its model
    // folder; "" for none.
    std::string foreignWeights(const std::string& folder, const std::string& checkpoint = {}) const;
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
    // Whether the installed server is one whose kv8, wide copy rounds,
    // snapshot stride and 16-bit index copy are on by default
    // (after 0.4.8): its --help says so (ServerOptions::newDefaults), or,
    // until it has answered, its version. The settings are read for it
    // (ServerSettings::newDefaults), and read again when the answer says
    // otherwise.
    bool serverHasNewDefaults() const;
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
    // Writes `folder` to settings.json as the model folder ("" takes the
    // key away). True where the file says so now.
    bool writeModelFolder(const std::string& folder, std::string* error);
    // Finds out what the installed server takes: from the settings where
    // they know this program, from the program itself otherwise.
    void detectServerOptions();
    // The PC check's answer taken, the server's dry run asked first where
    // setPcCheck() says.
    void finishPcCheck(std::vector<PcCheckItem> items);
    // No server, or one that runs: not one starting or stopping, whose
    // memory moves while a plan is made.
    bool canPlanBesideServer() const;

    // The options kept of the Mistral or the Cascade server's program, with
    // its version, and how they are kept: under what tells the program from
    // any other.
    ServerOptions keptOptions(ServerKind kind, std::string* version = nullptr) const;
    void keepOptions(ServerKind kind, const std::string& key, const std::string& version,
                     const ServerOptions& options);
    // What its program `exe` takes, whether that server is the active one
    // or not; not known where it was not asked yet.
    ServerOptions ownOptions(ServerKind kind, const std::string& exe) const;
    // The Mistral server's part of reinspect(), and its program for the
    // process.
    void inspectMistral(Installation& found);
    std::optional<ServerProgram> mistralProgram() const;
    // The same for the Cascade server.
    void inspectCascade(Installation& found);
    std::optional<ServerProgram> cascadeProgram() const;
    // The two downloads that go beside a checkpoint, the Mistral server's
    // side file and the Cascade server's draft model, into <root>/models;
    // the cache keeps its word on the files of that checkpoint.
    struct SideJob {
        // For the log.
        const char* what;
        std::string root;
        const ModelManifest& files;
        const ModelManifest& checkpoint;
        const std::string& baseUrl;
        bool& running;
        Signal<ModelInstallProgress>& progress;
        Signal<ModelInstallResult>& finished;
    };
    bool installBeside(const SideJob& job);
    // The switch's second half, once the old server has stopped.
    void finishSwitch();
    // The application's settings' kind, without a look at the files.
    void storeKind(ServerKind kind);

    ServerAppSettings* m_settings;
    Installation m_installation;

    bool m_switching = false;
    ServerKind m_switchTarget = ServerKind::Qwen;
    std::string m_switchError;
    BackgroundTask m_mistralProbeTask;
    bool m_mistralProbing = false;
    // The Mistral server's version, from its --help.
    std::string m_mistralVersion;
    std::string m_mistralReleaseUrl = MistralRelease::kLatestUrl;
    BackgroundTask m_mistralReleaseTask;
    bool m_mistralReleaseFetching = false;
    bool m_mistralReleaseKnown = false;
    MistralRelease::Lookup m_mistralRelease;
    // The package installer runs for the Mistral server; the model
    // installer for its checkpoint.
    bool m_mistralPackage = false;
    bool m_mistralModelJob = false;
    ModelManifest m_mistralManifest = MistralModel::manifest();
    std::string m_mistralModelBaseUrl = "https://huggingface.co";
    // The model installer runs for the 4-bit side file; the files of other
    // names checked for being it, each as it was when hashed, and the one
    // being hashed ("" none).
    bool m_mistralTrunk4Job = false;
    ModelManifest m_mistralTrunk4Manifest = MistralModel::trunk4Manifest();
    struct HashedFile {
        std::string path;
        int64_t size = 0;
        int64_t ticks = 0;
        bool right = false;
    };
    std::vector<HashedFile> m_trunk4Hashed;
    BackgroundTask m_trunk4CheckTask;
    std::string m_trunk4Checking;
    // What the Mistral server that runs was started with, as far as the
    // application knows: the settings it last configured the process with.
    MistralSettings m_mistralRunning;
    // The same for the Cascade server.
    BackgroundTask m_cascadeProbeTask;
    bool m_cascadeProbing = false;
    // The program cascadeOptions() asked, once.
    std::string m_cascadeAsked;
    std::string m_cascadeVersion;
    CascadeSettings m_cascadeRunning;
    std::string m_cascadeReleaseUrl = CascadeRelease::kLatestUrl;
    BackgroundTask m_cascadeReleaseTask;
    bool m_cascadeReleaseFetching = false;
    bool m_cascadeReleaseKnown = false;
    MistralRelease::Lookup m_cascadeRelease;
    // The package installer runs for the Cascade server.
    bool m_cascadePackage = false;
    // A port another server has: the next free of theirs instead, as the
    // Cascade server is set up.
    void takeFreeCascadePort();
    // The model installer runs for its checkpoint.
    bool m_cascadeModelJob = false;
    ModelManifest m_cascadeManifest = CascadeModel::manifest();
    std::string m_cascadeModelBaseUrl = "https://huggingface.co";
    // And for its draft model.
    bool m_cascadeDraftJob = false;
    ModelManifest m_cascadeDraftManifest = CascadeModel::draftManifest();

    std::vector<PcCheckItem> m_pcCheck;
    bool m_pcCheckRunning = false;
    bool m_pcCheckForCascade = false;
    BackgroundTask m_pcPlanTask;

    BackgroundTask m_memoryTask;
    bool m_memoryChecking = false;
    std::optional<MemoryPlan> m_memoryPlan;
    BackgroundTask m_ownMemoryTask;
    bool m_ownMemoryChecking = false;
    ServerKind m_ownPlanOf = ServerKind::Qwen;
    std::optional<MemoryPlan> m_ownPlan;

    BackgroundTask m_releaseTask;
    bool m_releaseFetching = false;
    std::string m_releaseUrl = ServerRelease::kLatestUrl;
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
