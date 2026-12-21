#pragma once

#include "ServerLayout.h"
#include "ServerRelease.h"
#include "core/Object.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

namespace nibbler {

struct PackageProgress {
    enum class Phase { Downloading, Checking, Unpacking, Installing, Done };
    Phase phase = Phase::Downloading;
    // Downloading: bytes, of the release's size. Installing and Done:
    // files. Checking and Unpacking say nothing of how far they are, and
    // report 0 of 0.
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
    // The version installed, as the package's package.json says.
    std::string version;
};

// Downloads a release of the Nibbler server and installs it, the program
// alone: what the server's own installer (install.ps1) does in its section
// "The program", with the same result on disk, so that either installer
// can update or repair what the other installed. The model files are not
// its business; the Start Menu shortcuts and the sign-in entry the
// server's installer makes are left out, because this application is the
// server's front end.
//
// The steps:
//
//  1. Download the release's zip into a folder of its own,
//     %TEMP%\nibbler-package-<random>, and check it against the size and
//     the SHA-256 the release gives. A mismatch changes nothing.
//  2. Unpack it with Windows' own tar.exe and find the package's folder
//     in it. A package without bin\nibbler.exe, one of the libraries its
//     package.json lists in "bin" (nibbler.exe does not start without
//     them), or one of the files the server's installer requires, or with
//     a models.json that is not JSON, is refused, and nothing is changed.
//  3. Refuse while a nibbler.exe is running from the installation's bin
//     folder: Windows would not let it or the libraries it loaded be
//     replaced, and the server's installer refuses the same. The
//     application stops the server before it updates it, so this is a
//     safety net.
//  4. Make the folders (root, bin, models, logs) and copy the program in,
//     overwriting: the libraries in bin\ first and nibbler.exe after
//     everything else, the scripts and the other files the server's
//     installer copies, and any file under the package's models folder
//     unless an identical one is already there. A file another program
//     holds open for a moment is tried again for some two seconds. Files
//     in bin\ that the package does not have (a library an older version
//     shipped) are removed. settings.json gets the defaults merged into
//     what it holds (ServerInstallation). package.json comes last, so an
//     update that fails part-way still names the version that was there,
//     and is offered again.
//
// The temporary folder is removed at the end, whatever happened.
//
// On Linux the same steps follow install.sh's "Program" step: the release's
// Nibbler-<version>-linux-arm64.tar.gz, unpacked by the system's tar; the
// program is bin/nibbler and the scripts are start-nibbler.sh,
// stop-nibbler.sh and uninstall.sh. Every file is written beside its
// target as <name>.new and renamed over it, the programs in bin/ and the
// scripts with mode 755, the rest 644. install.sh's systemd unit is left
// out, as the sign-in entry is on Windows. A running server is found by
// /proc (its program file's path or the file itself).
//
// Cancel is honoured until the copying begins. The copying takes a few
// seconds (most of it one large library), and stopping part-way would
// leave a program of two versions.
class ServerPackageInstaller : public Object
{
public:
    ServerPackageInstaller(ServerReleaseInfo release, ServerLayout layout);
    // Cancels a job that is running and waits for its thread.
    ~ServerPackageInstaller() override;

    // Runs the job on a thread of its own. Nothing while it runs.
    void start();
    void cancel();
    // From start() until `finished` has been emitted.
    bool isRunning() const { return m_running; }

    // On the main thread, at most every 100 ms or so, and always when the
    // phase changes.
    Signal<PackageProgress> progress;
    // On the main thread, once per start().
    Signal<PackageResult> finished;

    // The job, on the calling thread: what start() runs, for the tests.
    // `progress` and `cancelled` may be empty.
    static PackageResult run(const ServerReleaseInfo& release, const ServerLayout& layout,
                             const std::function<void(const PackageProgress&)>& progress,
                             const std::function<bool()>& cancelled);

    // Installs from a zip already on disk (UTF-8 path): run() from step 2,
    // without the download and its checks.
    // `programOnly`: as ServerReleaseInfo::programOnly.
    static PackageResult installZip(const std::string& zipPath, const ServerLayout& layout,
                                    const std::function<void(const PackageProgress&)>& progress,
                                    const std::function<bool()>& cancelled, bool programOnly = false);

private:
    // On the worker: keeps `progress` and posts it, unless one is already
    // on its way, which then carries this one instead.
    void queueProgress(const PackageProgress& progress);

    ServerReleaseInfo m_release;
    ServerLayout m_layout;
    std::thread m_worker;
    std::atomic<bool> m_cancel { false };
    // Main thread only.
    bool m_running = false;

    std::mutex m_progressMutex;
    PackageProgress m_pendingProgress;
    bool m_progressPosted = false;
    // The worker's own, for the throttle.
    PackageProgress::Phase m_lastPhase = PackageProgress::Phase::Done;
    std::chrono::steady_clock::time_point m_lastReport;
};

} // namespace nibbler
