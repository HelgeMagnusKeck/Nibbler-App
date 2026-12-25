#include "ServerController.h"
#include "SideFileCheck.h"

#include "core/MainThread.h"
#include "core/logging/LogCategories.h"
#include "core/logging/LogManager.h"
#include "core/settings/ServerAppSettings.h"
#include "core/utils/Paths.h"
#include "core/utils/Sha256.h"
#include "core/utils/StringUtils.h"
#include "server/VerifiedCache.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <functional>
#include <system_error>

namespace nibbler {

namespace {

// How often the running server is asked for its numbers.
constexpr int kPollIntervalMs = 1000;

// The folder the server reads the checkpoint from under --models, which
// --model-dir stands in for: what a manifest without a choice of
// checkpoint (packages before 0.4.3) leaves unsaid.
const char* const kServerCheckpointDir = "qwen4-nvfp4";

bool isFolder(const std::string& path)
{
    std::error_code error;
    return !path.empty() && std::filesystem::is_directory(Paths::toFsPath(path), error);
}

// The manifest's folder for the checkpoint's files: the one its choice
// is about, else the server's own where the manifest has files there.
std::string checkpointDirOf(const ModelManifest& manifest)
{
    if (manifest.checkpoints)
        return manifest.checkpoints->dir;
    for (const ModelFile& file : manifest.files)
        if (toLower(file.dir) == kServerCheckpointDir)
            return file.dir;
    return {};
}

// The names of every file a checkpoint of `manifest` may have left in
// the checkpoint folder: those of each choice, and of "files".
std::vector<std::string> checkpointFileNames(const ModelManifest& manifest, const std::string& dir)
{
    std::vector<std::string> names;
    for (const ModelFile& file : manifest.files)
        if (toLower(file.dir) == toLower(dir))
            names.push_back(file.name);
    if (manifest.checkpoints)
        for (const ModelCheckpoint& choice : manifest.checkpoints->choices)
            for (const ModelFile& file : choice.files)
                names.push_back(file.name);
    return names;
}

// A name for a folder from a Hugging Face repository's: "org/name" as
// "org-name", whatever a file name cannot hold as '-'.
std::string folderNameFor(const std::string& repo)
{
    std::string name;
    for (const char c : repo) {
        const bool plain = std::isalnum(static_cast<unsigned char>(c)) || c == '.' || c == '_' || c == '-';
        name += plain ? c : '-';
    }
    while (!name.empty() && (name.back() == '.' || name.back() == '-'))
        name.pop_back();
    return name;
}

// What a server's options are kept for: its version, and its program's
// size and time, so that a new build -- of the same version, even -- is
// asked again; and how the App reads --help ("|2": also the "--no-..."
// named in passing), so that a list an older App read is read again.
// Empty where the program cannot be read.
std::string programKey(const ServerLayout& layout, const InstalledServer& server)
{
    std::error_code error;
    const std::filesystem::path exe = Paths::toFsPath(layout.exe());
    const auto size = std::filesystem::file_size(exe, error);
    if (error)
        return {};
    const auto time = std::filesystem::last_write_time(exe, error);
    if (error)
        return {};
    return server.version + "|" + std::to_string(size) + "|"
           + std::to_string(time.time_since_epoch().count()) + "|2";
}

// What the polls, the stop, the pages and the benchmark go by, from the
// Cascade server's own settings: one request at a time where the server
// (`options`) does not take more, whatever is kept.
void takeOver(ServerSettings& to, const CascadeSettings& from, const ServerOptions& options)
{
    to.port = from.port;
    to.listen = from.listen;
    to.apiKey = from.apiKey;
    to.ctx = from.ctx;
    to.slots = options.supports(CascadeFlags::kSlots) ? from.slots : 1;
}

} // namespace

const ModelInstaller::Status& ServerController::Installation::modelsFor(const std::string& id) const
{
    if (manifest && manifest->checkpoints) {
        const std::vector<ModelCheckpoint>& choices = manifest->checkpoints->choices;
        for (size_t i = 0; i < choices.size() && i < checkpointModels.size(); ++i)
            if (choices[i].id == id)
                return checkpointModels[i];
    }
    return models;
}

ModelFolder ServerController::Installation::placement() const
{
    ModelFolder place;
    if (!modelFolder.empty() && !checkpointDir.empty()) {
        place.dir = checkpointDir;
        place.folder = modelFolder;
    }
    return place;
}

ServerController::ServerController(ServerAppSettings* settings)
    : m_settings(settings)
{
    m_process.statusChanged.connect(this, [this](const ServerStatus& status) {
        onStatusChanged(status);
    });
    m_monitor.updated.connect(this, [this](const ServerStats& stats) { statsUpdated.emit(stats); });
    reinspect();
}

ServerController::~ServerController()
{
    m_releaseTask.stop();
    m_scanTask.stop();
    m_optionsTask.stop();
    m_memoryTask.stop();
    m_ownMemoryTask.stop();
    m_pcPlanTask.stop();
    m_mistralProbeTask.stop();
    m_cascadeProbeTask.stop();
    m_mistralReleaseTask.stop();
    m_cascadeReleaseTask.stop();
    m_trunk4CheckTask.stop();
}

// ---------------------------------------------------------------------
// Where, and what is there
// ---------------------------------------------------------------------

std::string ServerController::installFolder() const
{
    const std::string chosen = m_settings ? m_settings->installFolder() : std::string();
    return chosen.empty() ? ServerLayout::defaultRoot() : chosen;
}

bool ServerController::setInstallFolder(const std::string& folder)
{
    if (busy() || serverActive())
        return false;
    if (m_settings)
        m_settings->setInstallFolder(folder == ServerLayout::defaultRoot() ? std::string() : folder);
    reinspect();
    return true;
}

std::string ServerController::installFolderFor(const std::string& picked)
{
    if (picked.empty())
        return picked;
    if (ServerInstallation::inspect(ServerLayout(picked)).present)
        return picked;
    const size_t slash = picked.find_last_of('/');
    std::string name = slash == std::string::npos ? picked : picked.substr(slash + 1);
    std::transform(name.begin(), name.end(), name.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (name == "nibbler")
        return picked;
    // "D:/" keeps its one slash.
    return picked.back() == '/' ? picked + "Nibbler" : picked + "/Nibbler";
}

namespace {

// The model's part of `found`, whose server and settings are read: the
// manifest -- without the side file where the settings leave it out --,
// where the checkpoint's files are, and what is there of them.
void inspectModelFiles(const ServerLayout& where, ServerController::Installation& found)
{
    if (found.server.hasManifest) {
        std::string error;
        found.manifest = ModelManifest::load(where.manifestFile(), &error);
        found.manifestError = error;
        if (found.manifest) {
            // One checkpoint is offered, the manifest's default, also where
            // an older package offers another (ModelManifest).
            found.manifest = found.manifest->defaultCheckpointOnly();
            found.sideFiles = found.manifest->sideFiles();
            if (!found.sideFiles.empty())
                found.sideFile = ModelInstaller::inspect(where, found.manifest->sideFileOnly());
            // Left out: neither downloaded nor needed from here on.
            if (!found.settings.w4)
                found.manifest = found.manifest->withoutSideFile();
            const ModelManifest& manifest = *found.manifest;
            found.checkpointDir = checkpointDirOf(manifest);
            // The model folder, where settings.json names one that is not
            // the installation's own: the files are looked for there, as
            // the server is started to read them there. One that is gone
            // holds nothing, so the model is not in place.
            if (!found.checkpointDir.empty() && !found.settings.modelDir.empty()) {
                const std::string folder = ModelFolder::normalized(found.settings.modelDir);
                if (!ModelFolder::same(folder, where.modelsDir() + "/" + found.checkpointDir)) {
                    found.modelFolder = folder;
                    found.modelFolderMissing = !isFolder(folder);
                }
            }
            const ModelFolder place = found.placement();
            if (!found.checkpointDir.empty())
                found.ownCopyBytes = ModelInstaller::ownCopyBytes(
                    where, found.checkpointDir, checkpointFileNames(manifest, found.checkpointDir));
            found.checkpoint = ModelInstaller::preferredCheckpoint(where, manifest, found.modelFolder);
            found.models =
                ModelInstaller::inspect(where, manifest.withCheckpoint(found.checkpoint), place);
            if (manifest.checkpoints) {
                for (const ModelCheckpoint& choice : manifest.checkpoints->choices)
                    found.checkpointModels.push_back(
                        choice.id == found.checkpoint
                            ? found.models
                            : ModelInstaller::inspect(where, manifest.withCheckpoint(choice.id), place));
                // Either checkpoint, all there and checked, is a model in
                // place.
                for (size_t i = 0; i < found.checkpointModels.size() && !found.models.complete(); ++i) {
                    if (found.checkpointModels[i].complete()) {
                        found.checkpoint = manifest.checkpoints->choices[i].id;
                        found.models = found.checkpointModels[i];
                    }
                }
            }
        }
    }
}

// Whether settings.json's W4 file is the side file, where it names one
// that is there: a checkpoint's shard picked in its place is a file too.
void inspectW4File(ServerController::Installation& found)
{
    found.w4FileProblem.clear();
    if (!found.settings.w4 || found.settings.w4File.empty())
        return;
    const SideFileCheck::Result w4 = SideFileCheck::onDisk(found.sideFiles).check(found.settings.w4File);
    if (w4.wrong())
        found.w4FileProblem = w4.problem;
}

// See serverHasNewDefaults(): by the server's own list where it has
// answered, by its version until then.
bool newDefaultsOf(const InstalledServer& server, const ServerOptions& options)
{
    if (options.known)
        return options.newDefaults();
    return server.present && !server.version.empty()
           && ServerRelease::compareVersions(server.version, "0.4.8") > 0;
}

} // namespace

int64_t ServerController::Installation::sideFileBytes() const
{
    int64_t total = 0;
    for (const ModelFile& file : sideFiles)
        total += file.size;
    return total;
}

void ServerController::reinspect()
{
    if (kind() != ServerKind::Qwen) {
        Installation found;
        if (kind() == ServerKind::Cascade)
            inspectCascade(found);
        else
            inspectMistral(found);
        m_installation = std::move(found);
        configureProcess();
        detectServerOptions();
        installationChanged.emit();
        return;
    }
    const ServerLayout where = layout();
    Installation found;
    found.server = ServerInstallation::inspect(where);
    // First: the settings say where the checkpoint's files are, and
    // whether the side file is one of them.
    found.settings = ServerInstallation::readSettings(where, nullptr, newDefaultsOf(found.server, m_serverOptions));
    inspectModelFiles(where, found);
    inspectW4File(found);
    m_installation = std::move(found);
    configureProcess();
    detectServerOptions();
    installationChanged.emit();
}

namespace {

// What tells a server's program in a folder of its own from another, or
// from itself after an update: its path, size and time, with the kind; ""
// where it is not there.
std::string ownProgramKey(ServerKind kind, const std::string& program)
{
    if (program.empty())
        return {};
    std::error_code error;
    const std::filesystem::path exe = Paths::toFsPath(program);
    const auto size = std::filesystem::file_size(exe, error);
    const auto time = error ? std::filesystem::file_time_type() : std::filesystem::last_write_time(exe, error);
    return error ? std::string()
                 : std::string(ServerKinds::key(kind)) + "|" + program + "|" + std::to_string(size) + "|"
                       + std::to_string(time.time_since_epoch().count());
}

} // namespace

ServerOptions ServerController::keptOptions(ServerKind which, std::string* version) const
{
    // Kept as "<version>\t<options>".
    const bool cascade = which == ServerKind::Cascade;
    const std::string text = !m_settings ? std::string()
                           : cascade     ? m_settings->cascadeServerOptions()
                                         : m_settings->mistralServerOptions();
    const size_t tab = text.find('\t');
    if (version)
        *version = tab == std::string::npos ? std::string() : text.substr(0, tab);
    const ServerOptions listed = ServerOptions::fromText(tab == std::string::npos ? text : text.substr(tab + 1));
    return cascade ? CascadeCheck::actedOn(listed) : listed;
}

void ServerController::keepOptions(ServerKind which, const std::string& key, const std::string& version,
                                   const ServerOptions& options)
{
    if (!m_settings)
        return;
    const std::string text = version + "\t" + options.toText();
    if (which == ServerKind::Cascade) {
        m_settings->setCascadeServerOptions(text);
        m_settings->setCascadeServerOptionsOf(key);
    } else {
        m_settings->setMistralServerOptions(text);
        m_settings->setMistralServerOptionsOf(key);
    }
}

ServerOptions ServerController::ownOptions(ServerKind which, const std::string& exe) const
{
    if (m_installation.kind == which)
        return m_serverOptions;
    const std::string key = m_settings ? ownProgramKey(which, exe) : std::string();
    if (key.empty()
        || key != (which == ServerKind::Cascade ? m_settings->cascadeServerOptionsOf()
                                                : m_settings->mistralServerOptionsOf()))
        return {};
    return keptOptions(which);
}

void ServerController::detectServerOptions()
{
    const ServerLayout where = layout();
    // One in a folder of the user's own, whose --help says what it is.
    const bool own = !m_installation.isQwen();
    std::string key;
    if (own && m_installation.server.present) {
        // Its folder is the user's: the program's path, size and time, with
        // the kind, so that no list is taken for another's.
        key = ownProgramKey(m_installation.kind,
                            m_installation.isCascade() ? m_installation.cascade.exe : m_installation.mistral.exe);
    } else if (!own && m_installation.server.present) {
        key = programKey(where, m_installation.server);
    }
    // Known, or being asked, for this program already.
    if (!key.empty() && key == m_serverOptionsOf)
        return;
    m_serverOptionsOf = key;
    m_optionsTask.cancel();

    const auto apply = [this](const ServerOptions& options) {
        if (options == m_serverOptions)
            return;
        m_serverOptions = options;
        m_process.setServerOptions(options);
        if (!m_installation.isQwen()) {
            if (m_installation.isCascade())
                takeOver(m_installation.settings, m_installation.cascade.settings, options);
            // Its command line leaves out what it does not take.
            if (!serverActive())
                configureProcess();
            serverOptionsChanged.emit();
            return;
        }
        // Of the other generation after all: what a key left out of
        // settings.json means is another thing.
        if (serverHasNewDefaults() != m_installation.settings.newDefaults) {
            m_installation.settings =
                ServerInstallation::readSettings(layout(), nullptr, serverHasNewDefaults());
            if (!serverActive())
                configureProcess();
            serverOptionsChanged.emit();
            installationChanged.emit();
            return;
        }
        serverOptionsChanged.emit();
    };
    if (key.empty()) {
        apply(ServerOptions());
        return;
    }
    if (own) {
        const bool cascade = m_installation.isCascade();
        std::string& version = cascade ? m_cascadeVersion : m_mistralVersion;
        if (m_settings
            && (cascade ? m_settings->cascadeServerOptionsOf() : m_settings->mistralServerOptionsOf()) == key) {
            std::string of;
            const ServerOptions kept = keptOptions(m_installation.kind, &of);
            if (kept.known) {
                version = of;
                m_installation.server.version = version;
                apply(kept);
                return;
            }
        }
        apply(ServerOptions());
        const std::string exe = cascade ? m_installation.cascade.exe : m_installation.mistral.exe;
        m_optionsTask.start([this, exe, key, apply, cascade](const std::atomic<bool>& cancelled) {
            struct Answer {
                ServerOptions options;
                std::string version;
                std::string problem;
            } found;
            if (cascade) {
                const CascadeCheck::ServerProbe probe = CascadeCheck::probe(exe);
                found = { probe.options, probe.version, probe.problem };
            } else {
                const MistralCheck::ServerProbe probe = MistralCheck::probe(exe);
                found = { probe.options, probe.version, probe.problem };
            }
            if (cancelled.load())
                return;
            postSelf([this, key, found, apply, cascade] {
                if (key != m_serverOptionsOf)
                    return;
                const char* name = ServerKinds::modelName(cascade ? ServerKind::Cascade : ServerKind::Mistral);
                if (!found.options.known) {
                    logWarning(lcServer) << name << "server: its options could not be read:" << found.problem;
                    m_serverOptionsOf.clear();
                    return;
                }
                logInfo(lcServer) << name << "server" << found.version << "takes" << found.options.toText();
                (cascade ? m_cascadeVersion : m_mistralVersion) = found.version;
                m_installation.server.version = found.version;
                keepOptions(cascade ? ServerKind::Cascade : ServerKind::Mistral, key, found.version, found.options);
                apply(found.options);
                installationChanged.emit();
            });
        });
        return;
    }
    if (m_settings && m_settings->serverOptionsOf() == key) {
        const ServerOptions kept = ServerOptions::fromText(m_settings->serverOptions());
        if (kept.known) {
            apply(kept);
            return;
        }
    }
    apply(ServerOptions());
    const std::string exe = where.exe();
    m_optionsTask.start([this, exe, key, apply](const std::atomic<bool>& cancelled) {
        std::string why;
        const ServerOptions found = ServerOptions::probe(exe, &why);
        if (cancelled.load())
            return;
        postSelf([this, key, found, why, apply] {
            // Another program since, or another folder.
            if (key != m_serverOptionsOf)
                return;
            if (!found.known) {
                logWarning(lcServer) << "the server's options could not be read:" << why;
                // Asked again at the next look at the installation.
                m_serverOptionsOf.clear();
                return;
            }
            logInfo(lcServer) << "the server takes" << found.toText();
            if (m_settings) {
                m_settings->setServerOptions(found.toText());
                m_settings->setServerOptionsOf(key);
            }
            apply(found);
        });
    });
}

bool ServerController::saveSettings(const ServerSettings& settings, std::string* error)
{
    if (!m_installation.isQwen()) {
        if (error)
            *error = std::string(ServerKinds::modelName(m_installation.kind))
                   + "'s server keeps its settings in Nibbler's own.";
        return false;
    }
    const ServerLayout where = layout();
    const bool sideFileWas = m_installation.settings.w4;
    if (!ServerInstallation::writeSettings(where, settings, error))
        return false;
    // As the file has them now, which is what the server's own start
    // script would start it with.
    m_installation.settings = ServerInstallation::readSettings(where, nullptr, serverHasNewDefaults());
    // The side file in or out: the model's files are another list now.
    if (m_installation.settings.w4 != sideFileWas) {
        Installation found;
        found.server = m_installation.server;
        found.settings = m_installation.settings;
        inspectModelFiles(where, found);
        m_installation = std::move(found);
        logInfo(lcServer) << (m_installation.settings.w4 ? "the W4 side file is used again"
                                                         : "the W4 side file is left out");
    }
    inspectW4File(m_installation);
    // A server that is up goes on with what it was started with: its
    // port, its key, for the stop and the numbers.
    if (!serverActive())
        configureProcess();
    installationChanged.emit();
    return true;
}

bool ServerController::restartNeeded() const
{
    if (!serverActive())
        return false;
    if (m_installation.isMistral())
        return m_mistralRunning != m_installation.mistral.settings;
    if (m_installation.isCascade())
        return m_cascadeRunning != m_installation.cascade.settings;
    // Which generation the settings were read for is no setting: the
    // server learned to be newer is running what it ran.
    ServerSettings running = m_process.settings();
    running.newDefaults = m_installation.settings.newDefaults;
    return running != m_installation.settings;
}

void ServerController::restart()
{
    if (!serverActive()) {
        start();
        return;
    }
    if (status().state == ServerState::Stopping) {
        m_restartPending = true;
        return;
    }
    m_restartPending = true;
    stop();
}

int ServerController::servingPort() const
{
    return serverActive() ? m_process.settings().port : m_installation.settings.port;
}

std::string ServerController::servingApiKey() const
{
    return serverActive() ? m_process.settings().apiKey : m_installation.settings.apiKey;
}

void ServerController::configureProcess()
{
    if (!m_installation.isQwen()) {
        // No layout of the Qwen server's: the program as the settings make
        // its line.
        const bool cascade = m_installation.isCascade();
        m_process.setLayout(ServerLayout());
        m_process.setSettings(m_installation.settings);
        m_process.setProgram(cascade ? cascadeProgram() : mistralProgram());
        m_mistralRunning = m_installation.mistral.settings;
        m_cascadeRunning = m_installation.cascade.settings;
        m_process.setExpectedLoadBytes(cascade ? m_installation.cascade.model.bytes
                                               : m_installation.mistral.model.bytes);
        if (m_settings)
            m_process.setPreviousLoadSeconds((cascade ? m_settings->cascadeLoadMilliseconds()
                                                      : m_settings->mistralLoadMilliseconds())
                                             / 1000.0);
        m_monitor.setEndpoint(m_installation.settings.port, m_installation.settings.apiKey);
        return;
    }
    m_process.setLayout(layout());
    m_process.setSettings(m_installation.settings);
    m_process.setProgram(std::nullopt);
    m_process.setExpectedLoadBytes(m_installation.manifest ? m_installation.models.bytesTotal : 0);
    if (m_settings)
        m_process.setPreviousLoadSeconds(m_settings->loadMilliseconds() / 1000.0);
    m_monitor.setEndpoint(m_installation.settings.port, m_installation.settings.apiKey);
}

bool ServerController::busy() const
{
    return installing();
}

// ---------------------------------------------------------------------
// This PC
// ---------------------------------------------------------------------

void ServerController::checkPc(bool cascadeOnly)
{
    if (m_pcCheckRunning)
        return;
    // The rows, and the package that says what it needs, of the server the
    // setup installs.
    const bool qwen = ServerKinds::has(ServerKind::Qwen);
    cascadeOnly = cascadeOnly || !qwen;
    m_pcCheckRunning = true;
    m_pcCheckForCascade = cascadeOnly;
    pcChecked.emit();
    // What a download would not have to write again: the files there, and
    // the parts of those it stopped in.
    const ModelInstaller::Status models = cascadeOnly ? inspectCascadeModel({}) : m_installation.models;
    PcCheck::runAsync(this, qwen ? layout() : ServerLayout(cascadeRoot()), models.bytesPresent + models.bytesPartial,
                      [this](std::vector<PcCheckItem> items) { finishPcCheck(std::move(items)); },
                      cascadeOnly ? PcCheck::cascadeLimits() : PcCheckLimits());
}

void ServerController::setPcCheck(std::vector<PcCheckItem> items)
{
    finishPcCheck(std::move(items));
}

void ServerController::finishPcCheck(std::vector<PcCheckItem> items)
{
    // The row of the memory the model needs, which the server's dry run
    // can judge with its own figures.
#ifdef _WIN32
    static constexpr const char* kMemoryRow = "windowsMemory";
#else
    static constexpr const char* kMemoryRow = "memoryFree";
#endif
    const bool hasRow = std::any_of(items.begin(), items.end(),
                                    [](const PcCheckItem& item) { return item.id == kMemoryRow; });
    if (m_pcCheckForCascade || !m_installation.isQwen() || !PcCheck::sixtyFourGb(items) || !hasRow
        || !m_installation.ready() || busy() || !canPlanBesideServer()
        || !m_serverOptions.supports("--plan") || !m_serverOptions.supports("--tables-gpu")) {
        m_pcCheck = std::move(items);
        m_pcCheckRunning = false;
        pcChecked.emit();
        return;
    }
    // A PC with 64 GB: the server is asked what the settings it is to
    // start with take -- those for 64 GB, which the setup applies, unless
    // the user's own -- and the share they need, before the check is
    // through.
    m_pcCheckRunning = true;
    const ServerLayout where = layout();
    const ServerSettings saved = m_installation.settings;
    const ServerOptions options = m_serverOptions;
    const ServerMemory::SixtyFourGbChoice choice = ServerMemory::sixtyFourGb(saved, options);
    ServerSettings settings = choice.own ? saved : choice.settings;
    settings.port = servingPort();
    const bool running = serverActive();
    m_pcPlanTask.start([this, where, settings, options, running,
                        items = std::move(items)](const std::atomic<bool>& cancelled) mutable {
        std::string error;
        std::optional<MemoryPlan> plan = ServerMemory::runPlan(where, settings, options, &error,
                                                                [&cancelled] { return cancelled.load(); });
        if (cancelled.load())
            return;
        postSelf([this, plan = std::move(plan), items = std::move(items), error = std::move(error),
                  running]() mutable {
            if (plan && running && !plan->runningCounted) {
                // Its figures hold the running server's memory: the row by
                // the app's own figures stays.
                logInfo(lcServer) << "the server's plan for 64 GB did not count the running server as stopped";
            } else if (plan) {
                for (PcCheckItem& item : items)
                    if (item.id == kMemoryRow)
                        item = ServerMemory::check(*plan);
            } else {
                // The row by the app's own figures stays.
                logWarning(lcServer) << "the server's plan for 64 GB could not be had:" << error;
            }
            m_pcCheck = std::move(items);
            m_pcCheckRunning = false;
            pcChecked.emit();
        });
    });
}

// ---------------------------------------------------------------------
// The memory the model takes
// ---------------------------------------------------------------------

void ServerController::checkMemory()
{
    if (m_memoryChecking)
        return;
    // The Qwen server's alone: the setup's verdict and the settings for
    // 64 GB are its. The Mistral 5 Nano server's settings page asks its
    // own plans, where its --plan answers with the parts (older ones have
    // none: their engine fits the context to the free GPU memory).
    if (!m_installation.isQwen() || !m_installation.ready() || busy() || !canPlanBesideServer()
        || !m_serverOptions.supports("--plan")) {
        if (m_memoryPlan) {
            m_memoryPlan.reset();
            memoryChecked.emit();
        }
        return;
    }
    m_memoryChecking = true;
    memoryChecked.emit();
    const ServerLayout where = layout();
    ServerSettings settings = m_installation.settings;
    // As every plan: the port of a server that runs, which servers from
    // 0.4.6 count as stopped.
    settings.port = servingPort();
    const ServerOptions options = m_serverOptions;
    const bool running = serverActive();
    m_memoryTask.start([this, where, settings, options, running](const std::atomic<bool>& cancelled) {
        std::string error;
        std::optional<MemoryPlan> plan = ServerMemory::runPlan(where, settings, options, &error,
                                                                [&cancelled] { return cancelled.load(); });
        if (cancelled.load())
            return;
        postSelf([this, plan = std::move(plan), error = std::move(error), running] {
            m_memoryChecking = false;
            m_memoryPlan = plan;
            // Beside a running server that was not counted as stopped
            // (an older server, Linux's) the figures hold its memory and
            // say nothing of a start: none, as before.
            if (plan && running && !plan->runningCounted) {
                logInfo(lcServer) << "memory plan: the running server was not counted as stopped; not shown";
                m_memoryPlan.reset();
            } else if (!plan)
                logWarning(lcServer) << "the server's memory plan could not be had:" << error;
            else if (plan->ok)
                logInfo(lcServer) << format("memory plan: %.1f GiB of the GPU's share, %.1f GiB pinned, a "
                                            "%.1f GiB cache, %d snapshots",
                                            plan->deviceBytes / (1024.0 * 1024 * 1024),
                                            plan->pinnedBytes / (1024.0 * 1024 * 1024), plan->kvGib,
                                            plan->snapshots);
            else
                logWarning(lcServer) << "memory plan: the server would not start:" << plan->error;
            memoryChecked.emit();
        });
    });
}

void ServerController::checkOwnMemory(ServerKind which)
{
    if (m_ownMemoryChecking && m_ownPlanOf == which)
        return;
    m_ownMemoryTask.cancel();
    m_ownMemoryChecking = false;
    m_ownPlan.reset();
    m_ownPlanOf = which;
    const bool cascade = which == ServerKind::Cascade;
    const std::string exe = which == ServerKind::Qwen || !m_settings
        ? std::string()
        : MistralCheck::findExe(cascade ? m_settings->cascadeServerFolder() : m_settings->mistralServerFolder());
    const ServerOptions options = ownOptions(which, exe);
    MistralCheck::ModelCheck model;
    if (!exe.empty() && (!options.known || options.supports("--plan")))
        model = cascade ? CascadeCheck::checkModel(m_settings->cascadeModelFolder())
                        : MistralCheck::checkModel(m_settings->mistralModelFolder());
    if (model.ok && !busy() && canPlanBesideServer()) {
        m_ownMemoryChecking = true;
        // The port of a server that runs, whichever it is: one that would
        // be stopped for this start is counted as stopped.
        std::function<std::vector<std::string>(const ServerOptions&)> arguments;
        if (cascade) {
            CascadeSettings settings = cascadeSettings();
            settings.port = servingPort();
            arguments = [settings, folder = model.folder](const ServerOptions& taken) {
                return CascadeCommand::arguments(settings, folder, taken);
            };
        } else {
            MistralSettings settings = mistralSettings();
            settings.port = servingPort();
            arguments = [settings, folder = model.folder](const ServerOptions& taken) {
                return MistralCommand::arguments(settings, folder, taken);
            };
        }
        const bool running = serverActive();
        m_ownMemoryTask.start([this, which, cascade, running, exe, options,
                               arguments = std::move(arguments)](const std::atomic<bool>& cancelled) {
            // What it takes, where that is not known yet: asked first.
            const ServerOptions taken = options.known ? options
                                      : cascade       ? CascadeCheck::probe(exe).options
                                                      : MistralCheck::probe(exe).options;
            std::string error = "it lists no --plan";
            std::optional<MemoryPlan> plan;
            if (taken.supports("--plan") && !cancelled.load())
                plan = ServerMemory::runPlanWith(exe, arguments(taken), &error,
                                                 [&cancelled] { return cancelled.load(); });
            if (cancelled.load())
                return;
            postSelf([this, which, running, plan = std::move(plan), error = std::move(error)] {
                if (which != m_ownPlanOf)
                    return;
                m_ownMemoryChecking = false;
                if (!plan)
                    logWarning(lcServer) << "the server's memory plan could not be had:" << error;
                // Only figures: a refusal without them may be a server that
                // has no plan (Mistral's up to 0.4.13), not one that would
                // not start. And none that hold a running server's.
                if (plan && plan->hasParts && (!running || plan->runningCounted))
                    m_ownPlan = plan;
                memoryChecked.emit();
            });
        });
    }
    memoryChecked.emit();
}

const std::optional<MemoryPlan>& ServerController::ownMemoryPlan(ServerKind which) const
{
    static const std::optional<MemoryPlan> none;
    return which == m_ownPlanOf ? m_ownPlan : none;
}

// ---------------------------------------------------------------------
// The release
// ---------------------------------------------------------------------

bool ServerController::updatable() const
{
    return m_installation.isQwen()
        || ModelFolder::same(serverFolder(), m_installation.isCascade() ? cascadeRoot() : mistralRoot());
}

void ServerController::checkForUpdate()
{
    if (!updatable())
        return;
    if (m_installation.isCascade())
        fetchCascadeRelease();
    else if (m_installation.isMistral())
        fetchMistralRelease();
    else
        fetchRelease();
}

bool ServerController::updateChecking() const
{
    return m_installation.isCascade()   ? m_cascadeReleaseFetching
           : m_installation.isMistral() ? m_mistralReleaseFetching
                                        : m_releaseFetching;
}

bool ServerController::updateChecked() const
{
    return m_installation.isCascade()   ? m_cascadeReleaseKnown
           : m_installation.isMistral() ? m_mistralReleaseKnown
                                        : m_release.has_value() || !m_releaseError.empty();
}

std::string ServerController::updateVersion() const
{
    const std::optional<ServerReleaseInfo>& found = m_installation.isCascade()   ? m_cascadeRelease.release
                                                  : m_installation.isMistral() ? m_mistralRelease.release
                                                                               : m_release;
    return found ? found->version : std::string();
}

void ServerController::fetchRelease()
{
    if (m_releaseFetching)
        return;
    m_releaseFetching = true;
    m_releaseError.clear();
    releaseChanged.emit();
    m_releaseTask.start([this, url = m_releaseUrl](const std::atomic<bool>&) {
        std::string error;
        std::optional<ServerReleaseInfo> found = ServerRelease::fetchLatest(&error, url);
        postSelf([this, found = std::move(found), error = std::move(error)] {
            m_releaseFetching = false;
            if (found) {
                m_release = found;
                m_releaseError.clear();
            } else {
                m_releaseError = error.empty() ? "The server's release could not be found." : error;
                logWarning(lcServer) << "the latest release could not be read:" << m_releaseError;
            }
            releaseChanged.emit();
        });
    });
}

bool ServerController::updateAvailable() const
{
    // A server in a folder of the user's own is the user's to update.
    const std::string found = updateVersion();
    if (found.empty() || !updatable() || !m_installation.serverPresent())
        return false;
    // A Qwen server that does not say its version is taken as older; the
    // others' come with their --help, a moment after the look at them.
    if (m_installation.server.version.empty())
        return m_installation.isQwen();
    return ServerRelease::compareVersions(found, m_installation.server.version) > 0;
}

// ---------------------------------------------------------------------
// Installing the server
// ---------------------------------------------------------------------

bool ServerController::installServer()
{
    if (!m_installation.isQwen() || !m_release || busy() || serverActive())
        return false;
    m_packageInstaller = std::make_unique<ServerPackageInstaller>(*m_release, layout());
    m_packageInstaller->progress.connect(this, [this](const PackageProgress& progress) {
        serverInstallProgress.emit(progress);
    });
    m_packageInstaller->finished.connect(this, [this](const PackageResult& result) {
        if (result.ok)
            logInfo(lcServer) << "server" << result.version << "installed";
        else if (!result.cancelled)
            logWarning(lcServer) << "the server could not be installed:" << result.error;
        reinspect();
        serverInstallFinished.emit(result);
    });
    m_packageInstaller->start();
    return true;
}

void ServerController::cancelServerInstall()
{
    if (m_packageInstaller)
        m_packageInstaller->cancel();
}

// ---------------------------------------------------------------------
// The model
// ---------------------------------------------------------------------

void ServerController::scanModelSource(const std::string& folder, const std::string& checkpoint)
{
    if (!m_installation.manifest)
        return;
    m_scanRunning = true;
    const ModelManifest manifest = m_installation.manifest->withCheckpoint(
        checkpoint.empty() ? m_installation.checkpoint : checkpoint);
    const ServerLayout where = layout();
    const std::string dir = m_installation.checkpointDir;
    m_scanTask.start([this, folder, manifest, where, dir](const std::atomic<bool>& cancelled) {
        ModelInstaller::SourceScan scan = ModelInstaller::scanSource(
            folder, manifest, where, [&cancelled] { return cancelled.load(); }, dir);
        if (cancelled.load())
            return;
        postSelf([this, folder, scan = std::move(scan)] {
            m_scanRunning = false;
            modelSourceScanned.emit(folder, scan);
        });
    });
}

bool ServerController::setSideFileWanted(bool on, std::string* error)
{
    if (modelInstallRunning()) {
        if (error)
            *error = "The model's files are being put in place.";
        return false;
    }
    if (m_installation.settings.w4 == on)
        return true;
    ServerSettings settings = ServerInstallation::readSettings(layout(), nullptr, serverHasNewDefaults());
    settings.w4 = on;
    return saveSettings(settings, error);
}

bool ServerController::serverHasNewDefaults() const
{
    return newDefaultsOf(m_installation.server, m_serverOptions);
}

bool ServerController::sideFileSwitchSupported() const
{
    return !m_serverOptions.known || m_serverOptions.supports("--no-w4");
}

bool ServerController::sideFileOff() const
{
    const Installation& installed = m_installation;
    if (!installed.hasSideFile() || installed.sideFileWanted())
        return false;
    const bool present = installed.sideFile.files > 0 && installed.sideFile.present == installed.sideFile.files;
    return sideFileSwitchSupported() || !present;
}

std::string ServerController::ownModelFolder() const
{
    return m_installation.checkpointDir.empty()
               ? layout().modelsDir()
               : layout().modelsDir() + "/" + m_installation.checkpointDir;
}

bool ServerController::modelFolderSupported() const
{
    return !m_serverOptions.known || m_serverOptions.supports("--model-dir");
}

std::string ServerController::modelFolderFor(const std::string& picked,
                                             const std::string& checkpoint) const
{
    if (picked.empty() || !m_installation.manifest || m_installation.checkpointDir.empty())
        return {};
    const ModelManifest& manifest = *m_installation.manifest;
    const std::string folder = ModelFolder::normalized(picked);
    // The installation's models folder, or anything in it, is Nibbler's own.
    const std::string models = toLower(ModelFolder::normalized(layout().modelsDir()));
    const std::string lower = toLower(folder);
    if (lower == models || startsWith(lower, models + "/"))
        return {};

    const std::string chosen = checkpoint.empty() ? m_installation.checkpoint : checkpoint;
    // The checkpoint's own folder already: one of its files is there with
    // its size, or a download of one of its shards was begun there. A
    // file that only shares a name (a config.json of something else) does
    // not make the folder the checkpoint's.
    for (const ModelFile& file : manifest.filesFor(chosen)) {
        if (toLower(file.dir) != toLower(m_installation.checkpointDir))
            continue;
        const std::string path = folder + "/" + file.name;
        std::error_code error;
        const auto size = std::filesystem::file_size(Paths::toFsPath(path), error);
        if (!error && static_cast<int64_t>(size) == file.size)
            return folder;
        if (toLower(file.name).ends_with(".safetensors") && Paths::isFile(path + ".part"))
            return folder;
    }
    const ModelCheckpoint* choice =
        manifest.checkpoints ? manifest.checkpoints->find(chosen) : nullptr;
    std::string name = choice ? folderNameFor(choice->repo) : std::string();
    if (name.empty())
        name = m_installation.checkpointDir + (chosen.empty() ? std::string() : "-" + chosen);
    // A folder that has the name already is the one meant.
    if (toLower(Paths::fileName(folder)) == toLower(name))
        return folder;
    return folder.back() == '/' ? folder + name : folder + "/" + name;
}

ModelInstaller::Status ServerController::inspectModels(const std::string& checkpoint,
                                                       const std::string& modelFolder) const
{
    if (!m_installation.manifest)
        return {};
    const std::string chosen = checkpoint.empty() ? m_installation.checkpoint : checkpoint;
    ModelFolder place;
    if (!modelFolder.empty() && !m_installation.checkpointDir.empty()) {
        place.dir = m_installation.checkpointDir;
        place.folder = modelFolder;
    }
    return ModelInstaller::inspect(layout(), m_installation.manifest->withCheckpoint(chosen), place);
}

std::string ServerController::foreignWeights(const std::string& folder,
                                             const std::string& checkpoint) const
{
    if (folder.empty() || !m_installation.manifest || m_installation.checkpointDir.empty())
        return {};
    const std::string chosen = checkpoint.empty() ? m_installation.checkpoint : checkpoint;
    return ModelInstaller::foreignWeights(folder, m_installation.manifest->withCheckpoint(chosen),
                                          m_installation.checkpointDir);
}

bool ServerController::writeModelFolder(const std::string& folder, std::string* error)
{
    const ServerLayout where = layout();
    ServerSettings settings = ServerInstallation::readSettings(where, nullptr, serverHasNewDefaults());
    // As the file's other paths are written: native.
    const std::string native = folder.empty() ? std::string() : Paths::toNative(folder);
    if (settings.modelDir == native)
        return true;
    settings.modelDir = native;
    if (!ServerInstallation::writeSettings(where, settings, error))
        return false;
    logInfo(lcServer) << "the model folder is now"
                      << (folder.empty() ? std::string("the installation's own") : loggablePath(folder));
    return true;
}

bool ServerController::installModels(const std::string& sourceFolder, const std::string& checkpoint,
                                     const std::optional<std::string>& modelFolder,
                                     const std::vector<std::string>& replace)
{
    if (!m_installation.isQwen() || !m_installation.manifest || busy() || serverActive())
        return false;
    const std::string chosen = checkpoint.empty() ? m_installation.checkpoint : checkpoint;
    {
        const ModelManifest& manifest = *m_installation.manifest;
        if (manifest.checkpoints ? !manifest.checkpoints->find(chosen) : !chosen.empty())
            return false;
    }
    const ServerLayout where = layout();
    const std::string dir = m_installation.checkpointDir;

    // Where the checkpoint's files are to be: "" for the installation's
    // own folder.
    std::string target = modelFolder ? ModelFolder::normalized(*modelFolder) : m_installation.modelFolder;
    if (!target.empty() && (dir.empty() || ModelFolder::same(target, where.modelsDir() + "/" + dir)))
        target.clear();
    // A server that cannot be told where the files are would not find them.
    if (!target.empty() && !modelFolderSupported()) {
        logWarning(lcServer) << "model files: this server takes no --model-dir; a model folder"
                             << "cannot be used with it";
        return false;
    }
    // The place in use until now, where the job leaves it: what it has is
    // taken from there, not downloaded again -- and stays there.
    const std::string before = m_installation.modelFolder;
    const bool leaving = !before.empty() && !ModelFolder::same(before, target) && isFolder(before);

    // With no model in place there is nothing a new folder could take
    // away: settings.json names it now, so that a download stopped part
    // way -- by Cancel, or by the application's end -- is found again and
    // goes on. With a model in place the file changes only once the new
    // place holds every file, checked.
    if (!m_installation.modelsComplete() && !ModelFolder::same(before, target)) {
        std::string why;
        if (writeModelFolder(target, &why))
            reinspect();
        else
            logWarning(lcServer) << "settings.json could not be written:" << why;
        // Looked at again: the manifest is the file's, read anew.
        if (!m_installation.manifest)
            return false;
    }

    const ModelManifest& manifest = *m_installation.manifest;
    if (!chosen.empty())
        logInfo(lcServer) << "model files: the checkpoint" << chosen;
    ModelInstallOptions options;
    options.layout = where;
    options.manifest = manifest.withCheckpoint(chosen);
    options.sourceFolder = sourceFolder;
    if (options.sourceFolder.empty() && leaving)
        options.sourceFolder = before;
    if (!target.empty()) {
        options.modelFolder.dir = dir;
        options.modelFolder.folder = target;
        options.ownCopyNames = checkpointFileNames(manifest, dir);
        // The user's files there are replaced only where they agreed to it.
        options.replaceInModelFolder = replace;
        if (!replace.empty())
            logInfo(lcServer) << "model files: the user agreed to have" << static_cast<int>(replace.size())
                              << (replace.size() == 1 ? "file" : "files") << "of the model folder replaced";
    }
    // The side file left out: one that is there stays, and the cache's
    // word on it too.
    if (!m_installation.settings.w4)
        for (const ModelFile& file : m_installation.sideFiles)
            options.leftOut.push_back(file.key());
    m_modelInstaller = std::make_unique<ModelInstaller>(std::move(options));
    m_modelInstaller->progress.connect(this, [this](const ModelInstallProgress& progress) {
        modelInstallProgress.emit(progress);
    });
    m_modelInstaller->finished.connect(this, [this, target](const ModelInstallResult& result) {
        ModelInstallResult outcome = result;
        if (outcome.ok) {
            logInfo(lcServer) << "the model's files are in place:" << result.kept << "kept,"
                              << result.linked << "linked," << result.copied << "copied,"
                              << result.downloaded << "downloaded";
            // The files are where they were to be: the server is told.
            std::string why;
            if (!writeModelFolder(target, &why)) {
                outcome.ok = false;
                outcome.error = "The model's files are in place"
                              + (target.empty() ? std::string() : " in " + Paths::toNative(target))
                              + ", but settings.json could not be written to say so: " + why
                              + ". Try again.";
                logWarning(lcServer) << "settings.json could not be written:" << why;
            }
        } else if (!outcome.cancelled) {
            logWarning(lcServer) << "the model's files could not be put in place:" << result.error;
        }
        reinspect();
        modelInstallFinished.emit(outcome);
    });
    m_modelInstaller->start();
    return true;
}

void ServerController::cancelModelInstall()
{
    if (m_modelInstaller)
        m_modelInstaller->cancel();
}

// ---------------------------------------------------------------------
// The server
// ---------------------------------------------------------------------

bool ServerController::serverActive() const
{
    const ServerState state = status().state;
    return state == ServerState::Starting || state == ServerState::Running
        || state == ServerState::Stopping;
}

bool ServerController::canPlanBesideServer() const
{
    // While a server starts or stops its memory moves: no plan says
    // anything then.
    return !serverActive() || status().state == ServerState::Running;
}

bool ServerController::canStart() const
{
    return m_installation.ready() && !busy() && !m_switching;
}

void ServerController::start()
{
    if (!canStart())
        return;
    configureProcess();
    m_process.start();
}

void ServerController::stop()
{
    m_process.stop();
}

void ServerController::toggle()
{
    switch (status().state) {
    case ServerState::Starting:
    case ServerState::Running:
        stop();
        break;
    case ServerState::Stopped:
    case ServerState::Failed:
        start();
        break;
    case ServerState::Stopping:
        break;
    }
}

void ServerController::refresh()
{
    if (!m_installation.serverPresent())
        return;
    configureProcess();
    m_process.refresh();
}

std::string ServerController::dashboardUrl() const
{
    return "http://127.0.0.1:" + std::to_string(servingPort()) + "/dashboard";
}

void ServerController::onStatusChanged(const ServerStatus& status)
{
    if (status.state != m_lastState) {
        if (status.state == ServerState::Running) {
            // What this start took, for the next one's progress.
            if (status.startedHere && status.loadSeconds > 0 && m_settings) {
                const int ms = static_cast<int>(std::lround(status.loadSeconds * 1000.0));
                if (m_installation.isMistral())
                    m_settings->setMistralLoadMilliseconds(ms);
                else if (m_installation.isCascade())
                    m_settings->setCascadeLoadMilliseconds(ms);
                else
                    m_settings->setLoadMilliseconds(ms);
            }
            // What the server was started with, which the file may no
            // longer say.
            m_monitor.setEndpoint(m_process.settings().port, m_process.settings().apiKey);
            m_monitor.start(kPollIntervalMs);
        } else if (m_lastState == ServerState::Running) {
            m_monitor.stop();
        }
        m_lastState = status.state;
    }
    if (m_restartPending
        && (status.state == ServerState::Stopped || status.state == ServerState::Failed)) {
        m_restartPending = false;
        // From the queue rather than from inside this change: the start's
        // own changes then come after this one.
        if (status.state == ServerState::Stopped)
            postSelf([this] { start(); });
    }
    // A switch's old server gone: the new one's turn, from the queue as
    // the restart's.
    if (m_switching && (status.state == ServerState::Stopped || status.state == ServerState::Failed))
        postSelf([this] {
            if (m_switching && !serverActive())
                finishSwitch();
        });
    statusChanged.emit(status);
}

void ServerController::shutdown()
{
    m_releaseTask.cancel();
    m_scanTask.cancel();
    m_optionsTask.cancel();
    m_memoryTask.cancel();
    m_ownMemoryTask.cancel();
    m_pcPlanTask.cancel();
    m_mistralProbeTask.cancel();
    m_cascadeProbeTask.cancel();
    m_mistralReleaseTask.cancel();
    m_cascadeReleaseTask.cancel();
    m_trunk4CheckTask.cancel();
    m_restartPending = false;
    m_switching = false;
    if (m_packageInstaller)
        m_packageInstaller->cancel();
    if (m_modelInstaller)
        m_modelInstaller->cancel();
    m_monitor.stop();

    // The server is left running, whoever started it: an installer
    // closing the application, a sign-out or a Quit does not take the model
    // away from the agents using it. The next start takes it on again
    // (ServerProcess adopts a server serving the port), and Unload ends it.
    const ServerStatus& now = status();
    if (now.state == ServerState::Starting || now.state == ServerState::Running)
        logInfo(lcServer) << "leaving the server running (PID" << now.pid << ")";
}

// ---------------------------------------------------------------------
// Which server
// ---------------------------------------------------------------------

ServerKind ServerController::kind() const
{
    return m_settings ? ServerKinds::fromKey(m_settings->serverKind()) : ServerKinds::kDefault;
}

bool ServerController::kindInstalled(ServerKind which) const
{
    if (!ServerKinds::has(which))
        return false;
    if (which == ServerKind::Mistral)
        return m_settings && !m_settings->mistralServerFolder().empty()
            && !MistralCheck::findExe(m_settings->mistralServerFolder()).empty();
    if (which == ServerKind::Cascade)
        return m_settings && !m_settings->cascadeServerFolder().empty()
            && !MistralCheck::findExe(m_settings->cascadeServerFolder()).empty();
    return ServerInstallation::inspect(ServerLayout(installFolder())).present;
}

void ServerController::storeKind(ServerKind which)
{
    if (m_settings)
        m_settings->setServerKind(ServerKinds::key(which));
}

bool ServerController::setKind(ServerKind which)
{
    if (!ServerKinds::has(which))
        return false;
    if (which == kind())
        return true;
    if (busy() || serverActive() || m_switching)
        return false;
    logInfo(lcServer) << "the server is now" << ServerKinds::modelName(which) << "'s";
    storeKind(which);
    m_memoryPlan.reset();
    reinspect();
    kindChanged.emit();
    return true;
}

bool ServerController::canSwitchTo(ServerKind which) const
{
    return !m_switching && !busy() && kindInstalled(which);
}

bool ServerController::switchTo(ServerKind which)
{
    if (!canSwitchTo(which))
        return false;
    if (which == kind() && serverActive())
        return true;
    logInfo(lcServer) << "switching to" << ServerKinds::modelName(which);
    m_switching = true;
    m_switchTarget = which;
    m_switchError.clear();
    m_restartPending = false;
    kindChanged.emit();
    if (serverActive()) {
        // Its end brings the rest (onStatusChanged).
        if (status().state != ServerState::Stopping)
            stop();
        return true;
    }
    finishSwitch();
    return true;
}

void ServerController::finishSwitch()
{
    const ServerKind target = m_switchTarget;
    if (target != kind()) {
        storeKind(target);
        m_memoryPlan.reset();
        reinspect();
    }
    m_switching = false;
    if (!canStart()) {
        m_switchError = std::string(ServerKinds::modelName(target))
                      + (m_installation.serverPresent() ? "'s model files are not all there."
                                                        : "'s server is not there.");
        logWarning(lcServer) << "switch: not starting:" << m_switchError;
    } else {
        start();
    }
    kindChanged.emit();
}

// ---------------------------------------------------------------------
// The Mistral 5 Nano server
// ---------------------------------------------------------------------

void ServerController::inspectMistral(Installation& found)
{
    found.kind = ServerKind::Mistral;
    Installation::Mistral& m = found.mistral;
    if (m_settings) {
        m.serverFolder = m_settings->mistralServerFolder();
        m.modelFolder = m_settings->mistralModelFolder();
        m.settings = MistralSettings::fromJson(m_settings->mistralOptions(), &m.settingsWarning);
        if (!m.settingsWarning.empty())
            logWarning(lcServer) << "the Mistral server's settings:" << m.settingsWarning;
    }
    m.exe = MistralCheck::findExe(m.serverFolder);
    found.server.present = !m.exe.empty();
    found.server.version = m_mistralVersion;
    if (!m.modelFolder.empty())
        m.model = MistralCheck::checkModel(m.modelFolder);
    else
        m.model.problem = "No model folder is chosen.";
    // What the polls, the stop and the pages go by.
    found.settings.port = m.settings.port;
    found.settings.listen = m.settings.listen;
    found.settings.apiKey = m.settings.apiKey;
    found.settings.ctx = m.settings.ctx;
    found.settings.slots = m.settings.slots;
}

std::optional<ServerProgram> ServerController::mistralProgram() const
{
    const Installation::Mistral& m = m_installation.mistral;
    if (m.exe.empty())
        return std::nullopt;
    ServerProgram program;
    program.exe = m.exe;
    program.workingDir = Paths::parentDir(m.exe);
    const std::string models = m.model.folder.empty() ? m.modelFolder : m.model.folder;
    const auto line = [exe = m.exe, settings = m.settings, models](ServerProgram& p, const ServerOptions& options) {
        p.arguments = MistralCommand::arguments(settings, models, options);
        p.commandForLog = MistralCommand::commandLine(exe, settings, models, options, true);
    };
    line(program, m_serverOptions);
    if (!m_serverOptions.known)
        program.resolve = [line, exe = m.exe](ServerProgram& p) { line(p, MistralCheck::probe(exe).options); };
    // The application's own logs: the server's folder is the user's.
    program.logFile = Paths::appData() + "/logs/mistral-" + std::to_string(m.settings.port) + ".log";
    program.startTimeoutSeconds = MistralLimits::kStartTimeoutSeconds;
    return program;
}

bool ServerController::setMistralFolders(const std::string& serverFolder, const std::string& modelFolder,
                                         std::string* error)
{
    if (m_installation.isMistral() && serverActive()) {
        if (error)
            *error = "The Mistral server is running: unload it first.";
        return false;
    }
    if (!m_settings)
        return false;
    m_settings->setMistralServerFolder(ModelFolder::normalized(serverFolder));
    m_settings->setMistralModelFolder(ModelFolder::normalized(modelFolder));
    logInfo(lcServer) << "the Mistral server's folder:" << loggablePath(serverFolder) << "- its model:"
                      << loggablePath(modelFolder);
    if (m_installation.isMistral())
        reinspect();
    else
        installationChanged.emit();
    return true;
}

bool ServerController::forgetMistral(std::string* error)
{
    if (m_installation.isMistral() && (serverActive() || m_switching)) {
        if (error)
            *error = "The Mistral server is running: unload it first.";
        return false;
    }
    if (!m_settings)
        return false;
    m_settings->setMistralServerFolder({});
    m_settings->setMistralModelFolder({});
    m_settings->setMistralOptions({});
    m_settings->setMistralServerOptions({});
    m_settings->setMistralServerOptionsOf({});
    logInfo(lcServer) << "the Mistral server is forgotten; its folders are left as they are";
    if (kind() == ServerKind::Mistral) {
        storeKind(ServerKind::Qwen);
        reinspect();
        kindChanged.emit();
    } else {
        installationChanged.emit();
    }
    return true;
}

MistralSettings ServerController::mistralSettings() const
{
    if (m_installation.isMistral())
        return m_installation.mistral.settings;
    return m_settings ? MistralSettings::fromJson(m_settings->mistralOptions()) : MistralSettings();
}

bool ServerController::saveMistralSettings(const MistralSettings& settings, std::string* error)
{
    if (!m_settings) {
        if (error)
            *error = "There are no settings to save to.";
        return false;
    }
    const std::vector<MistralProblem> problems = mistralProblems(settings, qwenPort(), cascadePort());
    if (!problems.empty()) {
        if (error)
            *error = problems.front().message;
        return false;
    }
    m_settings->setMistralOptions(settings.toJson());
    if (m_installation.isMistral()) {
        m_installation.mistral.settings = settings;
        m_installation.mistral.settingsWarning.clear();
        m_installation.settings.port = settings.port;
        m_installation.settings.listen = settings.listen;
        m_installation.settings.apiKey = settings.apiKey;
        m_installation.settings.ctx = settings.ctx;
        m_installation.settings.slots = settings.slots;
        // A server that is up goes on with what it was started with.
        if (!serverActive())
            configureProcess();
        installationChanged.emit();
    }
    return true;
}

void ServerController::probeMistralServer(const std::string& folder)
{
    m_mistralProbing = true;
    m_mistralProbeTask.start([this, folder](const std::atomic<bool>& cancelled) {
        const std::string exe = MistralCheck::findExe(folder);
        MistralCheck::ServerProbe probe = MistralCheck::probe(exe);
        // No program: say what the folder holds instead, since the model's
        // folder and the side file's are the ones people pick here.
        if (exe.empty()) {
            if (Paths::isFile(folder + "/params.json") && Paths::isFile(folder + "/tekken.json"))
                probe.problem = "This folder holds the Mistral 5 Nano model files: they go in the next step, Models. "
                                "Here, choose the folder with the Mistral 5 Nano server program (nibbler.exe).";
            else if (Paths::isFile(folder + "/trunk-nvfp4.safetensors"))
                probe.problem = "This folder holds a 4-bit side file, not the server. Choose the folder with the "
                                "Mistral 5 Nano server program (nibbler.exe).";
        }
        if (cancelled.load())
            return;
        postSelf([this, folder, probe = std::move(probe)] {
            m_mistralProbing = false;
            mistralServerProbed.emit(folder, probe);
        });
    });
}

int ServerController::qwenPort() const
{
    if (!ServerKinds::has(ServerKind::Qwen))
        return 0;
    if (m_installation.isQwen())
        return m_installation.settings.port;
    return ServerInstallation::readSettings(ServerLayout(installFolder())).port;
}

std::string ServerController::serverFolder() const
{
    return m_installation.isMistral() ? m_installation.mistral.serverFolder
         : m_installation.isCascade() ? m_installation.cascade.serverFolder
                                      : installFolder();
}

// ---------------------------------------------------------------------
// The Nemotron Cascade-3 server
// ---------------------------------------------------------------------

void ServerController::inspectCascade(Installation& found)
{
    found.kind = ServerKind::Cascade;
    Installation::Cascade& c = found.cascade;
    if (m_settings) {
        c.serverFolder = m_settings->cascadeServerFolder();
        c.modelFolder = m_settings->cascadeModelFolder();
        c.settings = CascadeSettings::fromJson(m_settings->cascadeOptions(), &c.settingsWarning);
        if (!c.settingsWarning.empty())
            logWarning(lcServer) << "the Cascade server's settings:" << c.settingsWarning;
    }
    c.exe = MistralCheck::findExe(c.serverFolder);
    found.server.present = !c.exe.empty();
    found.server.version = m_cascadeVersion;
    if (!c.modelFolder.empty())
        c.model = CascadeCheck::checkModel(c.modelFolder);
    else
        c.model.problem = "No model folder is chosen.";
    takeOver(found.settings, c.settings, ownOptions(ServerKind::Cascade, c.exe));
}

std::optional<ServerProgram> ServerController::cascadeProgram() const
{
    const Installation::Cascade& c = m_installation.cascade;
    if (c.exe.empty())
        return std::nullopt;
    ServerProgram program;
    program.exe = c.exe;
    program.workingDir = Paths::parentDir(c.exe);
    const std::string model = c.model.folder.empty() ? c.modelFolder : c.model.folder;
    const auto line = [exe = c.exe, settings = c.settings, model](ServerProgram& p, const ServerOptions& options) {
        p.arguments = CascadeCommand::arguments(settings, model, options);
        p.commandForLog = CascadeCommand::commandLine(exe, settings, model, options, true);
    };
    line(program, m_serverOptions);
    if (!m_serverOptions.known)
        program.resolve = [line, exe = c.exe](ServerProgram& p) { line(p, CascadeCheck::probe(exe).options); };
    program.logFile = Paths::appData() + "/logs/cascade-" + std::to_string(c.settings.port) + ".log";
    program.startTimeoutSeconds = CascadeLimits::kStartTimeoutSeconds;
    return program;
}

bool ServerController::setCascadeFolders(const std::string& serverFolder, const std::string& modelFolder,
                                         std::string* error)
{
    if (m_installation.isCascade() && (serverActive() || m_switching)) {
        if (error)
            *error = "The Cascade server is running: unload it first.";
        return false;
    }
    if (!m_settings)
        return false;
    const bool first = m_settings->cascadeServerFolder().empty();
    m_settings->setCascadeServerFolder(ModelFolder::normalized(serverFolder));
    m_settings->setCascadeModelFolder(ModelFolder::normalized(modelFolder));
    logInfo(lcServer) << "the Cascade server's folder:" << loggablePath(serverFolder) << "- its model:"
                      << loggablePath(modelFolder);
    if (first)
        takeFreeCascadePort();
    if (m_installation.isCascade())
        reinspect();
    else
        installationChanged.emit();
    return true;
}

void ServerController::takeFreeCascadePort()
{
    CascadeSettings settings = cascadeSettings();
    const int asked = settings.port;
    while (settings.port == qwenPort() || settings.port == mistralPort())
        ++settings.port;
    if (settings.port != asked)
        m_settings->setCascadeOptions(settings.toJson());
}

bool ServerController::forgetCascade(std::string* error)
{
    if (m_installation.isCascade() && (serverActive() || m_switching)) {
        if (error)
            *error = "The Cascade server is running: unload it first.";
        return false;
    }
    if (!m_settings)
        return false;
    m_settings->setCascadeServerFolder({});
    m_settings->setCascadeModelFolder({});
    m_settings->setCascadeOptions({});
    m_settings->setCascadeServerOptions({});
    m_settings->setCascadeServerOptionsOf({});
    logInfo(lcServer) << "the Cascade server is forgotten; its folders are left as they are";
    if (kind() == ServerKind::Cascade) {
        const bool mistral = !kindInstalled(ServerKind::Qwen) && kindInstalled(ServerKind::Mistral);
        storeKind(mistral ? ServerKind::Mistral : ServerKinds::kDefault);
        reinspect();
        kindChanged.emit();
    } else {
        installationChanged.emit();
    }
    return true;
}

CascadeSettings ServerController::cascadeSettings() const
{
    if (m_installation.isCascade())
        return m_installation.cascade.settings;
    return m_settings ? CascadeSettings::fromJson(m_settings->cascadeOptions()) : CascadeSettings();
}

bool ServerController::saveCascadeSettings(const CascadeSettings& settings, std::string* error)
{
    if (!m_settings) {
        if (error)
            *error = "There are no settings to save to.";
        return false;
    }
    const std::vector<MistralProblem> problems = cascadeProblems(settings, qwenPort(), mistralPort());
    if (!problems.empty()) {
        if (error)
            *error = problems.front().message;
        return false;
    }
    m_settings->setCascadeOptions(settings.toJson());
    if (m_installation.isCascade()) {
        m_installation.cascade.settings = settings;
        m_installation.cascade.settingsWarning.clear();
        takeOver(m_installation.settings, settings, m_serverOptions);
        // A server that is up goes on with what it was started with.
        if (!serverActive())
            configureProcess();
        installationChanged.emit();
    }
    return true;
}

ServerOptions ServerController::cascadeOptions()
{
    if (m_installation.isCascade())
        return m_serverOptions;
    const std::string exe = MistralCheck::findExe(cascadeServerFolder());
    const ServerOptions options = ownOptions(ServerKind::Cascade, exe);
    // Its folder kept by an application that did not keep them, or its
    // program another one now: asked once.
    const std::string key = ownProgramKey(ServerKind::Cascade, exe);
    if (!options.known && !key.empty() && !m_cascadeProbing && key != m_cascadeAsked) {
        m_cascadeAsked = key;
        probeCascadeServer(cascadeServerFolder());
    }
    return options;
}

bool ServerController::cascadeLeftHere() const
{
    return cascadeServerFolder().empty() && !MistralCheck::findExe(cascadeRoot()).empty();
}

bool ServerController::cascadeInstalledHere() const
{
    return ModelFolder::same(cascadeServerFolder(), cascadeRoot())
        || ModelFolder::same(cascadeModelFolder(), cascadeOwnModelFolder());
}

std::string ServerController::cascadeServerFolder() const
{
    return m_settings ? m_settings->cascadeServerFolder() : std::string();
}

std::string ServerController::cascadeModelFolder() const
{
    return m_settings ? m_settings->cascadeModelFolder() : std::string();
}

void ServerController::probeCascadeServer(const std::string& folder)
{
    m_cascadeProbing = true;
    m_cascadeProbeTask.start([this, folder](const std::atomic<bool>& cancelled) {
        const std::string exe = MistralCheck::findExe(folder);
        const CascadeCheck::ServerProbe probe = CascadeCheck::probe(exe);
        if (cancelled.load())
            return;
        postSelf([this, folder, exe, probe] {
            m_cascadeProbing = false;
            // Its options kept: known before it is the active server.
            if (probe.ok())
                keepOptions(ServerKind::Cascade, ownProgramKey(ServerKind::Cascade, exe), probe.version, probe.options);
            cascadeServerProbed.emit(folder, probe);
        });
    });
}

int ServerController::mistralPort() const
{
    const bool there = ServerKinds::has(ServerKind::Mistral) && m_settings
                    && !m_settings->mistralServerFolder().empty();
    return there ? mistralSettings().port : 0;
}

int ServerController::cascadePort() const
{
    return cascadeServerFolder().empty() ? 0 : cascadeSettings().port;
}

// ---------------------------------------------------------------------
// The Mistral 5 Nano server's package and model
// ---------------------------------------------------------------------

namespace {

// A folder of the application's own beside the Qwen server's installation.
std::string besideQwen(const std::string& installFolder, const char* name)
{
    const std::string qwen = ModelFolder::normalized(installFolder);
    const std::string parent = Paths::parentDir(qwen);
    return (parent.empty() ? qwen : parent) + "/" + name;
}

// Where a download of `manifest` goes for the folder the user picked: ""
// for `own`; the folder itself where it holds one of the files (or the
// .part of one) already; else a folder `name` in it.
std::string downloadFolderFor(const std::string& picked, const ModelManifest& manifest, const std::string& own,
                              const char* name)
{
    const std::string folder = ModelFolder::normalized(picked);
    if (folder.empty() || ModelFolder::same(folder, own))
        return {};
    for (const ModelFile& file : manifest.files) {
        const std::string path = folder + "/" + file.name;
        std::error_code error;
        if (std::filesystem::exists(Paths::toFsPath(path), error)
            || std::filesystem::exists(Paths::toFsPath(path + ".part"), error))
            return folder;
    }
    return folder + "/" + name;
}

} // namespace

std::string ServerController::mistralRoot() const
{
    return besideQwen(installFolder(), "Nibbler-Mistral");
}

void ServerController::fetchMistralRelease()
{
    if (m_mistralReleaseFetching)
        return;
    m_mistralReleaseFetching = true;
    mistralReleaseChanged.emit();
    m_mistralReleaseTask.start([this, url = m_mistralReleaseUrl](const std::atomic<bool>& cancelled) {
        MistralRelease::Lookup found = MistralRelease::fetchLatest(url);
        if (cancelled.load())
            return;
        postSelf([this, found = std::move(found)] {
            m_mistralReleaseFetching = false;
            m_mistralReleaseKnown = true;
            m_mistralRelease = found;
            if (found.release)
                logInfo(lcServer) << "the Mistral server's latest release is" << found.release->tag;
            else
                logInfo(lcServer) << "no Mistral server release to install:" << found.error;
            mistralReleaseChanged.emit();
        });
    });
}

bool ServerController::installMistralServer()
{
    if (!m_mistralRelease.release || busy() || (m_installation.isMistral() && serverActive()))
        return false;
    const std::string root = mistralRoot();
    m_mistralPackage = true;
    m_packageInstaller = std::make_unique<ServerPackageInstaller>(*m_mistralRelease.release, ServerLayout(root));
    m_packageInstaller->progress.connect(this, [this](const PackageProgress& progress) {
        mistralInstallProgress.emit(progress);
    });
    m_packageInstaller->finished.connect(this, [this, root](const PackageResult& result) {
        m_mistralPackage = false;
        if (result.ok) {
            logInfo(lcServer) << "the Mistral server" << result.version << "installed in" << loggablePath(root);
            if (m_settings)
                m_settings->setMistralServerFolder(root);
            if (m_installation.isMistral())
                reinspect();
            else
                installationChanged.emit();
        } else if (!result.cancelled) {
            logWarning(lcServer) << "the Mistral server could not be installed:" << result.error;
        }
        mistralInstallFinished.emit(result);
    });
    m_packageInstaller->start();
    return true;
}

std::string ServerController::mistralOwnModelFolder() const
{
    return mistralRoot() + "/models/" + MistralModel::kDir;
}

std::string ServerController::mistralModelFolderFor(const std::string& picked) const
{
    return downloadFolderFor(picked, m_mistralManifest, mistralOwnModelFolder(), MistralModel::kFolderName);
}

ModelInstaller::Status ServerController::inspectMistralModel(const std::string& folder) const
{
    ModelFolder place;
    if (!folder.empty()) {
        place.dir = MistralModel::kDir;
        place.folder = ModelFolder::normalized(folder);
    }
    return ModelInstaller::inspect(ServerLayout(mistralRoot()), m_mistralManifest, place);
}

bool ServerController::installMistralModel(const std::string& folder, const std::vector<std::string>& replace)
{
    if (busy())
        return false;
    ModelInstallOptions options;
    options.layout = ServerLayout(mistralRoot());
    options.manifest = m_mistralManifest;
    options.baseUrl = m_mistralModelBaseUrl;
    const std::string target = ModelFolder::normalized(folder);
    if (!target.empty() && !ModelFolder::same(target, mistralOwnModelFolder())) {
        options.modelFolder.dir = MistralModel::kDir;
        options.modelFolder.folder = target;
        options.replaceInModelFolder = replace;
    }
    // The side file shares the cache: its word on it is kept.
    for (const ModelFile& file : m_mistralTrunk4Manifest.files)
        options.leftOut.push_back(file.key());
    const std::string where = options.modelFolder.isSet() ? target : mistralOwnModelFolder();
    logInfo(lcServer) << "the Mistral model's files: to" << loggablePath(where);
    m_mistralModelJob = true;
    m_modelInstaller = std::make_unique<ModelInstaller>(std::move(options));
    m_modelInstaller->progress.connect(this, [this](const ModelInstallProgress& progress) {
        mistralModelProgress.emit(progress);
    });
    m_modelInstaller->finished.connect(this, [this, where](const ModelInstallResult& result) {
        m_mistralModelJob = false;
        if (result.ok) {
            logInfo(lcServer) << "the Mistral model's files are in place:" << result.kept << "kept,"
                              << result.downloaded << "downloaded";
            if (m_settings)
                m_settings->setMistralModelFolder(where);
            if (m_installation.isMistral())
                reinspect();
            else
                installationChanged.emit();
        } else if (!result.cancelled) {
            logWarning(lcServer) << "the Mistral model's files could not be put in place:" << result.error;
        }
        mistralModelFinished.emit(result);
    });
    m_modelInstaller->start();
    return true;
}

// ---------------------------------------------------------------------
// The Nemotron Cascade-3 server's package and model
// ---------------------------------------------------------------------

std::string ServerController::cascadeRoot() const
{
    return besideQwen(installFolder(), "Nibbler-Cascade");
}

void ServerController::fetchCascadeRelease()
{
    if (m_cascadeReleaseFetching)
        return;
    m_cascadeReleaseFetching = true;
    cascadeReleaseChanged.emit();
    m_cascadeReleaseTask.start([this, url = m_cascadeReleaseUrl](const std::atomic<bool>& cancelled) {
        MistralRelease::Lookup found = MistralRelease::fetchLatest(url, CascadeRelease::kProgram);
        if (cancelled.load())
            return;
        postSelf([this, found = std::move(found)] {
            m_cascadeReleaseFetching = false;
            m_cascadeReleaseKnown = true;
            m_cascadeRelease = found;
            if (found.release)
                logInfo(lcServer) << "the Cascade server's latest release is" << found.release->tag;
            else
                logInfo(lcServer) << "no Cascade server release to install:" << found.error;
            cascadeReleaseChanged.emit();
        });
    });
}

bool ServerController::installCascadeServer()
{
    if (!m_cascadeRelease.release || busy() || (m_installation.isCascade() && serverActive()))
        return false;
    const std::string root = cascadeRoot();
    m_cascadePackage = true;
    m_packageInstaller = std::make_unique<ServerPackageInstaller>(*m_cascadeRelease.release, ServerLayout(root));
    m_packageInstaller->progress.connect(this, [this](const PackageProgress& progress) {
        cascadeInstallProgress.emit(progress);
    });
    m_packageInstaller->finished.connect(this, [this, root](const PackageResult& result) {
        m_cascadePackage = false;
        if (result.ok) {
            logInfo(lcServer) << "the Cascade server" << result.version << "installed in" << loggablePath(root);
            if (m_settings) {
                const bool first = m_settings->cascadeServerFolder().empty();
                m_settings->setCascadeServerFolder(root);
                if (first)
                    takeFreeCascadePort();
            }
            if (m_installation.isCascade())
                reinspect();
            else
                installationChanged.emit();
        } else if (!result.cancelled) {
            logWarning(lcServer) << "the Cascade server could not be installed:" << result.error;
        }
        cascadeInstallFinished.emit(result);
    });
    m_packageInstaller->start();
    return true;
}

std::string ServerController::cascadeOwnModelFolder() const
{
    return cascadeRoot() + "/models/" + CascadeModel::kDir;
}

std::string ServerController::cascadeModelFolderFor(const std::string& picked) const
{
    return downloadFolderFor(picked, m_cascadeManifest, cascadeOwnModelFolder(), CascadeModel::kFolderName);
}

ModelInstaller::Status ServerController::inspectCascadeModel(const std::string& folder) const
{
    ModelFolder place;
    if (!folder.empty()) {
        place.dir = CascadeModel::kDir;
        place.folder = ModelFolder::normalized(folder);
    }
    return ModelInstaller::inspect(ServerLayout(cascadeRoot()), m_cascadeManifest, place);
}

bool ServerController::installCascadeModel(const std::string& folder, const std::vector<std::string>& replace)
{
    if (busy())
        return false;
    ModelInstallOptions options;
    options.layout = ServerLayout(cascadeRoot());
    options.manifest = m_cascadeManifest;
    options.baseUrl = m_cascadeModelBaseUrl;
    const std::string target = ModelFolder::normalized(folder);
    if (!target.empty() && !ModelFolder::same(target, cascadeOwnModelFolder())) {
        options.modelFolder.dir = CascadeModel::kDir;
        options.modelFolder.folder = target;
        options.replaceInModelFolder = replace;
    }
    // The draft model shares the cache: its word on it is kept.
    for (const ModelFile& file : m_cascadeDraftManifest.files)
        options.leftOut.push_back(file.key());
    const std::string where = options.modelFolder.isSet() ? target : cascadeOwnModelFolder();
    logInfo(lcServer) << "the Cascade model's files: to" << loggablePath(where);
    m_cascadeModelJob = true;
    m_modelInstaller = std::make_unique<ModelInstaller>(std::move(options));
    m_modelInstaller->progress.connect(this, [this](const ModelInstallProgress& progress) {
        cascadeModelProgress.emit(progress);
    });
    m_modelInstaller->finished.connect(this, [this, where](const ModelInstallResult& result) {
        m_cascadeModelJob = false;
        if (result.ok) {
            logInfo(lcServer) << "the Cascade model's files are in place:" << result.kept << "kept,"
                              << result.downloaded << "downloaded";
            if (m_settings)
                m_settings->setCascadeModelFolder(where);
            if (m_installation.isCascade())
                reinspect();
            else
                installationChanged.emit();
        } else if (!result.cancelled) {
            logWarning(lcServer) << "the Cascade model's files could not be put in place:" << result.error;
        }
        cascadeModelFinished.emit(result);
    });
    m_modelInstaller->start();
    return true;
}

std::string ServerController::cascadeOwnDraftFolder() const
{
    return cascadeRoot() + "/models/" + CascadeModel::kDraftDir;
}

ModelInstaller::Status ServerController::inspectCascadeDraft() const
{
    return ModelInstaller::inspect(ServerLayout(cascadeRoot()), m_cascadeDraftManifest);
}

std::string ServerController::cascadeDraftThere(const std::string& modelFolder) const
{
    return inspectCascadeDraft().complete() ? cascadeOwnDraftFolder() : CascadeCheck::drafterBeside(modelFolder);
}

bool ServerController::installCascadeDraft()
{
    return installBeside({ "the Cascade server's draft model", cascadeRoot(), m_cascadeDraftManifest,
                           m_cascadeManifest, m_cascadeModelBaseUrl, m_cascadeDraftJob, cascadeDraftProgress,
                           cascadeDraftFinished });
}

bool ServerController::installBeside(const SideJob& job)
{
    if (busy() || job.files.files.empty())
        return false;
    ModelInstallOptions options;
    options.layout = ServerLayout(job.root);
    options.manifest = job.files;
    options.baseUrl = job.baseUrl;
    // The checkpoint shares the cache: its word on the model's files is
    // kept, wherever they are.
    for (const ModelFile& file : job.checkpoint.files)
        options.leftOut.push_back(file.key());
    logInfo(lcServer) << job.what << "goes to" << loggablePath(job.root + "/models/" + job.files.files.front().dir);
    job.running = true;
    m_modelInstaller = std::make_unique<ModelInstaller>(std::move(options));
    m_modelInstaller->progress.connect(this, [&progress = job.progress](const ModelInstallProgress& now) {
        progress.emit(now);
    });
    m_modelInstaller->finished.connect(this, [what = job.what, &running = job.running,
                                              &finished = job.finished](const ModelInstallResult& result) {
        running = false;
        if (result.ok)
            logInfo(lcServer) << what << "is in place:" << result.kept << "kept," << result.downloaded << "downloaded";
        else if (!result.cancelled)
            logWarning(lcServer) << what << "could not be put in place:" << result.error;
        finished.emit(result);
    });
    m_modelInstaller->start();
    return true;
}

// ---------------------------------------------------------------------
// The Mistral 5 Nano server's 4-bit side file
// ---------------------------------------------------------------------

std::string ServerController::mistralTrunk4File() const
{
    if (m_mistralTrunk4Manifest.files.empty())
        return {};
    return ModelFolder().pathOf(ServerLayout(mistralRoot()), m_mistralTrunk4Manifest.files.front());
}

ModelInstaller::Status ServerController::inspectMistralTrunk4() const
{
    return ModelInstaller::inspect(ServerLayout(mistralRoot()), m_mistralTrunk4Manifest);
}

bool ServerController::installMistralTrunk4()
{
    return installBeside({ "the Mistral server's 4-bit side file", mistralRoot(), m_mistralTrunk4Manifest,
                           m_mistralManifest, m_mistralModelBaseUrl, m_mistralTrunk4Job, mistralTrunk4Progress,
                           mistralTrunk4Finished });
}

ServerController::Trunk4Match ServerController::mistralTrunk4Match(const std::string& path) const
{
    if (trimmed(path).empty() || m_mistralTrunk4Manifest.files.empty())
        return Trunk4Match::No;
    const ModelFile& file = m_mistralTrunk4Manifest.files.front();
    // The App's own, at the cache's word.
    if (ModelFolder::same(path, mistralTrunk4File()) && inspectMistralTrunk4().complete())
        return Trunk4Match::Yes;
    int64_t size = 0;
    int64_t ticks = 0;
    if (!VerifiedCache::stamp(ModelFolder::normalized(path), &size, &ticks) || size != file.size)
        return Trunk4Match::No;
    for (const HashedFile& hashed : m_trunk4Hashed)
        if (ModelFolder::same(hashed.path, path) && hashed.size == size && hashed.ticks == ticks)
            return hashed.right ? Trunk4Match::Yes : Trunk4Match::No;
    return Trunk4Match::Unknown;
}

void ServerController::checkMistralTrunk4File(const std::string& path)
{
    const std::string target = ModelFolder::normalized(path);
    if (target.empty() || m_mistralTrunk4Manifest.files.empty() || mistralTrunk4Checking(target))
        return;
    m_trunk4Checking = target;
    m_trunk4CheckTask.start([this, target, file = m_mistralTrunk4Manifest.files.front()](
                                const std::atomic<bool>& cancelled) {
        HashedFile hashed;
        hashed.path = target;
        // A file that cannot be read counts as not the side file: asked
        // again only once it changes.
        const bool known = VerifiedCache::stamp(target, &hashed.size, &hashed.ticks);
        if (known && hashed.size == file.size) {
            Sha256::FileOptions options;
            options.cancelled = [&cancelled] { return cancelled.load(); };
            const std::optional<std::string> digest = Sha256::ofFile(target, options);
            hashed.right = digest && file.accepts(*digest);
        }
        if (cancelled.load())
            return;
        postSelf([this, hashed, known] {
            if (ModelFolder::same(m_trunk4Checking, hashed.path))
                m_trunk4Checking.clear();
            if (known) {
                std::erase_if(m_trunk4Hashed,
                              [&hashed](const HashedFile& h) { return ModelFolder::same(h.path, hashed.path); });
                m_trunk4Hashed.push_back(hashed);
                logInfo(lcServer) << "4-bit side file check:" << loggablePath(hashed.path)
                                  << (hashed.right ? "is the side file" : "is not the side file");
            }
            mistralTrunk4Checked.emit(hashed.path);
        });
    });
}

bool ServerController::mistralTrunk4Checking(const std::string& path) const
{
    return !m_trunk4Checking.empty() && ModelFolder::same(m_trunk4Checking, path);
}

} // namespace nibbler
