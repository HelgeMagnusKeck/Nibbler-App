#include "ServerController.h"

#include "core/logging/LogCategories.h"
#include "core/settings/ServerAppSettings.h"
#include "core/utils/Paths.h"
#include "core/utils/StringUtils.h"
#include "server/InPlaceUpdate.h"
#include "server/PackageFiles.h"

#include <algorithm>
#include <filesystem>
#include <set>
#include <utility>

namespace nibbler {

namespace {

namespace fs = std::filesystem;

constexpr int kPollIntervalMs = 1000;
// How long the list of kernels is good for, and how soon one that could not
// be read is asked for again.
constexpr auto kListAge = std::chrono::minutes(10);
constexpr auto kListRetry = std::chrono::seconds(20);
// The kernel's archive as a file of a model's job.
constexpr const char* kKernelFile = "The kernel";

#ifdef _WIN32
constexpr const char* kFolderName = "Nibbler";
#else
constexpr const char* kFolderName = "nibbler";
#endif

// What tells the program and its kernels from any other: their sizes and
// times.
std::string stampOf(const ServerLayout& layout)
{
    std::string stamp;
    const auto add = [&stamp](const std::string& path) {
        std::error_code error;
        const fs::path file = Paths::toFsPath(path);
        const auto size = fs::file_size(file, error);
        if (error)
            return;
        const auto time = fs::last_write_time(file, error);
        stamp += path + ":" + std::to_string(size) + ":" + std::to_string(time.time_since_epoch().count()) + "\n";
    };
    add(layout.exe());
    std::error_code error;
    fs::directory_iterator it(Paths::toFsPath(layout.kernelsDir()), error);
    std::vector<std::string> folders;
    for (const fs::directory_iterator end; !error && it != end; it.increment(error))
        folders.push_back(Paths::fromFsPath(it->path()));
    std::sort(folders.begin(), folders.end());
    for (const std::string& folder : folders)
        add(folder + "/" + kKernelFileName);
    return stamp;
}

// Whether `folder` is in `parent`, wherever links lead.
bool isInside(const std::string& folder, const std::string& parent)
{
    std::error_code error;
    const auto real = [&error](const std::string& path) {
        std::string name = Paths::fromFsPath(fs::weakly_canonical(Paths::toFsPath(path), error));
#ifdef _WIN32
        name = toLower(std::move(name));
#endif
        return name;
    };
    return !folder.empty() && startsWith(real(folder), real(parent) + "/") && !error;
}

// A name as a folder may have it.
std::string folderName(const std::string& title)
{
    std::string name;
    for (const char c : title)
        name += c == ' ' || c == '/' || c == '\\' || c == ':' ? '-' : c;
    return name;
}

} // namespace

ServerController::ServerController(ServerAppSettings* settings)
    : m_app(settings)
{
    m_process.statusChanged.connect(this, [this](const ServerStatus& status) { onStatusChanged(status); });
    m_monitor.updated.connect(this, [this](const ServerStats& stats) {
        askPlansWhereLoadedChanged();
        statsUpdated.emit(stats);
    });
    reinspect();
}

ServerController::~ServerController() = default;

// ---------------------------------------------------------------------
// Where
// ---------------------------------------------------------------------

std::string ServerController::installFolder() const
{
    return m_app && !m_app->folder().empty() ? m_app->folder() : ServerLayout::defaultRoot();
}

bool ServerController::setInstallFolder(const std::string& folder)
{
    if (installing() || serverActive())
        return false;
    if (m_app)
        m_app->setFolder(folder.empty() || ServerLayout::same(folder, ServerLayout::defaultRoot()) ? std::string()
                                                                                                   : folder);
    reinspect();
    return true;
}

std::string ServerController::installFolderFor(const std::string& picked)
{
    const std::string folder = ServerLayout::normalized(picked);
    const InstalledServer there = InstalledServer::inspect(ServerLayout(folder));
    if (folder.empty() || there.present || there.earlier
        || toLower(Paths::fileName(folder)) == toLower(kFolderName))
        return folder;
    return folder + (folder.back() == '/' ? "" : "/") + kFolderName;
}

// ---------------------------------------------------------------------
// What is there
// ---------------------------------------------------------------------

const Kernel* ServerController::kernel(const std::string& name) const
{
    const auto it = std::find_if(m_kernels.begin(), m_kernels.end(), [&](const Kernel& k) { return k.name == name; });
    return it == m_kernels.end() ? nullptr : &*it;
}

const ModelCard* ServerController::card(const std::string& kernel) const
{
    const auto it = std::find_if(m_cards.begin(), m_cards.end(), [&](const ModelCard& c) { return c.kernel == kernel; });
    if (it != m_cards.end())
        return &*it;
    const KernelRelease* release = installedKernel(kernel) ? nullptr : listedRelease(kernel);
    return release ? &release->card : nullptr;
}

std::string ServerController::modelTitle(const std::string& name) const
{
    const ModelEntry* entry = m_settings.model(name);
    const ModelCard* its = entry ? card(entry->kernel) : nullptr;
    if (!its)
        return name;
    const auto same = std::count_if(m_settings.models.begin(), m_settings.models.end(),
                                    [&](const ModelEntry& m) { return m.kernel == entry->kernel; });
    return same > 1 ? its->title + " (" + name + ")" : its->title;
}

void ServerController::reinspect()
{
    const ServerLayout where = layout();
    m_installed = InstalledServer::inspect(where);
    m_cards = m_installed.present ? Kernels::cards(where) : std::vector<ModelCard>();
    m_installedKernels = m_installed.present ? Kernels::installed(where) : std::vector<Kernels::Installed>();
    std::string error;
    m_settingsEarlier = InPlaceUpdate::hasEarlierSettings(where);
    std::optional<ServerSettings> read;
    if (!m_settingsEarlier)
        read = ServerSettings::load(where.settingsFile(), &error);
    m_settings = read ? std::move(*read) : ServerSettings();
    m_settingsError = error;
    if (m_settings.store.empty())
        m_settings.store = where.storeDir();
    if (!error.empty())
        logWarning(lcServer) << "the server's settings could not be read:" << loggablePath(where.settingsFile()) << error;
    m_earlierFound = m_installed.present && m_settings.models.empty() && m_app
        && OldInstallations::any(where, m_app->earlier());
    describeKernels();
    askPlans();
    changed.emit();
}

void ServerController::describeKernels()
{
    const std::string stamp = m_installed.present ? stampOf(layout()) : std::string();
    if (stamp == m_kernelsOf)
        return;
    m_kernelsOf = stamp;
    m_kernels.clear();
    m_kernelsError.clear();
    m_kernelsReading = !stamp.empty();
    if (stamp.empty()) {
        m_kernelsTask.cancel();
        return;
    }
    m_kernelsTask.start([this, stamp, where = layout()](const std::atomic<bool>& cancelled) {
        std::string error;
        std::vector<Kernel> found = Kernels::describe(where, &error, [&cancelled] { return cancelled.load(); });
        postSelf([this, stamp, found = std::move(found), error = std::move(error)]() mutable {
            if (stamp != m_kernelsOf)
                return;
            m_kernelsReading = false;
            m_kernels = std::move(found);
            m_kernelsError = std::move(error);
            if (!m_kernelsError.empty())
                logWarning(lcServer) << "the kernels could not be read:" << m_kernelsError;
            if (std::exchange(m_takeOverNext, false))
                takeOver();
            changed.emit();
        });
    });
}

// ---------------------------------------------------------------------
// The settings
// ---------------------------------------------------------------------

bool ServerController::saveSettings(ServerSettings settings, std::string* error)
{
    if (!m_settingsError.empty()) {
        if (error)
            *error = "settings.json could not be read, so it is not written over: " + m_settingsError + ".";
        return false;
    }
    if (settings.store.empty())
        settings.store = layout().storeDir();
    if (!settings.model(settings.defaultModel))
        settings.defaultModel.clear();
    if (m_settingsEarlier) {
        std::string rules;
        std::string why;
        Paths::readFile(layout().root + "/installer/earlier-settings.json", &rules);
        if (!InPlaceUpdate::keepSettings(layout(), rules, &why)) {
            if (error)
                *error = "The earlier server's settings.json could not be renamed: " + why + ".";
            return false;
        }
        m_settingsEarlier = false;
    }
    if (!settings.save(layout().settingsFile(), error))
        return false;
    m_settings = std::move(settings);
    if (!m_settings.models.empty())
        m_earlierFound = false;
    askPlans();
    changed.emit();
    return true;
}

bool ServerController::restartNeeded() const
{
    return serverActive() && m_running != m_settings;
}

void ServerController::restart()
{
    if (!serverActive()) {
        start();
        return;
    }
    keepLoaded();
    m_restartPending = true;
    if (status().state != ServerState::Stopping)
        stop();
}

// ---------------------------------------------------------------------
// The kernels there are
// ---------------------------------------------------------------------

void ServerController::refreshKernelList(bool again)
{
    if (m_kernelListReading)
        return;
    const auto age = m_kernelList.origin == KernelList::Origin::Current ? std::chrono::steady_clock::duration(kListAge)
                                                                        : std::chrono::steady_clock::duration(kListRetry);
    if (!again && m_kernelListTime && std::chrono::steady_clock::now() - *m_kernelListTime < age)
        return;
    m_kernelListReading = true;
    changed.emit();
    m_kernelListTask.start([this, source = m_kernelListSource,
                            copy = layout().kernelListFile()](const std::atomic<bool>& cancelled) {
        std::string error;
        KernelList list = KernelList::read(source, copy, &error, &cancelled);
        postSelf([this, list = std::move(list), error = std::move(error)]() mutable {
            m_kernelListReading = false;
            m_kernelListTime = std::chrono::steady_clock::now();
            // One read before is worth more than the installation's copy.
            if (list.origin == KernelList::Origin::Current || m_kernelList.origin != KernelList::Origin::Current)
                m_kernelList = std::move(list);
            m_kernelListError = std::move(error);
            changed.emit();
        });
    });
}

const Kernels::Installed* ServerController::installedKernel(const std::string& name) const
{
    const auto it = std::find_if(m_installedKernels.begin(), m_installedKernels.end(),
                                 [&](const Kernels::Installed& k) { return k.name == name; });
    return it == m_installedKernels.end() ? nullptr : &*it;
}

const KernelRelease* ServerController::listedRelease(const std::string& name) const
{
    const ListedKernel* listed = m_installed.present ? m_kernelList.kernel(name) : nullptr;
    return listed ? listed->releaseFor(m_installed.api) : nullptr;
}

std::vector<const ModelCard*> ServerController::offers() const
{
    std::vector<const ModelCard*> found;
    if (!m_pcFacts)
        return found;
    const std::vector<std::string> pcGpus = gpus();
    for (const ListedKernel& kernel : m_kernelList.kernels) {
        const KernelRelease* release = installedKernel(kernel.name) ? nullptr : listedRelease(kernel.name);
        if (release && release->card.runsOn(pcGpus) && (!pcGpus.empty() || release->card.gpus.empty()))
            found.push_back(&release->card);
    }
    std::sort(found.begin(), found.end(), [](const ModelCard* a, const ModelCard* b) { return a->title < b->title; });
    return found;
}

std::string ServerController::kernelUpdate(const std::string& name) const
{
    const Kernels::Installed* installed = installedKernel(name);
    const ListedKernel* listed = m_kernelList.kernel(name);
    const KernelRelease* release = !installed ? listedRelease(name)
                                 : listed     ? listed->updateFor(*installed, m_installed.api)
                                              : nullptr;
    return release ? release->version : std::string();
}

int64_t ServerController::kernelBytes(const std::string& name) const
{
    const KernelRelease* release = installedKernel(name) ? nullptr : listedRelease(name);
    return release ? release->package()->size : 0;
}

bool ServerController::kernelFits(const std::string& name) const
{
    const Kernels::Installed* installed = installedKernel(name);
    if (!installed)
        return false;
    if (installed->api != 0 && m_installed.api != 0 && installed->api != m_installed.api)
        return false;
    // The server leaves out what it cannot load.
    return m_kernelsReading || !m_kernelsError.empty() || kernel(name);
}

bool ServerController::kernelForeign(const std::string& name) const
{
    return m_kernelList.origin == KernelList::Origin::Current && installedKernel(name) && kernelRemovable(name)
        && !m_kernelList.kernel(name);
}

bool ServerController::kernelRemovable(const std::string& name) const
{
    return std::none_of(m_installed.kernels.begin(), m_installed.kernels.end(),
                        [&](const auto& kernel) { return kernel.first == name; });
}

std::string ServerController::kernelError(const std::string& name) const
{
    const auto it = m_kernelErrors.find(name);
    return it == m_kernelErrors.end() ? std::string() : it->second;
}

void ServerController::runKernelInstaller(const std::vector<std::string>& names,
                                          std::function<void(const KernelResult&)> done)
{
    std::vector<KernelDownload> downloads;
    for (const std::string& name : names)
        if (const KernelRelease* release = listedRelease(name))
            downloads.push_back(KernelDownload::of(*m_kernelList.kernel(name), *release));
    m_kernelProgress = {};
    m_kernelInstaller = std::make_unique<KernelInstaller>(std::move(downloads), layout());
    m_kernelInstaller->progress.connect(this, [this](const KernelProgress& progress) {
        m_kernelProgress = progress;
        kernelInstallChanged.emit();
    });
    m_kernelInstaller->ready.connect(this, [this] {
        holdServer([this] {
            if (m_kernelInstaller)
                m_kernelInstaller->proceed();
        });
    });
    m_kernelInstaller->finished.connect(this, [this, done = std::move(done)](const KernelResult& result) {
        // From the queue: the installer is not deleted from inside its own
        // signal.
        postSelf([this, done, result] {
            m_kernelInstaller.reset();
            if (m_held) {
                m_kernelsOf.clear();
                reinspect();
            }
            done(result);
            letGo();
            kernelInstallChanged.emit();
            changed.emit();
        });
    });
    m_kernelInstaller->start();
}

bool ServerController::installKernel(const std::string& name)
{
    if (installing() || kernelUpdate(name).empty())
        return false;
    m_kernelJob = name;
    m_kernelErrors.erase(name);
    runKernelInstaller({ name }, [this, name](const KernelResult& result) {
        m_kernelJob.clear();
        if (!result.ok && !result.cancelled)
            m_kernelErrors[name] = result.error;
    });
    kernelInstallChanged.emit();
    changed.emit();
    return true;
}

void ServerController::cancelKernelInstall()
{
    if (m_kernelInstaller)
        m_kernelInstaller->cancel();
}

// ---------------------------------------------------------------------
// Models of earlier installations
// ---------------------------------------------------------------------

void ServerController::takeOverEarlier()
{
    if (m_takingOver || installing() || !m_app || !m_installed.present || m_kernelsReading)
        return;
    m_takingOver = true;
    m_earlierNotes.clear();
    m_earlierError.clear();
    std::vector<std::string> missing;
    for (const std::string& name : OldInstallations::kernels(layout(), m_app->earlier()))
        if (!installedKernel(name) && listedRelease(name))
            missing.push_back(name);
    if (missing.empty()) {
        takeOver();
        return;
    }
    runKernelInstaller(missing, [this](const KernelResult& result) {
        m_takeOverNext = result.ok;
        if (result.ok)
            return;
        m_takingOver = false;
        if (!result.cancelled)
            m_earlierError = result.error;
    });
    changed.emit();
}

void ServerController::takeOver()
{
    changed.emit();
    m_earlierTask.start([this, where = layout(), kept = m_app->earlier(), kernels = m_kernels, cards = m_cards,
                         pcGpus = gpus(), settings = m_settings](const std::atomic<bool>&) {
        TakenOver taken = OldInstallations::takeOver(where, kept, kernels, cards, pcGpus, settings);
        postSelf([this, taken = std::move(taken)] {
            m_takingOver = false;
            m_earlierNotes = taken.notes;
            std::string error;
            if (!taken.models.empty() && !saveSettings(taken.settings, &error))
                m_earlierNotes.push_back(error);
            m_earlierFound = false;
            for (const std::string& note : m_earlierNotes)
                logInfo(lcServer) << "not taken over:" << note;
            changed.emit();
        });
    });
}

// ---------------------------------------------------------------------
// This PC
// ---------------------------------------------------------------------

void ServerController::checkPc()
{
    if (m_pcCheckRunning)
        return;
    m_pcCheckRunning = true;
    pcChecked.emit();
    PcCheck::runAsync(this, layout(), [this](PcFacts facts) { setPcFacts(std::move(facts)); });
}

void ServerController::setPcFacts(PcFacts facts)
{
    m_pcCheckRunning = false;
    m_pcFacts = std::move(facts);
    pcChecked.emit();
}

std::vector<PcCheckItem> ServerController::pcCheck() const
{
    if (!m_pcFacts)
        return {};
    std::vector<ModelCard> all = m_cards;
    for (const ListedKernel& kernel : m_kernelList.kernels)
        if (const KernelRelease* release = installedKernel(kernel.name) ? nullptr : listedRelease(kernel.name))
            all.push_back(release->card);
    return PcCheck::evaluate(*m_pcFacts, all);
}

MemoryFacts ServerController::memoryFor(const std::string& kernel) const
{
    const ModelCard* its = card(kernel);
    return !m_pcFacts ? MemoryFacts {} : its ? PcCheck::memoryFor(*its, *m_pcFacts) : m_pcFacts->memory;
}

// ---------------------------------------------------------------------
// The memory the models take
// ---------------------------------------------------------------------

const ModelPlan* ServerController::plan(const std::string& name) const
{
    const auto it = m_plans.find(name);
    return it == m_plans.end() ? nullptr : &it->second;
}

void ServerController::askPlans()
{
    // It would run the program a job is about to replace.
    if (m_held)
        return;
    if (!ready() || !m_settingsError.empty()) {
        m_plansTask.cancel();
        m_plans.clear();
        plansChanged.emit();
        return;
    }
    m_plansTask.start([this, where = layout(), settings = m_settings](const std::atomic<bool>& cancelled) {
        std::string error;
        const auto found = ServerMemory::plan(where, settings, &error, [&cancelled] { return cancelled.load(); });
        if (cancelled)
            return;
        postSelf([this, found, error] {
            m_plans.clear();
            if (found)
                for (const ModelPlan& plan : *found)
                    m_plans[plan.model] = plan;
            else
                logWarning(lcServer) << "the server's plan could not be read:" << error;
            plansChanged.emit();
        });
    });
}

std::optional<std::vector<std::string>> ServerController::settledModels() const
{
    const ServerState state = status().state;
    // One that ends falls silent first and holds its memory until its
    // process is gone, whoever told it to.
    if (state == ServerState::Starting || state == ServerState::Stopping || (running() && !stats().reachable))
        return std::nullopt;
    std::vector<std::string> loaded;
    for (const ServerModel* m : loadedModels()) {
        if (m->state == ServerModel::State::Loading)
            return std::nullopt;
        loaded.push_back(m->id);
    }
    return loaded;
}

void ServerController::askPlansWhereLoadedChanged()
{
    std::optional<std::vector<std::string>> loaded = settledModels();
    if (loaded == m_plansWith)
        return;
    m_plansWith = std::move(loaded);
    if (m_plansWith)
        askPlans();
}

// ---------------------------------------------------------------------
// The release and the package
// ---------------------------------------------------------------------

void ServerController::fetchRelease()
{
    if (m_releaseFetching)
        return;
    m_releaseFetching = true;
    releaseChanged.emit();
    m_releaseTask.start([this, url = m_releaseUrl](const std::atomic<bool>&) {
        std::string error;
        std::optional<ServerReleaseInfo> found = ServerRelease::fetchLatest(&error, url);
        postSelf([this, found = std::move(found), error = std::move(error)] {
            m_releaseFetching = false;
            m_releaseChecked = true;
            m_release = found;
            m_releaseError = found || !error.empty() ? error : "The server's release could not be found.";
            if (!m_releaseError.empty())
                logInfo(lcServer) << "no release of the server:" << m_releaseError;
            releaseChanged.emit();
        });
    });
}

bool ServerController::updateAvailable() const
{
    return m_release && m_installed.present
        && (m_installed.version.empty()
            || ServerRelease::compareVersions(m_release->version, m_installed.version) > 0);
}

bool ServerController::installServer(const std::string& file)
{
    if (installing() || (file.empty() && !m_release))
        return false;
    m_packageInstaller = file.empty()
        ? std::make_unique<ServerPackageInstaller>(*m_release, layout(), m_kernelListSource)
        : std::make_unique<ServerPackageInstaller>(file, layout(), m_kernelListSource);
    m_packageInstaller->progress.connect(this, [this](const PackageProgress& progress) {
        serverInstallProgress.emit(progress);
    });
    m_packageInstaller->finished.connect(this, [this](const PackageResult& result) { packageFinished(result); });
    m_packageJob = true;
    holdServer([this] { m_packageInstaller->start(); });
    return true;
}

void ServerController::packageFinished(const PackageResult& result)
{
    if (result.ok)
        logInfo(lcServer) << "server" << result.version << "installed";
    else if (!result.cancelled)
        logWarning(lcServer) << "the server could not be installed:" << result.error;
    m_packageJob = false;
    m_kernelsOf.clear();
    reinspect();
    // The package brought a list along.
    if (result.ok && m_kernelListTime && m_kernelList.origin != KernelList::Origin::Current)
        refreshKernelList(true);
    serverInstallFinished.emit(result);
    letGo();
}

bool ServerController::serverInstallRunning() const
{
    return m_packageJob;
}

void ServerController::cancelServerInstall()
{
    if (!m_packageJob)
        return;
    if (m_packageInstaller->isRunning()) {
        m_packageInstaller->cancel();
    } else {
        PackageResult result;
        result.cancelled = true;
        packageFinished(result);
    }
}

void ServerController::holdServer(std::function<void()> then)
{
    m_held = true;
    m_startAgain = running() || status().state == ServerState::Starting || m_restartPending;
    // Each of them runs the program.
    m_plansTask.stop();
    if (m_kernelsReading) {
        m_kernelsTask.stop();
        m_kernelsOf.clear();
    }
    if (!serverActive()) {
        then();
        return;
    }
    keepLoaded();
    m_whenDown = std::move(then);
    m_restartPending = false;
    if (status().state != ServerState::Stopping)
        stop();
}

void ServerController::letGo()
{
    if (!std::exchange(m_held, false))
        return;
    m_whenDown = nullptr;
    askPlans();
    describeKernels();
    if (!std::exchange(m_startAgain, false))
        return;
    if (serverActive())
        m_restartPending = true;
    else
        start();
}

// ---------------------------------------------------------------------
// A model's files
// ---------------------------------------------------------------------

std::vector<std::string> ServerController::partsInUse(const ModelEntry& entry) const
{
    std::vector<std::string> used;
    const ModelCard* its = card(entry.kernel);
    if (!its)
        return used;
    const std::vector<ModelPart> offered = its->partsFor(gpus());
    std::set<std::string> asked;
    for (const ModelPart& first : its->parts) {
        const auto set = entry.options.find(first.option);
        if (first.option.empty() || set == entry.options.end() || set->second.empty() || !asked.insert(first.option).second)
            continue;
        const std::string path = ServerLayout::normalized(set->second);
        const bool there = Paths::isDir(path) || Paths::isFile(path);
        const ModelPart* best = nullptr;
        int bestRank = 0;
        for (const ModelPart& part : its->parts) {
            if (part.option != first.option)
                continue;
            int rank = 0;
            if (!there) {
                // Nothing tells which it was: the one to fetch is one for
                // this PC.
                rank = 1;
            } else if (part.file.empty() || toLower(Paths::fileName(path)) == toLower(part.file)) {
                const std::string folder = part.file.empty() ? path : Paths::parentDir(path);
                const ModelInstaller::Status files = ModelInstaller::inspect({ { folder, part.files } }, {});
                // Half of them: a licence alone may be another's too.
                rank = files.complete()                                               ? 3
                     : toLower(Paths::fileName(folder)) == toLower(part.folder)       ? 2
                     : files.present > 0 && 2 * files.present >= files.files          ? 1
                                                                                      : 0;
            }
            const bool here = std::any_of(offered.begin(), offered.end(), [&](const ModelPart& p) { return p.name == part.name; });
            if (rank == 0 || (!there && !here))
                continue;
            rank = 2 * rank + (here ? 1 : 0);
            if (rank > bestRank) {
                best = &part;
                bestRank = rank;
            }
        }
        if (best)
            used.push_back(best->name);
    }
    return used;
}

std::vector<ModelPlace> ServerController::placesFor(const ModelRequest& request) const
{
    std::vector<ModelPlace> places;
    const ModelCard* its = card(request.kernel);
    if (!its)
        return places;
    const ServerLayout where = layout();
    const std::string own = where.modelsDir() + "/";
    const ModelEntry* entry = m_settings.model(request.model);
    const std::string mainFolder = !request.folder.empty() ? request.folder : entry ? entry->dir : std::string();
    const std::vector<ModelPart> offered = its->partsFor(gpus());
    for (const ModelPart& part : its->parts) {
        // One that is asked for by name may be in use without being offered
        // on this PC.
        const bool wanted = std::find(request.parts.begin(), request.parts.end(), part.name) != request.parts.end()
            || (part.required
                && std::any_of(offered.begin(), offered.end(), [&](const ModelPart& p) { return p.name == part.name; }));
        if (!wanted)
            continue;
        ModelPlace place;
        place.files = part.files;
        if (part.option.empty()) {
            place.folder = mainFolder.empty() ? own + part.folder : ServerLayout::normalized(mainFolder);
        } else {
            // Where the settings have it, or beside the model, if it is
            // there; else the installation's own folder.
            std::vector<std::string> candidates;
            if (entry)
                if (const auto it = entry->options.find(part.option); it != entry->options.end())
                    candidates.push_back(part.file.empty() ? it->second : Paths::parentDir(ServerLayout::normalized(it->second)));
            candidates.push_back(own + part.folder);
            if (!mainFolder.empty())
                candidates.push_back(Paths::parentDir(ServerLayout::normalized(mainFolder)) + "/" + part.folder);
            place.folder = own + part.folder;
            for (const std::string& folder : candidates) {
                if (ModelInstaller::inspect({ { folder, part.files } }, where.verifiedCacheFile()).complete()) {
                    place.folder = ServerLayout::normalized(folder);
                    break;
                }
            }
        }
        place.usersFolder = !startsWith(toLower(place.folder), toLower(own));
        place.mayReplace = request.mayReplace;
        places.push_back(std::move(place));
    }
    return places;
}

ModelInstaller::Status ServerController::inspectModel(const ModelRequest& request) const
{
    return ModelInstaller::inspect(placesFor(request), layout().verifiedCacheFile());
}

bool ServerController::installModel(const ModelRequest& request)
{
    const bool kernelThere = installedKernel(request.kernel) != nullptr;
    if (installing() || placesFor(request).empty() || (!kernelThere && !listedRelease(request.kernel)))
        return false;
    m_modelJob = true;
    m_modelRequest = request;
    m_modelProgress = {};
    m_modelKernelBytes = 0;
    if (kernelThere) {
        installFiles(request);
        changed.emit();
        return true;
    }

    const ModelInstaller::Status files = inspectModel(request);
    const int64_t missing = request.asItIs ? 0 : std::max<int64_t>(0, files.bytesMissing());
    m_kernelErrors.erase(request.kernel);
    runKernelInstaller({ request.kernel }, [this, request](const KernelResult& result) {
        if (!result.ok) {
            ModelInstallResult failed;
            failed.cancelled = result.cancelled;
            failed.error = result.error;
            modelFinished(std::move(failed));
            return;
        }
        m_modelKernelBytes = m_kernelProgress.total;
        installFiles(request);
    });
    m_kernelInstaller->progress.connect(this, [this, missing, count = files.files](const KernelProgress& kernel) {
        ModelInstallProgress& p = m_modelProgress;
        p.phase = kernel.phase == KernelProgress::Phase::Downloading ? ModelInstallProgress::Phase::Downloading
                                                                    : ModelInstallProgress::Phase::Checking;
        p.file = kKernelFile;
        p.fileIndex = 1;
        p.fileCount = count + 1;
        p.fileDone = p.bytesDone = kernel.done;
        p.fileTotal = kernel.total;
        p.bytesTotal = kernel.total + missing;
        p.bytesPerSecond = kernel.bytesPerSecond;
        p.secondsLeft = p.bytesPerSecond > 0 ? static_cast<double>(p.bytesTotal - p.bytesDone) / p.bytesPerSecond : -1;
        modelInstallProgress.emit(p);
    });
    changed.emit();
    return true;
}

void ServerController::installFiles(const ModelRequest& request)
{
    if (request.asItIs) {
        ModelInstallResult result;
        result.ok = addModel(request, &result.error);
        modelFinished(std::move(result));
        return;
    }
    const std::vector<ModelPlace> places = placesFor(request);
    ModelInstallOptions options;
    options.places = places;
    options.cacheFile = layout().verifiedCacheFile();
    options.baseUrl = m_modelBaseUrl;
    m_modelInstaller = std::make_unique<ModelInstaller>(std::move(options));
    m_modelInstaller->progress.connect(this, [this](ModelInstallProgress progress) {
        // The kernel before them was the job's first file.
        if (m_modelKernelBytes > 0 && progress.bytesTotal <= 0)
            return;
        progress.bytesDone += m_modelKernelBytes;
        progress.bytesTotal += m_modelKernelBytes;
        if (m_modelKernelBytes > 0 && progress.fileCount > 0) {
            ++progress.fileCount;
            progress.fileIndex += progress.fileIndex > 0 ? 1 : 0;
        }
        m_modelProgress = progress;
        modelInstallProgress.emit(progress);
    });
    m_modelInstaller->finished.connect(this, [this, request, places](ModelInstallResult result) {
        if (result.ok && !enterModel(request, places, &result.error))
            result.ok = false;
        if (!result.ok && !result.cancelled)
            logWarning(lcServer) << "the model's files are not in place:" << result.error;
        modelFinished(std::move(result));
    });
    m_modelInstaller->start();
}

void ServerController::modelFinished(ModelInstallResult result)
{
    m_modelJob = false;
    changed.emit();
    modelInstallFinished.emit(result);
}

void ServerController::cancelModelInstall()
{
    if (!m_modelJob)
        return;
    if (m_kernelInstaller)
        m_kernelInstaller->cancel();
    else if (m_modelInstaller)
        m_modelInstaller->cancel();
}

bool ServerController::enterModel(const ModelRequest& request, const std::vector<ModelPlace>& places,
                                  std::string* error)
{
    const ModelCard* its = card(request.kernel);
    if (!its) {
        if (error)
            *error = "The model's kernel is no longer installed.";
        return false;
    }
    std::string folder;
    PartPaths parts;
    for (const ModelPart& part : its->parts) {
        const auto place = std::find_if(places.begin(), places.end(),
                                        [&](const ModelPlace& p) { return p.files == part.files; });
        if (place == places.end())
            continue;
        if (part.option.empty())
            folder = place->folder;
        else
            parts.emplace_back(&part, part.pathIn(place->folder));
    }
    return enter(request, folder, parts, error);
}

bool ServerController::enter(const ModelRequest& request, const std::string& folder,
                             const PartPaths& parts, std::string* error)
{
    ServerSettings settings = m_settings;
    const ModelCard* its = card(request.kernel);
    ModelEntry* entry = settings.model(request.model);
    if (!entry) {
        ModelEntry fresh;
        fresh.kernel = request.kernel;
        fresh.name = settings.freeName(request.kernel);
        for (const auto& [part, path] : parts)
            fresh.options[part->option] = path;
        if (its)
            its->startOptions(fresh.options, gpus());
        settings.models.push_back(std::move(fresh));
        entry = &settings.models.back();
    } else {
        for (const auto& [part, path] : parts)
            if (entry->options[part->option] != path)
                part->put(entry->options, path);
    }
    if (!folder.empty())
        entry->dir = folder;
    return saveSettings(std::move(settings), error);
}

std::string ServerController::modelFolderFor(const std::string& picked, const std::string& kernelName) const
{
    const std::string folder = ServerLayout::normalized(picked);
    const ModelCard* its = card(kernelName);
    const ModelPart* part = its ? its->modelPart() : nullptr;
    if (folder.empty() || !part)
        return folder;
    for (const ModelFile& file : part->files) {
        std::error_code error;
        const auto size = fs::file_size(Paths::toFsPath(folder + "/" + file.name), error);
        if ((!error && static_cast<int64_t>(size) == file.size) || Paths::isFile(folder + "/" + file.name + ".part"))
            return folder;
    }
    const std::string name = folderName(its->title);
    if (toLower(Paths::fileName(folder)) == toLower(name))
        return folder;
    return folder + (folder.back() == '/' ? "" : "/") + name;
}

bool ServerController::addModel(const ModelRequest& request, std::string* error)
{
    // The parts beside it that are there already.
    PartPaths parts;
    const ModelCard* its = card(request.kernel);
    const ModelEntry* entry = m_settings.model(request.model);
    const std::vector<ModelPart> offered = its ? its->partsFor(gpus()) : std::vector<ModelPart>();
    for (const ModelPart& part : offered) {
        if (part.option.empty() || (entry && entry->options.contains(part.option)))
            continue;
        for (const std::string& folder : { layout().modelsDir() + "/" + part.folder,
                                           Paths::parentDir(request.folder) + "/" + part.folder }) {
            if (ModelInstaller::inspect({ { folder, part.files } }, {}).complete()) {
                parts.emplace_back(&part, part.pathIn(folder));
                break;
            }
        }
    }
    return enter(request, request.folder, parts, error);
}

bool ServerController::removesKernel(const Removal& removal) const
{
    return installedKernel(removal.kernel) && kernelRemovable(removal.kernel)
        && (removal.model.empty()
            || std::none_of(m_settings.models.begin(), m_settings.models.end(), [&](const ModelEntry& m) {
                   return m.kernel == removal.kernel && m.name != removal.model;
               }));
}

std::vector<ModelPlace> ServerController::ownFiles(const Removal& removal) const
{
    std::vector<ModelPlace> places;
    const ModelCard* its = card(removal.kernel);
    if (!its)
        return places;
    const std::string own = layout().modelsDir();
    std::vector<const ModelEntry*> going;
    // The folders and files the models that stay use.
    std::vector<std::string> used;
    for (const ModelEntry& entry : m_settings.models) {
        if (removal.model.empty() ? entry.kernel == removal.kernel : entry.name == removal.model) {
            going.push_back(&entry);
            continue;
        }
        used.push_back(ServerLayout::normalized(entry.dir));
        for (const auto& [key, value] : entry.options)
            used.push_back(ServerLayout::normalized(value));
    }
    const auto add = [&](const ModelPart& part, const std::string& folder) {
        const bool taken = std::any_of(used.begin(), used.end(), [&](const std::string& path) {
            return ServerLayout::same(path, folder) || startsWith(toLower(path), toLower(folder) + "/");
        });
        const bool listed = std::any_of(places.begin(), places.end(), [&](const ModelPlace& place) {
            return ServerLayout::same(place.folder, folder) && place.files == part.files;
        });
        if (!taken && !listed && isInside(folder, own))
            places.push_back({ .folder = folder, .files = part.files });
    };
    for (const ModelPart& part : its->parts) {
        // Where a download of it goes, begun or whole.
        add(part, own + "/" + part.folder);
        for (const ModelEntry* entry : going) {
            const auto option = entry->options.find(part.option);
            if (part.option.empty())
                add(part, ServerLayout::normalized(entry->dir));
            else if (option != entry->options.end())
                add(part, part.file.empty() ? ServerLayout::normalized(option->second)
                                            : Paths::parentDir(ServerLayout::normalized(option->second)));
        }
    }
    return places;
}

bool ServerController::remove(const Removal& removal, std::string* error)
{
    if (installing()) {
        if (error)
            *error = "Another job is under way.";
        return false;
    }
    const bool kernelGoes = removesKernel(removal);
    std::vector<ModelPlace> files = removal.files ? ownFiles(removal) : std::vector<ModelPlace>();
    ServerSettings settings = m_settings;
    std::erase_if(settings.models, [&](const ModelEntry& m) {
        const bool goes = removal.model.empty() ? m.kernel == removal.kernel : m.name == removal.model;
        if (goes)
            m_modelErrors.erase(m.name);
        return goes;
    });
    m_kernelErrors.erase(removal.kernel);
    if (settings.models.size() != m_settings.models.size() && !saveSettings(std::move(settings), error))
        return false;
    if (!kernelGoes && files.empty())
        return true;

    m_removing = true;
    const std::string folder = kernelGoes ? installedKernel(removal.kernel)->folder : std::string();
    const auto work = [this, folder, files = std::move(files), cache = layout().verifiedCacheFile(),
                       kernel = removal.kernel] {
        m_removeTask.start([this, folder, files, cache, kernel](const std::atomic<bool>&) {
            std::string why;
            if (!folder.empty() && !PackageFiles::removeFolder(folder, &why))
                why = "The kernel could not be removed: " + why + ".";
            if (why.empty())
                why = ModelInstaller::removeFiles(files, cache);
            postSelf([this, kernel, why] {
                m_removing = false;
                if (!why.empty()) {
                    logWarning(lcServer) << "not all of" << kernel << "is removed:" << loggablePath(why);
                    m_kernelErrors[kernel] = why;
                }
                m_kernelsOf.clear();
                reinspect();
                letGo();
            });
        });
    };
    if (kernelGoes)
        holdServer(work);
    else
        work();
    changed.emit();
    return true;
}

// ---------------------------------------------------------------------
// The server
// ---------------------------------------------------------------------

bool ServerController::serverActive() const
{
    const ServerState state = status().state;
    return state == ServerState::Starting || state == ServerState::Running || state == ServerState::Stopping;
}

bool ServerController::canStart() const
{
    return ready() && m_settingsError.empty() && !m_held;
}

void ServerController::start()
{
    if (!canStart() || serverActive())
        return;
    std::erase_if(m_loadWhenUp, [this](const std::string& name) { return !m_settings.model(name); });
    // The server loads the default model by itself, where that is wanted.
    const bool loads = m_loadWhenUp.empty()
        || (m_settings.loadAtStart && std::erase(m_loadWhenUp, m_settings.defaultName()) > 0);
    m_modelErrors.clear();
    configureProcess();
    m_process.start(loads);
}

void ServerController::stop()
{
    m_process.stop();
}

bool ServerController::serving() const
{
    if (status().state == ServerState::Starting)
        return true;
    // Until the first poll says which models are loaded, one is taken to be.
    return running() && (!stats().reachable || currentModel() || !m_modelBusy.empty());
}

bool ServerController::canToggle() const
{
    return serving() || canLoad();
}

void ServerController::toggle()
{
    if (serving())
        stop();
    else
        load(m_settings.defaultName());
}

void ServerController::refresh()
{
    if (!m_installed.present || serverActive() || m_held)
        return;
    configureProcess();
    m_process.refresh();
}

void ServerController::configureProcess()
{
    m_running = m_settings;
    m_process.setLayout(layout());
    m_process.setSettings(m_settings);
}

ServerEndpoint ServerController::endpoint() const
{
    const ServerSettings& s = serverActive() ? m_running : m_settings;
    return { ServerEndpoint::localHost(s.host), s.port, s.apiKey };
}

void ServerController::onStatusChanged(const ServerStatus& status)
{
    if (status.state != m_lastState) {
        if (status.state == ServerState::Running) {
            m_monitor.setEndpoint(endpoint());
            m_monitor.start(kPollIntervalMs);
            loadNext();
        } else if (m_lastState == ServerState::Running) {
            m_monitor.stop();
            m_modelTask.cancel();
        }
        m_lastState = status.state;
    }
    const bool down = status.state == ServerState::Stopped || status.state == ServerState::Failed;
    if (down && !m_restartPending && !m_held)
        m_loadWhenUp.clear();
    // From the queue rather than from inside this change: the start's own
    // changes then come after this one.
    if (down && std::exchange(m_restartPending, false) && status.state == ServerState::Stopped)
        postSelf([this] { start(); });
    if (down && m_whenDown)
        std::exchange(m_whenDown, nullptr)();
    askPlansWhereLoadedChanged();
    statusChanged.emit(status);
}

// ---------------------------------------------------------------------
// Its models
// ---------------------------------------------------------------------

const ServerModel* ServerController::model(const std::string& name) const
{
    if (!running())
        return nullptr;
    const std::vector<ServerModel>& models = stats().models;
    const auto it = std::find_if(models.begin(), models.end(), [&](const ServerModel& m) { return m.id == name; });
    return it == models.end() ? nullptr : &*it;
}

std::vector<const ServerModel*> ServerController::loadedModels() const
{
    std::vector<const ServerModel*> loaded;
    if (running())
        for (const ServerModel& m : stats().models)
            if (m.state != ServerModel::State::Unloaded)
                loaded.push_back(&m);
    return loaded;
}

const ServerModel* ServerController::currentModel() const
{
    const std::vector<const ServerModel*> loaded = loadedModels();
    const auto loading = std::find_if(loaded.begin(), loaded.end(), [](const ServerModel* m) {
        return m->state == ServerModel::State::Loading;
    });
    return loading != loaded.end() ? *loading : loaded.empty() ? nullptr : loaded.front();
}

const ServerModel* ServerController::loadedModel(std::string_view ability) const
{
    for (const ServerModel* m : loadedModels())
        if (m->state == ServerModel::State::Loaded && m->can(ability))
            return m;
    return nullptr;
}

std::string ServerController::loadedTitles() const
{
    std::string titles;
    for (const ServerModel* m : loadedModels())
        titles += (titles.empty() ? "" : ", ") + modelTitle(m->id);
    return titles;
}

void ServerController::keepLoaded()
{
    for (const ServerModel* m : loadedModels())
        if (std::find(m_loadWhenUp.begin(), m_loadWhenUp.end(), m->id) == m_loadWhenUp.end())
            m_loadWhenUp.push_back(m->id);
}

void ServerController::loadNext()
{
    if (m_loadWhenUp.empty() || !running())
        return;
    const std::string next = m_loadWhenUp.front();
    m_loadWhenUp.erase(m_loadWhenUp.begin());
    sendModelRequest(next, true);
}

bool ServerController::canLoad() const
{
    return m_modelBusy.empty() && !m_held && !m_restartPending
        && (running() || (!serverActive() && canStart()));
}

void ServerController::load(const std::string& name)
{
    if (!canLoad() || !m_settings.model(name))
        return;
    if (!running()) {
        m_loadWhenUp = { name };
        start();
        return;
    }
    // Entered since the server was started.
    if (!m_running.model(name)) {
        keepLoaded();
        m_restartPending = true;
        m_loadWhenUp.push_back(name);
        stop();
        return;
    }
    sendModelRequest(name, true);
}

void ServerController::unload(const std::string& name)
{
    if (canLoad() && running())
        sendModelRequest(name, false);
}

void ServerController::sendModelRequest(const std::string& name, bool load)
{
    m_modelBusy = name;
    m_modelErrors.erase(name);
    modelsChanged.emit();
    m_modelTask.start([this, name, load, where = endpoint()](const std::atomic<bool>& cancelled) {
        std::string error = load ? ServerApi::load(where, name, &cancelled) : ServerApi::unload(where, name, &cancelled);
        const bool dropped = cancelled;
        postSelf([this, name, dropped, error = std::move(error)] {
            m_modelBusy.clear();
            if (!error.empty() && !dropped) {
                m_modelErrors[name] = error;
                logWarning(lcServer) << name << "|" << error;
            }
            modelsChanged.emit();
            if (m_modelBusy.empty())
                loadNext();
        });
    });
}

std::string ServerController::modelError(const std::string& name) const
{
    if (const auto it = m_modelErrors.find(name); it != m_modelErrors.end())
        return it->second;
    const ServerModel* its = model(name);
    return its ? its->error : std::string();
}

void ServerController::shutdown()
{
    m_kernelsTask.cancel();
    m_plansTask.cancel();
    m_releaseTask.cancel();
    m_modelTask.cancel();
    m_kernelListTask.cancel();
    m_restartPending = false;
    m_startAgain = false;
    m_whenDown = nullptr;
    if (m_packageInstaller)
        m_packageInstaller->cancel();
    if (m_modelInstaller)
        m_modelInstaller->cancel();
    cancelKernelInstall();
    m_monitor.stop();

    // The server is left running, whoever started it: an installer closing
    // the application, a sign-out or a Quit does not take the models away
    // from the agents using them. The next start takes it on again, and
    // Stop ends it.
    if (status().state == ServerState::Starting || running())
        logInfo(lcServer) << "leaving the server running (PID" << status().pid << ")";
}

} // namespace nibbler
