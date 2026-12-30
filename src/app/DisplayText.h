#pragma once

#include <cstdint>
#include <string>

namespace nibbler {

struct AppUpdateStatus;
struct CacheCounts;
struct KernelProgress;
struct ModelInstallProgress;
struct PackageProgress;
struct ServerModel;
struct ServerStatus;

// The numbers the setup and the dashboards show, in words, as Windows
// writes them: sizes as Explorer gives them, rates and time left as its
// copy dialog does.
//
// Pure, so every case is tested without a window.
namespace DisplayText {

// Between the parts of a line.
inline constexpr const char* kSeparator = " \xc2\xb7 ";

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

// The server's state in a few words: "Running", "Stopped", "Starting",
// "Stopping", "Not running" (failed: see statusDetail()).
std::string statusTitle(const ServerStatus& status);

// The line under it: the address a running server serves, the first line
// of the reason for a failure; empty otherwise.
std::string statusDetail(const ServerStatus& status, const std::string& address);

// The two on one line: "Running · http://127.0.0.1:8085".
std::string statusLine(const ServerStatus& status, const std::string& address);

// A model's state in a few words: "Loaded", "Loading · 45%", "Not loaded";
// for null, a server that does not run, "Not loaded".
std::string modelState(const ServerModel* model);

// The conversation cache's counters, for Home's Server card, on one line:
// "312 of 400 requests resumed (78 %) · 1,234,567 prompt tokens reused ·
// 3 conversations evicted".
std::string cacheCounts(const CacheCounts& counts);

// What a job that puts the model's files in place does now, for the line
// over its bar: "Downloading the model", "Checking the model's files", "Looking at the model's files", "The
// model is in place".
std::string modelPhase(const ModelInstallProgress& progress);
// The line under the bar: how much of how much, how fast, how long still
// -- "12.1 GB of 45.3 GB · 112 MB/s · About 12 minutes left" -- and
// which file, of how many, on a line of its own.
std::string modelDetail(const ModelInstallProgress& progress);
std::string modelFile(const ModelInstallProgress& progress);

// The model job's progress, 0 to 1; -1 while it cannot say.
double modelFraction(const ModelInstallProgress& progress);

// The same for installing the server's program: "Downloading the server",
// "Checking the download", "Unpacking", "Installing", "Installed"; the
// bytes of the download, the files of the install.
std::string packagePhase(const PackageProgress& progress);
std::string packageDetail(const PackageProgress& progress);
double packageFraction(const PackageProgress& progress);

// The same for a kernel that is installed or updated alone.
std::string kernelPhase(const KernelProgress& progress);
double kernelFraction(const KernelProgress& progress);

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
