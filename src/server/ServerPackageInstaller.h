#pragma once

#include "core/Object.h"
#include "core/Signal.h"
#include "server/KernelList.h"
#include "server/ServerLayout.h"
#include "server/ServerRelease.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

namespace nibbler {

struct PackageProgress {
    // Kernels: those of the list that the server's update brings along.
    enum class Phase { Downloading, Checking, Unpacking, Kernels, Installing, Done };
    Phase phase = Phase::Downloading;
    // Downloading and Kernels: bytes. Installing and Done: files. Checking
    // and Unpacking, and Kernels at first, say nothing of how far they are,
    // and report 0 of 0.
    int64_t done = 0;
    int64_t total = 0;
    // While downloading, smoothed over the last few seconds; 0 otherwise.
    double bytesPerSecond = 0;
};

struct PackageResult {
    bool ok = false;
    bool cancelled = false;
    // Why it failed, in words for the user; empty when it did not.
    std::string error;
    // The version installed.
    std::string version;
};

// Installs the server's package, or updates what is there: the program,
// its kernels and its scripts. settings.json, the models, the saved
// conversations, the logs and every other kernel stay as they are, and
// installed kernels of the list (KernelList) are updated along with it.
//
//  1. Download the release's package into a folder of its own in the
//     temporary folder and check its size and SHA-256 -- or take a package
//     already on the disk.
//  2. Unpack it with the system's tar, and refuse it, nothing changed,
//     where it is no package of this server for this kind of PC, or where
//     its files are not those its SHA256SUMS names.
//  3. Get the newest release for this server of each installed kernel on
//     the list, where that is newer than what is installed and what the
//     package brings. One that is not to be had stays as it is.
//  4. Refuse while a server runs from the installation.
//  5. Copy: the kernels, each folder as a whole, the scripts and texts, the
//     program, and package.json last, so an update that fails part-way
//     still names the version that was there and is offered again. A kernel
//     is never replaced by an older version of it.
//
// Cancel is honoured until the copying begins, which takes a few seconds;
// stopping part-way would leave a program of two versions.
class ServerPackageInstaller : public Object
{
public:
    ServerPackageInstaller(ServerReleaseInfo release, ServerLayout layout,
                           KernelList::Source kernels = KernelList::source());
    // The same with a package on the disk, at `file`.
    ServerPackageInstaller(std::string file, ServerLayout layout, KernelList::Source kernels = KernelList::source());
    // Cancels a job that is running and waits for its thread.
    ~ServerPackageInstaller() override;

    void start();
    void cancel() { m_cancel = true; }
    // From start() until `finished` has been emitted.
    bool isRunning() const { return m_running; }

    // On the main thread, at most every 100 ms or so, and always when the
    // phase changes.
    Signal<PackageProgress> progress;
    // On the main thread, once per start().
    Signal<PackageResult> finished;

    // The job, on the calling thread; both functions may be empty. `abort`,
    // where given, breaks a download off at once.
    static PackageResult run(const ServerReleaseInfo& release, const ServerLayout& layout,
                             const std::function<void(const PackageProgress&)>& progress,
                             const std::function<bool()>& cancelled,
                             const KernelList::Source& kernelList = KernelList::source(),
                             const std::atomic<bool>* abort = nullptr);
    static PackageResult installFile(const std::string& file, const ServerLayout& layout,
                                     const std::function<void(const PackageProgress&)>& progress,
                                     const std::function<bool()>& cancelled,
                                     const KernelList::Source& kernelList = KernelList::source(),
                                     const std::atomic<bool>* abort = nullptr);

private:
    // On the worker: keeps `progress` and posts it, unless one is already
    // on its way, which then carries this one instead.
    void queueProgress(const PackageProgress& progress);

    ServerReleaseInfo m_release;
    std::string m_file;
    ServerLayout m_layout;
    KernelList::Source m_kernelList;
    std::thread m_worker;
    std::atomic<bool> m_cancel { false };
    bool m_running = false;

    std::mutex m_progressMutex;
    PackageProgress m_pendingProgress;
    bool m_progressPosted = false;
    // The worker's own, for the throttle.
    PackageProgress::Phase m_lastPhase = PackageProgress::Phase::Done;
    std::chrono::steady_clock::time_point m_lastReport;
};

} // namespace nibbler
