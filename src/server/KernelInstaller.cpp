#include "KernelInstaller.h"

#include "Kernels.h"
#include "core/logging/LogCategories.h"
#include "core/utils/Paths.h"
#include "core/utils/StringUtils.h"
#include "net/VerifiedDownload.h"

#include <algorithm>
#include <filesystem>
#include <utility>

namespace nibbler {

namespace {

namespace fs = std::filesystem;
using Phase = KernelProgress::Phase;

// The files of an archive lie in <work>/<kUnpacked>/<name>, which is so a
// folder of kernels with this one in it.
constexpr const char* kUnpacked = "kernels";
constexpr int64_t kReportMs = 100;

KernelResult failed(const std::string& name, const std::string& why)
{
    logWarning(lcServer) << "the kernel" << name << "was not installed:" << loggablePath(why);
    return { .error = why };
}

// The name of an entry that would end up outside the folder `name`; empty
// where there is none.
std::string outside(const std::vector<std::string>& entries, const std::string& name)
{
    for (const std::string& entry : entries) {
        std::vector<std::string> parts = split(entry, '/');
        if (!parts.empty() && parts.back().empty())
            parts.pop_back();
        if (parts.empty() || parts.front() != name
            || !std::all_of(parts.begin(), parts.end(), &Kernels::isPlainName))
            return entry;
    }
    return {};
}

// Files and folders, and nothing that points to somewhere else.
bool onlyFiles(const std::string& folder)
{
    std::error_code error;
    fs::recursive_directory_iterator it(Paths::toFsPath(folder), error);
    for (const fs::recursive_directory_iterator end; !error && it != end; it.increment(error)) {
        const fs::file_type type = it->symlink_status(error).type();
        if (error || (type != fs::file_type::regular && type != fs::file_type::directory))
            return false;
    }
    return !error;
}

} // namespace

KernelDownload KernelDownload::of(const ListedKernel& kernel, const KernelRelease& release)
{
    return { kernel.name, release.version, release.api, release.package() ? *release.package() : KernelPackage() };
}

// ---------------------------------------------------------------------
// The archive
// ---------------------------------------------------------------------

KernelResult KernelArchive::get(const KernelDownload& download, const std::string& exe,
                                const std::function<void(const KernelProgress&)>& progress,
                                const std::function<bool()>& cancelled, const std::atomic<bool>* abort)
{
    const auto report = [&progress](const KernelProgress& p) {
        if (progress)
            progress(p);
    };
    const auto isCancelled = [&cancelled] { return cancelled && cancelled(); };
    const auto stopped = [] { return KernelResult { .cancelled = true, .error = "The installation was cancelled." }; };
    const auto damaged = [&download](const std::string& why) {
        return failed(download.name, "The kernel's archive is not as it should be: " + why + ".");
    };
    m_name = download.name;
    if (!m_work.isValid())
        return failed(m_name, "No temporary folder could be made for the download.");

    // ---- The download ----
    const int64_t size = download.package.size;
    logInfo(lcServer) << "downloading the kernel" << m_name << download.version;
    const std::string archive = std::string("kernel") + PackageFiles::kEnding;
    const VerifiedDownload::Result got = VerifiedDownload::run(
        download.package.url, m_work.path() + "/" + archive, size, download.package.sha256, "The kernel",
        [&](const VerifiedDownload::Progress& p) {
            report({ p.checking ? Phase::Checking : Phase::Downloading, std::min(p.done, size), size,
                     p.checking ? 0 : p.bytesPerSecond });
        },
        cancelled, abort);
    if (got.cancelled || isCancelled())
        return stopped();
    if (!got.ok)
        return failed(m_name, got.error);
    report({ Phase::Checking, size, size, 0 });

    // ---- What is in it ----
    const std::vector<std::string> names = PackageFiles::namesIn(m_work, archive, cancelled);
    if (isCancelled())
        return stopped();
    if (names.empty())
        return damaged("it cannot be read");
    if (const std::string entry = outside(names, m_name); !entry.empty())
        return damaged("it has files outside the kernel's folder");
    const PackageFiles::Unpacked unpacked = PackageFiles::unpack(m_work, archive, kUnpacked, cancelled);
    if (unpacked.cancelled)
        return stopped();
    if (!unpacked.ok)
        return failed(m_name, "The kernel could not be unpacked: " + unpacked.error + ".");
    const std::string kernels = m_work.path() + "/" + kUnpacked;
    const std::string folder = kernels + "/" + m_name;
    const std::optional<Kernels::Installed> found = Kernels::inspect(folder);
    if (!onlyFiles(folder) || !found)
        return damaged("the kernel is not in it");
    if (found->name != m_name || found->version != download.version || found->platform != Kernels::platform()
        || found->api != download.api)
        return damaged("it holds another kernel or version than the list says");
    std::string text;
    std::string why = "it is missing";
    if (!Paths::readFile(folder + "/model.json", &text) || !ModelCard::parse(text, &why))
        return damaged("its model.json: " + why);

    // ---- Does the server take it? ----
    const std::vector<Kernel> described = Kernels::describeIn(exe, kernels, &why, cancelled);
    if (isCancelled())
        return stopped();
    if (std::none_of(described.begin(), described.end(), [this](const Kernel& k) { return k.name == m_name; }))
        return failed(m_name, "The server could not load the kernel" + (why.empty() ? std::string() : ": " + why) + ".");
    return { .ok = true };
}

KernelResult KernelArchive::place(const ServerLayout& layout) const
{
    std::string why;
    if (!Kernels::put(layout, m_name, m_work.path() + "/" + kUnpacked + "/" + m_name, &why))
        return failed(m_name, "The kernel could not be put in place: " + why + ".");
    logInfo(lcServer) << "installed the kernel" << m_name;
    return { .ok = true };
}

// ---------------------------------------------------------------------
// The job
// ---------------------------------------------------------------------

KernelResult KernelInstaller::run(const std::vector<KernelDownload>& downloads, const ServerLayout& layout,
                                  const std::function<void(const KernelProgress&)>& progress,
                                  const std::function<bool()>& cancelled, const std::function<bool()>& mayPlace,
                                  const std::atomic<bool>* abort)
{
    int64_t total = 0;
    for (const KernelDownload& download : downloads)
        total += download.package.size;
    int64_t before = 0;
    const auto report = [&](KernelProgress p) {
        p.done += before;
        p.total = total;
        if (progress)
            progress(p);
    };

    std::vector<std::unique_ptr<KernelArchive>> archives;
    for (const KernelDownload& download : downloads) {
        archives.push_back(std::make_unique<KernelArchive>());
        if (KernelResult result = archives.back()->get(download, layout.exe(), report, cancelled, abort); !result.ok)
            return result;
        before += download.package.size;
    }

    report({ Phase::Waiting });
    if ((mayPlace && !mayPlace()) || (cancelled && cancelled()))
        return { .cancelled = true, .error = "The installation was cancelled." };
    if (const unsigned long pid = PackageFiles::runningFrom(layout.exe()))
        return { .error = format("The server is running from %s (process %lu). Stop it first, then try again.",
                                 Paths::toNative(layout.root).c_str(), pid) };
    report({ Phase::Placing });
    for (const std::unique_ptr<KernelArchive>& archive : archives)
        if (KernelResult result = archive->place(layout); !result.ok)
            return result;
    report({ Phase::Done });
    return { .ok = true };
}

// ---------------------------------------------------------------------
// The object
// ---------------------------------------------------------------------

KernelInstaller::KernelInstaller(std::vector<KernelDownload> downloads, ServerLayout layout)
    : m_downloads(std::move(downloads)), m_layout(std::move(layout))
{
}

KernelInstaller::~KernelInstaller()
{
    cancel();
    if (m_worker.joinable())
        m_worker.join();
}

void KernelInstaller::cancel()
{
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_cancel = true;
    }
    m_condition.notify_all();
}

void KernelInstaller::proceed()
{
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_proceed = true;
    }
    m_condition.notify_all();
}

void KernelInstaller::start()
{
    if (m_running)
        return;
    if (m_worker.joinable())
        m_worker.join();
    m_cancel = false;
    m_proceed = false;
    m_running = true;
    m_lastPhase = Phase::Done;
    m_lastReport = {};

    m_worker = std::thread([this] {
        const auto mayPlace = [this] {
            postSelf([this] { ready.emit(); });
            std::unique_lock<std::mutex> lock(m_mutex);
            m_condition.wait(lock, [this] { return m_proceed || m_cancel; });
            return m_proceed;
        };
        KernelResult result = run(m_downloads, m_layout, [this](const KernelProgress& p) { report(p); },
                                  [this] { return m_cancel.load(); }, mayPlace, &m_cancel);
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

void KernelInstaller::report(const KernelProgress& p)
{
    const auto now = std::chrono::steady_clock::now();
    if (p.phase == m_lastPhase && p.done < p.total && now - m_lastReport < std::chrono::milliseconds(kReportMs))
        return;
    m_lastPhase = p.phase;
    m_lastReport = now;
    postSelf([this, p] { progress.emit(p); });
}

} // namespace nibbler
