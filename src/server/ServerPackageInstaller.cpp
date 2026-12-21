#include "ServerPackageInstaller.h"

#include "ConsoleProgram.h"
#include "ServerInstallation.h"
#include "core/logging/LogCategories.h"
#include "core/utils/Paths.h"
#include "core/utils/Sha256.h"
#include "core/utils/StringUtils.h"
#include "net/VerifiedDownload.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>
#include <random>
#include <utility>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <tlhelp32.h>
#else
#include "ProcessTableLinux.h"

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace nibbler {

namespace {

namespace fs = std::filesystem;
using Phase = PackageProgress::Phase;
using ProgressFunction = std::function<void(const PackageProgress&)>;
using CancelFunction = std::function<bool()>;

#ifdef _WIN32
// What the server's installer copies from the package's folder besides
// bin\*: the first list has to be in a package, the second may be. They
// are install.ps1's $Required and $Optional, and the server's uninstaller
// removes the same files, so the lists have to stay as they are there.
constexpr const char* kRequired[] = {
    "start-nibbler.ps1", "stop-nibbler.ps1", "banner.ps1", "Start Nibbler.cmd",
    "Stop Nibbler.cmd", "uninstall.ps1", "Uninstall Nibbler.cmd", "models.json",
    "LICENSE", "THIRD-PARTY-NOTICES.md",
};
constexpr const char* kOptional[] = { "package.json", "INSTALL.txt", "nibbler.ico" };
// A program-only package (ServerReleaseInfo::programOnly) has to hold these.
constexpr const char* kProgramOnlyRequired[] = { "LICENSE", "THIRD-PARTY-NOTICES.md" };

// The zip and the folder it is unpacked into, by these names inside the
// work folder. tar is run in the work folder and handed only these: a
// user's name in the temporary folder's path that tar could not spell in
// its own code page then never reaches it.
constexpr const char* kZipName = "package.zip";
constexpr const char* kUnpackedName = "unpacked";

// The server's program, and the folders as messages name them.
constexpr const char* kExeName = "nibbler.exe";
constexpr const char* kBinPrefix = "bin\\";
constexpr const char* kModelsPrefix = "models\\";

bool isExeName(const std::string& name)
{
    return toLower(name) == kExeName;
}
#else
// install.sh's lists, as its "Program" step copies them; the server's
// uninstall.sh removes the same files.
constexpr const char* kRequired[] = {
    "start-nibbler.sh", "stop-nibbler.sh", "uninstall.sh", "models.json", "LICENSE", "THIRD-PARTY-NOTICES.md",
};
constexpr const char* kOptional[] = { "package.json", "INSTALL.txt" };
constexpr const char* kProgramOnlyRequired[] = { "LICENSE", "THIRD-PARTY-NOTICES.md" };

// The tarball and the folder it is unpacked into, inside the work folder;
// tar is handed only these names.
constexpr const char* kZipName = "package.tar.gz";
constexpr const char* kUnpackedName = "unpacked";

constexpr const char* kExeName = "nibbler";
constexpr const char* kBinPrefix = "bin/";
constexpr const char* kModelsPrefix = "models/";

// File names are case-sensitive here.
bool isExeName(const std::string& name)
{
    return name == kExeName;
}
#endif

// How long tar may take. The package is some 260 MB, most of it a
// library the server needs; this only bounds a tar that has stopped
// making progress.
constexpr int kUnpackTimeoutMs = 10 * 60 * 1000;

// A file another program holds open for a moment -- a virus scanner
// looking at what was just written, or at the old copy of a large
// library about to be replaced -- is tried again: this often, this far
// apart, some two seconds in all.
constexpr int kCopyAttempts = 10;
constexpr int kCopyRetryMs = 200;

// A folder of the job's own, %TEMP%\nibbler-package-<random>, removed
// with the object whatever happened in it.
class WorkFolder
{
public:
    WorkFolder()
    {
        std::error_code error;
        const fs::path base = fs::temp_directory_path(error);
        if (error)
            return;
        std::random_device random;
        for (int attempt = 0; attempt < 16 && m_path.empty(); ++attempt) {
            const unsigned long long suffix =
                (static_cast<unsigned long long>(random()) << 32) ^ random();
            const fs::path candidate = base / format("nibbler-package-%016llx", suffix);
            if (fs::create_directory(candidate, error))
                m_path = candidate;
        }
    }

    ~WorkFolder()
    {
        if (m_path.empty())
            return;
        // A virus scanner looks at a program as soon as it is unpacked and
        // holds it open while it does; a moment later it lets go.
        std::error_code error;
        for (int attempt = 0; attempt < 10; ++attempt) {
            error.clear();
            fs::remove_all(m_path, error);
            if (!error)
                return;
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
        }
        logWarning(lcServer) << "the temporary folder could not be removed:"
                             << loggablePath(path()) << error.message();
    }

    WorkFolder(const WorkFolder&) = delete;
    WorkFolder& operator=(const WorkFolder&) = delete;

    bool isValid() const { return !m_path.empty(); }
    std::string path() const { return Paths::fromFsPath(m_path); }

private:
    fs::path m_path;
};

PackageResult failed(const std::string& error)
{
    logWarning(lcServer) << "the server package was not installed:" << loggablePath(error);
    PackageResult result;
    result.error = error;
    return result;
}

PackageResult cancelledResult()
{
    logInfo(lcServer) << "the server package's installation was cancelled";
    PackageResult result;
    result.cancelled = true;
    result.error = "The installation was cancelled; nothing was changed.";
    return result;
}

#ifdef _WIN32
std::string describe(DWORD error)
{
    switch (error) {
    case ERROR_SHARING_VIOLATION:
    case ERROR_LOCK_VIOLATION: return "another program has it open";
    case ERROR_ACCESS_DENIED: return "access was denied";
    case ERROR_DISK_FULL:
    case ERROR_HANDLE_DISK_FULL: return "the disk is full";
    case ERROR_FILE_NOT_FOUND:
    case ERROR_PATH_NOT_FOUND: return "it was not found";
    default: return format("system error %lu", static_cast<unsigned long>(error));
    }
}

// Copies `from` over `to`, as the server's installer does: a read-only
// file there is overwritten too (Copy-Item -Force), and the copy loses
// the mark of a download from the internet (Unblock-File), which would
// otherwise have Windows warn before every script in it runs. A target
// held open by another program is tried again for a while
// (kCopyAttempts), as the server's installer does too.
bool copyFile(const std::string& from, const std::string& to, std::string* error)
{
    const std::wstring source = Paths::toFsPath(Paths::toNative(from)).wstring();
    const std::wstring target = Paths::toFsPath(Paths::toNative(to)).wstring();
    const DWORD attributes = GetFileAttributesW(target.c_str());
    if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_READONLY))
        SetFileAttributesW(target.c_str(), attributes & ~FILE_ATTRIBUTE_READONLY);
    for (int attempt = 1; !CopyFileW(source.c_str(), target.c_str(), FALSE); ++attempt) {
        const DWORD code = GetLastError();
        const bool held = code == ERROR_SHARING_VIOLATION || code == ERROR_LOCK_VIOLATION;
        if (!held || attempt >= kCopyAttempts) {
            *error = describe(code);
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(kCopyRetryMs));
    }
    DeleteFileW((target + L":Zone.Identifier").c_str());
    return true;
}

// Deletes a file, a read-only one too; false, with the reason, when it
// stays.
bool removeFile(const std::string& path, std::string* error)
{
    const std::wstring file = Paths::toFsPath(Paths::toNative(path)).wstring();
    const DWORD attributes = GetFileAttributesW(file.c_str());
    if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_READONLY))
        SetFileAttributesW(file.c_str(), attributes & ~FILE_ATTRIBUTE_READONLY);
    if (DeleteFileW(file.c_str()))
        return true;
    *error = describe(GetLastError());
    return false;
}
#else
std::string describe(int error)
{
    switch (error) {
    case EACCES:
    case EPERM: return "access was denied";
    case ENOSPC: return "the disk is full";
    case ENOENT: return "it was not found";
    case ETXTBSY: return "a running program has it open";
    case EROFS: return "the file system is read-only";
    default: return std::strerror(error);
    }
}

// The mode install.sh gives a file: the programs in bin/ and the scripts
// may run, everything else is read and written by its owner.
mode_t modeFor(const std::string& to)
{
    const std::string parent = Paths::parentDir(to);
    const bool inBin = parent.size() >= 4 && parent.compare(parent.size() - 4, 4, "/bin") == 0;
    const bool script = to.size() >= 3 && to.compare(to.size() - 3, 3, ".sh") == 0;
    return inBin || script ? 0755 : 0644;
}

// Copies `from` to `<to>.new` and renames that over `to`, as install.sh
// does: a program that runs from the old file keeps it, and `to` is never
// half written.
bool copyFile(const std::string& from, const std::string& to, std::string* error)
{
    const int source = open(from.c_str(), O_RDONLY | O_CLOEXEC);
    if (source < 0) {
        *error = describe(errno);
        return false;
    }
    const std::string temporary = to + ".new";
    const mode_t mode = modeFor(to);
    const int target = open(temporary.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, mode);
    if (target < 0) {
        *error = describe(errno);
        close(source);
        return false;
    }
    std::vector<char> buffer(1 << 20);
    int code = 0;
    for (;;) {
        const ssize_t got = read(source, buffer.data(), buffer.size());
        if (got < 0) {
            if (errno == EINTR)
                continue;
            code = errno;
            break;
        }
        if (got == 0)
            break;
        for (ssize_t written = 0; written < got;) {
            const ssize_t put = write(target, buffer.data() + written, static_cast<size_t>(got - written));
            if (put < 0) {
                if (errno == EINTR)
                    continue;
                code = errno;
                break;
            }
            written += put;
        }
        if (code != 0)
            break;
    }
    close(source);
    // The umask may have taken bits off: the mode is install.sh's.
    if (code == 0 && fchmod(target, mode) != 0)
        code = errno;
    if (close(target) != 0 && code == 0)
        code = errno;
    if (code == 0 && rename(temporary.c_str(), to.c_str()) != 0)
        code = errno;
    if (code != 0) {
        unlink(temporary.c_str());
        *error = describe(code);
        return false;
    }
    return true;
}

bool removeFile(const std::string& path, std::string* error)
{
    if (unlink(path.c_str()) == 0)
        return true;
    *error = describe(errno);
    return false;
}
#endif

// The same size and the same SHA-256.
bool sameContent(const std::string& a, const std::string& b)
{
    std::error_code errorA;
    std::error_code errorB;
    const auto sizeA = fs::file_size(Paths::toFsPath(a), errorA);
    const auto sizeB = fs::file_size(Paths::toFsPath(b), errorB);
    if (errorA || errorB || sizeA != sizeB)
        return false;
    const std::optional<std::string> hashA = Sha256::ofFile(a);
    const std::optional<std::string> hashB = Sha256::ofFile(b);
    return hashA && hashB && !hashA->empty() && *hashA == *hashB;
}

// The regular files directly in `folder`, by name, sorted.
std::vector<std::string> fileNamesIn(const std::string& folder)
{
    std::vector<std::string> names;
    std::error_code error;
    fs::directory_iterator it(Paths::toFsPath(folder), error);
    for (; !error && it != fs::directory_iterator(); it.increment(error)) {
        std::error_code typeError;
        if (it->is_regular_file(typeError))
            names.push_back(Paths::fromFsPath(it->path().filename()));
    }
    std::sort(names.begin(), names.end());
    return names;
}

std::vector<std::string> folderNamesIn(const std::string& folder)
{
    std::vector<std::string> names;
    std::error_code error;
    fs::directory_iterator it(Paths::toFsPath(folder), error);
    for (; !error && it != fs::directory_iterator(); it.increment(error)) {
        std::error_code typeError;
        if (it->is_directory(typeError))
            names.push_back(Paths::fromFsPath(it->path().filename()));
    }
    std::sort(names.begin(), names.end());
    return names;
}

// Every regular file under `folder`, by its path relative to it with
// forward slashes, sorted.
std::vector<std::string> filesUnder(const std::string& folder)
{
    std::vector<std::string> files;
    const fs::path base = Paths::toFsPath(folder);
    std::error_code error;
    if (!fs::is_directory(base, error))
        return files;
    fs::recursive_directory_iterator it(base, error);
    for (; !error && it != fs::recursive_directory_iterator(); it.increment(error)) {
        std::error_code typeError;
        if (it->is_regular_file(typeError))
            files.push_back(Paths::fromFsPath(it->path().lexically_relative(base)));
    }
    std::sort(files.begin(), files.end());
    return files;
}

// The package's own folder in what the zip unpacked into: the zip's one
// top folder, as the server's release script makes it, or the unpacked
// folder itself where a zip was made without one. Empty when neither
// looks like a package.
std::string findPackageFolder(const std::string& unpacked)
{
    if (Paths::isFile(unpacked + "/bin/" + kExeName))
        return unpacked;
    for (const char* name : kRequired)
        if (Paths::isFile(unpacked + "/" + name))
            return unpacked;
    const std::vector<std::string> folders = folderNamesIn(unpacked);
    if (folders.size() == 1)
        return unpacked + "/" + folders.front();
    for (const std::string& folder : folders)
        if (Paths::isFile(unpacked + "/" + folder + "/bin/" + kExeName))
            return unpacked + "/" + folder;
    return {};
}

// The files package.json's "bin" names besides nibbler.exe: what the
// package's bin folder holds, the libraries nibbler.exe needs among them.
// Without one of those Windows does not start the server at all, so the
// server's installer refuses a package that lacks one, and so does this
// one. A package made before the list was names none; a name that is not
// a plain file name is passed over.
std::vector<std::string> listedLibraries(const std::string& package)
{
    std::vector<std::string> names;
    std::string text;
    if (!Paths::readFile(package + "/package.json", &text))
        return names;
    const nlohmann::json json = nlohmann::json::parse(text, nullptr, false);
    if (json.is_discarded() || !json.is_object() || !json.contains("bin") || !json["bin"].is_array())
        return names;
    for (const nlohmann::json& entry : json["bin"]) {
        if (!entry.is_string())
            continue;
        const std::string name = entry.get<std::string>();
        const bool plain = !name.empty() && name != "." && name != ".."
                           && name.find_first_of("\\/:*?\"<>|") == std::string::npos;
        if (plain && !isExeName(name))
            names.push_back(name);
    }
    return names;
}

#ifdef _WIN32
struct FileId {
    DWORD volume = 0;
    DWORD high = 0;
    DWORD low = 0;
    bool operator==(const FileId&) const = default;
};

bool fileIdOf(const std::wstring& path, FileId* id)
{
    // Attributes only, sharing everything: a running program's file opens
    // this way.
    HANDLE file = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                              OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return false;
    BY_HANDLE_FILE_INFORMATION info = {};
    const BOOL ok = GetFileInformationByHandle(file, &info);
    CloseHandle(file);
    if (!ok)
        return false;
    *id = { info.dwVolumeSerialNumber, info.nFileIndexHigh, info.nFileIndexLow };
    return true;
}

// The id of a process running `exe`, 0 when none is. Only processes named
// nibbler.exe are looked at -- this application's own Nibbler.exe among
// them, which runs from elsewhere -- and their full image paths compared
// without regard to case. Two spellings of one file, an 8.3 name or a
// path through a junction, are caught by comparing the files themselves
// as well.
unsigned long runningFrom(const std::string& exe)
{
    const std::wstring target = Paths::toFsPath(Paths::toNative(exe)).wstring();
    FileId targetId;
    // Nothing runs from a file that is not there.
    if (target.empty() || !fileIdOf(target, &targetId))
        return 0;
    std::wstring fullTarget(32768, L'\0');
    const DWORD fullLength = GetFullPathNameW(target.c_str(), static_cast<DWORD>(fullTarget.size()),
                                              fullTarget.data(), nullptr);
    fullTarget.resize(fullLength < fullTarget.size() ? fullLength : 0);

    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE)
        return 0;
    unsigned long found = 0;
    PROCESSENTRY32W entry = {};
    entry.dwSize = sizeof(entry);
    for (BOOL more = Process32FirstW(snapshot, &entry); more && found == 0;
         more = Process32NextW(snapshot, &entry)) {
        if (_wcsicmp(entry.szExeFile, L"nibbler.exe") != 0)
            continue;
        HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ProcessID);
        if (!process)
            continue;
        std::wstring image(32768, L'\0');
        DWORD length = static_cast<DWORD>(image.size());
        const BOOL ok = QueryFullProcessImageNameW(process, 0, image.data(), &length);
        CloseHandle(process);
        if (!ok)
            continue;
        image.resize(length);
        FileId id;
        const bool samePath =
            !fullTarget.empty()
            && CompareStringOrdinal(image.c_str(), static_cast<int>(image.size()),
                                    fullTarget.c_str(), static_cast<int>(fullTarget.size()), TRUE)
                   == CSTR_EQUAL;
        if (samePath || (fileIdOf(image, &id) && id == targetId))
            found = entry.th32ProcessID;
    }
    CloseHandle(snapshot);
    return found;
}
#else
// The id of a process running `exe`, 0 when none is: among the processes
// named nibbler, one whose program is that path or that same file.
unsigned long runningFrom(const std::string& exe)
{
    struct stat target = {};
    if (exe.empty() || stat(exe.c_str(), &target) != 0)
        return 0;
    char* real = realpath(exe.c_str(), nullptr);
    const std::string resolved = real ? real : "";
    std::free(real);
    for (const int pid : ProcessTable::named(kExeName)) {
        const std::string image = ProcessTable::executable(pid);
        if (image.empty())
            continue;
        struct stat info = {};
        if ((!resolved.empty() && image == resolved)
            || (stat(image.c_str(), &info) == 0 && info.st_dev == target.st_dev && info.st_ino == target.st_ino))
            return static_cast<unsigned long>(pid);
    }
    return 0;
}
#endif

std::string joined(const std::vector<std::string>& parts, const char* separator)
{
    std::string text;
    for (const std::string& part : parts)
        text += (text.empty() ? "" : separator) + part;
    return text;
}

// Step 2 on: the zip is in `work` as kZipName.
PackageResult installFromWork(const WorkFolder& work, const ServerLayout& layout,
                              const ProgressFunction& report, const CancelFunction& cancelled,
                              const std::string& releaseVersion, bool programOnly)
{
    const auto isCancelled = [&cancelled] { return cancelled && cancelled(); };
    std::vector<std::string> required;
    if (programOnly)
        required.assign(std::begin(kProgramOnlyRequired), std::end(kProgramOnlyRequired));
    else
        required.assign(std::begin(kRequired), std::end(kRequired));

    // ---- Unpacking ----
    report({ Phase::Unpacking, 0, 0, 0 });
    if (isCancelled())
        return cancelledResult();
    const std::string unpacked = work.path() + "/" + kUnpackedName;
    if (!Paths::makePath(unpacked))
        return failed("No temporary folder could be made to unpack the package in.");
    ConsoleProgram::Options options;
    options.workingDir = work.path();
    options.timeoutMs = kUnpackTimeoutMs;
    options.captureErrors = true;
    options.cancelled = cancelled;
#ifdef _WIN32
    const ConsoleProgram::Result tar = ConsoleProgram::run(
        ConsoleProgram::systemProgram("tar.exe"), { "-xf", kZipName, "-C", kUnpackedName }, options);
#else
    // Files as this user's, whatever owner the tarball records.
    const ConsoleProgram::Result tar = ConsoleProgram::run(
        ConsoleProgram::systemProgram("tar"), { "-xzf", kZipName, "-C", kUnpackedName, "--no-same-owner" },
        options);
#endif
    if (tar.cancelled)
        return cancelledResult();
#ifdef _WIN32
    if (!tar.started)
        return failed("Windows' tar.exe, which unpacks the package, could not be started: "
                      + tar.error + ".");
#else
    if (!tar.started)
        return failed("tar, which unpacks the package, could not be started: " + tar.error + ".");
#endif
    if (!tar.ok()) {
        logWarning(lcServer) << "tar ended with" << tar.exitCode << loggablePath(trimmed(tar.output));
        return failed(tar.timedOut
                          ? "The package could not be unpacked: " + tar.error + "."
                          : std::string("The package could not be unpacked; it may be damaged. "
                                        "Nothing was changed."));
    }

    // ---- Is it a whole package? ----
    const std::string package = findPackageFolder(unpacked);
    if (package.empty())
        return failed(std::string("The download is not a Nibbler server package: it has no ") + kBinPrefix
                      + kExeName + ". Nothing was changed.");
    std::vector<std::string> missing;
    for (const std::string& name : required)
        if (!Paths::isFile(package + "/" + name))
            missing.push_back(name);
    if (!Paths::isFile(package + "/bin/" + kExeName))
        missing.push_back(std::string(kBinPrefix) + kExeName);
    for (const std::string& name : listedLibraries(package))
        if (!Paths::isFile(package + "/bin/" + name))
            missing.push_back(kBinPrefix + name);
    if (!missing.empty())
        return failed("The package is not complete; missing: " + joined(missing, ", ")
                      + ". Nothing was changed.");
    // The server's installer stops at a models.json it cannot read, and
    // the server needs it to find its model files.
    std::string manifest;
    if (!programOnly
        && (!Paths::readFile(package + "/models.json", &manifest) || !nlohmann::json::accept(manifest)))
        return failed("The package's models.json is not valid JSON. Nothing was changed.");

    PackageResult result;
    const InstalledServer packaged = ServerInstallation::inspect(ServerLayout(package));
    result.version = packaged.version.empty() ? releaseVersion : packaged.version;

    // ---- Not over a running server ----
    if (const unsigned long pid = runningFrom(layout.exe()))
        return failed(format("The Nibbler server is running from %s (process %lu). Stop it first, "
                             "then install again. Nothing was changed.",
                             Paths::toNative(layout.root).c_str(), pid));
    if (isCancelled())
        return cancelledResult();

    // ---- Installing ----
    // The order is the point: nibbler.exe after everything it needs, and
    // package.json, which says which version is there, after everything.
    struct Copy {
        std::string name;   // for the error, as Windows writes paths
        std::string from;
        std::string to;
        bool unlessIdentical = false;
    };
    const std::string root = layout.root;
    std::vector<Copy> copies;
    std::string exeName = kExeName;
    const std::vector<std::string> binNames = fileNamesIn(package + "/bin");
    for (const std::string& name : binNames) {
        if (isExeName(name)) {
            exeName = name;
            continue;
        }
        copies.push_back({ kBinPrefix + name, package + "/bin/" + name, layout.binDir() + "/" + name });
    }
    for (const std::string& name : required)
        copies.push_back({ name, package + "/" + name, root + "/" + name });
    for (const char* name : kOptional) {
        if (std::string(name) != "package.json" && Paths::isFile(package + "/" + name))
            copies.push_back({ name, package + "/" + name, root + "/" + name });
    }
    for (const std::string& file : filesUnder(package + "/models"))
        copies.push_back({ kModelsPrefix + Paths::toNative(file), package + "/models/" + file,
                           layout.modelsDir() + "/" + file, true });
    copies.push_back({ kBinPrefix + exeName, package + "/bin/" + exeName, layout.binDir() + "/" + exeName });
    const bool hasPackageJson = Paths::isFile(package + "/package.json");

    // The copies, settings.json, and package.json.
    const int64_t steps = static_cast<int64_t>(copies.size()) + 1 + (hasPackageJson ? 1 : 0);
    int64_t done = 0;
    report({ Phase::Installing, done, steps, 0 });

    for (const std::string& folder : { root, layout.binDir(), layout.modelsDir(), layout.logsDir() }) {
        if (!Paths::makePath(folder))
            return failed(format("The folder %s could not be made.", Paths::toNative(folder).c_str()));
    }

    const auto copyFailed = [&root](const std::string& name, const std::string& why) {
        return failed(format("%s could not be copied into %s: %s. The installation is not "
                             "complete; install again.",
                             name.c_str(), Paths::toNative(root).c_str(), why.c_str()));
    };
    for (const Copy& copy : copies) {
        const bool keep = copy.unlessIdentical && Paths::isFile(copy.to) && sameContent(copy.from, copy.to);
        if (!keep) {
            std::string why;
            if (!Paths::makePath(Paths::parentDir(copy.to)) || !copyFile(copy.from, copy.to, &why))
                return copyFailed(copy.name, why.empty() ? "its folder could not be made" : why);
        }
        report({ Phase::Installing, ++done, steps, 0 });
    }

    // bin\ holds the package's files only, as the server's installer
    // leaves it: a library an older version shipped would only take room.
    // One that cannot be removed now stays; that is no reason to fail.
    for (const std::string& name : fileNamesIn(layout.binDir())) {
#ifdef _WIN32
        const std::string lower = toLower(name);
        const bool inPackage = std::any_of(binNames.begin(), binNames.end(),
                                           [&lower](const std::string& kept) { return toLower(kept) == lower; });
#else
        const bool inPackage = std::find(binNames.begin(), binNames.end(), name) != binNames.end();
#endif
        if (inPackage)
            continue;
        std::string why;
        if (removeFile(layout.binDir() + "/" + name, &why))
            logInfo(lcServer) << "removed " + (kBinPrefix + name) + ", which this version does not have";
        else
            logWarning(lcServer) << kBinPrefix + name + ", which this version does not have, stays:" << why;
    }

    // settings.json: what is there, with the defaults for what is not.
    std::string warning;
    const ServerSettings settings = ServerInstallation::readSettings(layout, &warning);
    if (!warning.empty())
        logWarning(lcServer) << warning;
    std::string settingsError;
    if (!ServerInstallation::writeSettings(layout, settings, &settingsError))
        return failed("settings.json could not be written: " + settingsError + ".");
    report({ Phase::Installing, ++done, steps, 0 });

    if (hasPackageJson) {
        std::string why;
        if (!copyFile(package + "/package.json", layout.packageFile(), &why))
            return copyFailed("package.json", why);
        report({ Phase::Installing, ++done, steps, 0 });
    }

    report({ Phase::Done, done, steps, 0 });
    logInfo(lcServer) << "installed the server" << (result.version.empty() ? "?" : result.version)
                      << "into" << loggablePath(root) << format("(%zu files)", copies.size());
    result.ok = true;
    return result;
}

} // namespace

// ---------------------------------------------------------------------
// The job
// ---------------------------------------------------------------------

PackageResult ServerPackageInstaller::run(const ServerReleaseInfo& release,
                                          const ServerLayout& layout,
                                          const std::function<void(const PackageProgress&)>& progress,
                                          const std::function<bool()>& cancelled)
{
    const ProgressFunction report = [&progress](const PackageProgress& p) {
        if (progress)
            progress(p);
    };
    const auto isCancelled = [&cancelled] { return cancelled && cancelled(); };

    if (release.zipUrl.empty())
        return failed("The release names no package to download.");
    WorkFolder work;
    if (!work.isValid())
        return failed("No temporary folder could be made for the download.");
    logInfo(lcServer) << "downloading" << release.zipName << "of" << release.tag
                      << format("(%lld bytes)", static_cast<long long>(release.zipSize));

    // Checked against the release's size and SHA-256 as it arrives.
    const VerifiedDownload::Result download = VerifiedDownload::run(
        release.zipUrl, work.path() + "/" + kZipName, release.zipSize, release.zipSha256,
        "The server package",
        [&report](const VerifiedDownload::Progress& p) {
            if (p.checking)
                report({ Phase::Checking, 0, 0, 0 });
            else
                report({ Phase::Downloading, p.done, p.total, p.bytesPerSecond });
        },
        cancelled);
    if (download.cancelled || isCancelled())
        return cancelledResult();
    if (!download.ok)
        return failed(download.error);
    return installFromWork(work, layout, report, cancelled, release.version, release.programOnly);
}

PackageResult ServerPackageInstaller::installZip(
    const std::string& zipPath, const ServerLayout& layout,
    const std::function<void(const PackageProgress&)>& progress,
    const std::function<bool()>& cancelled, bool programOnly)
{
    const ProgressFunction report = [&progress](const PackageProgress& p) {
        if (progress)
            progress(p);
    };
    if (!Paths::isFile(zipPath))
        return failed(format("There is no package at %s.", Paths::toNative(zipPath).c_str()));
    WorkFolder work;
    if (!work.isValid())
        return failed("No temporary folder could be made to unpack the package in.");
    // Under the name tar is given (kZipName says why).
    std::string why;
    if (!copyFile(zipPath, work.path() + "/" + kZipName, &why))
        return failed("The package could not be read: " + why + ".");
    return installFromWork(work, layout, report, cancelled, {}, programOnly);
}

// ---------------------------------------------------------------------
// The object
// ---------------------------------------------------------------------

ServerPackageInstaller::ServerPackageInstaller(ServerReleaseInfo release, ServerLayout layout)
    : m_release(std::move(release)), m_layout(std::move(layout))
{
}

ServerPackageInstaller::~ServerPackageInstaller()
{
    m_cancel = true;
    if (m_worker.joinable())
        m_worker.join();
}

void ServerPackageInstaller::start()
{
    if (m_running)
        return;
    if (m_worker.joinable())
        m_worker.join();
    m_cancel = false;
    m_running = true;
    m_lastPhase = PackageProgress::Phase::Done;
    m_lastReport = {};

    m_worker = std::thread([this] {
        PackageResult result = run(
            m_release, m_layout, [this](const PackageProgress& p) { queueProgress(p); },
            [this] { return m_cancel.load(); });
        postSelf([this, result = std::move(result)] {
            // Posting this was the worker's last act, so the join takes
            // no time, and a slot may start() again.
            if (m_worker.joinable())
                m_worker.join();
            m_running = false;
            finished.emit(result);
        });
    });
}

void ServerPackageInstaller::cancel()
{
    m_cancel = true;
}

void ServerPackageInstaller::queueProgress(const PackageProgress& p)
{
    const auto now = std::chrono::steady_clock::now();
    const bool phaseChanged = p.phase != m_lastPhase;
    const bool complete = p.total > 0 && p.done >= p.total;
    if (!phaseChanged && !complete && now - m_lastReport < std::chrono::milliseconds(100))
        return;
    m_lastPhase = p.phase;
    m_lastReport = now;

    std::lock_guard<std::mutex> lock(m_progressMutex);
    m_pendingProgress = p;
    if (m_progressPosted)
        return;
    m_progressPosted = true;
    postSelf([this] {
        PackageProgress latest;
        {
            std::lock_guard<std::mutex> lock(m_progressMutex);
            latest = m_pendingProgress;
            m_progressPosted = false;
        }
        progress.emit(latest);
    });
}

} // namespace nibbler
