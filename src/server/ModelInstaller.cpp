#include "ModelInstaller.h"

#include "core/MainThread.h"
#include "core/logging/LogCategories.h"
#include "core/utils/Paths.h"
#include "core/utils/Sha256.h"
#include "core/utils/StringUtils.h"
#include "core/utils/WideString.h"
#include "net/HttpClient.h"
#include "server/VerifiedCache.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <limits>
#include <map>
#include <memory>
#include <set>
#include <system_error>
#include <utility>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>
#endif

namespace nibbler {

namespace {

namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;
using Phase = ModelInstallProgress::Phase;

// The piece a copy or a hash reads at a time: large, since the file system
// reads ahead and each call costs the same whatever its size.
#ifdef _WIN32
constexpr DWORD kChunk = 8u << 20;
#else
constexpr size_t kChunk = 8u << 20;
#endif
// Progress is reported at most this often, phase and file changes aside.
constexpr auto kReportEvery = std::chrono::milliseconds(100);
// A download that fails this many times in a row without a byte of
// progress gives up on the file; one that makes progress starts counting
// again, so a long download over a connection that drops now and then
// still finishes.
constexpr int kMaxFailedAttempts = 5;

#ifdef _WIN32
// ---------------------------------------------------------------------
// Files, through Win32: the paths here are UTF-8 with forward slashes.
// ---------------------------------------------------------------------

std::wstring wide(const std::string& path)
{
    return toWide(Paths::toNative(path));
}

std::string systemMessage(DWORD code)
{
    switch (code) {
    case ERROR_DISK_FULL:
    case ERROR_HANDLE_DISK_FULL: return "the disk is full";
    case ERROR_SHARING_VIOLATION:
    case ERROR_LOCK_VIOLATION:
    case ERROR_USER_MAPPED_FILE:
        return "the file is in use by another program (is the server running?)";
    case ERROR_ACCESS_DENIED: return "access was denied";
    case ERROR_FILE_NOT_FOUND:
    case ERROR_PATH_NOT_FOUND: return "the file is not there";
    case ERROR_NOT_SAME_DEVICE: return "the files are on different drives";
    default: return format("system error %lu", static_cast<unsigned long>(code));
    }
}

// The size of the file at `path`; -1 when there is none (or a folder).
int64_t fileSize(const std::string& path)
{
    WIN32_FILE_ATTRIBUTE_DATA data {};
    if (!GetFileAttributesExW(wide(path).c_str(), GetFileExInfoStandard, &data)
        || (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
        return -1;
    return static_cast<int64_t>((static_cast<uint64_t>(data.nFileSizeHigh) << 32)
                                | data.nFileSizeLow);
}

bool exists(const std::string& path)
{
    return GetFileAttributesW(wide(path).c_str()) != INVALID_FILE_ATTRIBUTES;
}

bool isDirectory(const std::string& path)
{
    const DWORD attributes = GetFileAttributesW(wide(path).c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY);
}

// Deletes a file, read-only or not, as Remove-Item -Force does. True when
// it is gone (or was never there); `why` says otherwise.
bool removeFile(const std::string& path, std::string* why = nullptr)
{
    const std::wstring name = wide(path);
    if (DeleteFileW(name.c_str()))
        return true;
    DWORD error = GetLastError();
    if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND)
        return true;
    if (error == ERROR_ACCESS_DENIED) {
        const DWORD attributes = GetFileAttributesW(name.c_str());
        if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_READONLY)) {
            if (SetFileAttributesW(name.c_str(), attributes & ~FILE_ATTRIBUTE_READONLY)
                && DeleteFileW(name.c_str()))
                return true;
            error = GetLastError();
        }
    }
    if (why)
        *why = systemMessage(error);
    return false;
}

// Renames `from` to `to`, replacing what is there in one step: until it
// is through, the file there stays whole. A read-only file there is
// replaced all the same, as Remove-Item -Force would delete it.
bool moveInto(const std::string& from, const std::string& to, std::string* why)
{
    const std::wstring source = wide(from);
    const std::wstring target = wide(to);
    if (MoveFileExW(source.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING))
        return true;
    DWORD error = GetLastError();
    if (error == ERROR_ACCESS_DENIED) {
        const DWORD attributes = GetFileAttributesW(target.c_str());
        if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_READONLY)
            && !(attributes & FILE_ATTRIBUTE_DIRECTORY)
            && SetFileAttributesW(target.c_str(), attributes & ~FILE_ATTRIBUTE_READONLY)) {
            if (MoveFileExW(source.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING))
                return true;
            error = GetLastError();
            SetFileAttributesW(target.c_str(), attributes);
        }
    }
    *why = systemMessage(error);
    return false;
}

// The volume `path` is on, as its mount point ("C:\" for a drive); the nearest
// existing folder above it answers for a path not made yet.
std::string volumeRoot(const std::string& path)
{
    std::string at = path;
    while (!at.empty()) {
        wchar_t buffer[MAX_PATH + 1] = {};
        if (exists(at) && GetVolumePathNameW(wide(at).c_str(), buffer, MAX_PATH + 1))
            return fromWide(buffer);
        const std::string parent = Paths::parentDir(at);
        if (parent == at)
            break;
        at = parent;
    }
    return {};
}

// The same, lower-cased, to compare: Windows spells a drive either way.
std::string volumeOf(const std::string& path)
{
    return toLower(volumeRoot(path));
}

// The file a copy is written to: CREATE_ALWAYS, sequential. The handle,
// kNoOutput where it could not be made (`why` says why).
using OutputFile = HANDLE;
const OutputFile kNoOutput = INVALID_HANDLE_VALUE;

OutputFile createOutput(const std::string& path, std::string* why)
{
    const HANDLE out = CreateFileW(wide(path).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                   FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (out == INVALID_HANDLE_VALUE)
        *why = systemMessage(GetLastError());
    return out;
}

void closeOutput(OutputFile file)
{
    CloseHandle(file);
}

// A hard link at `link` to the file `target`; false with the reason.
bool hardLink(const std::string& link, const std::string& target, std::string* why)
{
    if (CreateHardLinkW(wide(link).c_str(), wide(target).c_str(), nullptr))
        return true;
    *why = systemMessage(GetLastError());
    return false;
}

// The bytes this user may still write in the folder `probe`; false where
// that cannot be read.
bool freeBytes(const std::string& probe, uint64_t* bytes)
{
    ULARGE_INTEGER available {};
    if (!GetDiskFreeSpaceExW(wide(probe + "/").c_str(), &available, nullptr, nullptr))
        return false;
    *bytes = available.QuadPart;
    return true;
}
#else
// ---------------------------------------------------------------------
// Files, through POSIX: the paths here are UTF-8 as the system takes them.
// ---------------------------------------------------------------------

std::string systemMessage(int code)
{
    switch (code) {
    case ENOSPC:
    case EDQUOT: return "the disk is full";
    case ETXTBSY:
    case EBUSY: return "the file is in use by another program (is the server running?)";
    case EACCES:
    case EPERM:
    case EROFS: return "access was denied";
    case ENOENT:
    case ENOTDIR: return "the file is not there";
    case EXDEV: return "the files are on different drives";
    default: return format("system error %d (%s)", code, std::strerror(code));
    }
}

// The size of the file at `path` (a link's target's); -1 when there is
// none (or a folder).
int64_t fileSize(const std::string& path)
{
    struct stat info {};
    if (::stat(path.c_str(), &info) != 0 || S_ISDIR(info.st_mode))
        return -1;
    return static_cast<int64_t>(info.st_size);
}

bool isDirectory(const std::string& path)
{
    struct stat info {};
    return ::stat(path.c_str(), &info) == 0 && S_ISDIR(info.st_mode);
}

// Deletes a file. True when it is gone (or was never there); `why` says
// otherwise.
bool removeFile(const std::string& path, std::string* why = nullptr)
{
    if (::unlink(path.c_str()) == 0 || errno == ENOENT)
        return true;
    if (why)
        *why = systemMessage(errno);
    return false;
}

// Renames `from` to `to`, replacing what is there in one step: until it
// is through, the file there stays whole.
bool moveInto(const std::string& from, const std::string& to, std::string* why)
{
    if (::rename(from.c_str(), to.c_str()) == 0)
        return true;
    *why = systemMessage(errno);
    return false;
}

// The nearest folder at or above `path` that exists, with its stat: a path
// not made yet lies on the file system of that one.
bool nearestExisting(const std::string& path, std::string* at, struct stat* info)
{
    *at = path;
    while (!at->empty()) {
        if (::stat(at->c_str(), info) == 0)
            return true;
        const std::string parent = Paths::parentDir(*at);
        if (parent == *at)
            break;
        *at = parent;
    }
    return false;
}

// The file system `path` is on, as its mount point ("/", "/data"): the
// highest folder above it that is still on the same device.
std::string volumeRoot(const std::string& path)
{
    std::string at;
    struct stat info {};
    if (!nearestExisting(path, &at, &info))
        return {};
    if (!S_ISDIR(info.st_mode))
        at = Paths::parentDir(at);
    while (at != "/" && !at.empty()) {
        const std::string parent = Paths::parentDir(at);
        struct stat above {};
        if (parent.empty() || parent == at || ::stat(parent.c_str(), &above) != 0 || above.st_dev != info.st_dev)
            break;
        at = parent;
    }
    return at;
}

// The same as a key to compare: the device the file system is on, which
// is what a hard link needs to be shared.
std::string volumeOf(const std::string& path)
{
    std::string at;
    struct stat info {};
    if (!nearestExisting(path, &at, &info))
        return {};
    return format("dev:%llu", static_cast<unsigned long long>(info.st_dev));
}

// The file a copy is written to, emptied. The descriptor, kNoOutput where
// it could not be made (`why` says why).
using OutputFile = int;
constexpr OutputFile kNoOutput = -1;

OutputFile createOutput(const std::string& path, std::string* why)
{
    const int out = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (out < 0)
        *why = systemMessage(errno);
    return out;
}

void closeOutput(OutputFile file)
{
    ::close(file);
}

// A hard link at `link` to the file `target` -- to what a link there
// points to, as install.sh's `ln -L` makes it; false with the reason.
bool hardLink(const std::string& link, const std::string& target, std::string* why)
{
    if (::linkat(AT_FDCWD, target.c_str(), AT_FDCWD, link.c_str(), AT_SYMLINK_FOLLOW) == 0)
        return true;
    *why = systemMessage(errno);
    return false;
}

// The bytes this user may still write in the folder `probe`; false where
// that cannot be read.
bool freeBytes(const std::string& probe, uint64_t* bytes)
{
    struct statvfs info {};
    if (::statvfs(probe.c_str(), &info) != 0)
        return false;
    *bytes = static_cast<uint64_t>(info.f_bavail) * static_cast<uint64_t>(info.f_frsize);
    return true;
}
#endif

// `path` as an absolute path with forward slashes and no trailing one.
std::string absolutePath(const std::string& path)
{
    std::error_code ec;
    const fs::path absolute = fs::absolute(Paths::toFsPath(path), ec);
    std::string out = Paths::fromFsPath(ec ? Paths::toFsPath(path) : absolute.lexically_normal());
    while (out.size() > 3 && out.back() == '/')
        out.pop_back();
    return out;
}

#ifdef _WIN32
// Whether `path` is `folder` or inside it, case ignored as Windows does.
bool isInside(const std::string& path, const std::string& folder)
{
    const std::string p = toLower(path);
    const std::string f = toLower(folder);
    return p == f || startsWith(p, f.back() == '/' ? f : f + "/");
}
#else
// Whether `path` is `folder` or inside it; Linux names keep their case.
bool isInside(const std::string& path, const std::string& folder)
{
    return path == folder || startsWith(path, folder.back() == '/' ? folder : folder + "/");
}
#endif

std::string gigabytes(int64_t bytes)
{
    return format("%.1f GB", static_cast<double>(bytes) / (1024.0 * 1024.0 * 1024.0));
}

bool sameName(const std::string& a, const std::string& b)
{
    return toLower(a) == toLower(b);
}

// Whether two folders are one on disk, whatever their paths say: a
// junction, a mapped drive or a subst reach the same folder under another
// name. False where either cannot be opened.
#ifdef _WIN32
bool sameDirectory(const std::string& a, const std::string& b)
{
    const auto identity = [](const std::string& path, BY_HANDLE_FILE_INFORMATION* info) {
        HANDLE handle = CreateFileW(wide(path).c_str(), 0,
                                    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                    OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        if (handle == INVALID_HANDLE_VALUE)
            return false;
        const BOOL ok = GetFileInformationByHandle(handle, info);
        CloseHandle(handle);
        return ok != FALSE;
    };
    BY_HANDLE_FILE_INFORMATION first {};
    BY_HANDLE_FILE_INFORMATION second {};
    return identity(a, &first) && identity(b, &second)
        && first.dwVolumeSerialNumber == second.dwVolumeSerialNumber
        && first.nFileIndexHigh == second.nFileIndexHigh
        && first.nFileIndexLow == second.nFileIndexLow;
}
#else
bool sameDirectory(const std::string& a, const std::string& b)
{
    // A link or a bind mount reaches the same folder under another name.
    struct stat first {};
    struct stat second {};
    return ::stat(a.c_str(), &first) == 0 && ::stat(b.c_str(), &second) == 0
        && first.st_dev == second.st_dev && first.st_ino == second.st_ino;
}
#endif

bool isWeightsName(const std::string& lowerName)
{
    return lowerName.size() > 12 && lowerName.ends_with(".safetensors");
}

bool isWeightsPartName(const std::string& lowerName)
{
    return lowerName.size() > 17 && lowerName.ends_with(".safetensors.part");
}

// The model folder a job or a look goes by: the one given, as a full
// path. None where it stands for no folder of the manifest's, or names
// the models folder's own -- the files are simply where they always are.
ModelFolder effectiveFolder(const ServerLayout& layout, const ModelManifest& manifest,
                            const ModelFolder& given)
{
    ModelFolder place;
    if (!given.isSet())
        return place;
    const std::string folder = ModelFolder::normalized(given.folder);
    const bool named = std::any_of(manifest.files.begin(), manifest.files.end(),
                                   [&](const ModelFile& file) {
                                       return sameName(file.dir, given.dir);
                                   });
    if (folder.empty() || !named
        || ModelFolder::same(folder, layout.modelsDir() + "/" + given.dir))
        return place;
    place.dir = given.dir;
    place.folder = folder;
    return place;
}

// The files of a copy of the checkpoint in <models>\<dir> that go once a
// model folder's files are right: `names` (lower case), every
// *.safetensors, and the .part of either.
bool isOwnCopyFile(const std::string& lowerName, const std::set<std::string>& names)
{
    if (isWeightsName(lowerName) || isWeightsPartName(lowerName) || names.count(lowerName))
        return true;
    return lowerName.size() > 5 && lowerName.ends_with(".part")
        && names.count(lowerName.substr(0, lowerName.size() - 5));
}

std::set<std::string> lowerNames(const std::vector<std::string>& names)
{
    std::set<std::string> out;
    for (const std::string& name : names)
        out.insert(toLower(name));
    return out;
}

// What a read through stream() came to.
struct StreamResult {
    bool ok = false;
    bool cancelled = false;
    std::string error;
    int64_t bytes = 0;
};

// Reads `from` from its start -- `limit` bytes of it, or all with -1 --
// into `hash`, writing each piece to `to` as well where one is given:
// one read serves both the copy and its check. `onPiece` hears the size
// of each piece once it is through.
#ifdef _WIN32
StreamResult stream(const std::string& from, HANDLE to, Sha256& hash, int64_t limit,
                    const std::function<bool()>& cancelled,
                    const std::function<void(int64_t)>& onPiece)
{
    StreamResult r;
    // Shared every way: the server may have the file open, and the hash is
    // what decides whether its bytes are right.
    HANDLE in = CreateFileW(wide(from).c_str(), GENERIC_READ,
                            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                            OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (in == INVALID_HANDLE_VALUE) {
        r.error = "it could not be read: " + systemMessage(GetLastError());
        return r;
    }
    std::unique_ptr<char[]> buffer(new char[kChunk]);
    while (limit < 0 || r.bytes < limit) {
        if (cancelled && cancelled()) {
            r.cancelled = true;
            break;
        }
        const DWORD want =
            limit < 0 ? kChunk : static_cast<DWORD>(std::min<int64_t>(kChunk, limit - r.bytes));
        DWORD got = 0;
        if (!ReadFile(in, buffer.get(), want, &got, nullptr)) {
            r.error = "it could not be read: " + systemMessage(GetLastError());
            break;
        }
        if (got == 0) {
            if (limit >= 0)
                r.error = "it ended early";
            break;
        }
        if (to != INVALID_HANDLE_VALUE) {
            DWORD written = 0;
            if (!WriteFile(to, buffer.get(), got, &written, nullptr) || written != got) {
                r.error = "the copy could not be written: " + systemMessage(GetLastError());
                break;
            }
        }
        hash.update(buffer.get(), got);
        r.bytes += got;
        if (onPiece)
            onPiece(got);
    }
    CloseHandle(in);
    r.ok = !r.cancelled && r.error.empty();
    return r;
}
#else
StreamResult stream(const std::string& from, OutputFile to, Sha256& hash, int64_t limit,
                    const std::function<bool()>& cancelled,
                    const std::function<void(int64_t)>& onPiece)
{
    StreamResult r;
    const int in = ::open(from.c_str(), O_RDONLY | O_CLOEXEC);
    if (in < 0) {
        r.error = "it could not be read: " + systemMessage(errno);
        return r;
    }
    ::posix_fadvise(in, 0, 0, POSIX_FADV_SEQUENTIAL);
    std::unique_ptr<char[]> buffer(new char[kChunk]);
    while (limit < 0 || r.bytes < limit) {
        if (cancelled && cancelled()) {
            r.cancelled = true;
            break;
        }
        const size_t want = limit < 0 ? kChunk : static_cast<size_t>(std::min<int64_t>(kChunk, limit - r.bytes));
        const ssize_t got = ::read(in, buffer.get(), want);
        if (got < 0 && errno == EINTR)
            continue;
        if (got < 0) {
            r.error = "it could not be read: " + systemMessage(errno);
            break;
        }
        if (got == 0) {
            if (limit >= 0)
                r.error = "it ended early";
            break;
        }
        if (to != kNoOutput) {
            bool failed = false;
            for (ssize_t written = 0; written < got;) {
                const ssize_t n = ::write(to, buffer.get() + written, static_cast<size_t>(got - written));
                if (n < 0 && errno == EINTR)
                    continue;
                if (n <= 0) {
                    r.error = "the copy could not be written: " + systemMessage(n < 0 ? errno : ENOSPC);
                    failed = true;
                    break;
                }
                written += n;
            }
            if (failed)
                break;
        }
        hash.update(buffer.get(), static_cast<size_t>(got));
        r.bytes += got;
        if (onPiece)
            onPiece(got);
    }
    ::close(in);
    r.ok = !r.cancelled && r.error.empty();
    return r;
}
#endif

// Waits `ms`, or until cancelled. True when cancelled.
bool pause(int ms, const std::function<bool()>& cancelled)
{
    const auto until = Clock::now() + std::chrono::milliseconds(ms);
    while (Clock::now() < until) {
        if (cancelled && cancelled())
            return true;
#ifdef _WIN32
        Sleep(20);
#else
        ::usleep(20 * 1000);
#endif
    }
    return cancelled && cancelled();
}

// ---------------------------------------------------------------------
// Progress
// ---------------------------------------------------------------------

// A byte rate, smoothed exponentially over `tau` seconds, so one slow
// second does not swing the estimate and a lasting change still shows
// within a few.
class RateMeter
{
public:
    explicit RateMeter(double tau) : m_tau(tau) {}

    void restart(Clock::time_point now)
    {
        m_start = now;
        m_last = now;
        m_bytes = 0;
        m_lastBytes = 0;
        m_rate = 0;
        m_primed = false;
    }
    void add(int64_t bytes) { m_bytes += bytes; }

    // The rate now. Sampled at most every quarter second: a shorter window
    // is mostly noise.
    double sample(Clock::time_point now)
    {
        const double dt = std::chrono::duration<double>(now - m_last).count();
        if (dt < 0.25)
            return m_rate;
        const double instant = static_cast<double>(m_bytes - m_lastBytes) / dt;
        if (!m_primed) {
            m_rate = instant;
            m_primed = true;
        } else {
            m_rate += (1.0 - std::exp(-dt / m_tau)) * (instant - m_rate);
        }
        m_last = now;
        m_lastBytes = m_bytes;
        return m_rate;
    }
    bool isPrimed() const { return m_primed; }

private:
    double m_tau;
    Clock::time_point m_start {};
    Clock::time_point m_last {};
    int64_t m_bytes = 0;
    int64_t m_lastBytes = 0;
    double m_rate = 0;
    bool m_primed = false;
};

// The one progress bar's numbers, and when to report them.
//
// Each file gets a budget in bytesTotal when it begins: what the plan said
// it would read or write. What it does is counted against that; more work
// than planned (a candidate that turned out wrong, a server that ignored
// a range) grows the budget and the total with it, and what it did not
// spend is counted as done when it ends. So bytesDone never passes
// bytesTotal and ends equal to it.
class Tracker
{
public:
    Tracker(const std::function<void(const ModelInstallProgress&)>& sink, int fileCount)
        : m_sink(sink)
    {
        m_p.fileCount = fileCount;
        const auto now = Clock::now();
        m_transfer.restart(now);
        m_overall.restart(now);
    }

    void addToTotal(int64_t bytes) { m_p.bytesTotal += bytes; }

    void beginFile(int index, const std::string& key, int64_t budget)
    {
        m_p.fileIndex = index;
        m_p.file = key;
        m_p.fileDone = 0;
        m_p.fileTotal = 0;
        m_budget = budget;
        m_used = 0;
    }

    // At least `bytes` of work still ahead for this file: the budget, and
    // the total, grow to fit.
    void ensure(int64_t bytes)
    {
        const int64_t left = m_budget - m_used;
        if (left < bytes) {
            m_budget += bytes - left;
            m_p.bytesTotal += bytes - left;
        }
    }

    void phase(Phase phase, int64_t fileTotal, int64_t fileDone = 0)
    {
        m_p.phase = phase;
        m_p.fileTotal = fileTotal;
        m_p.fileDone = fileDone;
        m_transfer.restart(Clock::now());
        m_p.bytesPerSecond = 0;
        report();
    }

    void setFileDone(int64_t done) { m_p.fileDone = done; }

    void consume(int64_t bytes)
    {
        m_used += bytes;
        if (m_used > m_budget) {
            m_p.bytesTotal += m_used - m_budget;
            m_budget = m_used;
        }
        m_p.bytesDone += bytes;
        m_transfer.add(bytes);
        m_overall.add(bytes);
        report();
    }

    void endFile()
    {
        if (m_used < m_budget)
            m_p.bytesDone += m_budget - m_used;
        m_budget = 0;
        m_used = 0;
    }

    void finish()
    {
        m_p.phase = Phase::Done;
        m_p.file.clear();
        m_p.fileIndex = m_p.fileCount;
        m_p.fileDone = 0;
        m_p.fileTotal = 0;
        m_p.bytesPerSecond = 0;
        m_p.secondsLeft = m_p.bytesDone >= m_p.bytesTotal ? 0 : -1;
        emit();
    }

    // Reports when the phase or the file changed, or the last report is a
    // tenth of a second old.
    void report()
    {
        const auto now = Clock::now();
        const bool changed = m_p.phase != m_lastPhase || m_p.file != m_lastFile
                          || m_p.fileIndex != m_lastIndex || !m_reported;
        if (!changed && now - m_lastReport < kReportEvery)
            return;
        m_lastReport = now;
        const bool transferring = m_p.phase != Phase::Scanning && m_p.phase != Phase::Done;
        m_p.bytesPerSecond = transferring ? std::max(0.0, m_transfer.sample(now)) : 0.0;
        const double overall = m_overall.sample(now);
        const int64_t left = m_p.bytesTotal - m_p.bytesDone;
        m_p.secondsLeft = left <= 0                                   ? 0
                        : m_overall.isPrimed() && overall > 0 ? left / overall
                                                              : -1;
        emit();
    }

    const ModelInstallProgress& current() const { return m_p; }

private:
    void emit()
    {
        m_reported = true;
        m_lastPhase = m_p.phase;
        m_lastFile = m_p.file;
        m_lastIndex = m_p.fileIndex;
        if (m_sink)
            m_sink(m_p);
    }

    const std::function<void(const ModelInstallProgress&)>& m_sink;
    ModelInstallProgress m_p;
    int64_t m_budget = 0;
    int64_t m_used = 0;
    // The transfer under way, over a few seconds; the whole job, over
    // longer, for the time left.
    RateMeter m_transfer { 3.0 };
    RateMeter m_overall { 10.0 };
    Clock::time_point m_lastReport {};
    Phase m_lastPhase = Phase::Scanning;
    std::string m_lastFile;
    int m_lastIndex = 0;
    bool m_reported = false;
};

// ---------------------------------------------------------------------
// The source folder
// ---------------------------------------------------------------------

struct Candidate {
    std::string path;
    int64_t size = 0;
    bool sameVolume = false;
};

// The candidates for each manifest file, by its index: files in the source
// folder of the same name (case ignored, as Windows names are) and size,
// outside the target's models folder, which holds the very files being
// replaced. Those on the target's volume first, since they can be linked.
struct SourceIndex {
    std::vector<std::vector<Candidate>> byFile;
    bool cancelled = false;
};

// `targetVolumes`: for each manifest file, the volume it goes to.
SourceIndex indexFolder(const std::string& folder, const ModelManifest& manifest,
                        const std::string& modelsDir,
                        const std::vector<std::string>& targetVolumes,
                        const std::function<bool()>& cancelled,
                        const std::function<void()>& onStep = {})
{
    SourceIndex index;
    index.byFile.resize(manifest.files.size());

    std::map<std::string, std::vector<size_t>> wanted;
    for (size_t i = 0; i < manifest.files.size(); ++i)
        wanted[toLower(manifest.files[i].name)].push_back(i);

    // Mount points are folders, so a folder's files share its volume.
    std::map<std::string, std::string> volumes;
    const auto volumeOfFolder = [&](const std::string& dir) {
        const auto it = volumes.find(dir);
        if (it != volumes.end())
            return it->second;
        return volumes[dir] = volumeOf(dir);
    };

    const fs::path root = Paths::toFsPath(absolutePath(folder));
    std::error_code ec;
    fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec);
    const fs::recursive_directory_iterator end;
    for (; !ec && it != end; it.increment(ec)) {
        if (cancelled && cancelled()) {
            index.cancelled = true;
            break;
        }
        if (onStep)
            onStep();
        std::error_code entryError;
        if (!it->is_regular_file(entryError))
            continue;
        const auto match = wanted.find(toLower(Paths::fromFsPath(it->path().filename())));
        if (match == wanted.end())
            continue;
        const std::string path = Paths::fromFsPath(it->path());
        if (path.empty() || isInside(path, modelsDir))
            continue;
        const auto size = static_cast<int64_t>(it->file_size(entryError));
        if (entryError)
            continue;
        for (const size_t i : match->second) {
            if (manifest.files[i].size != size)
                continue;
            Candidate candidate { path, size, false };
            const std::string volume = volumeOfFolder(Paths::parentDir(path));
            candidate.sameVolume = !volume.empty() && volume == targetVolumes[i];
            index.byFile[i].push_back(std::move(candidate));
        }
    }
    for (auto& list : index.byFile)
        std::stable_partition(list.begin(), list.end(),
                              [](const Candidate& c) { return c.sameVolume; });
    return index;
}

// ---------------------------------------------------------------------
// The job
// ---------------------------------------------------------------------

enum class Action {
    // There, the right size, and trusted by the cache.
    Keep,
    // There and the right size: to be hashed.
    Check,
    // Missing or the wrong size: to be got.
    Fetch,
    // The wrong size, in the model folder, and not to be replaced without
    // the user's word: left as it is.
    Leave,
};

struct Plan {
    const ModelFile* file = nullptr;
    std::string key;
    std::string dest;
    std::string part;
    Action action = Action::Fetch;
    // The size of what is at `dest`, -1 for nothing.
    int64_t present = -1;
    // `dest` is in the model folder, the user's; and whether a file there
    // that is not this version's may be replaced (the user agreed to it).
    // Always true outside the model folder.
    bool inModelFolder = false;
    bool mayReplace = true;
    std::vector<Candidate> candidates;
    // The bytes the job will read or write for this file, as far as the
    // plan can tell: its share of the progress bar.
    int64_t weight = 0;
    // The bytes of disk it will take.
    int64_t needs = 0;
};

// Differs: a file of the model folder that is not this version's, left as
// it is for the user to decide on.
enum class Outcome { Kept, Linked, Copied, Downloaded, Failed, Differs, Cancelled };

struct Job {
    const ModelInstallOptions& options;
    const std::function<bool()>& cancelled;
    Tracker& tracker;
    VerifiedCache& cache;
};

bool isCancelled(const Job& job)
{
    return job.cancelled && job.cancelled();
}

// Hashes the file at `path` under `phase`, the progress counting each
// piece. The digest, or empty when it could not be read or was cancelled
// (`r` says which).
std::string hashFile(Job& job, const std::string& path, int64_t size, Phase phase, StreamResult* r)
{
    job.tracker.phase(phase, size);
    Sha256 hash;
    int64_t done = 0;
    *r = stream(path, kNoOutput, hash, -1, job.cancelled, [&](int64_t piece) {
        done += piece;
        job.tracker.setFileDone(done);
        job.tracker.consume(piece);
    });
    return r->ok ? hash.finishHex() : std::string();
}

// A candidate from disk: hard linked when the job links and it is on the
// target's volume, else copied while hashing -- either way to the .part,
// renamed over whatever is at the file's place only once its hash is one
// the manifest accepts (`digest` then says which).
Outcome fromCandidate(Job& job, const Plan& plan, const Candidate& candidate, std::string* digest)
{
    const ModelFile& file = *plan.file;
    job.tracker.ensure(file.size);

    if (job.options.link && candidate.sameVolume) {
        std::string linkError;
        // A link cannot be made over a file; what an earlier run left there
        // goes, as a copy would empty it.
        removeFile(plan.part);
        if (hardLink(plan.part, candidate.path, &linkError)) {
            StreamResult r;
            const std::string found = hashFile(job, plan.part, file.size, Phase::Linking, &r);
            if (r.cancelled) {
                removeFile(plan.part);
                return Outcome::Cancelled;
            }
            if (file.accepts(found)) {
                std::string why;
                if (!moveInto(plan.part, plan.dest, &why)) {
                    removeFile(plan.part);
                    logWarning(lcServer) << "model file" << plan.key << "could not be put in place:" << why;
                    return Outcome::Failed;
                }
                *digest = found;
                logInfo(lcServer) << "model file" << plan.key << "linked from"
                                  << loggablePath(candidate.path);
                return Outcome::Linked;
            }
            removeFile(plan.part);
            if (r.ok)
                logWarning(lcServer) << "model file" << plan.key << "skipped"
                                     << loggablePath(candidate.path) << "(sha256 differs)";
            else
                logWarning(lcServer) << "model file" << plan.key << "skipped"
                                     << loggablePath(candidate.path) << "(" + r.error + ")";
            return Outcome::Failed;
        }
        logWarning(lcServer) << "model file" << plan.key << "could not be hard linked ("
                                    + linkError + "); copying it";
        job.tracker.ensure(file.size);
    }

    job.tracker.phase(Phase::Copying, file.size);
    std::string createError;
    const OutputFile out = createOutput(plan.part, &createError);
    if (out == kNoOutput) {
        logWarning(lcServer) << "model file" << plan.key << "could not be copied:" << createError;
        return Outcome::Failed;
    }
    Sha256 hash;
    int64_t done = 0;
    const StreamResult r = stream(candidate.path, out, hash, -1, job.cancelled, [&](int64_t piece) {
        done += piece;
        job.tracker.setFileDone(done);
        job.tracker.consume(piece);
    });
    closeOutput(out);
    if (r.cancelled) {
        removeFile(plan.part);
        return Outcome::Cancelled;
    }
    const std::string found = r.ok ? hash.finishHex() : std::string();
    if (!file.accepts(found)) {
        removeFile(plan.part);
        logWarning(lcServer) << "model file" << plan.key << "skipped"
                             << loggablePath(candidate.path)
                             << (r.ok ? "(sha256 differs)" : "(" + r.error + ")");
        return Outcome::Failed;
    }
    std::string why;
    if (!moveInto(plan.part, plan.dest, &why)) {
        removeFile(plan.part);
        logWarning(lcServer) << "model file" << plan.key << "could not be put in place:" << why;
        return Outcome::Failed;
    }
    *digest = found;
    logInfo(lcServer) << "model file" << plan.key << "copied from" << loggablePath(candidate.path);
    return Outcome::Copied;
}

// Downloads the file into its .part, resuming what is there, hashing as
// the bytes arrive, and renames it over whatever is at the file's place
// once the hash is right (`digest` then says which it is).
Outcome download(Job& job, const Plan& plan, std::string* reason, std::string* digest)
{
    const ModelFile& file = *plan.file;
    const std::string url = file.url(job.options.baseUrl);
    if (url.empty()) {
        *reason = "models.json gives no place to download it from";
        return Outcome::Failed;
    }
    Sha256 hash;
    // The bytes of the .part that are in `hash`.
    int64_t have = 0;

    // What an earlier run left: hashed first, so the download carries on
    // from there instead of starting over. One longer than the file cannot
    // be the start of it.
    int64_t partSize = fileSize(plan.part);
    if (partSize > file.size) {
        removeFile(plan.part);
        partSize = -1;
    }
    if (partSize > 0) {
        job.tracker.ensure(file.size);
        job.tracker.phase(Phase::Checking, partSize);
        int64_t done = 0;
        const auto onPiece = [&](int64_t piece) {
            done += piece;
            job.tracker.setFileDone(done);
            job.tracker.consume(piece);
        };
        const StreamResult r =
            stream(plan.part, kNoOutput, hash, partSize, job.cancelled, onPiece);
        if (r.cancelled)
            return Outcome::Cancelled;
        if (r.ok) {
            have = partSize;
            logInfo(lcServer) << "model file" << plan.key << "resuming its download at" << have
                              << "of" << file.size << "bytes";
        } else {
            hash.reset();
            removeFile(plan.part);
        }
    }
    // The whole file there already (an earlier run stopped just before the
    // rename): only the rename is left, if it is right.
    if (have == file.size && fileSize(plan.part) == file.size) {
        const std::string found = hash.finishHex();
        if (file.accepts(found)) {
            std::string why;
            if (!moveInto(plan.part, plan.dest, &why)) {
                *reason = "it could not be put in place: " + why;
                return Outcome::Failed;
            }
            *digest = found;
            logInfo(lcServer) << "model file" << plan.key << "downloaded (by an earlier run)";
            return Outcome::Downloaded;
        }
        removeFile(plan.part);
        have = 0;
    }

    job.tracker.ensure(file.size - have);
    job.tracker.phase(Phase::Downloading, file.size, have);
    if (have == 0)
        logInfo(lcServer) << "model file" << plan.key << "downloading from" << url;

    int failures = 0;
    bool restartedAfter416 = false;
    while (true) {
        if (isCancelled(job))
            return Outcome::Cancelled;

        const int64_t before = have;
        // Set when the server sends something that cannot be this file:
        // the transfer is stopped rather than left to fill the disk.
        std::string wrong;
        Http::DownloadOptions o;
        o.offset = have;
        o.cancelled = [&] { return !wrong.empty() || isCancelled(job); };
        // Reaches a read that waits on a stalled connection, too.
        o.abort = job.options.abort;
        o.onData = [&](const char* data, size_t size) {
            hash.update(data, size);
            have += static_cast<int64_t>(size);
            job.tracker.setFileDone(have);
            job.tracker.consume(static_cast<int64_t>(size));
            if (have > file.size)
                wrong = "the server sent more than the file's " + std::to_string(file.size)
                      + " bytes";
        };
        o.onRestart = [&] {
            // The server sent the whole file to a range request: what was
            // hashed of the .part is being written again.
            hash.reset();
            have = 0;
            job.tracker.ensure(file.size);
            job.tracker.setFileDone(0);
        };
        o.onProgress = [&](int64_t, int64_t total) {
            if (total >= 0 && total != file.size && wrong.empty())
                wrong = format("the server's file has %lld bytes, models.json says %lld",
                               static_cast<long long>(total), static_cast<long long>(file.size));
        };
        const Http::DownloadResult r = Http::download(url, plan.part, o);

        if (!wrong.empty()) {
            removeFile(plan.part);
            *reason = wrong;
            return Outcome::Failed;
        }
        if (r.cancelled)
            return Outcome::Cancelled;
        if (r.ok && have == file.size) {
            const std::string found = hash.finishHex();
            if (!file.accepts(found)) {
                removeFile(plan.part);
                *reason = "the downloaded file is not the right one (its sha256 differs); "
                          "it was deleted";
                return Outcome::Failed;
            }
            std::string why;
            if (!moveInto(plan.part, plan.dest, &why)) {
                *reason = "it could not be put in place: " + why;
                return Outcome::Failed;
            }
            *digest = found;
            logInfo(lcServer) << "model file" << plan.key << "downloaded";
            return Outcome::Downloaded;
        }

        // Asked for bytes past the server's end: the .part is not the start
        // of this file after all. Once from the start, then no more.
        if (r.status == 416 && before > 0 && !restartedAfter416) {
            restartedAfter416 = true;
            removeFile(plan.part);
            hash.reset();
            have = 0;
            job.tracker.ensure(file.size);
            job.tracker.setFileDone(0);
            continue;
        }
        // A client error is an answer, not a hiccup: the file is not there
        // to be had. Timeouts and rate limits aside.
        if (r.status >= 400 && r.status < 500 && r.status != 408 && r.status != 429) {
            *reason = format("the download host answered %d", r.status);
            return Outcome::Failed;
        }

        const std::string error = r.ok ? std::string("the download ended early") : r.error;
        failures = have > before ? 0 : failures + 1;
        if (failures >= kMaxFailedAttempts) {
            *reason = "the download failed: " + error;
            return Outcome::Failed;
        }
        logWarning(lcServer) << "model file" << plan.key << "download broke off at" << have << "of"
                             << file.size << "bytes (" + error + "); resuming";
        // A connection that delivered something is tried again at once; one
        // that did not is given a little longer each time.
        if (pause(failures == 0 ? 250 : std::min(1000 * failures, 5000), job.cancelled))
            return Outcome::Cancelled;
    }
}

// One file, start to finish. `reason` says why when it fails; `digest`,
// which of the versions the manifest accepts is in place, once one is
// hashed there.
Outcome installFile(Job& job, const Plan& plan, std::string* reason, std::string* digest)
{
    const ModelFile& file = *plan.file;
    const std::string leftAsItIs =
        "left as it is: it is in the model folder, and is replaced only when the user agrees";

    if (plan.action == Action::Keep) {
        job.tracker.phase(Phase::Checking, 0);
        logInfo(lcServer) << "model file" << plan.key << "kept (checked before)";
        return Outcome::Kept;
    }
    if (plan.action == Action::Leave) {
        job.tracker.phase(Phase::Checking, 0);
        logWarning(lcServer) << "model file" << plan.key
                             << format("differs (%lld bytes, this version's file has %lld);",
                                       static_cast<long long>(plan.present),
                                       static_cast<long long>(file.size))
                             << leftAsItIs;
        return Outcome::Differs;
    }

    if (!Paths::makePath(Paths::parentDir(plan.dest))) {
        *reason = "its folder could not be created";
        return Outcome::Failed;
    }

    if (plan.action == Action::Check) {
        StreamResult r;
        const std::string found = hashFile(job, plan.dest, file.size, Phase::Checking, &r);
        if (r.cancelled)
            return Outcome::Cancelled;
        if (file.accepts(found)) {
            *digest = found;
            logInfo(lcServer) << "model file" << plan.key
                              << (found == file.sha256 ? "checked and kept"
                                                       : "checked and kept (another version the manifest "
                                                         "accepts)");
            return Outcome::Kept;
        }
        // A file that could not be read is no file of this version
        // either; the user's stays all the same.
        if (!plan.mayReplace) {
            logWarning(lcServer) << "model file" << plan.key
                                 << (r.ok ? "differs (sha256 is none of this version's);"
                                          : "could not be checked (" + r.error + ");")
                                 << leftAsItIs;
            return Outcome::Differs;
        }
        logInfo(lcServer) << "model file" << plan.key << "replacing it"
                          << (r.ok ? "(sha256 differs from this version's file)"
                                   : "(" + r.error + ")");
    } else if (plan.present >= 0) {
        logInfo(lcServer) << "model file" << plan.key
                          << format("replacing it (%lld bytes, this version's file has %lld)",
                                    static_cast<long long>(plan.present),
                                    static_cast<long long>(file.size));
    }

    // Nothing is deleted first: the new file comes to the .part and is
    // renamed over the old one once checked, so a download that fails or
    // is cancelled leaves the old one as it was. The cache's word on it
    // goes: it vouched for none of this (or the file would be kept).
    job.cache.remove(plan.key);

    for (const Candidate& candidate : plan.candidates) {
        const Outcome outcome = fromCandidate(job, plan, candidate, digest);
        if (outcome != Outcome::Failed)
            return outcome;
    }

    if (file.bundled) {
        *reason = job.options.sourceFolder.empty()
                      ? "it is not in the package's models folder"
                      : "it is not in the package's models folder, nor in the folder given";
        return Outcome::Failed;
    }
    if (!job.options.sourceFolder.empty())
        logInfo(lcServer) << "model file" << plan.key
                          << (plan.candidates.empty() ? "not in the folder given;"
                                                      : "no good copy in the folder given;")
                          << "downloading it";
    return download(job, plan, reason, digest);
}

std::string failureMessage(const std::vector<std::pair<std::string, std::string>>& failures,
                           int fileCount)
{
    const auto& [key, reason] = failures.front();
    const std::string retry =
        " Finished files are kept and downloads resume, so trying again carries on from here.";
    if (failures.size() == 1)
        return "The model file " + key + " could not be installed: " + reason + "." + retry;
    return format("%d of %d model files could not be installed; the first, %s: %s.",
                  static_cast<int>(failures.size()), fileCount, key.c_str(), reason.c_str())
         + retry;
}

// The files of the model folder `folder` left as they were (their keys):
// which, where, and that only the user's word replaces them.
std::string differingMessage(const std::vector<std::string>& keys, const std::string& folder)
{
    const auto nameOf = [](const std::string& key) {
        const size_t slash = key.find_last_of('/');
        return slash == std::string::npos ? key : key.substr(slash + 1);
    };
    const std::string where = Paths::toNative(folder);
    const std::string rule = "a file in your model folder is replaced only when you agree to it.";
    if (keys.size() == 1)
        return nameOf(keys.front()) + " in " + where
             + " is not the version of that file this server needs (its contents differ). It was left as "
               "it is: "
             + rule;
    return format("%d files in %s are not the versions this server needs (their contents differ), the "
                  "first %s. They were left as they are: ",
                  static_cast<int>(keys.size()), where.c_str(), nameOf(keys.front()).c_str())
         + rule;
}

// Removes from the manifest's folders every *.safetensors (and .part of
// one) the manifest does not name: the server loads every .safetensors in
// a folder, and an older version's file would be loaded with the new ones.
// Not from a model folder, which is the user's: a job there is refused
// before it begins where such a file is (foreignWeights()).
void removeStaleFiles(const ModelInstallOptions& options, const ModelFolder& place)
{
    std::set<std::string> known;
    std::set<std::string> dirs;
    for (const ModelFile& file : options.manifest.files) {
        known.insert(toLower(file.key()));
        dirs.insert(file.dir);
    }
    for (const std::string& dir : dirs) {
        if (place.isSet() && sameName(dir, place.dir))
            continue;
        std::error_code ec;
        const std::string folder = options.layout.modelsDir() + "/" + dir;
        for (fs::directory_iterator it(Paths::toFsPath(folder), ec), end; !ec && it != end;
             it.increment(ec)) {
            std::error_code entryError;
            if (!it->is_regular_file(entryError))
                continue;
            const std::string name = Paths::fromFsPath(it->path().filename());
            const std::string lower = toLower(name);
            const bool weights = isWeightsName(lower);
            const bool part = isWeightsPartName(lower);
            if (!weights && !part)
                continue;
            const std::string rel = toLower(dir) + "/" + lower;
            if (known.count(rel) || (part && known.count(rel.substr(0, rel.size() - 5))))
                continue;
            std::string why;
            if (removeFile(folder + "/" + name, &why))
                logInfo(lcServer) << "removed" << dir + "/" + name
                                  << "(not part of this version; the server would load it)";
            else
                logWarning(lcServer) << "could not remove" << dir + "/" + name << "(" + why + ")";
        }
    }
}

// The names a copy of the checkpoint in <models>\<dir> is made of, lower
// case: the ones the job was given, else the manifest's own for `dir`.
std::set<std::string> ownCopyNamesOf(const ModelInstallOptions& options, const std::string& dir)
{
    if (!options.ownCopyNames.empty())
        return lowerNames(options.ownCopyNames);
    std::set<std::string> names;
    for (const ModelFile& file : options.manifest.files)
        if (sameName(file.dir, dir))
            names.insert(toLower(file.name));
    return names;
}

// With the model folder's files all in place and checked: the copy of the
// checkpoint in the models folder goes, and its folder with it where
// nothing else is in it. Nothing is removed where that folder is the
// model folder under another name (a junction): those are the very files
// in use.
void removeOwnCopy(const ModelInstallOptions& options, const ModelFolder& place)
{
    const std::string folder = options.layout.modelsDir() + "/" + place.dir;
    if (!isDirectory(folder))
        return;
    if (sameDirectory(folder, place.folder)) {
        logInfo(lcServer) << "model files: models/" + place.dir
                          << "is the model folder itself; nothing is removed there";
        return;
    }
    const std::set<std::string> names = ownCopyNamesOf(options, place.dir);
    std::vector<std::string> doomed;
    std::error_code ec;
    for (fs::directory_iterator it(Paths::toFsPath(folder), ec), end; !ec && it != end;
         it.increment(ec)) {
        std::error_code entryError;
        if (!it->is_regular_file(entryError))
            continue;
        const std::string name = Paths::fromFsPath(it->path().filename());
        if (isOwnCopyFile(toLower(name), names))
            doomed.push_back(name);
    }
    int removed = 0;
    int64_t bytes = 0;
    for (const std::string& name : doomed) {
        const int64_t size = fileSize(folder + "/" + name);
        std::string why;
        if (removeFile(folder + "/" + name, &why)) {
            ++removed;
            bytes += std::max<int64_t>(size, 0);
        } else {
            logWarning(lcServer) << "could not remove" << place.dir + "/" + name
                                 << "(" + why + ")";
        }
    }
    // Only an empty folder goes; one that holds anything else stays.
#ifdef _WIN32
    RemoveDirectoryW(wide(folder).c_str());
#else
    ::rmdir(folder.c_str());
#endif
    if (removed > 0)
        logInfo(lcServer) << "model files: removed the copy in models/" + place.dir
                          << "(" + std::to_string(removed) + " files, " + gigabytes(bytes)
                                 + "): the model folder's files are the ones in use";
}

std::string foreignMessage(const std::string& folder, const std::string& name)
{
    return "The folder " + Paths::toNative(folder) + " also holds " + name
         + ", which is not one of this checkpoint's files: the server would load it with the "
           "model. Choose a folder that holds only this checkpoint's files.";
}

} // namespace

// ---------------------------------------------------------------------
// ModelFolder
// ---------------------------------------------------------------------

std::string ModelFolder::folderOf(const ServerLayout& layout, const std::string& ofDir) const
{
    if (isSet() && sameName(ofDir, dir))
        return folder;
    return layout.modelsDir() + "/" + ofDir;
}

std::string ModelFolder::pathOf(const ServerLayout& layout, const ModelFile& file) const
{
    return folderOf(layout, file.dir) + "/" + file.name;
}

std::string ModelFolder::normalized(const std::string& path)
{
    const std::string text = trimmed(path);
    return text.empty() ? std::string() : absolutePath(text);
}

#ifdef _WIN32
bool ModelFolder::same(const std::string& a, const std::string& b)
{
    return toLower(normalized(a)) == toLower(normalized(b));
}
#else
// Linux names keep their case: /data/Models and /data/models are two.
bool ModelFolder::same(const std::string& a, const std::string& b)
{
    return normalized(a) == normalized(b);
}
#endif

// ---------------------------------------------------------------------
// ModelInstaller
// ---------------------------------------------------------------------

ModelInstaller::ModelInstaller(ModelInstallOptions options)
    : m_options(std::move(options))
{
}

ModelInstaller::~ModelInstaller()
{
    m_cancel = true;
    if (m_worker.joinable())
        m_worker.join();
}

void ModelInstaller::start()
{
    if (m_running)
        return;
    // A finished job's worker has posted its result and is all but gone.
    if (m_worker.joinable())
        m_worker.join();
    m_cancel = false;
    m_running = true;
    m_options.abort = &m_cancel;
    m_worker = std::thread([this] {
        ModelInstallResult result = run(
            m_options,
            [this](const ModelInstallProgress& p) { postSelf([this, p] { progress.emit(p); }); },
            [this] { return m_cancel.load(); });
        postSelf([this, result = std::move(result)] {
            m_running = false;
            finished.emit(result);
        });
    });
}

void ModelInstaller::cancel()
{
    m_cancel = true;
}

bool ModelInstaller::isRunning() const
{
    return m_running;
}

ModelInstallResult ModelInstaller::run(
    const ModelInstallOptions& options,
    const std::function<void(const ModelInstallProgress&)>& onProgress,
    const std::function<bool()>& cancelled)
{
    ModelInstallResult result;
    const std::vector<ModelFile>& files = options.manifest.files;
    const int fileCount = static_cast<int>(files.size());
    Tracker tracker(onProgress, fileCount);
    tracker.report();

    const auto stop = [&](std::string error) {
        result.error = std::move(error);
        logWarning(lcServer) << "model files:" << loggablePath(result.error);
        tracker.finish();
        return result;
    };
    const auto stopCancelled = [&] {
        result.cancelled = true;
        result.error = "The installation of the model files was cancelled.";
        logInfo(lcServer) << "model files: cancelled";
        tracker.finish();
        return result;
    };

    if (files.empty())
        return stop("There are no model files to install.");
    const std::string modelsDir = options.layout.modelsDir();
    if (!Paths::makePath(modelsDir))
        return stop("The folder for the model files could not be created: "
                    + Paths::toNative(modelsDir) + ".");

    // The checkpoint's files in a folder of the user's own, where the job
    // names one. Refused before anything is touched where that folder
    // holds weights that are not this checkpoint's: the server would load
    // them, and they are not this job's to delete.
    const ModelFolder place = effectiveFolder(options.layout, options.manifest,
                                              options.modelFolder);
    if (place.isSet()) {
        if (!Paths::makePath(place.folder))
            return stop("The folder " + Paths::toNative(place.folder)
                        + " could not be created.");
        const std::string foreign = foreignWeights(place.folder, options.manifest, place.dir);
        if (!foreign.empty())
            return stop(foreignMessage(place.folder, foreign));
        logInfo(lcServer) << "model files:" << place.dir << "in the model folder"
                          << loggablePath(place.folder);
    }

    // The volume each file goes to: what can be hard linked there.
    std::map<std::string, std::string> volumeOfTarget;
    std::vector<std::string> targetVolumes(files.size());
    for (size_t i = 0; i < files.size(); ++i) {
        const std::string folder = place.folderOf(options.layout, files[i].dir);
        const auto known = volumeOfTarget.find(folder);
        if (known == volumeOfTarget.end())
            targetVolumes[i] = volumeOfTarget[folder] = volumeOf(folder);
        else
            targetVolumes[i] = known->second;
    }

    VerifiedCache cache;
    if (!cache.load(options.layout.verifiedCacheFile()))
        logWarning(lcServer) << "model files: the cache of checked files could not be read;"
                             << "checking them all";

    // The candidates on disk, before anything is decided.
    SourceIndex index;
    index.byFile.resize(files.size());
    if (!options.sourceFolder.empty()) {
        if (!isDirectory(options.sourceFolder))
            return stop("The folder " + Paths::toNative(options.sourceFolder)
                        + " could not be found.");
        logInfo(lcServer) << "model files: looking for them under"
                          << loggablePath(options.sourceFolder);
        index = indexFolder(options.sourceFolder, options.manifest, modelsDir, targetVolumes,
                            cancelled, [&] { tracker.report(); });
        if (index.cancelled)
            return stopCancelled();
    }

    // The plan: what each file needs, from sizes and the cache alone.
    // What each volume has to take at most on the way: the models folder's
    // and the model folder's may be two. A file being replaced gives its
    // room back only once its replacement is renamed over it, so what is
    // needed is the most there is at one time, file by file in order.
    struct Room {
        // An existing folder on the volume, to ask it for its free space.
        std::string probe;
        int64_t running = 0;
        int64_t peak = 0;
        bool modelFolder = false;
    };
    std::map<std::string, Room> rooms;
    // The files of the model folder the user agreed to have replaced.
    std::set<std::string> agreed;
    for (const std::string& key : options.replaceInModelFolder)
        agreed.insert(toLower(key));

    std::vector<Plan> plans(files.size());
    for (size_t i = 0; i < files.size(); ++i) {
        const ModelFile& file = files[i];
        const bool inModelFolder = place.isSet() && sameName(file.dir, place.dir);
        Plan& plan = plans[i];
        plan.file = &file;
        plan.key = file.key();
        plan.dest = place.pathOf(options.layout, file);
        plan.part = plan.dest + ".part";
        plan.present = fileSize(plan.dest);
        plan.inModelFolder = inModelFolder;
        plan.mayReplace = !inModelFolder || agreed.count(toLower(plan.key)) > 0;
        Room& room = rooms[targetVolumes[i]];
        if (room.probe.empty() || inModelFolder)
            room.probe = inModelFolder ? place.folder : modelsDir;
        room.modelFolder = room.modelFolder || inModelFolder;

        if (plan.present == file.size) {
            const bool trusted = cache.isVerified(plan.key, plan.dest, file.digests());
            plan.action = trusted && !options.verifyAll ? Action::Keep : Action::Check;
            plan.weight = plan.action == Action::Check ? file.size : 0;
        } else if (plan.present >= 0 && !plan.mayReplace) {
            // The user's file, of another size: theirs to replace.
            plan.action = Action::Leave;
        } else {
            plan.action = Action::Fetch;
        }

        const auto onTargetVolume = [&](const std::string& path) {
            const std::string volume = volumeOf(path);
            return !volume.empty() && volume == targetVolumes[i];
        };
        if (file.bundled && !options.bundleFolder.empty()) {
            const std::string bundled =
                absolutePath(options.bundleFolder) + "/" + file.dir + "/" + file.name;
            if (fileSize(bundled) == file.size && !isInside(bundled, modelsDir)
                && !sameName(bundled, plan.dest))
                plan.candidates.push_back({ bundled, file.size, onTargetVolume(bundled) });
        }
        // The file itself, found where the source folder holds the model
        // folder, is no candidate for its own place.
        for (const Candidate& candidate : index.byFile[i])
            if (!sameName(candidate.path, plan.dest))
                plan.candidates.push_back(candidate);
        if (inModelFolder) {
            // The copy in the models folder: there already, so nothing it
            // has is downloaded again. Those that can be linked go first.
            const std::string own = modelsDir + "/" + file.dir + "/" + file.name;
            if (fileSize(own) == file.size)
                plan.candidates.push_back({ own, file.size, onTargetVolume(own) });
            std::stable_partition(plan.candidates.begin(), plan.candidates.end(),
                                  [](const Candidate& c) { return c.sameVolume; });
        }

        if (plan.action != Action::Fetch)
            continue;
        plan.weight = file.size;
        if (!plan.candidates.empty()) {
            const bool links = options.link && plan.candidates.front().sameVolume;
            plan.needs = links ? 0 : file.size;
        } else if (!file.bundled) {
            const int64_t part = fileSize(plan.part);
            plan.needs = part > 0 && part <= file.size ? file.size - part : file.size;
        } else {
            plan.weight = 0;
        }
        room.running += plan.needs;
        room.peak = std::max(room.peak, room.running);
        // The file there goes once this one is renamed over it.
        if (plan.present > 0)
            room.running -= plan.present;
    }

    // Enough room for what is still to come, before any of it comes.
    for (const auto& [volume, room] : rooms) {
        uint64_t available = 0;
        if (room.peak <= 0 || !freeBytes(room.probe, &available))
            continue;
        const int64_t free = static_cast<int64_t>(
            std::min<uint64_t>(available,
                               static_cast<uint64_t>(std::numeric_limits<int64_t>::max())));
        if (room.peak <= free)
            continue;
        for (const Plan& plan : plans)
            if (plan.action == Action::Fetch)
                result.failed.push_back(plan.key);
        const std::string root = volumeRoot(room.probe);
        const std::string drive = Paths::toNative(root.empty() ? room.probe : root);
        return stop("There is not enough free space on " + drive
                    + " for the model files: they need " + gigabytes(room.peak)
                    + " more, and " + gigabytes(free) + " are free. Free some space, or "
                    + (room.modelFolder ? "choose a folder on another drive."
                                        : "install to another drive."));
    }

    for (const Plan& plan : plans)
        tracker.addToTotal(plan.weight);

    Job job { options, cancelled, tracker, cache };
    std::vector<std::pair<std::string, std::string>> failures;
    bool wasCancelled = false;
    size_t next = 0;
    for (; next < plans.size(); ++next) {
        const Plan& plan = plans[next];
        if (isCancelled(job)) {
            wasCancelled = true;
            break;
        }
        tracker.beginFile(static_cast<int>(next) + 1, plan.key, plan.weight);
        std::string reason;
        std::string digest;
        const Outcome outcome = installFile(job, plan, &reason, &digest);
        tracker.endFile();

        switch (outcome) {
        case Outcome::Kept: ++result.kept; break;
        case Outcome::Linked: ++result.linked; break;
        case Outcome::Copied: ++result.copied; break;
        case Outcome::Downloaded: ++result.downloaded; break;
        case Outcome::Failed:
            logCritical(lcServer) << "model file" << plan.key << "failed:" << reason;
            failures.emplace_back(plan.key, reason);
            result.failed.push_back(plan.key);
            break;
        case Outcome::Differs:
            result.differing.push_back(plan.key);
            result.failed.push_back(plan.key);
            break;
        case Outcome::Cancelled: wasCancelled = true; break;
        }
        if (wasCancelled)
            break;

        if (outcome != Outcome::Failed && outcome != Outcome::Differs) {
            // A download's leftover is no use once the file is right.
            removeFile(plan.part);
            // The version found, which may be another the manifest accepts.
            if (plan.action != Action::Keep
                && !cache.markVerified(plan.key, plan.dest, digest.empty() ? plan.file->sha256 : digest))
                logWarning(lcServer) << "model file" << plan.key
                                     << "could not be recorded as checked";
        }
        // After every file, so a run cut short keeps what it learned.
        if (plan.action != Action::Keep || outcome != Outcome::Kept) {
            std::string error;
            if (!cache.save(options.layout.verifiedCacheFile(), &error))
                logWarning(lcServer)
                    << "model files: the cache of checked files could not be saved:" << error;
        }
    }

    if (wasCancelled) {
        for (size_t i = next; i < plans.size(); ++i)
            if (plans[i].action != Action::Keep)
                result.failed.push_back(plans[i].key);
        return stopCancelled();
    }

    if (!failures.empty() || !result.differing.empty()) {
        std::string message = failures.empty() ? std::string() : failureMessage(failures, fileCount);
        if (!result.differing.empty())
            message += (message.empty() ? "" : " ") + differingMessage(result.differing, place.folder);
        return stop(message);
    }

    // Only once every file is in place: after a switch of checkpoint the
    // other one's shards go here, and a run that failed part way keeps
    // them -- and the cache's word on them -- for a switch back. With a
    // model folder, the copy in the models folder goes here as well, and
    // not a moment before: until now it was the one whole checkpoint.
    removeStaleFiles(options, place);
    if (place.isSet())
        removeOwnCopy(options, place);
    std::vector<std::string> known;
    for (const ModelFile& file : files)
        known.push_back(file.key());
    known.insert(known.end(), options.leftOut.begin(), options.leftOut.end());
    cache.prune(known);
    std::string error;
    if (!cache.save(options.layout.verifiedCacheFile(), &error))
        logWarning(lcServer) << "model files: the cache of checked files could not be saved:"
                             << error;

    result.ok = true;
    logInfo(lcServer) << "model files: done;" << result.kept << "kept," << result.linked
                      << "linked," << result.copied << "copied," << result.downloaded
                      << "downloaded";
    tracker.finish();
    return result;
}

ModelInstaller::Status ModelInstaller::inspect(const ServerLayout& layout,
                                               const ModelManifest& manifest,
                                               const ModelFolder& modelFolder)
{
    Status status;
    VerifiedCache cache;
    cache.load(layout.verifiedCacheFile());
    const ModelFolder place = effectiveFolder(layout, manifest, modelFolder);
    for (const ModelFile& file : manifest.files) {
        ++status.files;
        status.bytesTotal += file.size;
        const std::string dest = place.pathOf(layout, file);
        if (fileSize(dest) != file.size) {
            // As planDownloads() resumes it: a .part no longer than the file.
            const int64_t part = fileSize(dest + ".part");
            if (part > 0 && part <= file.size)
                status.bytesPartial += part;
            continue;
        }
        ++status.present;
        status.bytesPresent += file.size;
        if (cache.isVerified(file.key(), dest, file.digests())) {
            ++status.trusted;
            status.bytesTrusted += file.size;
        }
    }
    return status;
}

std::string ModelInstaller::checkpointInPlace(const ServerLayout& layout,
                                              const ModelManifest& manifest,
                                              const std::string& modelFolder)
{
    if (!manifest.checkpoints)
        return {};
    ModelFolder place;
    if (!trimmed(modelFolder).empty()) {
        place.dir = manifest.checkpoints->dir;
        place.folder = ModelFolder::normalized(modelFolder);
    }
    for (const ModelCheckpoint& choice : manifest.checkpoints->choices) {
        const bool all = std::all_of(choice.files.begin(), choice.files.end(),
                                     [&](const ModelFile& file) {
                                         return fileSize(place.pathOf(layout, file)) == file.size;
                                     });
        if (all)
            return choice.id;
    }
    return {};
}

std::string ModelInstaller::preferredCheckpoint(const ServerLayout& layout,
                                                const ModelManifest& manifest,
                                                const std::string& modelFolder)
{
    if (!manifest.checkpoints)
        return {};
    const std::string there = checkpointInPlace(layout, manifest, modelFolder);
    return there.empty() ? manifest.checkpoints->defaultId : there;
}

std::string ModelInstaller::foreignWeights(const std::string& folder,
                                           const ModelManifest& manifest, const std::string& dir)
{
    std::set<std::string> known;
    for (const ModelFile& file : manifest.files)
        if (sameName(file.dir, dir))
            known.insert(toLower(file.name));
    // The first by name, so the same folder gives the same answer.
    std::string foreign;
    std::error_code ec;
    for (fs::directory_iterator it(Paths::toFsPath(folder), ec), end; !ec && it != end;
         it.increment(ec)) {
        std::error_code entryError;
        if (!it->is_regular_file(entryError))
            continue;
        const std::string name = Paths::fromFsPath(it->path().filename());
        const std::string lower = toLower(name);
        if (!isWeightsName(lower) || known.count(lower))
            continue;
        if (foreign.empty() || lower < toLower(foreign))
            foreign = name;
    }
    return foreign;
}

int64_t ModelInstaller::ownCopyBytes(const ServerLayout& layout, const std::string& dir,
                                     const std::vector<std::string>& names)
{
    const std::set<std::string> lower = lowerNames(names);
    int64_t bytes = 0;
    std::error_code ec;
    for (fs::directory_iterator it(Paths::toFsPath(layout.modelsDir() + "/" + dir), ec), end;
         !ec && it != end; it.increment(ec)) {
        std::error_code entryError;
        if (!it->is_regular_file(entryError))
            continue;
        if (!isOwnCopyFile(toLower(Paths::fromFsPath(it->path().filename())), lower))
            continue;
        const auto size = it->file_size(entryError);
        if (!entryError)
            bytes += static_cast<int64_t>(size);
    }
    return bytes;
}

ModelInstaller::SourceScan ModelInstaller::scanSource(const std::string& folder,
                                                      const ModelManifest& manifest,
                                                      const ServerLayout& layout,
                                                      const std::function<bool()>& cancelled,
                                                      const std::string& modelDir)
{
    SourceScan scan;
    scan.files = static_cast<int>(manifest.files.size());
    SourceIndex index;
    if (isDirectory(folder))
        index = indexFolder(folder, manifest, layout.modelsDir(),
                            std::vector<std::string>(manifest.files.size(),
                                                     volumeOf(layout.modelsDir())),
                            cancelled);
    else
        index.byFile.resize(manifest.files.size());
    for (size_t i = 0; i < manifest.files.size(); ++i) {
        const ModelFile& file = manifest.files[i];
        const std::vector<Candidate>& candidates = index.byFile[i];
        const bool inPlace =
            fileSize(layout.modelsDir() + "/" + file.dir + "/" + file.name) == file.size;
        if (inPlace)
            ++scan.inPlace;
        if (candidates.empty()) {
            scan.missing.push_back(file.key());
            continue;
        }
        ++scan.found;
        scan.bytes += file.size;
        if (candidates.front().sameVolume)
            ++scan.sameVolume;
        if (!inPlace) {
            ++scan.toTake;
            scan.bytesToTake += file.size;
        }
    }

    if (modelDir.empty())
        return scan;
    // The model folder: of the folders that hold files of `modelDir`, the
    // one with the most of them; of several with as many, the nearest to
    // the folder chosen.
    struct Holder {
        std::string folder;
        int found = 0;
        int64_t bytes = 0;
    };
    std::map<std::string, Holder> holders;
    for (size_t i = 0; i < manifest.files.size(); ++i) {
        const ModelFile& file = manifest.files[i];
        if (!sameName(file.dir, modelDir))
            continue;
        ++scan.modelFiles;
        std::set<std::string> counted;
        for (const Candidate& candidate : index.byFile[i]) {
            const std::string parent = Paths::parentDir(candidate.path);
            if (!counted.insert(toLower(parent)).second)
                continue;
            Holder& holder = holders[toLower(parent)];
            holder.folder = parent;
            ++holder.found;
            holder.bytes += file.size;
        }
    }
    const Holder* best = nullptr;
    for (const auto& [key, holder] : holders) {
        if (!best || holder.found > best->found
            || (holder.found == best->found && holder.folder.size() < best->folder.size()))
            best = &holder;
    }
    if (best) {
        scan.modelFolder = absolutePath(best->folder);
        scan.modelFound = best->found;
        scan.modelBytes = best->bytes;
        scan.foreign = foreignWeights(scan.modelFolder, manifest, modelDir);
    }
    return scan;
}

} // namespace nibbler
