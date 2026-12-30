#pragma once

#include "KernelList.h"
#include "PackageFiles.h"
#include "ServerLayout.h"
#include "core/Object.h"
#include "core/Signal.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace nibbler {

// A kernel to get: a release of the list, for the server it is to run in.
struct KernelDownload {
    std::string name;
    std::string version;
    int api = 0;
    KernelPackage package;

    static KernelDownload of(const ListedKernel& kernel, const KernelRelease& release);
};

struct KernelProgress {
    // Checking: from the last byte until the server has loaded the kernel.
    // Waiting: for the server to stop. Placing takes a moment.
    enum class Phase { Downloading, Checking, Waiting, Placing, Done };
    Phase phase = Phase::Downloading;
    // The bytes of all the kernels of the job.
    int64_t done = 0;
    int64_t total = 0;
    double bytesPerSecond = 0;
};

struct KernelResult {
    bool ok = false;
    bool cancelled = false;
    // Why it failed, in words for the user; empty when it did not.
    std::string error {};
};

// A kernel's archive, downloaded, unpacked and checked, in a temporary
// folder that goes with this.
class KernelArchive
{
public:
    // Blocking. The archive's size and SHA-256 have to be the list's; its
    // files all in the one folder named after the kernel; its package.json
    // that of the kernel, the version, the platform and the interface asked
    // for; and the server `exe` has to load the kernel, alone.
    KernelResult get(const KernelDownload& download, const std::string& exe,
                     const std::function<void(const KernelProgress&)>& progress,
                     const std::function<bool()>& cancelled, const std::atomic<bool>* abort = nullptr);
    // Puts it into the installation in place of what is there under its
    // name. The server must not run.
    KernelResult place(const ServerLayout& layout) const;

private:
    PackageFiles::WorkFolder m_work;
    std::string m_name;
};

// Installs kernels of the list, or updates them. All are downloaded and
// checked first, then `ready` is emitted, and once proceed() says that the
// server has stopped they are put in place.
//
// Cancel is honoured until then; the installation is as it was.
class KernelInstaller : public Object
{
public:
    KernelInstaller(std::vector<KernelDownload> downloads, ServerLayout layout);
    // Cancels a job that is running and waits for its thread.
    ~KernelInstaller() override;

    void start();
    void cancel();
    void proceed();
    // From start() until `finished` has been emitted.
    bool isRunning() const { return m_running; }

    // On the main thread, at most every 100 ms or so, and always when the
    // phase changes.
    Signal<KernelProgress> progress;
    // Nothing has been changed yet; the job waits for proceed().
    Signal<> ready;
    // Once per start().
    Signal<KernelResult> finished;

    // The job, on the calling thread. `mayPlace` waits for the server to
    // stop, and is false where that is not to be; it may be empty.
    static KernelResult run(const std::vector<KernelDownload>& downloads, const ServerLayout& layout,
                            const std::function<void(const KernelProgress&)>& progress,
                            const std::function<bool()>& cancelled, const std::function<bool()>& mayPlace = {},
                            const std::atomic<bool>* abort = nullptr);

private:
    void report(const KernelProgress& progress);

    std::vector<KernelDownload> m_downloads;
    ServerLayout m_layout;
    std::thread m_worker;
    std::atomic<bool> m_cancel { false };
    bool m_running = false;

    std::mutex m_mutex;
    std::condition_variable m_condition;
    bool m_proceed = false;
    // The worker's own, for the throttle.
    KernelProgress::Phase m_lastPhase = KernelProgress::Phase::Done;
    std::chrono::steady_clock::time_point m_lastReport;
};

} // namespace nibbler
