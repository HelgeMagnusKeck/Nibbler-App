#include "PackageFiles.h"

#include "ConsoleProgram.h"
#include "ServerLayout.h"
#include "core/logging/LogCategories.h"
#include "core/utils/Paths.h"
#include "core/utils/StringUtils.h"

#include <algorithm>
#include <chrono>
#include <random>
#include <thread>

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

namespace nibbler::PackageFiles {

namespace fs = std::filesystem;

namespace {

// This only bounds a tar that has stopped making progress.
constexpr int kUnpackTimeoutMs = 10 * 60 * 1000;

// A file another program holds open for a moment -- a virus scanner
// looking at what was just written, or at the old copy of a large
// library about to be replaced -- is tried again: this often, this far
// apart, some two seconds in all.
constexpr int kCopyAttempts = 10;
constexpr int kCopyRetryMs = 200;

// `step` until it works, for as long as another program may hold a file.
std::error_code tryAWhile(const std::function<void(std::error_code&)>& step)
{
    std::error_code error;
    for (int attempt = 1;; ++attempt) {
        error.clear();
        step(error);
        if (!error || attempt >= kCopyAttempts)
            return error;
        std::this_thread::sleep_for(std::chrono::milliseconds(kCopyRetryMs));
    }
}

std::string reason(const std::error_code& error)
{
    return error == std::errc::permission_denied || error == std::errc::device_or_resource_busy
        ? std::string("another program has it open")
        : error.message();
}

ConsoleProgram::Result tar(const WorkFolder& work, std::vector<std::string> arguments, const std::function<bool()>& cancelled,
                           bool captureErrors)
{
    ConsoleProgram::Options options;
    options.workingDir = work.path();
    options.timeoutMs = kUnpackTimeoutMs;
    options.captureErrors = captureErrors;
    options.cancelled = cancelled;
#ifdef _WIN32
    return ConsoleProgram::run(ConsoleProgram::systemProgram("tar.exe"), arguments, options);
#else
    return ConsoleProgram::run(ConsoleProgram::systemProgram("tar"), arguments, options);
#endif
}

} // namespace

WorkFolder::WorkFolder()
{
    std::error_code error;
    const fs::path base = fs::temp_directory_path(error);
    if (error)
        return;
    std::random_device random;
    for (int attempt = 0; attempt < 16 && m_path.empty(); ++attempt) {
        const unsigned long long suffix = (static_cast<unsigned long long>(random()) << 32) ^ random();
        const fs::path candidate = base / format("nibbler-package-%016llx", suffix);
        if (fs::create_directory(candidate, error))
            m_path = candidate;
    }
}

WorkFolder::~WorkFolder()
{
    if (m_path.empty())
        return;
    // A virus scanner looks at a program as soon as it is unpacked and
    // holds it open while it does; a moment later it lets go.
    if (const std::error_code error = tryAWhile([this](std::error_code& e) { fs::remove_all(m_path, e); }))
        logWarning(lcServer) << "the temporary folder could not be removed:" << loggablePath(path()) << error.message();
}

std::string WorkFolder::path() const
{
    return Paths::fromFsPath(m_path);
}

Unpacked unpack(const WorkFolder& work, const std::string& archive, const std::string& into,
                const std::function<bool()>& cancelled)
{
    if (!Paths::makePath(work.path() + "/" + into))
        return { .error = "no temporary folder could be made to unpack it in" };
#ifdef _WIN32
    const ConsoleProgram::Result result = tar(work, { "-xf", archive, "-C", into }, cancelled, true);
#else
    // Files as this user's, whatever owner the package records.
    const ConsoleProgram::Result result = tar(work, { "-xzf", archive, "-C", into, "--no-same-owner" }, cancelled, true);
#endif
    if (result.cancelled)
        return { .cancelled = true };
    if (!result.ok()) {
        logWarning(lcServer) << "tar ended with" << result.exitCode << loggablePath(trimmed(result.output));
        return { .error = result.started && !result.timedOut ? "it may be damaged" : result.error };
    }
    return { .ok = true };
}

std::vector<std::string> namesIn(const WorkFolder& work, const std::string& archive, const std::function<bool()>& cancelled)
{
    std::vector<std::string> names;
    const ConsoleProgram::Result result = tar(work, { "-tf", archive }, cancelled, false);
    if (result.ok())
        for (const std::string& line : split(result.output, '\n'))
            if (std::string name = trimmed(line); !name.empty())
                names.push_back(std::move(name));
    return names;
}

#ifdef _WIN32
namespace {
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
} // namespace

// A read-only file there is overwritten too, and the copy loses the mark of
// a download from the internet, which would have Windows warn before every
// script in it runs. A target held open by another program is tried again
// for a while (kCopyAttempts).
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

#else
namespace {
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

// The program and the scripts may run, everything else is read.
mode_t modeFor(const std::string& to)
{
    return Paths::fileName(to) == kServerExeName || to.ends_with(".sh") || to.ends_with(".so") ? 0755 : 0644;
}
} // namespace

// Copies `from` to `<to>.new` and renames that over `to`: a program that
// runs from the old file keeps it, and `to` is never half written.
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
    // The umask may have taken bits off.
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

#endif

bool removeFolder(const std::string& folder, std::string* error)
{
    const std::error_code code = tryAWhile([&](std::error_code& e) { fs::remove_all(Paths::toFsPath(folder), e); });
    if (code)
        *error = reason(code);
    return !code;
}

bool replaceFolder(const std::string& from, const std::string& to, std::string* error)
{
    // Next to the folder `to` is in, not in it: who looks there finds whole
    // folders only.
    const std::string beside = Paths::parentDir(Paths::parentDir(to)) + "/" + Paths::fileName(to);
    const std::string fresh = beside + ".new";
    const std::string old = beside + ".old";
    if (!removeFolder(fresh, error) || !removeFolder(old, error))
        return false;
    for (const std::string& file : filesUnder(from)) {
        const std::string target = fresh + "/" + file;
        if (Paths::makePath(Paths::parentDir(target)) && copyFile(from + "/" + file, target, error))
            continue;
        if (error->empty())
            *error = "its folder could not be made";
        std::string ignored;
        removeFolder(fresh, &ignored);
        return false;
    }
    const auto rename = [](const std::string& a, const std::string& b) {
        return tryAWhile([&](std::error_code& e) { fs::rename(Paths::toFsPath(a), Paths::toFsPath(b), e); });
    };
    Paths::makePath(Paths::parentDir(to));
    std::error_code code = Paths::isDir(to) ? rename(to, old) : std::error_code();
    if (!code) {
        code = rename(fresh, to);
        if (code && Paths::isDir(old))
            rename(old, to);
    }
    std::string ignored;
    removeFolder(fresh, &ignored);
    removeFolder(old, &ignored);
    if (code)
        *error = reason(code);
    return !code;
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

#ifdef _WIN32
namespace {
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
} // namespace

// Only processes named nibbler.exe are looked at -- this application's own
// Nibbler.exe among them, which runs from elsewhere -- and their full image
// paths compared without regard to case. Two spellings of one file, an 8.3
// name or a path through a junction, are caught by comparing the files
// themselves as well.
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
// Among the processes named nibbler, one whose program is that path or that
// same file.
unsigned long runningFrom(const std::string& exe)
{
    struct stat target = {};
    if (exe.empty() || stat(exe.c_str(), &target) != 0)
        return 0;
    char* real = realpath(exe.c_str(), nullptr);
    const std::string resolved = real ? real : "";
    std::free(real);
    for (const int pid : ProcessTable::named(kServerExeName)) {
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

} // namespace nibbler::PackageFiles
