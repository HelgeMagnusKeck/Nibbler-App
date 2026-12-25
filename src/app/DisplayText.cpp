#include "DisplayText.h"

#include "app/AppUpdater.h"
#include "core/utils/Paths.h"
#include "server/ModelInstaller.h"
#include "server/ServerPackageInstaller.h"
#include "server/ServerMonitor.h"
#include "server/ServerProcess.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace nibbler::DisplayText {

namespace {

// " · ", between the parts of a line.
constexpr const char* kSeparator = " \xc2\xb7 ";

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
    case ServerState::Stopped:
        return "Stopped";
    case ServerState::Starting:
        return "Loading the model";
    case ServerState::Running:
        return "Running";
    case ServerState::Stopping:
        return "Stopping";
    case ServerState::Failed:
        // A start that failed, a server that ended by itself, a stop
        // refused: the reason, on the line under it, tells which.
        return "Not running";
    }
    return {};
}

std::string statusDetail(const ServerStatus& status, int port)
{
    switch (status.state) {
    case ServerState::Stopped:
        return "The model is not loaded";
    case ServerState::Starting: {
        std::string line = status.phase.empty() ? std::string("Starting the server") : status.phase;
        // Said by the title already.
        if (line == statusTitle(status))
            line.clear();
        if (status.loadProgress >= 0) {
            const int percent = static_cast<int>(std::floor(status.loadProgress * 100.0));
            const std::string done =
                std::to_string(percent < 0 ? 0 : (percent > 100 ? 100 : percent)) + '%';
            line = line.empty() ? done : line + kSeparator + done;
        }
        return line;
    }
    case ServerState::Running:
        return "Serving on 127.0.0.1:" + std::to_string(port);
    case ServerState::Stopping:
        return "Unloading the model";
    case ServerState::Failed:
        return status.error.empty() ? std::string("The server stopped") : firstLine(status.error);
    }
    return {};
}

std::string statusLine(const ServerStatus& status, int port)
{
    const std::string title = statusTitle(status);
    const std::string detail = statusDetail(status, port);
    return detail.empty() ? title : title + kSeparator + detail;
}

std::string modelState(const ServerStatus& status)
{
    switch (status.state) {
    case ServerState::Stopped:
        return "Not loaded";
    case ServerState::Starting: {
        std::string line = "Loading the model";
        if (status.loadProgress >= 0) {
            const int percent = static_cast<int>(std::floor(status.loadProgress * 100.0));
            line += kSeparator + std::to_string(percent < 0 ? 0 : (percent > 100 ? 100 : percent))
                + '%';
        }
        return line;
    }
    case ServerState::Running:
        return "Loaded";
    case ServerState::Stopping:
        return "Unloading the model";
    case ServerState::Failed:
        return "Not running";
    }
    return {};
}

std::string serverAddress(int port)
{
    return "http://127.0.0.1:" + std::to_string(port);
}

std::string modelPhase(const ModelInstallProgress& progress)
{
    using Phase = ModelInstallProgress::Phase;
    switch (progress.phase) {
    case Phase::Scanning:
        return "Looking at the model's files";
    case Phase::Checking:
        return "Checking the model's files";
    case Phase::Linking:
    case Phase::Copying:
        return "Copying the model's files";
    case Phase::Downloading:
        return "Downloading the model";
    case Phase::Done:
        return "The model is in place";
    }
    return {};
}

std::string sidePhase(const ModelInstallProgress& progress, const std::string& noun)
{
    using Phase = ModelInstallProgress::Phase;
    switch (progress.phase) {
    case Phase::Scanning:
        return "Looking at the " + noun;
    case Phase::Checking:
    case Phase::Linking:
        return "Checking the " + noun;
    case Phase::Copying:
        return "Copying the " + noun;
    case Phase::Downloading:
        return "Downloading the " + noun;
    case Phase::Done:
        return "The " + noun + " is in place";
    }
    return {};
}

std::string modelSource(int needed, int found, int64_t byteCount, bool othersInPlace)
{
    if (needed <= 0)
        return "Every file is in place already: nothing is taken from this folder.";
    const std::string still = othersInPlace ? " still needed" : "";
    if (found <= 0)
        return othersInPlace ? "This folder has none of the files still needed."
                             : "No model files were found in this folder.";
    const std::string size = " (" + bytes(byteCount) + "). ";
    if (found >= needed)
        return needed == 1
            ? "Found the one file" + still + size + "It is checked as it is taken."
            : "Found all " + std::to_string(needed) + " files" + still + size
                  + "Each is checked as it is taken.";
    return "Found " + std::to_string(found) + " of " + std::to_string(needed) + " files" + still + size
         + (needed - found == 1 ? "The other one is downloaded." : "The others are downloaded.");
}

std::string modelFolderName(const std::string& folder)
{
    return folder.empty() ? std::string("Nibbler's folder") : Paths::toNative(folder);
}

std::string modelInPlace(const std::string& checkpointName, const std::string& folder,
                         int64_t byteCount, int files)
{
    const std::string where = checkpointName.empty() ? std::string("In ")
                                                     : "The " + checkpointName + " checkpoint in ";
    return where + modelFolderName(folder) + ": " + bytes(byteCount) + " in " + std::to_string(files)
         + (files == 1 ? " file, checked." : " files, checked.");
}

std::string modelFolderRefused(const std::string& foreign)
{
    // Short: the line shares its row with a check box, and has two lines.
    return "This folder also holds " + foreign
         + ", which the server would load too. Choose a folder with only this checkpoint's files.";
}

std::string modelFolderUse(int files, int found, int64_t byteCount, const std::string& foreign)
{
    if (found <= 0)
        return "None of the model's files were found in this folder.";
    if (!foreign.empty())
        return modelFolderRefused(foreign);
    // Found by name and size only: what the check finds decides, and a
    // file that differs is the user's to replace (modelFilesDiffer()).
    const std::string size = " (" + bytes(byteCount) + "). ";
    if (found >= files)
        return files == 1 ? "Found the model's file" + size
                                + "It is checked, then used where it is; it is not replaced without asking you."
                          : "Found all " + std::to_string(files) + " files" + size
                                + "Each is checked, then used where it is; none is replaced without asking you.";
    return "Found " + std::to_string(found) + " of " + std::to_string(files) + " files" + size
         + (files - found == 1 ? "Each is checked, then used where it is; the other one is downloaded to this "
                                 "folder."
                               : "Each is checked, then used where it is; the others are downloaded to this "
                                 "folder.");
}

std::string modelFolderHint(bool inPlace)
{
    return inPlace ? "From an earlier installation, or files you downloaded yourself. They are checked and used "
                     "where they are, whatever is missing is downloaded into that folder, and no file of yours "
                     "there is replaced without asking you."
                   : "From an earlier installation, or files you downloaded yourself. Every file is checked, and "
                     "whatever is missing is downloaded.";
}

std::string modelFilesDifferTitle(int count)
{
    return count == 1 ? std::string("A file in your model folder differs from Nibbler's")
                      : std::to_string(count) + " files in your model folder differ from Nibbler's";
}

std::string modelFilesDiffer(const std::vector<std::string>& names, const std::string& folder,
                             int64_t byteCount, int otherFailures)
{
    const std::string where = modelFolderName(folder);
    std::string text;
    if (names.size() == 1) {
        text = names.front() + " in " + where
             + " is not the version this server needs (its contents differ), so it was left as it is and the "
               "model is not in place yet. To use Nibbler's version ("
             + bytes(byteCount) + "), choose Replace it: yours stays until that one is complete and checked.";
    } else {
        // Named all, up to three; the rest counted.
        std::string list;
        const size_t shown = std::min<size_t>(names.size(), 3);
        for (size_t i = 0; i < shown; ++i)
            list += (i == 0 ? "" : i + 1 == shown && shown == names.size() ? " and " : ", ") + names[i];
        if (shown < names.size())
            list += " and " + std::to_string(names.size() - shown) + " more";
        text = std::to_string(names.size()) + " files in " + where + " are not the versions this server needs ("
             + list
             + "; their contents differ), so they were left as they are and the model is not in place yet. "
               "To use Nibbler's versions ("
             + bytes(byteCount) + "), choose Replace them: each of yours stays until its replacement is "
                                  "complete and checked.";
    }
    if (otherFailures == 1)
        text += " Another file could not be put in place either: the same click tries it again.";
    else if (otherFailures > 1)
        text += " " + std::to_string(otherFailures)
              + " other files could not be put in place either: the same click tries them again.";
    return text;
}

std::string modelFilesReplace(int count)
{
    return count == 1 ? "Replace it" : "Replace them";
}

std::string modelCopyRemoved(int64_t byteCount)
{
    return "The copy in Nibbler's folder (" + bytes(byteCount)
         + ") is removed once the folder's files are checked.";
}

std::string modelFilesStay(const std::string& folder)
{
    return "The files in " + modelFolderName(folder) + " stay where they are.";
}

std::string sideFile(bool wanted, bool present, int64_t byteCount, bool serverObeys)
{
    // Short: it stands beside the box, in a step with little room.
    std::string line;
    if (wanted && present)
        line = "In place (" + bytes(byteCount) + ").";
    else if (wanted)
        line = bytes(byteCount) + " from Hugging Face, with the model's files.";
    else if (!present)
        line = "Not downloaded (" + bytes(byteCount) + ").";
    else if (serverObeys)
        line = "Not used: the file (" + bytes(byteCount) + ") stays in the models folder.";
    else
        line = "The file (" + bytes(byteCount)
             + ") stays, and the server installed uses it all the same; a newer one can be told not to.";
    // Off, the warning after it says what it costs (sideFileOffWarning()).
    return wanted ? line + " " + sideFileCost() : line;
}

std::string sideFileCost()
{
    return "Without it, writing is about 13-20 % slower and long prompts read more slowly (the prompt options "
           "need it).";
}

std::string sideFileOffWarning()
{
    return "Off: the server writes about 13-20 % slower and reads long prompts more slowly.";
}

std::string sideFileOffTitle()
{
    return "Side file off: slower writing and reading";
}

std::string sideFileOffDetail()
{
    return "Without the 4-bit side file, writing is about 13-20 % slower (measured 2026-12-09) and long "
           "prompts read more slowly: the 8-bit prompt path and its options need it. The setup turns it "
           "on and downloads it.";
}

std::string w4FileWrongTitle()
{
    return "Wrong W4 file: slower writing and reading";
}

std::string w4FileWrongDetail()
{
    return "The W4 file in the settings is not the 4-bit side file, so the server goes without it: writing is "
           "about 13-20 % slower and long prompts read more slowly. Choose the side file's folder in the W4 "
           "settings, or leave the W4 file empty for the models folder's.";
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
    // The file's name, without the folder the key starts with.
    const size_t slash = progress.file.find_last_of('/');
    const std::string name = slash == std::string::npos ? progress.file
                                                        : progress.file.substr(slash + 1);
    return name + kSeparator + "file " + std::to_string(progress.fileIndex) + " of "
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
    if (progress.phase != Phase::Downloading || progress.total <= 0)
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
    if ((progress.phase != Phase::Downloading && progress.phase != Phase::Installing)
        || progress.total <= 0)
        return -1.0;
    const double fraction = static_cast<double>(progress.done) / static_cast<double>(progress.total);
    return fraction < 0 ? 0.0 : (fraction > 1 ? 1.0 : fraction);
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

std::string keptConversations(const std::string& folder)
{
    return "Saves cached conversations when the server stops, so after a restart they go on without reading the "
           "whole prompt again; same answers. The files, in " + folder + ", hold what users wrote. Default: off.";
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
    if (c.snapshots > 0)
        out += kSeparator + count(c.snapshotsUsed) + " of " + count(c.snapshots) + " resume points in use";
    if (c.hostSaves > 0 || c.hostRestores > 0)
        out += kSeparator + count(c.hostRestores) + " copied back from RAM";
    return out;
}

} // namespace nibbler::DisplayText
