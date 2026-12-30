#include "DisplayText.h"

#include "app/AppUpdater.h"
#include "server/KernelInstaller.h"
#include "server/ModelInstaller.h"
#include "server/ServerApi.h"
#include "server/ServerMonitor.h"
#include "server/ServerPackageInstaller.h"
#include "server/ServerProcess.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace nibbler::DisplayText {

namespace {

// `value` with three significant digits: "45.3", "512", "1.25".
std::string threeDigits(double value)
{
    char buffer[32];
    if (value >= 99.95)
        std::snprintf(buffer, sizeof(buffer), "%.0f", value);
    else if (value >= 9.995)
        std::snprintf(buffer, sizeof(buffer), "%.1f", value);
    else
        std::snprintf(buffer, sizeof(buffer), "%.2f", value);
    return buffer;
}

std::string plural(int64_t n, const char* one, const char* many)
{
    return count(n) + ' ' + (n == 1 ? one : many);
}

// The first line of `text`.
std::string firstLine(const std::string& text)
{
    const size_t end = text.find_first_of("\r\n");
    return end == std::string::npos ? text : text.substr(0, end);
}

} // namespace

std::string contextLength(int64_t tokens)
{
    constexpr int64_t kKilo = 1024;
    constexpr int64_t kMega = 1024 * 1024;
    if (tokens > 0 && tokens % kMega == 0)
        return std::to_string(tokens / kMega) + "M";
    if (tokens > 0 && tokens % kKilo == 0)
        return std::to_string(tokens / kKilo) + "K";
    return count(tokens);
}

std::string count(int64_t value)
{
    const bool negative = value < 0;
    // Through the unsigned magnitude, so the most negative value converts.
    uint64_t magnitude = negative ? 0 - static_cast<uint64_t>(value) : static_cast<uint64_t>(value);
    std::string digits = std::to_string(magnitude);
    std::string out;
    const size_t n = digits.size();
    for (size_t i = 0; i < n; ++i) {
        out += digits[i];
        const size_t left = n - 1 - i;
        if (left > 0 && left % 3 == 0)
            out += ',';
    }
    return negative ? '-' + out : out;
}

std::string bytes(int64_t value)
{
    if (value < 0)
        value = 0;
    if (value < 1024)
        return plural(value, "byte", "bytes");
    static const char* const kUnits[] = { "KB", "MB", "GB", "TB", "PB" };
    double scaled = static_cast<double>(value) / 1024.0;
    int unit = 0;
    // Up a unit where three digits would round to 1,000 or more.
    while (scaled >= 999.5 && unit < 4) {
        scaled /= 1024.0;
        ++unit;
    }
    return threeDigits(scaled) + ' ' + kUnits[unit];
}

std::string rate(double bytesPerSecond)
{
    if (!(bytesPerSecond > 0))
        return "0 bytes/s";
    return bytes(static_cast<int64_t>(std::llround(bytesPerSecond))) + "/s";
}

std::string timeLeft(double seconds)
{
    if (!(seconds >= 0) || std::isinf(seconds))
        return {};
    if (seconds < 60)
        return "Less than a minute left";
    const int64_t minutes = static_cast<int64_t>(std::llround(seconds / 60.0));
    if (minutes < 60)
        return "About " + plural(minutes, "minute", "minutes") + " left";
    const int64_t hours = minutes / 60;
    const int64_t rest = minutes % 60;
    // Past a few hours, the minutes are noise.
    if (hours >= 3 || rest == 0)
        return "About " + plural(rest >= 30 && hours >= 3 ? hours + 1 : hours, "hour", "hours")
            + " left";
    return "About " + plural(hours, "hour", "hours") + ' ' + plural(rest, "minute", "minutes")
        + " left";
}

std::string tokensPerSecond(double value)
{
    if (!(value > 0))
        return "0.0";
    if (value < 99.95) {
        char buffer[32];
        std::snprintf(buffer, sizeof(buffer), "%.1f", value);
        return buffer;
    }
    return count(static_cast<int64_t>(std::llround(value)));
}

std::string statusTitle(const ServerStatus& status)
{
    switch (status.state) {
    case ServerState::Stopped: return "Stopped";
    case ServerState::Starting: return "Starting";
    case ServerState::Running: return "Running";
    case ServerState::Stopping: return "Stopping";
    // A start that failed, a server that ended by itself, a stop refused:
    // the reason tells which.
    case ServerState::Failed: return "Not running";
    }
    return {};
}

std::string statusDetail(const ServerStatus& status, const std::string& address)
{
    if (status.state == ServerState::Running)
        return address;
    if (status.state == ServerState::Failed)
        return status.error.empty() ? std::string("The server stopped") : firstLine(status.error);
    return {};
}

std::string statusLine(const ServerStatus& status, const std::string& address)
{
    const std::string detail = statusDetail(status, address);
    return detail.empty() ? statusTitle(status) : statusTitle(status) + kSeparator + detail;
}

std::string modelState(const ServerModel* model)
{
    if (!model || model->state == ServerModel::State::Unloaded)
        return "Not loaded";
    if (model->state == ServerModel::State::Loaded)
        return "Loaded";
    const double progress = model->loadProgress();
    return progress < 0 ? std::string("Loading")
                        : std::string("Loading") + kSeparator + std::to_string(static_cast<int>(progress * 100.0)) + "%";
}

std::string modelPhase(const ModelInstallProgress& progress)
{
    using Phase = ModelInstallProgress::Phase;
    switch (progress.phase) {
    case Phase::Scanning:
        return "Looking at the model's files";
    case Phase::Checking:
        return "Checking the model's files";
    case Phase::Downloading:
        return "Downloading the model";
    case Phase::Done:
        return "The model is in place";
    }
    return {};
}

std::string modelDetail(const ModelInstallProgress& progress)
{
    using Phase = ModelInstallProgress::Phase;
    if (progress.phase == Phase::Scanning || progress.bytesTotal <= 0)
        return {};
    std::string line = bytes(progress.bytesDone) + " of " + bytes(progress.bytesTotal);
    if (progress.phase == Phase::Done)
        return line;
    if (progress.bytesPerSecond > 0)
        line += kSeparator + rate(progress.bytesPerSecond);
    const std::string left = timeLeft(progress.secondsLeft);
    if (!left.empty())
        line += kSeparator + left;
    return line;
}

std::string modelFile(const ModelInstallProgress& progress)
{
    if (progress.file.empty() || progress.fileCount <= 0)
        return {};
    return progress.file + kSeparator + "file " + std::to_string(progress.fileIndex) + " of "
        + std::to_string(progress.fileCount);
}

double modelFraction(const ModelInstallProgress& progress)
{
    if (progress.phase == ModelInstallProgress::Phase::Done)
        return 1.0;
    if (progress.phase == ModelInstallProgress::Phase::Scanning || progress.bytesTotal <= 0)
        return -1.0;
    const double fraction = static_cast<double>(progress.bytesDone)
        / static_cast<double>(progress.bytesTotal);
    return fraction < 0 ? 0.0 : (fraction > 1 ? 1.0 : fraction);
}

std::string packagePhase(const PackageProgress& progress)
{
    using Phase = PackageProgress::Phase;
    switch (progress.phase) {
    case Phase::Downloading:
        return "Downloading the server";
    case Phase::Checking:
        return "Checking the download";
    case Phase::Unpacking:
        return "Unpacking";
    case Phase::Kernels:
        return "Updating the models' kernels";
    case Phase::Installing:
        return "Installing";
    case Phase::Done:
        return "Installed";
    }
    return {};
}

std::string packageDetail(const PackageProgress& progress)
{
    using Phase = PackageProgress::Phase;
    if ((progress.phase != Phase::Downloading && progress.phase != Phase::Kernels) || progress.total <= 0)
        return {};
    std::string line = bytes(progress.done) + " of " + bytes(progress.total);
    if (progress.bytesPerSecond > 0)
        line += kSeparator + rate(progress.bytesPerSecond);
    return line;
}

double packageFraction(const PackageProgress& progress)
{
    using Phase = PackageProgress::Phase;
    if (progress.phase == Phase::Done)
        return 1.0;
    if (progress.phase == Phase::Checking || progress.phase == Phase::Unpacking || progress.total <= 0)
        return -1.0;
    const double fraction = static_cast<double>(progress.done) / static_cast<double>(progress.total);
    return fraction < 0 ? 0.0 : (fraction > 1 ? 1.0 : fraction);
}

std::string kernelPhase(const KernelProgress& progress)
{
    using Phase = KernelProgress::Phase;
    switch (progress.phase) {
    case Phase::Downloading:
        return "Downloading it";
    case Phase::Checking:
        return "Checking the download";
    case Phase::Waiting:
        return "Waiting for the server to stop";
    case Phase::Placing:
    case Phase::Done:
        return "Installing it";
    }
    return {};
}

double kernelFraction(const KernelProgress& progress)
{
    return progress.total > 0 ? std::clamp(static_cast<double>(progress.done) / static_cast<double>(progress.total), 0.0, 1.0)
                              : -1.0;
}

std::string releaseDate(const std::string& timestamp)
{
    static const char* const kMonths[] = { "January", "February", "March", "April", "May", "June", "July",
                                           "August", "September", "October", "November", "December" };
    int year = 0, month = 0, day = 0;
    char dash1 = 0, dash2 = 0;
    if (timestamp.size() < 10
        || std::sscanf(timestamp.c_str(), "%4d%c%2d%c%2d", &year, &dash1, &month, &dash2, &day) != 5
        || dash1 != '-' || dash2 != '-' || year < 1 || month < 1 || month > 12 || day < 1 || day > 31)
        return {};
    return std::to_string(day) + ' ' + kMonths[month - 1] + ' ' + std::to_string(year);
}

std::string appVersion(const char* version, const char* architecture, const char* buildDate,
                       const char* commit)
{
    std::string line = std::string(version) + " (" + architecture + ")";
    const std::string day = releaseDate(buildDate ? buildDate : "");
    const bool hasCommit = commit && *commit;
    if (!day.empty())
        line += ", built " + day;
    if (hasCommit)
        line += (day.empty() ? ", built from " : " from ") + std::string(commit);
    return line;
}

std::string appUpdateState(const AppUpdateStatus& status)
{
    using State = AppUpdateStatus::State;
    const std::string version = status.release ? status.release->version : std::string();
    switch (status.state) {
    case State::Idle:
        return "Not checked since Nibbler started.";
    case State::Checking:
        return "Checking for updates";
    case State::UpToDate:
        return "Nibbler is up to date.";
    case State::Available: {
        const std::string day = releaseDate(status.release ? status.release->publishedAt : std::string());
        std::string line = "Version " + version + " is available"
                           + (day.empty() ? std::string(".") : ", released " + day + ".");
#ifndef _WIN32
        // Nibbler updates itself on Windows alone, through its installer.
        line += " On Linux Nibbler does not update itself: download the new version from its "
                "release page.";
#endif
        if (!status.message.empty())
            line += "\n" + status.message;
        return line;
    }
    case State::Downloading: {
        std::string line = "Downloading version " + version;
        if (status.total > 0) {
            const int64_t done = status.done < 0 ? 0 : (status.done > status.total ? status.total : status.done);
            line += kSeparator + std::to_string(done * 100 / status.total) + "%";
        }
        return line;
    }
    case State::Installing:
        return "Installing version " + version
               + ": Windows asks for permission, then Nibbler closes and starts again.";
    case State::CheckFailed:
        return "Could not check for updates: " + status.message;
    }
    return {};
}

double appUpdateFraction(const AppUpdateStatus& status)
{
    if (status.state != AppUpdateStatus::State::Downloading || status.total <= 0)
        return -1.0;
    const double fraction = static_cast<double>(status.done) / static_cast<double>(status.total);
    return fraction < 0 ? 0.0 : (fraction > 1 ? 1.0 : fraction);
}

std::string cacheCounts(const CacheCounts& c)
{
    std::string out;
    if (c.lookups > 0) {
        // Whole percent, rounded down: 99.9 % is not all of them.
        const int64_t percent = std::max<int64_t>(0, std::min(c.hits, c.lookups)) * 100 / c.lookups;
        out = count(c.hits) + " of " + count(c.lookups) + (c.lookups == 1 ? " request" : " requests")
            + " resumed (" + std::to_string(percent) + " %)";
    } else {
        out = "No requests yet";
    }
    out += kSeparator + count(c.tokensReused) + (c.tokensReused == 1 ? " prompt token" : " prompt tokens")
         + " reused";
    out += kSeparator + count(c.evictions) + (c.evictions == 1 ? " conversation" : " conversations") + " evicted";
    return out;
}

} // namespace nibbler::DisplayText
