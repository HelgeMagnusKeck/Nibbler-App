#pragma once

#include <cstdint>
#include <string>

namespace nibbler {

struct AppUpdateStatus;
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

// What a job that puts the model's files in place does now, for the line
// over its bar: "Downloading the model", "Copying the model's files",
// "Checking the model's files", "Looking at the model's files", "The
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
