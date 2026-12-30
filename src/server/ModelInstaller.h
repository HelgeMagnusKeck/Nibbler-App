#pragma once

#include "core/Object.h"
#include "core/Signal.h"
#include "server/Kernels.h"
#include "server/ServerLayout.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <thread>
#include <vector>

namespace nibbler {

// The files of one part of a model, and the folder they are, or go, in.
struct ModelPlace {
    std::string folder;
    std::vector<ModelFile> files;
    // The folder is the user's own: a file there that is not the one
    // needed is left as it is, and named, unless `mayReplace` says that
    // the user agreed to have it replaced.
    bool usersFolder = false;
    bool mayReplace = false;
};

struct ModelInstallOptions {
    std::vector<ModelPlace> places;
    // What was checked before (ServerLayout::verifiedCacheFile()).
    std::string cacheFile;
    // The download host; the tests point it at a server of their own.
    std::string baseUrl = "https://huggingface.co";
    // Hashes again even the files the cache trusts.
    bool verifyAll = false;
    // A flag another thread sets to stop the job even while a download
    // waits on a stalled connection; start() points it at the installer's
    // own. It must outlive the job.
    const std::atomic<bool>* abort = nullptr;
};

struct ModelInstallProgress {
    // Scanning: deciding what each file needs, from sizes and the cache.
    // Checking: hashing a file that is there, or the part of a download an
    // earlier run left. Downloading: fetching a file, hashing it as it
    // arrives.
    enum class Phase { Scanning, Checking, Downloading, Done };
    Phase phase = Phase::Scanning;
    // The name of the file worked on; empty while scanning and when done.
    std::string file;
    // Its place among the files, from 1; 0 while scanning.
    int fileIndex = 0;
    int fileCount = 0;
    int64_t fileDone = 0;
    int64_t fileTotal = 0;
    // The whole job, for one progress bar: the bytes still to be read or
    // written when it began. It grows when a file turns out wrong and has
    // to be fetched after all; bytesDone never passes it and ends equal to
    // it.
    int64_t bytesDone = 0;
    int64_t bytesTotal = 0;
    // The rate of the transfer under way, smoothed over a few seconds.
    double bytesPerSecond = 0;
    // What is left of the job; -1 while unknown.
    double secondsLeft = -1;
};

struct ModelInstallResult {
    bool ok = false;
    bool cancelled = false;
    // What went wrong, in words for the user; empty when ok.
    std::string error;
    // The paths of the files missing or wrong at the end; and of those,
    // the ones of a user's folder that differ and were left as they were.
    std::vector<std::string> failed;
    std::vector<std::string> differing;
    int kept = 0;
    int downloaded = 0;
};

// Puts model files in place: checks those that are there by their SHA-256,
// downloads the others, and remembers what it checked.
//
// A download goes to <file>.part, resumes what an earlier run left there,
// and is renamed into place only once its hash is right: a file being
// replaced stays whole until then. The cache is saved after every file, so
// a run cut short keeps what it got. Before it begins, the job checks that
// the disks can hold what is still to fetch.
//
// start() runs it on a worker thread and reports through the signals, on
// the main thread. run() is the job itself, on the calling thread.
class ModelInstaller : public Object
{
public:
    explicit ModelInstaller(ModelInstallOptions options);
    // Cancels a job under way and waits for its worker to stop.
    ~ModelInstaller() override;

    void start();
    // Stops within a moment, with what is finished kept and a download's
    // .part left to resume.
    void cancel();
    // From start() until `finished` is emitted.
    bool isRunning() const { return m_running; }

    // At most about ten times a second, and at every change of phase or
    // file.
    Signal<ModelInstallProgress> progress;
    // Once per start(), after the last progress.
    Signal<ModelInstallResult> finished;

    static ModelInstallResult run(const ModelInstallOptions& options,
                                  const std::function<void(const ModelInstallProgress&)>& onProgress,
                                  const std::function<bool()>& cancelled);

    // What of `places` is there, quickly: no hashing, the cache taken at
    // its word.
    struct Status {
        int files = 0;
        // There with the right size, and of those the ones the cache
        // vouches for.
        int present = 0;
        int trusted = 0;
        int64_t bytesTotal = 0;
        int64_t bytesPresent = 0;
        // What the .part files of the others hold.
        int64_t bytesPartial = 0;

        bool complete() const { return files > 0 && present == files; }
        int64_t bytesMissing() const { return bytesTotal - bytesPresent - bytesPartial; }
    };
    static Status inspect(const std::vector<ModelPlace>& places, const std::string& cacheFile);

    // Deletes the files named in `places`, what is there of their downloads,
    // the folders that are empty then, and what the cache has on them. What
    // could not be deleted, in words for the user; empty where all could.
    // Blocking.
    static std::string removeFiles(const std::vector<ModelPlace>& places, const std::string& cacheFile);

    // The folder, `folder` or one under it, that holds the most of
    // `files` by name and size; empty where none holds any. Blocking.
    static std::string findFolder(const std::string& folder, const std::vector<ModelFile>& files,
                                  const std::function<bool()>& cancelled = {});

private:
    ModelInstallOptions m_options;
    std::thread m_worker;
    std::atomic<bool> m_cancel { false };
    bool m_running = false;
};

} // namespace nibbler
