#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace nibbler {

struct AppUpdateStatus;
struct CacheCounts;
struct ModelInstallProgress;
struct PackageProgress;
struct ServerStatus;

// The numbers the setup and the dashboards show, in words, as Windows
// writes them: sizes as Explorer gives them, rates and time left as its
// copy dialog does.
//
// Pure, so every case is tested without a window.
namespace DisplayText {

// A size as Explorer shows one: binary units named KB, MB, GB and TB, with
// three significant digits -- "45.3 GB", "512 MB", "1.25 GB" -- and whole
// bytes below a kilobyte ("0 bytes", "1 byte", "900 bytes").
std::string bytes(int64_t count);

// "112 MB/s": bytes() of a second's worth. "0 bytes/s" for none.
std::string rate(double bytesPerSecond);

// What is left of a job, for the line under its bar: "About 3 hours left",
// "About 1 hour 20 minutes left", "About 12 minutes left", "Less than a
// minute left". Empty where it is not known (negative).
std::string timeLeft(double seconds);

// A speed in tokens per second, for a tile: one decimal below 100
// ("52.3", "0.0"), whole above with a thousands separator ("1,234").
std::string tokensPerSecond(double value);

// A whole number with a thousands separator: "1,234,567".
std::string count(int64_t value);

// A context length as the settings pages' sliders say it: a step's name
// ("4K", "192K", "1M") where it is a whole number of K or M tokens, else
// the number itself ("100,000").
std::string contextLength(int64_t tokens);

// The server's state in a few words, for the flyout's and the page's
// heading: "Running", "Stopped", "Loading the model", "Stopping",
// "Not running" (failed: see statusDetail()).
std::string statusTitle(const ServerStatus& status);

// The line under it: for a start the phase and how far it is ("Starting
// the server", "45%"; the phase left out where the title says it), for a
// running server the address it serves, for a failure the first line of
// the reason. Empty while a start says no more than its title.
std::string statusDetail(const ServerStatus& status, int port);

// The two on one line, for the home page: "Loading the model · 45%".
std::string statusLine(const ServerStatus& status, int port);

// The model's state in a few words, for the flyout's footer beside its
// load button: "Not loaded", "Loading the model · 45%", "Loaded",
// "Unloading the model", "Not running" (failed).
std::string modelState(const ServerStatus& status);

// Where the server answers on this PC: "http://127.0.0.1:8085".
std::string serverAddress(int port);

// The conversation cache's counters, for Home's Server card, on one line:
// "312 of 400 requests resumed (78 %) · 1,234,567 prompt tokens reused ·
// 3 conversations evicted · 41 of 64 resume points in use", with "· 2
// copied back from RAM" where conversations were kept there.
std::string cacheCounts(const CacheCounts& counts);

// What a job that puts the model's files in place does now, for the line
// over its bar: "Downloading the model", "Copying the model's files",
// "Checking the model's files", "Looking at the model's files", "The
// model is in place".
std::string modelPhase(const ModelInstallProgress& progress);
// The same for a download beside the model, by its name ("side file",
// "draft model"): "Downloading the side file", "Checking the side file",
// "Looking at the side file", "The side file is in place".
std::string sidePhase(const ModelInstallProgress& progress, const std::string& noun);

// The line under the bar: how much of how much, how fast, how long still
// -- "12.1 GB of 45.3 GB · 112 MB/s · About 12 minutes left" -- and
// which file, of how many, on a line of its own.
std::string modelDetail(const ModelInstallProgress& progress);
std::string modelFile(const ModelInstallProgress& progress);

// The model job's progress, 0 to 1; -1 while it cannot say.
double modelFraction(const ModelInstallProgress& progress);

// What a folder of model files the user picked holds, for the line under
// it: of the `needed` files not in place yet, `found` are in the folder,
// `byteCount` in all. "Found all 17 files (45.3 GB). Each is checked as it is
// taken."; "Found 5 of 7 files (30.1 GB). The others are downloaded.";
// "No model files were found in this folder." With `othersInPlace` --
// the installation has some of the model's files already, as after a
// switch of checkpoint -- the files are those "still needed".
std::string modelSource(int needed, int found, int64_t byteCount, bool othersInPlace);

// Where the checkpoint's files are, by name: "Nibbler's folder" for the
// installation's own (`folder` empty), else the folder as Windows writes
// it ("D:\Models\nvidia-Qwen4-35B-NVFP4").
std::string modelFolderName(const std::string& folder);

// The Model step's line under "The model is in place": which checkpoint
// (`checkpointName`; "" where the server offers no choice), where its
// files are (`folder`; "" for the installation's own), and how much
// there is. "The NVIDIA checkpoint in D:\Models\nvidia: 45.1 GB in 10
// files, checked."; "In Nibbler's folder: 45.3 GB in 17 files, checked."
std::string modelInPlace(const std::string& checkpointName, const std::string& folder,
                         int64_t byteCount, int files);

// A folder of the user's own to be used where it is, for the line under
// it: of the checkpoint's `files`, `found` are in it by name and size,
// `byteCount` in all. None of them is used unchecked, and none replaced
// without the user's word: "Found all 7 files (43.7 GB). Each is checked,
// then used where it is; none is replaced without asking you."; "Found 3
// of 7 files (20.1 GB). Each is checked, then used where it is; the
// others are downloaded to this folder."; "None of the model's files were
// found in this folder." `foreign` names a *.safetensors there that is not
// the checkpoint's: the folder is refused (modelFolderRefused()).
std::string modelFolderUse(int files, int found, int64_t byteCount, const std::string& foreign);
// The hint under "Use model files I already have" before a folder is
// chosen; `inPlace`: the files are used where they are (the server can
// be told of a model folder), else copied.
std::string modelFolderHint(bool inPlace);

// Files of the user's model folder `folder` that a job left as they were,
// since they are not the versions this server needs
// (ModelInstallResult::differing), for the info bar that offers to
// replace them: its title, its words and its button. `names` are the
// files' names, `byteCount` what replacing them fetches, and
// `otherFailures` how many other files the job could not put in place.
// "A file in your model folder differs from Nibbler's" / "model-00004-
// of-00004.safetensors in D:\Models\checkpoint is not the version this
// server needs (its contents differ), so it was left as it is and the
// model is not in place yet. To use Nibbler's version (5.95 GB), choose
// Replace it: yours stays until that one is complete and checked." /
// "Replace it".
std::string modelFilesDifferTitle(int count);
std::string modelFilesDiffer(const std::vector<std::string>& names, const std::string& folder,
                             int64_t byteCount, int otherFailures);
std::string modelFilesReplace(int count);
// Why a folder that also holds `foreign`, a *.safetensors that is not the
// checkpoint's, cannot be the model folder.
std::string modelFolderRefused(const std::string& foreign);

// What a job that takes a folder of the user's into use does to the copy
// in the installation's own folder: "The copy in Nibbler's folder (43.7
// GB) is removed once the folder's files are checked."
std::string modelCopyRemoved(int64_t byteCount);
// What a job that leaves `folder` for another place does to its files:
// "The files in D:\Models\nvidia stay where they are."
std::string modelFilesStay(const std::string& folder);

// The line beside the setup's choice of the dense W4 side file: whether it
// is used, whether it is there, and its size, then -- while it is used --
// what going without it costs (sideFileCost()); off, the warning under the
// box's line goes on with that (sideFileOffWarning()). `serverObeys`: the installed server can
// be told to leave a file that is there unused (--no-w4); one that cannot
// uses it all the same, and the line says so.
std::string sideFile(bool wanted, bool present, int64_t byteCount, bool serverObeys);
// What the server loses without the side file, as measured (2026-12-09,
// the server's src/kern/prod README, "W4 defaults": one request 154.5 ->
// 186.0 tok/s, four at once 350 -> 394 with it): "Without it, writing is
// about 13-20 % slower and long prompts read more slowly (the prompt
// options need it)."
std::string sideFileCost();
// The warning after the setup's line on the side file once it is off.
std::string sideFileOffWarning();
// Where the App sums up the server's state (Home's Server card, the
// settings' Performance card) while the side file is off: a short title
// and the line under it.
std::string sideFileOffTitle();
std::string sideFileOffDetail();
// The same note while the W4 file the settings name is there but is not
// the side file (a checkpoint's shard, say): the server checks it and goes
// without the side file, as slow as with it off.
std::string w4FileWrongTitle();
std::string w4FileWrongDetail();

// The same for installing the server's program: "Downloading the server",
// "Checking the download", "Unpacking", "Installing", "Installed"; the
// bytes of the download, the files of the install.
std::string packagePhase(const PackageProgress& progress);
std::string packageDetail(const PackageProgress& progress);
double packageFraction(const PackageProgress& progress);

// The note of the conversations kept across a restart (both servers'
// pages), with the folder they go to.
std::string keptConversations(const std::string& folder);

// The day of a GitHub timestamp, "2026-12-20T10:00:00Z", as "20 December
// 2026"; empty where it is not one.
std::string releaseDate(const std::string& timestamp);

// The application's version line for Home: "0.1.0 (arm64), built 14
// December 2026 from eef9a46"; the build's day and commit left out where
// they are not known.
std::string appVersion(const char* version, const char* architecture, const char* buildDate,
                       const char* commit);

// What the application's update does, for Home's App section: "Checking
// for updates", "Nibbler is up to date.", "Version 0.2.0 is available,
// released 20 December 2026." (and on a line of its own what became of
// the last update tried), "Downloading version 0.2.0 · 45%", "Installing
// version 0.2.0: ...", "Could not check for updates: <why>".
std::string appUpdateState(const AppUpdateStatus& status);
// The download's progress, 0 to 1; -1 when nothing downloads.
double appUpdateFraction(const AppUpdateStatus& status);

} // namespace DisplayText
} // namespace nibbler
