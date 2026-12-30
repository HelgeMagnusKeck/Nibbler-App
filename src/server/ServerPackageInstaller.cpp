#include "ServerPackageInstaller.h"

#include "InPlaceUpdate.h"
#include "InstalledServer.h"
#include "KernelInstaller.h"
#include "Kernels.h"
#include "PackageFiles.h"
#include "core/logging/LogCategories.h"
#include "core/utils/Paths.h"
#include "core/utils/Sha256.h"
#include "core/utils/StringUtils.h"
#include "net/VerifiedDownload.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace nibbler {

namespace {

using PackageFiles::WorkFolder;
using Phase = PackageProgress::Phase;
using ProgressFunction = std::function<void(const PackageProgress&)>;
using CancelFunction = std::function<bool()>;

// The package and the folder it is unpacked into, in the work folder.
const std::string kPackageName = std::string("package") + PackageFiles::kEnding;
constexpr const char* kUnpackedName = "unpacked";
constexpr const char* kKernelsFolder = "bin/kernels/";

PackageResult failed(const std::string& error)
{
    logWarning(lcServer) << "the server package was not installed:" << loggablePath(error);
    PackageResult result;
    result.error = error;
    return result;
}

PackageResult cancelledResult()
{
    logInfo(lcServer) << "the server package's installation was cancelled";
    PackageResult result;
    result.cancelled = true;
    result.error = "The installation was cancelled; nothing was changed.";
    return result;
}

// The package's own folder in what it unpacked into: its one top folder,
// or the unpacked folder itself. Empty where neither has the program.
std::string findPackageFolder(const std::string& unpacked)
{
    const std::string exe = std::string("/bin/") + kServerExeName;
    if (Paths::isFile(unpacked + exe))
        return unpacked;
    for (const std::string& folder : PackageFiles::folderNamesIn(unpacked))
        if (Paths::isFile(unpacked + "/" + folder + exe))
            return unpacked + "/" + folder;
    return {};
}

// The first file of the package that is not the one its SHA256SUMS names;
// empty where all are, or where it has no such list.
std::string damagedFile(const std::string& package)
{
    std::string sums;
    if (!Paths::readFile(package + "/SHA256SUMS", &sums))
        return {};
    for (const std::string& raw : split(sums, '\n')) {
        // "<64 hex digits>  <path>", the path with a "*" or "./" before it.
        const std::string line = trimmed(raw);
        if (line.size() < 67)
            continue;
        std::string path = replaceAll(trimmed(std::string_view(line).substr(64)), "\\", "/");
        if (startsWith(path, "*"))
            path.erase(0, 1);
        if (startsWith(path, "./"))
            path.erase(0, 2);
        const std::optional<std::string> found = Sha256::ofFile(package + "/" + path);
        if (!found || *found != toLower(line.substr(0, 64)))
            return path;
    }
    return {};
}

// What of a package's top folder is not installed: what belongs to the
// installing, and what is the installation's own.
bool staysInPackage(const std::string& path)
{
    const std::string name = toLower(path);
    return name == "sha256sums" || name == "settings.json" || name == "package.json" || startsWith(name, "install.ps1")
        || startsWith(name, "install.sh") || startsWith(name, "install.cmd") || startsWith(name, "install ")
        || startsWith(name, "models/") || startsWith(name, "store/") || startsWith(name, "logs/");
}

// The installed kernels of the list with a newer release for the server in
// `package`: got, checked and loaded by that server once. One that is not to
// be had stays as it is.
std::vector<std::unique_ptr<KernelArchive>> kernelUpdates(const std::string& package, const InstalledServer& packaged,
                                                          const ServerLayout& layout, const KernelList::Source& source,
                                                          const ProgressFunction& report, const CancelFunction& cancelled,
                                                          const std::atomic<bool>* abort)
{
    std::vector<std::unique_ptr<KernelArchive>> updates;
    const std::vector<Kernels::Installed> installed = Kernels::installed(layout);
    if (installed.empty() || packaged.api == 0)
        return updates;
    report({ Phase::Kernels, 0, 0, 0 });
    const ServerLayout from(package);
    const std::vector<Kernels::Installed> brought = Kernels::installed(from);
    const KernelList list = KernelList::read(source, from.kernelListFile(), nullptr, abort);
    for (const Kernels::Installed& kernel : installed) {
        const ListedKernel* listed = list.kernel(kernel.name);
        const KernelRelease* release = listed ? listed->updateFor(kernel, packaged.api) : nullptr;
        const auto its = std::find_if(brought.begin(), brought.end(),
                                      [&](const Kernels::Installed& k) { return k.name == kernel.name; });
        if (!release || (its != brought.end() && !listed->updateFor(*its, packaged.api)))
            continue;
        auto archive = std::make_unique<KernelArchive>();
        const KernelResult result = archive->get(
            KernelDownload::of(*listed, *release), from.exe(),
            [&report](const KernelProgress& p) { report({ Phase::Kernels, p.done, p.total, p.bytesPerSecond }); },
            cancelled, abort);
        if (result.cancelled)
            break;
        if (result.ok)
            updates.push_back(std::move(archive));
    }
    return updates;
}

// Whether the kernel of the package stays out: a newer one that this server
// takes is installed.
bool staysInstalled(const Kernels::Installed& brought, const std::vector<Kernels::Installed>& installed)
{
    return std::any_of(installed.begin(), installed.end(), [&](const Kernels::Installed& k) {
        return k.name == brought.name && k.api == brought.api && !k.version.empty() && !brought.version.empty()
            && ServerRelease::compareVersions(k.version, brought.version) > 0;
    });
}

// Step 2 on: the package is in `work` as kPackageName.
PackageResult installFromWork(const WorkFolder& work, const ServerLayout& layout, const ProgressFunction& report,
                              const CancelFunction& cancelled, const KernelList::Source& kernelList,
                              const std::atomic<bool>* abort)
{
    const auto isCancelled = [&cancelled] { return cancelled && cancelled(); };

    // ---- Unpacking ----
    report({ Phase::Unpacking, 0, 0, 0 });
    if (isCancelled())
        return cancelledResult();
    const PackageFiles::Unpacked unpacking = PackageFiles::unpack(work, kPackageName, kUnpackedName, cancelled);
    if (unpacking.cancelled)
        return cancelledResult();
    if (!unpacking.ok)
        return failed("The package could not be unpacked: " + unpacking.error + ". Nothing was changed.");
    const std::string unpacked = work.path() + "/" + kUnpackedName;

    // ---- Is it a whole package, and for this PC? ----
    const std::string package = findPackageFolder(unpacked);
    const InstalledServer packaged = package.empty() ? InstalledServer() : InstalledServer::inspect(ServerLayout(package));
    if (packaged.earlier)
        return failed("This package is of an earlier Nibbler, a server for one model. This Nibbler needs version "
                      + std::string(ServerRelease::kFirstVersion) + " or newer. Nothing was changed.");
    if (packaged.version.empty())
        return failed("This is not a package of the Nibbler server. Nothing was changed.");
    if (packaged.platform != Kernels::platform())
        return failed("This package is for " + packaged.platform + ", and this PC needs one for "
                      + Kernels::platform() + ". Nothing was changed.");
    if (const std::string damaged = damagedFile(package); !damaged.empty())
        return failed("The package is damaged: " + damaged + " is not as it should be. Nothing was changed.");

    PackageResult result;
    result.version = packaged.version;

    // ---- The kernels to update with it ----
    const std::vector<std::unique_ptr<KernelArchive>> updates =
        kernelUpdates(package, packaged, layout, kernelList, report, cancelled, abort);

    // ---- Not over a running server ----
    const bool inPlace = InstalledServer::inspect(layout).earlier;
    if (inPlace && !InPlaceUpdate::stop(layout, cancelled) && isCancelled())
        return cancelledResult();
    if (const unsigned long pid = PackageFiles::runningFrom(layout.exe()))
        return failed(format("The server is running from %s (process %lu). Stop it first, then install again.",
                             Paths::toNative(layout.root).c_str(), pid));
    if (isCancelled())
        return cancelledResult();

    // ---- In the place of a server for one model ----
    if (inPlace) {
        std::string rules;
        std::string why;
        Paths::readFile(package + "/installer/earlier-settings.json", &rules);
        if (!InPlaceUpdate::clear(layout, rules, &why))
            return failed(format("The server in %s could not be replaced: %s. Nothing was changed.",
                                 Paths::toNative(layout.root).c_str(), why.c_str()));
        logInfo(lcServer) << "takes the place of an earlier server in" << loggablePath(layout.root);
    }

    // ---- Installing ----
    const std::string exe = std::string("bin/") + kServerExeName;
    std::vector<std::string> files;
    for (const std::string& file : PackageFiles::filesUnder(package))
        if (file != exe && !staysInPackage(file) && !startsWith(file, kKernelsFolder))
            files.push_back(file);
    files.push_back(exe);
    files.push_back("package.json");
    std::vector<Kernels::Installed> kernels = Kernels::installed(ServerLayout(package));
    std::erase_if(kernels, [installed = Kernels::installed(layout)](const Kernels::Installed& k) {
        return staysInstalled(k, installed);
    });

    int64_t done = 0;
    const int64_t steps = static_cast<int64_t>(files.size() + kernels.size() + updates.size());
    report({ Phase::Installing, done, steps, 0 });
    for (const std::string& folder : { layout.kernelsDir(), layout.modelsDir(), layout.storeDir(), layout.logsDir() })
        if (!Paths::makePath(folder))
            return failed(format("The folder %s could not be made.", Paths::toNative(folder).c_str()));
    for (const Kernels::Installed& kernel : kernels) {
        std::string why;
        if (!Kernels::put(layout, kernel.name, kernel.folder, &why))
            return failed("The kernel " + kernel.name + " could not be replaced: " + why + ".");
        report({ Phase::Installing, ++done, steps, 0 });
    }
    for (const std::unique_ptr<KernelArchive>& update : updates) {
        update->place(layout);
        report({ Phase::Installing, ++done, steps, 0 });
    }
    for (const std::string& file : files) {
        const std::string to = layout.root + "/" + file;
        std::string why;
        if (!Paths::makePath(Paths::parentDir(to)) || !PackageFiles::copyFile(package + "/" + file, to, &why))
            return failed(format("%s could not be copied into %s: %s. The installation is not complete; install again.",
                                 file.c_str(), Paths::toNative(layout.root).c_str(),
                                 why.empty() ? "its folder could not be made" : why.c_str()));
        report({ Phase::Installing, ++done, steps, 0 });
    }

    report({ Phase::Done, done, steps, 0 });
    logInfo(lcServer) << "installed the server" << result.version << "into" << loggablePath(layout.root)
                      << format("(%zu files)", files.size());
    result.ok = true;
    return result;
}

} // namespace

// ---------------------------------------------------------------------
// The job
// ---------------------------------------------------------------------

PackageResult ServerPackageInstaller::run(const ServerReleaseInfo& release,
                                          const ServerLayout& layout,
                                          const std::function<void(const PackageProgress&)>& progress,
                                          const std::function<bool()>& cancelled, const KernelList::Source& kernelList,
                                          const std::atomic<bool>* abort)
{
    const ProgressFunction report = [&progress](const PackageProgress& p) {
        if (progress)
            progress(p);
    };
    const auto isCancelled = [&cancelled] { return cancelled && cancelled(); };

    if (release.packageUrl.empty())
        return failed("The release names no package to download.");
    WorkFolder work;
    if (!work.isValid())
        return failed("No temporary folder could be made for the download.");
    logInfo(lcServer) << "downloading" << release.packageName
                      << format("(%lld bytes)", static_cast<long long>(release.packageSize));

    // Checked against the release's size and SHA-256 as it arrives.
    const VerifiedDownload::Result download = VerifiedDownload::run(
        release.packageUrl, work.path() + "/" + kPackageName, release.packageSize, release.packageSha256,
        "The server package",
        [&report](const VerifiedDownload::Progress& p) {
            if (p.checking)
                report({ Phase::Checking, 0, 0, 0 });
            else
                report({ Phase::Downloading, p.done, p.total, p.bytesPerSecond });
        },
        cancelled, abort);
    if (download.cancelled || isCancelled())
        return cancelledResult();
    if (!download.ok)
        return failed(download.error);
    return installFromWork(work, layout, report, cancelled, kernelList, abort);
}

PackageResult ServerPackageInstaller::installFile(const std::string& file, const ServerLayout& layout,
                                                  const std::function<void(const PackageProgress&)>& progress,
                                                  const std::function<bool()>& cancelled,
                                                  const KernelList::Source& kernelList, const std::atomic<bool>* abort)
{
    const ProgressFunction report = [&progress](const PackageProgress& p) {
        if (progress)
            progress(p);
    };
    if (!Paths::isFile(file))
        return failed(format("There is no package at %s.", Paths::toNative(file).c_str()));
    WorkFolder work;
    if (!work.isValid())
        return failed("No temporary folder could be made to unpack the package in.");
    std::string why;
    if (!PackageFiles::copyFile(file, work.path() + "/" + kPackageName, &why))
        return failed("The package could not be read: " + why + ".");
    return installFromWork(work, layout, report, cancelled, kernelList, abort);
}

// ---------------------------------------------------------------------
// The object
// ---------------------------------------------------------------------

ServerPackageInstaller::ServerPackageInstaller(ServerReleaseInfo release, ServerLayout layout, KernelList::Source kernels)
    : m_release(std::move(release)), m_layout(std::move(layout)), m_kernelList(std::move(kernels))
{
}

ServerPackageInstaller::ServerPackageInstaller(std::string file, ServerLayout layout, KernelList::Source kernels)
    : m_file(std::move(file)), m_layout(std::move(layout)), m_kernelList(std::move(kernels))
{
}

ServerPackageInstaller::~ServerPackageInstaller()
{
    m_cancel = true;
    if (m_worker.joinable())
        m_worker.join();
}

void ServerPackageInstaller::start()
{
    if (m_running)
        return;
    if (m_worker.joinable())
        m_worker.join();
    m_cancel = false;
    m_running = true;
    m_lastPhase = PackageProgress::Phase::Done;
    m_lastReport = {};

    m_worker = std::thread([this] {
        const auto report = [this](const PackageProgress& p) { queueProgress(p); };
        const auto cancelled = [this] { return m_cancel.load(); };
        PackageResult result = m_file.empty() ? run(m_release, m_layout, report, cancelled, m_kernelList, &m_cancel)
                                              : installFile(m_file, m_layout, report, cancelled, m_kernelList, &m_cancel);
        postSelf([this, result = std::move(result)] {
            // Posting this was the worker's last act, so the join takes
            // no time, and a slot may start() again.
            if (m_worker.joinable())
                m_worker.join();
            m_running = false;
            finished.emit(result);
        });
    });
}

void ServerPackageInstaller::queueProgress(const PackageProgress& p)
{
    const auto now = std::chrono::steady_clock::now();
    const bool phaseChanged = p.phase != m_lastPhase;
    const bool complete = p.total > 0 && p.done >= p.total;
    if (!phaseChanged && !complete && now - m_lastReport < std::chrono::milliseconds(100))
        return;
    m_lastPhase = p.phase;
    m_lastReport = now;

    std::lock_guard<std::mutex> lock(m_progressMutex);
    m_pendingProgress = p;
    if (m_progressPosted)
        return;
    m_progressPosted = true;
    postSelf([this] {
        PackageProgress latest;
        {
            std::lock_guard<std::mutex> lock(m_progressMutex);
            latest = m_pendingProgress;
            m_progressPosted = false;
        }
        progress.emit(latest);
    });
}

} // namespace nibbler
