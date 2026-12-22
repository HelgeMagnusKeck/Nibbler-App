#pragma once

#include "core/Object.h"
#include "core/Signal.h"
#include "server/ModelManifest.h"
#include "server/ServerLayout.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <thread>
#include <vector>

namespace nibbler {

// Where one of the manifest's folders is when it is not under
// <root>\models: the checkpoint's, in a folder of the user's own choosing
// (settings.json "modelDir"; the server is started with --model-dir).
struct ModelFolder {
    // The manifest folder it stands for ("qwen4-nvfp4"), and the folder
    // its files are in: absolute, forward slashes. Both empty: every
    // folder is under <root>\models.
    std::string dir;
    std::string folder;

    bool isSet() const { return !dir.empty() && !folder.empty(); }
    // The folder the files of the manifest's `ofDir` are in.
    std::string folderOf(const ServerLayout& layout, const std::string& ofDir) const;
    // Where `file` is, or goes.
    std::string pathOf(const ServerLayout& layout, const ModelFile& file) const;

    // `path` as the folders here are written: absolute, forward slashes,
    // no trailing one. "" stays "".
    static std::string normalized(const std::string& path);
    // Whether two such paths name one folder, as Windows compares them
    // (case ignored); on Linux, case kept.
    static bool same(const std::string& a, const std::string& b);
};

struct ModelInstallOptions {
    // Where the files go: <root>\models\<dir>\<name>, the cache beside them.
    ServerLayout layout;
    // The files to install: their list is `manifest.files`. For a manifest
    // that offers a choice of checkpoint, the one withCheckpoint() makes
    // for the checkpoint chosen.
    ModelManifest manifest;
    // A folder to take files from before downloading them: a previous
    // installation, or a folder of files downloaded by hand. Searched with
    // every folder under it for the manifest's files by name; only a file
    // of the right size is a candidate, and every one is hashed before it
    // counts. Empty: none.
    std::string sourceFolder;
    // A candidate on the target's own volume is hard linked rather than
    // copied: no second 45 GB on the disk, and done in a moment. Copied
    // when this is false, or the candidate is on another volume.
    bool link = true;
    // Hashes again even the files the cache trusts, as the server
    // installer's -Verify does.
    bool verifyAll = false;
    // The download host; the tests point it at a server of their own.
    std::string baseUrl = "https://huggingface.co";
    // Where the files the manifest marks "bundled" are: an unpacked server
    // package's models folder, laid out as <dir>\<name>. Empty: none.
    std::string bundleFolder;
    // A flag another thread sets to stop the job even while a download
    // waits on a stalled connection (Http::Options::abort); start() points
    // it at the installer's own. It must outlive the job.
    const std::atomic<bool>* abort = nullptr;
    // The checkpoint's files in a folder of the user's own rather than in
    // <root>\models: they are checked there and used where they are, a
    // file missing there is taken from the source folder or downloaded
    // into it, and the folder is made where it is missing. It is the
    // user's, though: no file of it is ever deleted, and the only files
    // written there are the manifest's own that are missing (and the
    // .part of one on its way). A file there under one of the manifest's
    // names that is not this version's -- its size differs, or its
    // SHA-256 is none the manifest accepts -- is left as it is unless
    // `replaceInModelFolder` names it: the job goes on with the others,
    // and ends not ok with the file in ModelInstallResult::differing. A
    // job is refused before it begins where the folder holds a
    // *.safetensors the manifest does not name -- the server loads every
    // one it finds, and it is not this job's to delete. A folder that is
    // <root>\models\<dir> itself is no model folder.
    ModelFolder modelFolder;
    // With a model folder: the keys ("dir/name") of its files the user has
    // agreed to have replaced, having been told they differ (the setup's
    // Replace). Each that is not this version's is then replaced as a file
    // in <root>\models is: the new one is written beside it as its .part
    // and renamed over it once checked. Empty: none is.
    std::vector<std::string> replaceInModelFolder;
    // With a model folder: the file names a copy of the checkpoint in
    // <root>\models\<dir> may be made of -- those of every checkpoint the
    // manifest offers. Each of that copy's files with the right size is a
    // candidate, as the source folder's are; and once every file is in
    // place and checked the copy is removed: these names, every
    // *.safetensors and the .part of either, and the folder if nothing
    // else is in it. Empty: the names of the manifest's own files there.
    std::vector<std::string> ownCopyNames;
    // The keys ("dir/name") of files the manifest has that this job leaves
    // out on purpose -- the side file the user turned off: a file of them
    // that is there stays, and so does the cache's word on it, so that
    // turning it on again needs no download and no hashing. Their folders
    // are not the job's (it cleans only the folders of `manifest.files`).
    std::vector<std::string> leftOut;
};

struct ModelInstallProgress {
    // Scanning: deciding what each file needs (sizes, the cache, the
    // source folder); nothing is read or written. Checking: hashing a file
    // that is there, or the part of a download an earlier run left.
    // Linking: hashing a file just hard linked into place. Copying: copying
    // a file from the source folder, hashing it on the way. Downloading:
    // fetching a file, hashing it as it arrives.
    enum class Phase { Scanning, Checking, Linking, Copying, Downloading, Done };
    Phase phase = Phase::Scanning;
    // The key of the file being worked on ("dir/name"); empty while
    // scanning and when done.
    std::string file;
    // That file's place in the manifest, from 1; 0 while scanning. Done
    // ends with fileIndex == fileCount.
    int fileIndex = 0;
    int fileCount = 0;
    // That file's bytes in this phase: hashed, copied, or in the download
    // so far (what an earlier run left included).
    int64_t fileDone = 0;
    int64_t fileTotal = 0;
    // The whole job, for one progress bar: the bytes still to be read or
    // written when the job began -- each file to download, copy or hash
    // counts its size, a file kept counts nothing. When a file turns out
    // wrong and has to be fetched after all, bytesTotal grows, and the bar
    // steps back a little; bytesDone never passes it, never goes back,
    // and ends equal to it.
    int64_t bytesDone = 0;
    int64_t bytesTotal = 0;
    // The rate of the transfer under way, smoothed over a few seconds; 0
    // when none.
    double bytesPerSecond = 0;
    // What is left of the whole job at its smoothed overall rate; -1 while
    // that is unknown.
    double secondsLeft = -1;
};

struct ModelInstallResult {
    bool ok = false;
    bool cancelled = false;
    // What went wrong, in words for the user; empty when ok.
    std::string error;
    // The keys of the files that are missing or wrong at the end: those
    // that failed, and on a cancel those not reached.
    std::vector<std::string> failed;
    // Of those, the files of the model folder that are there but not this
    // version's and were left as they are, since the user has not agreed
    // to have them replaced (ModelInstallOptions::replaceInModelFolder).
    std::vector<std::string> differing;
    // Files already right and left alone; files hard linked, copied and
    // downloaded into place.
    int kept = 0;
    int linked = 0;
    int copied = 0;
    int downloaded = 0;
};

// Puts the server's model files in place: downloads them from Hugging
// Face, or takes them from a folder the user picked, checks every one by
// its SHA-256, and records what it checked in models\.verified.json.
//
// It does what the server's own installer (install.ps1) does to the
// models folder, file for file, so that either can repair or update what
// the other installed:
//
//   * a file there with the right size that the cache trusts is kept; one
//     the cache does not trust is hashed, kept when right and replaced
//     when not; one of the wrong size is replaced. Right is the
//     manifest's SHA-256, or one of the other versions it accepts for the
//     file (ModelFile::sha256Also), and the cache records the one found
//     (an install.ps1 that knows no "sha256Also" hashes such a file again
//     and replaces it);
//   * a file to get comes from the package's bundle (for a file marked
//     "bundled") or the source folder, hard linked or copied and hashed,
//     and failing those from Hugging Face; a download goes to <file>.part,
//     resumes what an earlier run left there, and is renamed into place
//     only once its hash is right. A link or a copy goes to the .part
//     too. Nothing is deleted to make room first: a file being replaced
//     stays where it is until its replacement is renamed over it, so a
//     download that fails or is cancelled leaves it as it was;
//   * the cache is saved after every file, so a run that is cut short
//     keeps what it got;
//   * at the end, once every file is in place, any *.safetensors the
//     manifest does not name is removed from the manifest's folders -- the
//     server loads every one it finds; after a switch of checkpoint, the
//     other checkpoint's shards -- and the cache forgets files the manifest
//     no longer has. A run that failed part way leaves both alone (where
//     install.ps1 goes on regardless), so the other checkpoint's files stay
//     for a switch back.
//
// The checkpoint's files may be in a folder of the user's own instead
// (ModelInstallOptions::modelFolder): checked there by the same rules and
// completed there, but a file of the user's that is not this version's is
// left as it is and named (ModelInstallResult::differing) unless the user
// has agreed to have it replaced, nothing else in that folder is touched,
// and the copy in <root>\models goes once the folder's files are right.
//
// Beyond the installer, it checks first that the target's volume can hold
// what is still to fetch, and drops a download's leftover .part once its
// file is in place and right by other means.
//
// A job of 45 GB runs for a long time; start() runs it on a worker thread
// and reports through the signals, on the main thread. run() is the job
// itself, on the calling thread, for the tests.
class ModelInstaller : public Object
{
public:
    explicit ModelInstaller(ModelInstallOptions options);
    // Cancels a job under way and waits for its worker to stop.
    ~ModelInstaller() override;

    // Starts the job on a worker thread. Nothing when one is running.
    void start();
    // Asks the job to stop at its next chance: within a moment, with what
    // is finished kept and a download's .part left to resume.
    void cancel();
    // From start() until `finished` is emitted.
    bool isRunning() const;

    // On the main thread, at most about ten times a second, and at every
    // change of phase or file.
    Signal<ModelInstallProgress> progress;
    // On the main thread, once per start(), after the last progress.
    Signal<ModelInstallResult> finished;

    // The job, on the calling thread. `onProgress` hears it as `progress`
    // does, at most about ten times a second and at every change of phase
    // or file, ending with Done; `cancelled`, asked often, ends it early.
    // Either may be empty.
    static ModelInstallResult
    run(const ModelInstallOptions& options,
        const std::function<void(const ModelInstallProgress&)>& onProgress,
        const std::function<bool()>& cancelled);

    // What an installation has, quickly: no hashing, the cache taken at
    // its word.
    struct Status {
        int files = 0;
        // There with the right size.
        int present = 0;
        // There with the right size, and vouched for by the cache.
        int trusted = 0;
        int64_t bytesTotal = 0;
        int64_t bytesPresent = 0;
        int64_t bytesTrusted = 0;
        // Of the files not there yet, what their .part files hold: a
        // download goes on from it.
        int64_t bytesPartial = 0;
        // Every file there and trusted: a job would have nothing to do.
        bool complete() const { return files > 0 && trusted == files; }
    };
    static Status inspect(const ServerLayout& layout, const ModelManifest& manifest,
                          const ModelFolder& modelFolder = {});

    // The first of the manifest's checkpoints whose files are all in the
    // checkpoint folder with the right size, as install.ps1 picks the one
    // to keep; "" where none is, or the manifest offers no choice. The
    // checkpoint folder is `modelFolder` where one is given, the models
    // folder's own otherwise.
    static std::string checkpointInPlace(const ServerLayout& layout,
                                         const ModelManifest& manifest,
                                         const std::string& modelFolder = {});
    // The checkpoint to install when the user is not asked, and to offer
    // first when they are: the one in place, else the manifest's default;
    // "" where the manifest offers no choice.
    static std::string preferredCheckpoint(const ServerLayout& layout,
                                           const ModelManifest& manifest,
                                           const std::string& modelFolder = {});

    // The name of a *.safetensors in `folder` itself that `manifest` does
    // not name for its folder `dir`: what rules `folder` out as the model
    // folder. "" where there is none, or no such folder.
    static std::string foreignWeights(const std::string& folder, const ModelManifest& manifest,
                                      const std::string& dir);
    // The bytes of a copy of the checkpoint in <root>\models\<dir>: of the
    // files a job with a model folder removes at its end (`names` as
    // ModelInstallOptions::ownCopyNames).
    static int64_t ownCopyBytes(const ServerLayout& layout, const std::string& dir,
                                const std::vector<std::string>& names);

    // What a source folder holds for the manifest, by name and size, no
    // hashing: for the wizard to say "Found all 17 files (45.3 GB)" before
    // anything is copied. Files inside the target's own models folder do
    // not count as found; those it has with the right size are in place.
    struct SourceScan {
        // The files looked for: the manifest's.
        int files = 0;
        // Manifest files with at least one candidate, and their bytes.
        int found = 0;
        int64_t bytes = 0;
        // Of those, how many have a candidate on the target's volume, which
        // a job with `link` would hard link rather than copy.
        int sameVolume = 0;
        // Manifest files the target has already, with the right size: a job
        // leaves them where they are (after a switch of checkpoint, the
        // drafter and the side file).
        int inPlace = 0;
        // What a job would take from the folder: the files found that are
        // not in place, and their bytes.
        int toTake = 0;
        int64_t bytesToTake = 0;
        // The keys of the manifest files with no candidate.
        std::vector<std::string> missing;

        // With a `modelDir` asked about: the one folder, `folder` or under
        // it, that holds the most of that manifest folder's files -- where
        // they would be used as they are, and the others downloaded to --,
        // "" where none holds any; how many of them the manifest has, how
        // many that folder holds, and their bytes.
        std::string modelFolder;
        int modelFiles = 0;
        int modelFound = 0;
        int64_t modelBytes = 0;
        // A *.safetensors there that the manifest does not name, which
        // rules the folder out (foreignWeights()); "" for none.
        std::string foreign;
    };
    // `modelDir`: the manifest folder to find a model folder for (the
    // checkpoint's); "" asks about none.
    static SourceScan scanSource(const std::string& folder, const ModelManifest& manifest,
                                 const ServerLayout& layout,
                                 const std::function<bool()>& cancelled = {},
                                 const std::string& modelDir = {});

private:
    ModelInstallOptions m_options;
    std::thread m_worker;
    std::atomic<bool> m_cancel { false };
    std::atomic<bool> m_running { false };
};

} // namespace nibbler
