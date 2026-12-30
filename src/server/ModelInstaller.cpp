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

std::string gigabytes(int64_t bytes)
{
    return format("%.1f GB", static_cast<double>(bytes) / (1024.0 * 1024.0 * 1024.0));
}

// What a read through stream() came to.
struct StreamResult {
    bool ok = false;
    bool cancelled = false;
    std::string error;
    int64_t bytes = 0;
};

// Reads `from` from its start -- `limit` bytes of it, or all with -1 --
// into `hash`. `onPiece` hears the size of each piece once it is through.
#ifdef _WIN32
StreamResult stream(const std::string& from, Sha256& hash, int64_t limit,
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
StreamResult stream(const std::string& from, Sha256& hash, int64_t limit,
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
// than planned (a file that turned out wrong, a server that ignored a
// range) grows the budget and the total with it, and what it did not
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
// The job
// ---------------------------------------------------------------------

enum class Action {
    // There, the right size, and trusted by the cache.
    Keep,
    // There and the right size: to be hashed.
    Check,
    // Missing or the wrong size: to be got.
    Fetch,
    // The wrong size, in the user's folder: left as it is.
    Leave,
};

struct Plan {
    const ModelFile* file = nullptr;
    std::string dest;
    std::string part;
    Action action = Action::Fetch;
    // The size of what is at `dest`, -1 for nothing.
    int64_t present = -1;
    // Whether a file there that is not the right one may be replaced.
    bool mayReplace = true;
    // The bytes the job will read or write for this file, as far as the
    // plan can tell: its share of the progress bar.
    int64_t weight = 0;
};

// Differs: a file of the user's that is not the one needed, left as it is
// for the user to decide on.
enum class Outcome { Kept, Downloaded, Failed, Differs, Cancelled };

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

// Hashes the file at `path`, the progress counting each piece. The digest, or empty when it could not be read or was cancelled
// (`r` says which).
std::string hashFile(Job& job, const std::string& path, int64_t size, StreamResult* r)
{
    job.tracker.phase(Phase::Checking, size);
    Sha256 hash;
    int64_t done = 0;
    *r = stream(path, hash, -1, job.cancelled, [&](int64_t piece) {
        done += piece;
        job.tracker.setFileDone(done);
        job.tracker.consume(piece);
    });
    return r->ok ? hash.finishHex() : std::string();
}

// Downloads the file into its .part, resuming what is there, hashing as
// the bytes arrive, and renames it over whatever is at the file's place
// once the hash is right (`digest` then says which it is).
Outcome download(Job& job, const Plan& plan, std::string* reason, std::string* digest)
{
    const ModelFile& file = *plan.file;
    const std::string url = file.url(job.options.baseUrl);
    if (url.empty()) {
        *reason = "it is not said where to download it from";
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
            stream(plan.part, hash, partSize, job.cancelled, onPiece);
        if (r.cancelled)
            return Outcome::Cancelled;
        if (r.ok) {
            have = partSize;
            logInfo(lcServer) << "model file" << file.name << "resuming its download at" << have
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
            logInfo(lcServer) << "model file" << file.name << "downloaded (by an earlier run)";
            return Outcome::Downloaded;
        }
        removeFile(plan.part);
        have = 0;
    }

    job.tracker.ensure(file.size - have);
    job.tracker.phase(Phase::Downloading, file.size, have);
    if (have == 0)
        logInfo(lcServer) << "model file" << file.name << "downloading from" << url;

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
                wrong = format("the host's file has %lld bytes, %lld were expected",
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
            logInfo(lcServer) << "model file" << file.name << "downloaded";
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
        logWarning(lcServer) << "model file" << file.name << "download broke off at" << have << "of"
                             << file.size << "bytes (" + error + "); resuming";
        // A connection that delivered something is tried again at once; one
        // that did not is given a little longer each time.
        if (pause(failures == 0 ? 250 : std::min(1000 * failures, 5000), job.cancelled))
            return Outcome::Cancelled;
    }
}

// One file, start to finish. `reason` says why when it fails; `digest`,
// which of the versions that do is in place, once one is hashed there.
Outcome installFile(Job& job, const Plan& plan, std::string* reason, std::string* digest)
{
    const ModelFile& file = *plan.file;
    if (plan.action == Action::Keep) {
        job.tracker.phase(Phase::Checking, 0);
        return Outcome::Kept;
    }
    if (plan.action == Action::Leave) {
        job.tracker.phase(Phase::Checking, 0);
        logWarning(lcServer) << "model file" << loggablePath(plan.dest) << "differs in size; left as it is";
        return Outcome::Differs;
    }
    if (!Paths::makePath(Paths::parentDir(plan.dest))) {
        *reason = "its folder could not be created";
        return Outcome::Failed;
    }
    if (plan.action == Action::Check) {
        StreamResult r;
        const std::string found = hashFile(job, plan.dest, file.size, &r);
        if (r.cancelled)
            return Outcome::Cancelled;
        if (file.accepts(found)) {
            *digest = found;
            logInfo(lcServer) << "model file" << file.name << "checked and kept";
            return Outcome::Kept;
        }
        if (!plan.mayReplace) {
            logWarning(lcServer) << "model file" << loggablePath(plan.dest)
                                 << (r.ok ? "differs (its sha256);" : "could not be checked (" + r.error + ");")
                                 << "left as it is";
            return Outcome::Differs;
        }
        logInfo(lcServer) << "model file" << file.name << "is not the right one; replacing it";
    }
    // Nothing is deleted first: the new file is renamed over the old one
    // once checked. The cache's word on it goes.
    job.cache.remove(plan.dest);
    return download(job, plan, reason, digest);
}

std::string failureMessage(const std::vector<std::pair<std::string, std::string>>& failures, int fileCount)
{
    const auto& [name, reason] = failures.front();
    const std::string what = failures.size() == 1
        ? "The file " + name + " could not be installed: " + reason + "."
        : format("%d of %d files could not be installed; the first, %s: %s.", static_cast<int>(failures.size()),
                 fileCount, name.c_str(), reason.c_str());
    return what + " Finished files are kept and downloads resume, so trying again carries on from here.";
}

std::string differingMessage(const std::vector<std::string>& paths)
{
    const std::string first = Paths::toNative(paths.front());
    return paths.size() == 1
        ? first + " is not the file this model needs (its contents differ). It was left as it is."
        : format("%d files are not the ones this model needs (their contents differ), the first %s. They were "
                 "left as they are.",
                 static_cast<int>(paths.size()), first.c_str());
}

} // namespace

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
            m_options, [this](const ModelInstallProgress& p) { postSelf([this, p] { progress.emit(p); }); },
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

ModelInstallResult ModelInstaller::run(const ModelInstallOptions& options,
                                       const std::function<void(const ModelInstallProgress&)>& onProgress,
                                       const std::function<bool()>& cancelled)
{
    ModelInstallResult result;
    int fileCount = 0;
    for (const ModelPlace& place : options.places)
        fileCount += static_cast<int>(place.files.size());
    Tracker tracker(onProgress, fileCount);
    tracker.report();

    const auto stop = [&](std::string error) {
        result.error = std::move(error);
        logWarning(lcServer) << "model files:" << loggablePath(result.error);
        tracker.finish();
        return result;
    };

    VerifiedCache cache;
    if (!cache.load(options.cacheFile))
        logWarning(lcServer) << "model files: the cache of checked files could not be read; checking them all";
    const auto saveCache = [&] {
        std::string error;
        if (!Paths::makePath(Paths::parentDir(options.cacheFile)) || !cache.save(options.cacheFile, &error))
            logWarning(lcServer) << "model files: the cache of checked files could not be saved:" << error;
    };

    // The plan: what each file needs, from sizes and the cache alone; and
    // the most each volume has to take on the way. A file being replaced
    // gives its room back only once its replacement is renamed over it.
    struct Room {
        std::string probe;
        int64_t running = 0;
        int64_t peak = 0;
    };
    std::map<std::string, Room> rooms;
    std::vector<Plan> plans;
    for (const ModelPlace& place : options.places) {
        const std::string folder = ServerLayout::normalized(place.folder);
        if (!Paths::makePath(folder))
            return stop("The folder " + Paths::toNative(folder) + " could not be created.");
        Room& room = rooms[volumeOf(folder)];
        room.probe = folder;
        for (const ModelFile& file : place.files) {
            Plan plan;
            plan.file = &file;
            plan.dest = folder + "/" + file.name;
            plan.part = plan.dest + ".part";
            plan.present = fileSize(plan.dest);
            plan.mayReplace = !place.usersFolder || place.mayReplace;
            if (plan.present == file.size) {
                const bool trusted = cache.isVerified(plan.dest, plan.dest, file.digests());
                plan.action = trusted && !options.verifyAll ? Action::Keep : Action::Check;
                plan.weight = plan.action == Action::Check ? file.size : 0;
            } else if (plan.present >= 0 && !plan.mayReplace) {
                plan.action = Action::Leave;
            } else {
                plan.weight = file.size;
                const int64_t part = fileSize(plan.part);
                room.running += part > 0 && part <= file.size ? file.size - part : file.size;
                room.peak = std::max(room.peak, room.running);
                room.running -= std::max<int64_t>(plan.present, 0);
            }
            plans.push_back(std::move(plan));
        }
    }

    // Enough room for what is still to come, before any of it comes.
    for (const auto& [volume, room] : rooms) {
        uint64_t available = 0;
        if (room.peak <= 0 || !freeBytes(room.probe, &available) || static_cast<uint64_t>(room.peak) <= available)
            continue;
        for (const Plan& plan : plans)
            if (plan.action == Action::Fetch)
                result.failed.push_back(plan.dest);
        const std::string root = volumeRoot(room.probe);
        return stop("There is not enough free space on " + Paths::toNative(root.empty() ? room.probe : root)
                    + ": the files need " + gigabytes(room.peak) + " more, and "
                    + gigabytes(static_cast<int64_t>(available)) + " are free.");
    }
    for (const Plan& plan : plans)
        tracker.addToTotal(plan.weight);

    Job job { options, cancelled, tracker, cache };
    std::vector<std::pair<std::string, std::string>> failures;
    size_t next = 0;
    for (; next < plans.size() && !isCancelled(job); ++next) {
        const Plan& plan = plans[next];
        tracker.beginFile(static_cast<int>(next) + 1, plan.file->name, plan.weight);
        std::string reason;
        std::string digest;
        const Outcome outcome = installFile(job, plan, &reason, &digest);
        tracker.endFile();
        if (outcome == Outcome::Cancelled)
            break;
        if (outcome == Outcome::Failed) {
            logWarning(lcServer) << "model file" << plan.file->name << "failed:" << reason;
            failures.emplace_back(plan.file->name, reason);
            result.failed.push_back(plan.dest);
        } else if (outcome == Outcome::Differs) {
            result.differing.push_back(plan.dest);
            result.failed.push_back(plan.dest);
        } else {
            ++(outcome == Outcome::Kept ? result.kept : result.downloaded);
            // A download's leftover is no use once the file is right.
            removeFile(plan.part);
            if (plan.action != Action::Keep) {
                if (!cache.markVerified(plan.dest, plan.dest, digest))
                    logWarning(lcServer) << "model file" << plan.file->name
                                         << "is right, but could not be noted as checked";
                saveCache();
            }
        }
    }
    if (next < plans.size()) {
        for (size_t i = next; i < plans.size(); ++i)
            if (plans[i].action != Action::Keep)
                result.failed.push_back(plans[i].dest);
        result.cancelled = true;
        result.error = "It was cancelled. What is finished is kept.";
        logInfo(lcServer) << "model files: cancelled";
        tracker.finish();
        return result;
    }
    if (!failures.empty() || !result.differing.empty()) {
        std::string message = failures.empty() ? std::string() : failureMessage(failures, fileCount);
        if (!result.differing.empty())
            message += (message.empty() ? "" : " ") + differingMessage(result.differing);
        return stop(message);
    }
    result.ok = true;
    logInfo(lcServer) << "model files: done;" << result.kept << "kept," << result.downloaded << "downloaded";
    tracker.finish();
    return result;
}

ModelInstaller::Status ModelInstaller::inspect(const std::vector<ModelPlace>& places, const std::string& cacheFile)
{
    Status status;
    VerifiedCache cache;
    cache.load(cacheFile);
    for (const ModelPlace& place : places) {
        const std::string folder = ServerLayout::normalized(place.folder);
        for (const ModelFile& file : place.files) {
            const std::string path = folder + "/" + file.name;
            ++status.files;
            status.bytesTotal += file.size;
            if (fileSize(path) == file.size) {
                ++status.present;
                status.bytesPresent += file.size;
                if (cache.isVerified(path, path, file.digests()))
                    ++status.trusted;
            } else if (const int64_t part = fileSize(path + ".part"); part > 0 && part <= file.size) {
                status.bytesPartial += part;
            }
        }
    }
    return status;
}

std::string ModelInstaller::removeFiles(const std::vector<ModelPlace>& places, const std::string& cacheFile)
{
    VerifiedCache cache;
    const bool cached = cache.load(cacheFile) && !cache.isEmpty();
    std::string failed;
    for (const ModelPlace& place : places) {
        const std::string folder = ServerLayout::normalized(place.folder);
        for (const ModelFile& file : place.files) {
            const std::string path = folder + "/" + file.name;
            for (const std::string& its : { path, path + ".part" }) {
                std::string why;
                if (fileSize(its) >= 0 && !removeFile(its, &why) && failed.empty())
                    failed = Paths::toNative(its) + " could not be deleted: " + why + ".";
            }
            cache.remove(path);
        }
        // Goes only where nothing is left in it.
        std::error_code ignored;
        fs::remove(Paths::toFsPath(folder), ignored);
    }
    if (cached)
        cache.save(cacheFile);
    return failed;
}

std::string ModelInstaller::findFolder(const std::string& folder, const std::vector<ModelFile>& files,
                                       const std::function<bool()>& cancelled)
{
    std::map<std::string, int64_t> wanted;
    for (const ModelFile& file : files)
        wanted[file.name] = file.size;
    std::map<std::string, int> found;
    std::error_code ec;
    fs::recursive_directory_iterator it(Paths::toFsPath(folder), fs::directory_options::skip_permission_denied, ec);
    for (const fs::recursive_directory_iterator end; !ec && it != end; it.increment(ec)) {
        if (cancelled && cancelled())
            return {};
        const auto match = wanted.find(Paths::fromFsPath(it->path().filename()));
        std::error_code sizeError;
        if (match != wanted.end() && it->is_regular_file(sizeError)
            && static_cast<int64_t>(it->file_size(sizeError)) == match->second)
            ++found[Paths::fromFsPath(it->path().parent_path())];
    }
    const auto best = std::max_element(found.begin(), found.end(),
                                       [](const auto& a, const auto& b) { return a.second < b.second; });
    return best == found.end() ? std::string() : ServerLayout::normalized(best->first);
}

} // namespace nibbler
