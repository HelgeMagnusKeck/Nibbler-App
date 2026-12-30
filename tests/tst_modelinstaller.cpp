#define NIBBLER_TEST_SUITE "TestModelInstaller"
// Before anything that brings in windows.h: winsock2 has to come first.
#include "LoopbackHttpServer.h"

#include "NibblerTest.h"
#include "TempDir.h"

#include "core/MainThread.h"
#include "core/utils/Paths.h"
#include "core/utils/Sha256.h"
#include "core/utils/StringUtils.h"
#include "core/utils/WideString.h"
#include "server/ModelInstaller.h"
#include "server/VerifiedCache.h"

#include <chrono>
#include <filesystem>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

using namespace nibbler;
using nibbler::test::LoopbackHttpServer;
using nibbler::test::TempDir;
using Phase = ModelInstallProgress::Phase;
using Clock = std::chrono::steady_clock;

namespace {

// Bytes that tell their places and their file apart, so a resume one byte
// off, or one file's bytes in another, hash differently.
std::string pattern(size_t size, int seed)
{
    std::string s(size, '\0');
    for (size_t i = 0; i < size; ++i)
        s[i] = static_cast<char>((i * 131 + i / 251 + static_cast<size_t>(seed) * 77) & 0xff);
    return s;
}

std::string slashed(const std::string& path)
{
    return Paths::fromFsPath(Paths::toFsPath(path));
}

bool writeFile(const std::string& path, const std::string& data)
{
    return Paths::makePath(Paths::parentDir(path)) && Paths::writeFileAtomically(path, data);
}

// Moves the file's last write time a second on, as a later change leaves
// it: a file written twice within one tick of the clock keeps its time,
// and the cache, which goes by size and time, could not tell.
#ifdef _WIN32
bool moveWriteTimeOn(const std::string& path)
{
    HANDLE h = CreateFileW(toWide(path).c_str(), FILE_READ_ATTRIBUTES | FILE_WRITE_ATTRIBUTES,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE)
        return false;
    FILETIME ft {};
    bool ok = GetFileTime(h, nullptr, nullptr, &ft) != 0;
    if (ok) {
        ULARGE_INTEGER t;
        t.LowPart = ft.dwLowDateTime;
        t.HighPart = ft.dwHighDateTime;
        t.QuadPart += 10'000'000;   // one second in 100 ns
        ft.dwLowDateTime = t.LowPart;
        ft.dwHighDateTime = t.HighPart;
        ok = SetFileTime(h, nullptr, nullptr, &ft) != 0;
    }
    CloseHandle(h);
    return ok;
}
#else
bool moveWriteTimeOn(const std::string& path)
{
    struct stat info {};
    if (stat(path.c_str(), &info) != 0)
        return false;
    // The access time as it is, the write time a second on.
    const timespec times[2] = { info.st_atim, { info.st_mtim.tv_sec + 1, info.st_mtim.tv_nsec } };
    return utimensat(AT_FDCWD, path.c_str(), times, 0) == 0;
}
#endif

std::string readFile(const std::string& path)
{
    std::string out;
    Paths::readFile(path, &out);
    return out;
}

// A stand-in for Hugging Face: each file at /<repo>/resolve/<commit>/<path>,
// with what a test wants of the way it is served.
class Host
{
public:
    struct File {
        std::string body;
        bool honourRange = true;
        // The first request for it breaks off after this many bytes.
        long long dropFirstAfter = -1;
        size_t chunkSize = 64 * 1024;
        int delayMs = 0;
        // The first request for it gets this status instead, as a busy
        // server answers.
        int failFirstWith = 0;
        int requests = 0;
    };

    Host() : m_server([this](const LoopbackHttpServer::Request& r) { return answer(r); }) {}

    bool isListening() const { return m_server.isListening(); }
    std::string baseUrl() const { return m_server.url(""); }
    int requestCount() const { return m_server.requestCount(); }

    static std::string pathOf(const ModelFile& file)
    {
        return "/" + file.repo + "/resolve/" + file.commit + "/" + file.path;
    }

    File& serve(const ModelFile& file, const std::string& body)
    {
        std::lock_guard lock(m_mutex);
        File& f = m_files[pathOf(file)];
        f = File();
        f.body = body;
        return f;
    }

    // The file answered with a redirect to `to`, where its bytes are, as
    // Hugging Face sends a large file's request on to its storage.
    File& serveRedirected(const ModelFile& file, const std::string& body, const std::string& to)
    {
        std::lock_guard lock(m_mutex);
        m_redirects[pathOf(file)] = to;
        File& f = m_files[to];
        f = File();
        f.body = body;
        return f;
    }

    std::vector<LoopbackHttpServer::Request> requestsFor(const std::string& path) const
    {
        std::vector<LoopbackHttpServer::Request> out;
        for (const auto& r : m_server.requests())
            if (r.path == path)
                out.push_back(r);
        return out;
    }

    // The requests for one file, in order.
    std::vector<LoopbackHttpServer::Request> requestsFor(const ModelFile& file) const
    {
        std::vector<LoopbackHttpServer::Request> out;
        for (const auto& r : m_server.requests())
            if (r.path == pathOf(file))
                out.push_back(r);
        return out;
    }

private:
    LoopbackHttpServer::Reply answer(const LoopbackHttpServer::Request& r)
    {
        std::lock_guard lock(m_mutex);
        LoopbackHttpServer::Reply reply;
        if (const auto redirect = m_redirects.find(r.path); redirect != m_redirects.end()) {
            reply.status = 302;
            reply.redirectTo = redirect->second;
            return reply;
        }
        const auto it = m_files.find(r.path);
        if (it == m_files.end()) {
            reply.status = 404;
            reply.body = "not found";
            return reply;
        }
        File& f = it->second;
        reply.body = f.body;
        reply.honourRange = f.honourRange;
        reply.chunkSize = f.chunkSize;
        reply.delayMs = f.delayMs;
        const bool first = f.requests++ == 0;
        if (first && f.dropFirstAfter >= 0)
            reply.dropAfter = f.dropFirstAfter;
        if (first && f.failFirstWith != 0) {
            reply.status = f.failFirstWith;
            reply.body = "busy";
        }
        return reply;
    }

    mutable std::mutex m_mutex;
    std::map<std::string, File> m_files;
    std::map<std::string, std::string> m_redirects;
    // Last, so it stops before what its threads read is gone.
    LoopbackHttpServer m_server;
};

ModelFile makeFile(const std::string& dir, const std::string& name, const std::string& body)
{
    ModelFile file;
    file.name = name;
    file.size = static_cast<int64_t>(body.size());
    file.sha256 = Sha256::hex(body.data(), body.size());
    file.repo = "org/" + dir;
    file.commit = "c0ffee";
    file.path = name;
    return file;
}

// Every report, and when it came.
struct Recorder {
    std::vector<ModelInstallProgress> reports;
    std::vector<Clock::time_point> times;

    std::function<void(const ModelInstallProgress&)> sink()
    {
        return [this](const ModelInstallProgress& p) {
            reports.push_back(p);
            times.push_back(Clock::now());
        };
    }
    bool saw(Phase phase, const std::string& key) const
    {
        for (const auto& p : reports)
            if (p.phase == phase && p.file == key)
                return true;
        return false;
    }
};

// What every run's reports have to hold: the bar's numbers never go back,
// done never passes the total, the last report is Done, and reports of one
// phase of one file come no faster than about ten a second.
void checkProgress(const Recorder& recorder, bool finishedWhole)
{
    NIBBLER_VERIFY(!recorder.reports.empty());
    for (size_t i = 0; i < recorder.reports.size(); ++i) {
        const ModelInstallProgress& p = recorder.reports[i];
        NIBBLER_VERIFY(p.bytesDone >= 0);
        NIBBLER_VERIFY(p.bytesDone <= p.bytesTotal);
        if (i == 0)
            continue;
        const ModelInstallProgress& before = recorder.reports[i - 1];
        NIBBLER_VERIFY(p.bytesDone >= before.bytesDone);
        NIBBLER_VERIFY(p.bytesTotal >= before.bytesTotal);
        if (p.phase == before.phase && p.file == before.file && p.fileIndex == before.fileIndex
            && p.phase != Phase::Done) {
            const auto gap = recorder.times[i] - recorder.times[i - 1];
            NIBBLER_VERIFY(gap >= std::chrono::milliseconds(90));
        }
    }
    const ModelInstallProgress& last = recorder.reports.back();
    NIBBLER_COMPARE(last.phase, Phase::Done);
    NIBBLER_COMPARE(last.fileIndex, last.fileCount);
    if (finishedWhole) {
        NIBBLER_COMPARE(last.bytesDone, last.bytesTotal);
        NIBBLER_COMPARE(last.secondsLeft, 0.0);
    }
}

// One test's installation: a temporary root, a host, and three
// files of a few kilobytes to a megabyte or two.
struct Setup {
    TempDir temp { "nibbler-models" };
    Host host;
    std::string base = slashed(temp.path());
    // Two folders: m and d.
    std::vector<ModelPlace> places { { .folder = base + "/models/m" }, { .folder = base + "/models/d" } };
    std::string cacheFile = base + "/models/.verified.json";
    // Every file, in the order the job goes through them, with its place
    // and its bytes.
    struct Known {
        ModelFile file;
        std::string folder;
        std::string body;
    };
    std::vector<Known> known;

    Setup()
    {
        add("m", "model-00001-of-00002.safetensors", pattern(1200 * 1024 + 3, 1));
        add("m", "config.json", pattern(5 * 1024, 2));
        add("d", "model.safetensors", pattern(300 * 1024 + 11, 3));
    }

    void add(const std::string& dir, const std::string& name, const std::string& body)
    {
        addUnserved(makeFile(dir, name, body), body, dir == "m" ? 0 : 1);
        host.serve(known.back().file, body);
    }
    void addUnserved(const ModelFile& file, const std::string& body, size_t place = 0)
    {
        places[place].files.push_back(file);
        known.push_back({ file, places[place].folder, body });
    }

    ModelInstallOptions options() const
    {
        ModelInstallOptions o;
        o.places = places;
        o.cacheFile = cacheFile;
        o.baseUrl = host.baseUrl();
        return o;
    }

    const ModelFile& file(size_t i) const { return known[i].file; }
    const std::string& body(size_t i) const { return known[i].body; }
    std::string dest(size_t i) const { return known[i].folder + "/" + file(i).name; }
    bool isInPlace(size_t i) const { return Paths::isFile(dest(i)) && readFile(dest(i)) == body(i); }
    bool isCached(size_t i) const
    {
        VerifiedCache cache;
        cache.load(cacheFile);
        return cache.isVerified(dest(i), dest(i), file(i).sha256);
    }
    int64_t totalBytes() const
    {
        int64_t bytes = 0;
        for (const Known& each : known)
            bytes += each.file.size;
        return bytes;
    }
    ModelInstaller::Status inspect() const { return ModelInstaller::inspect(places, cacheFile); }
};

ModelInstallResult runJob(const ModelInstallOptions& options, Recorder* recorder = nullptr,
                          const std::function<bool()>& cancelled = {})
{
    Recorder local;
    Recorder& r = recorder ? *recorder : local;
    return ModelInstaller::run(options, r.sink(), cancelled);
}

} // namespace

// Nothing there: every file downloaded, checked, cached, and the bar from
// nothing to the whole size.
NIBBLER_TEST_CASE(downloadsEverythingIntoAnEmptyInstallation)
{
    Setup s;
    NIBBLER_VERIFY(s.temp.isValid());
    NIBBLER_VERIFY(s.host.isListening());

    Recorder recorder;
    const ModelInstallResult result = runJob(s.options(), &recorder);
    NIBBLER_VERIFY(result.ok);
    NIBBLER_VERIFY(!result.cancelled);
    NIBBLER_COMPARE(result.error, std::string());
    NIBBLER_COMPARE(result.downloaded, 3);
    NIBBLER_COMPARE(result.kept, 0);
    NIBBLER_VERIFY(result.failed.empty());
    for (size_t i = 0; i < 3; ++i) {
        NIBBLER_VERIFY(s.isInPlace(i));
        NIBBLER_VERIFY(s.isCached(i));
        NIBBLER_VERIFY(!Paths::isFile(s.dest(i) + ".part"));
    }
    NIBBLER_COMPARE(s.host.requestCount(), 3);

    checkProgress(recorder, true);
    NIBBLER_COMPARE(recorder.reports.back().bytesTotal, s.totalBytes());
    NIBBLER_COMPARE(recorder.reports.back().fileCount, 3);
    NIBBLER_COMPARE(recorder.reports.front().phase, Phase::Scanning);
    NIBBLER_VERIFY(recorder.saw(Phase::Downloading, s.file(0).name));
    NIBBLER_VERIFY(recorder.saw(Phase::Downloading, s.file(2).name));
}

// A rerun keeps what the cache vouches for without a request or a byte
// read; verifyAll reads them all but fetches nothing; a file
// the cache does not know is hashed and kept.
NIBBLER_TEST_CASE(keepsTrustedFilesWithoutReadingThem)
{
    Setup s;
    NIBBLER_VERIFY(runJob(s.options()).ok);
    const int requests = s.host.requestCount();

    Recorder again;
    const ModelInstallResult kept = runJob(s.options(), &again);
    NIBBLER_VERIFY(kept.ok);
    NIBBLER_COMPARE(kept.kept, 3);
    NIBBLER_COMPARE(kept.downloaded, 0);
    NIBBLER_COMPARE(s.host.requestCount(), requests);
    checkProgress(again, true);
    // Nothing to read: the bar's total is nothing.
    NIBBLER_COMPARE(again.reports.back().bytesTotal, int64_t(0));

    ModelInstallOptions verify = s.options();
    verify.verifyAll = true;
    Recorder all;
    const ModelInstallResult rehashed = runJob(verify, &all);
    NIBBLER_VERIFY(rehashed.ok);
    NIBBLER_COMPARE(rehashed.kept, 3);
    NIBBLER_COMPARE(s.host.requestCount(), requests);
    checkProgress(all, true);
    NIBBLER_COMPARE(all.reports.back().bytesTotal, s.totalBytes());
    NIBBLER_VERIFY(all.saw(Phase::Checking, s.file(0).name));

    // The cache lost: every file hashed once, kept, and the cache written
    // again.
    NIBBLER_VERIFY(std::filesystem::remove(Paths::toFsPath(s.cacheFile)));
    Recorder lost;
    const ModelInstallResult recovered = runJob(s.options(), &lost);
    NIBBLER_VERIFY(recovered.ok);
    NIBBLER_COMPARE(recovered.kept, 3);
    NIBBLER_COMPARE(s.host.requestCount(), requests);
    NIBBLER_COMPARE(lost.reports.back().bytesTotal, s.totalBytes());
    for (size_t i = 0; i < 3; ++i)
        NIBBLER_VERIFY(s.isCached(i));
}

// A file of the right size with the wrong bytes, and one of the wrong
// size, are both replaced.
NIBBLER_TEST_CASE(replacesWrongFiles)
{
    Setup s;
    NIBBLER_VERIFY(writeFile(s.dest(0), pattern(s.body(0).size(), 9)));
    NIBBLER_VERIFY(writeFile(s.dest(1), "short"));

    Recorder recorder;
    const ModelInstallResult result = runJob(s.options(), &recorder);
    NIBBLER_VERIFY(result.ok);
    NIBBLER_COMPARE(result.downloaded, 3);
    NIBBLER_VERIFY(s.isInPlace(0));
    NIBBLER_VERIFY(s.isInPlace(1));
    checkProgress(recorder, true);
    // The wrong one was hashed first, then fetched: its size twice.
    NIBBLER_COMPARE(recorder.reports.back().bytesTotal,
                    s.totalBytes() + static_cast<int64_t>(s.body(0).size()));
}

// What an earlier run left in the .part is hashed, the rest asked for
// with a range, and the file comes out whole.
NIBBLER_TEST_CASE(resumesAPartialDownload)
{
    Setup s;
    const size_t have = 500 * 1024;
    NIBBLER_VERIFY(writeFile(s.dest(0) + ".part", s.body(0).substr(0, have)));

    Recorder recorder;
    const ModelInstallResult result = runJob(s.options(), &recorder);
    NIBBLER_VERIFY(result.ok);
    NIBBLER_VERIFY(s.isInPlace(0));
    NIBBLER_VERIFY(!Paths::isFile(s.dest(0) + ".part"));
    const auto requests = s.host.requestsFor(s.file(0));
    NIBBLER_COMPARE(requests.size(), size_t(1));
    NIBBLER_COMPARE(requests.front().header("range"), "bytes=" + std::to_string(have) + "-");
    checkProgress(recorder, true);
    // The part's hashing and the rest's download make the file's size.
    NIBBLER_COMPARE(recorder.reports.back().bytesTotal, s.totalBytes());
    NIBBLER_VERIFY(recorder.saw(Phase::Checking, s.file(0).name));
}

// A server that answers a range with the whole file: the hash starts over
// with the file, and the bar grows by what is fetched twice.
NIBBLER_TEST_CASE(copesWithAServerIgnoringRanges)
{
    Setup s;
    const size_t have = 400 * 1024;
    NIBBLER_VERIFY(writeFile(s.dest(0) + ".part", s.body(0).substr(0, have)));
    s.host.serve(s.file(0), s.body(0)).honourRange = false;

    Recorder recorder;
    const ModelInstallResult result = runJob(s.options(), &recorder);
    NIBBLER_VERIFY(result.ok);
    NIBBLER_VERIFY(s.isInPlace(0));
    NIBBLER_VERIFY(s.isCached(0));
    checkProgress(recorder, true);
    NIBBLER_COMPARE(recorder.reports.back().bytesTotal,
                    s.totalBytes() + static_cast<int64_t>(have));
}

// A connection that breaks off is retried from where it stopped.
NIBBLER_TEST_CASE(retriesABrokenOffDownload)
{
    Setup s;
    s.host.serve(s.file(0), s.body(0)).dropFirstAfter = 300 * 1024;

    Recorder recorder;
    const ModelInstallResult result = runJob(s.options(), &recorder);
    NIBBLER_VERIFY(result.ok);
    NIBBLER_VERIFY(s.isInPlace(0));
    const auto requests = s.host.requestsFor(s.file(0));
    NIBBLER_COMPARE(requests.size(), size_t(2));
    NIBBLER_COMPARE(requests[0].header("range"), std::string());
    NIBBLER_VERIFY(startsWith(requests[1].header("range"), "bytes="));
    checkProgress(recorder, true);
}

// A redirect is followed with the range still asked for, as the resumed
// download of a large file from Hugging Face needs.
NIBBLER_TEST_CASE(resumesThroughARedirect)
{
    Setup s;
    s.host.serveRedirected(s.file(0), s.body(0), "/storage/blob-1");
    const size_t have = 200 * 1024;
    NIBBLER_VERIFY(writeFile(s.dest(0) + ".part", s.body(0).substr(0, have)));

    const ModelInstallResult result = runJob(s.options());
    NIBBLER_VERIFY(result.ok);
    NIBBLER_VERIFY(s.isInPlace(0));
    const auto asked = s.host.requestsFor(s.file(0));
    NIBBLER_COMPARE(asked.size(), size_t(1));
    const auto fetched = s.host.requestsFor("/storage/blob-1");
    NIBBLER_COMPARE(fetched.size(), size_t(1));
    NIBBLER_COMPARE(fetched.front().header("range"), "bytes=" + std::to_string(have) + "-");
}

// A server error is a hiccup: tried again after a pause, and the file
// comes.
NIBBLER_TEST_CASE(retriesAServerError)
{
    Setup s;
    s.host.serve(s.file(2), s.body(2)).failFirstWith = 503;

    const ModelInstallResult result = runJob(s.options());
    NIBBLER_VERIFY(result.ok);
    NIBBLER_VERIFY(s.isInPlace(2));
    NIBBLER_COMPARE(s.host.requestsFor(s.file(2)).size(), size_t(2));
}

// A server whose file is not the size expected is stopped at
// once, not left to fill the disk; nothing of it is kept.
NIBBLER_TEST_CASE(stopsAFileOfAnotherSize)
{
    Setup s;
    s.host.serve(s.file(0), s.body(0) + pattern(2 * 1024 * 1024, 5));

    const ModelInstallResult result = runJob(s.options());
    NIBBLER_VERIFY(!result.ok);
    NIBBLER_COMPARE(result.failed, std::vector<std::string> { s.dest(0) });
    NIBBLER_VERIFY(result.error.find("bytes") != std::string::npos);
    NIBBLER_VERIFY(!Paths::isFile(s.dest(0)));
    NIBBLER_VERIFY(!Paths::isFile(s.dest(0) + ".part"));
    NIBBLER_VERIFY(s.isInPlace(1) && s.isInPlace(2));
}

// A download with the wrong bytes is deleted and its file failed; the
// others are still done, and a missing file fails without a retry.
NIBBLER_TEST_CASE(failsACorruptDownloadAndGoesOn)
{
    Setup s;
    s.host.serve(s.file(1), pattern(s.body(1).size(), 42));
    ModelFile missing = makeFile("d", "gone.json", "not on the server");
    s.addUnserved(missing, "not on the server", 1);

    Recorder recorder;
    const ModelInstallResult result = runJob(s.options(), &recorder);
    NIBBLER_VERIFY(!result.ok);
    NIBBLER_VERIFY(!result.cancelled);
    NIBBLER_VERIFY(!result.error.empty());
    NIBBLER_COMPARE(result.failed, (std::vector<std::string> { s.dest(1), s.dest(3) }));
    NIBBLER_COMPARE(result.downloaded, 2);
    NIBBLER_VERIFY(s.isInPlace(0) && s.isCached(0));
    NIBBLER_VERIFY(s.isInPlace(2) && s.isCached(2));
    NIBBLER_VERIFY(!Paths::isFile(s.dest(1)));
    NIBBLER_VERIFY(!Paths::isFile(s.dest(1) + ".part"));
    NIBBLER_VERIFY(!s.isCached(1));
    NIBBLER_VERIFY(!Paths::isFile(s.dest(3)));
    // A 404 is an answer, not something to try again.
    NIBBLER_COMPARE(s.host.requestsFor(missing).size(), size_t(1));
    checkProgress(recorder, true);
}

// Cancelled part way through a slow download: the files before it are
// kept and cached, nothing half-written is under a final name, and the
// next run resumes where it stopped.
NIBBLER_TEST_CASE(cancelsPartWay)
{
    Setup s;
    Host::File& slow = s.host.serve(s.file(0), s.body(0));
    // The large file second, so one finishes before it.
    std::swap(s.places[0].files[0], s.places[0].files[1]);
    std::swap(s.known[0], s.known[1]);
    slow.chunkSize = 16 * 1024;
    slow.delayMs = 15;

    bool cancel = false;
    Recorder recorder;
    const ModelInstallResult result = ModelInstaller::run(
        s.options(),
        [&](const ModelInstallProgress& p) {
            recorder.reports.push_back(p);
            recorder.times.push_back(Clock::now());
            if (p.file == s.file(1).name && p.phase == Phase::Downloading
                && p.fileDone > 64 * 1024)
                cancel = true;
        },
        [&] { return cancel; });
    NIBBLER_VERIFY(!result.ok);
    NIBBLER_VERIFY(result.cancelled);
    NIBBLER_VERIFY(!result.error.empty());
    NIBBLER_COMPARE(result.downloaded, 1);
    NIBBLER_COMPARE(result.failed, (std::vector<std::string> { s.dest(1), s.dest(2) }));
    NIBBLER_VERIFY(s.isInPlace(0) && s.isCached(0));
    NIBBLER_VERIFY(!Paths::isFile(s.dest(1)));
    NIBBLER_VERIFY(!Paths::isFile(s.dest(2)));
    checkProgress(recorder, false);

    // The part left is the start of the file, and the next run asks for
    // the rest.
    const std::string part = readFile(s.dest(1) + ".part");
    NIBBLER_VERIFY(part.size() > 64 * 1024);
    NIBBLER_VERIFY(part.size() < s.body(1).size());
    NIBBLER_VERIFY(s.body(1).compare(0, part.size(), part) == 0);

    slow.delayMs = 0;
    const ModelInstallResult resumed = runJob(s.options());
    NIBBLER_VERIFY(resumed.ok);
    NIBBLER_COMPARE(resumed.kept, 1);
    NIBBLER_COMPARE(resumed.downloaded, 2);
    NIBBLER_VERIFY(s.isInPlace(1));
    const auto requests = s.host.requestsFor(s.file(1));
    NIBBLER_COMPARE(requests.back().header("range"), "bytes=" + std::to_string(part.size()) + "-");
}

// A job that cannot fit on the volume says so before it fetches anything.
NIBBLER_TEST_CASE(refusesWhenTheDiskIsTooSmall)
{
    Setup s;
    ModelFile huge = makeFile("m", "huge.safetensors", "x");
    huge.size = int64_t(1) << 50;
    s.addUnserved(huge, "x");

    Recorder recorder;
    const ModelInstallResult result = runJob(s.options(), &recorder);
    NIBBLER_VERIFY(!result.ok);
    NIBBLER_VERIFY(result.error.find("not enough free space") != std::string::npos);
    NIBBLER_COMPARE(s.host.requestCount(), 0);
    NIBBLER_COMPARE(result.failed.size(), size_t(4));
    NIBBLER_COMPARE(recorder.reports.back().phase, Phase::Done);
}

// inspect(): what is there and what the cache vouches for, without
// hashing.
NIBBLER_TEST_CASE(inspectCountsPresentAndTrustedFiles)
{
    Setup s;
    ModelInstaller::Status before = s.inspect();
    NIBBLER_COMPARE(before.files, 3);
    NIBBLER_COMPARE(before.present, 0);
    NIBBLER_COMPARE(before.bytesTotal, s.totalBytes());
    NIBBLER_VERIFY(!before.complete());

    NIBBLER_VERIFY(runJob(s.options()).ok);
    const ModelInstaller::Status after = s.inspect();
    NIBBLER_COMPARE(after.present, 3);
    NIBBLER_COMPARE(after.trusted, 3);
    NIBBLER_COMPARE(after.bytesPresent, s.totalBytes());
    NIBBLER_VERIFY(after.complete());

    // Rewritten with the same bytes: there, but no longer vouched for.
    NIBBLER_VERIFY(Paths::writeFileAtomically(s.dest(2), s.body(2)));
    NIBBLER_VERIFY(moveWriteTimeOn(s.dest(2)));
    const ModelInstaller::Status touched = s.inspect();
    NIBBLER_COMPARE(touched.present, 3);
    NIBBLER_COMPARE(touched.trusted, 2);
    NIBBLER_VERIFY(touched.complete());
}

// inspect() counts what a stopped download left in its .part, as the
// download resumes from it -- but not a .part longer than its file, which
// the download starts over.
NIBBLER_TEST_CASE(inspectCountsTheStoppedDownloads)
{
    Setup s;
    const size_t have = s.body(0).size() / 2;
    NIBBLER_VERIFY(have > 0);
    NIBBLER_VERIFY(writeFile(s.dest(0) + ".part", s.body(0).substr(0, have)));
    NIBBLER_VERIFY(writeFile(s.dest(1) + ".part", s.body(1) + "too long"));

    const ModelInstaller::Status status = s.inspect();
    NIBBLER_COMPARE(status.present, 0);
    NIBBLER_COMPARE(status.bytesPresent, int64_t(0));
    NIBBLER_COMPARE(status.bytesPartial, static_cast<int64_t>(have));

    // A file that is there counts as there, whatever .part lies beside it.
    NIBBLER_VERIFY(writeFile(s.dest(0), s.body(0)));
    const ModelInstaller::Status whole = s.inspect();
    NIBBLER_COMPARE(whole.present, 1);
    NIBBLER_COMPARE(whole.bytesPartial, int64_t(0));
}

// start() runs the job on a worker; progress and the result arrive on the
// thread that drains the main thread's queue, the result once.
NIBBLER_TEST_CASE(reportsThroughSignalsFromAWorker)
{
    Setup s;
    ModelInstaller installer(s.options());
    int progressCount = 0;
    int finishedCount = 0;
    ModelInstallResult got;
    ModelInstallProgress lastProgress;
    installer.progress.connect(&installer, [&](const ModelInstallProgress& p) {
        ++progressCount;
        lastProgress = p;
    });
    installer.finished.connect(&installer, [&](const ModelInstallResult& r) {
        ++finishedCount;
        got = r;
    });
    NIBBLER_VERIFY(!installer.isRunning());
    installer.start();
    NIBBLER_VERIFY(installer.isRunning());

    const auto deadline = Clock::now() + std::chrono::seconds(30);
    while (finishedCount == 0 && Clock::now() < deadline) {
        MainThread::drain();
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    MainThread::drain();
    NIBBLER_COMPARE(finishedCount, 1);
    NIBBLER_VERIFY(got.ok);
    NIBBLER_COMPARE(got.downloaded, 3);
    NIBBLER_VERIFY(progressCount > 0);
    NIBBLER_COMPARE(lastProgress.phase, Phase::Done);
    NIBBLER_VERIFY(!installer.isRunning());
    for (size_t i = 0; i < 3; ++i)
        NIBBLER_VERIFY(s.isInPlace(i));

    // Again, now that everything is there.
    installer.start();
    const auto again = Clock::now() + std::chrono::seconds(30);
    while (finishedCount == 1 && Clock::now() < again) {
        MainThread::drain();
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    NIBBLER_COMPARE(finishedCount, 2);
    NIBBLER_COMPARE(got.kept, 3);
}

// An installer destroyed mid-job cancels it and waits for its worker; what
// it had queued is dropped.
NIBBLER_TEST_CASE(destroyingTheInstallerCancelsTheJob)
{
    Setup s;
    Host::File& slow = s.host.serve(s.file(0), s.body(0));
    slow.chunkSize = 16 * 1024;
    slow.delayMs = 20;
    int finishedCount = 0;
    {
        ModelInstaller installer(s.options());
        installer.finished.connect(&installer, [&](const ModelInstallResult&) { ++finishedCount; });
        installer.start();
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
    }
    MainThread::drain();
    NIBBLER_COMPARE(finishedCount, 0);
    NIBBLER_VERIFY(!Paths::isFile(s.dest(0)));
}

// Files that are in the user's folder already are checked where they are;
// nothing else there is touched.
NIBBLER_TEST_CASE(aFolderOfTheUsersIsUsedWhereItIs)
{
    Setup s;
    s.places[0].usersFolder = true;
    for (size_t i = 0; i < 2; ++i)
        NIBBLER_VERIFY(writeFile(s.dest(i), s.body(i)));
    const std::string other = s.places[0].folder + "/README.md";
    NIBBLER_VERIFY(writeFile(other, "the user's"));

    const ModelInstallResult result = runJob(s.options());
    NIBBLER_VERIFY(result.ok);
    NIBBLER_COMPARE(result.kept, 2);
    NIBBLER_COMPARE(result.downloaded, 1);
    NIBBLER_COMPARE(s.host.requestCount(), 1);
    NIBBLER_COMPARE(readFile(other), std::string("the user's"));
    for (size_t i = 0; i < 3; ++i)
        NIBBLER_VERIFY(s.isCached(i));
}

// A file there that is not the one needed, by its size or by its bytes, is
// left and named; with the user's word it is replaced, and only once its
// replacement is whole.
NIBBLER_TEST_CASE(aWrongFileOfTheUsersIsLeftAndNamed)
{
    Setup s;
    s.places[0].usersFolder = true;
    const std::string wrong = pattern(s.body(0).size(), 9);
    NIBBLER_VERIFY(writeFile(s.dest(0), wrong));
    NIBBLER_VERIFY(writeFile(s.dest(1), "short"));

    const ModelInstallResult left = runJob(s.options());
    NIBBLER_VERIFY(!left.ok);
    NIBBLER_COMPARE(left.differing, (std::vector<std::string> { s.dest(0), s.dest(1) }));
    NIBBLER_COMPARE(left.failed, left.differing);
    NIBBLER_VERIFY(left.error.find("left as they are") != std::string::npos);
    NIBBLER_VERIFY(readFile(s.dest(0)) == wrong);
    NIBBLER_COMPARE(readFile(s.dest(1)), std::string("short"));
    NIBBLER_COMPARE(s.host.requestCount(), 1);
    NIBBLER_VERIFY(s.isInPlace(2));

    s.places[0].mayReplace = true;
    s.host.serve(s.file(0), pattern(s.body(0).size(), 42));
    const ModelInstallResult failed = runJob(s.options());
    NIBBLER_VERIFY(!failed.ok);
    NIBBLER_VERIFY(readFile(s.dest(0)) == wrong);
    NIBBLER_VERIFY(s.isInPlace(1));

    s.host.serve(s.file(0), s.body(0));
    NIBBLER_VERIFY(runJob(s.options()).ok);
    NIBBLER_VERIFY(s.isInPlace(0) && s.isCached(0));
}

// Another version of a file that does as well is kept, and vouched for as
// what it is.
NIBBLER_TEST_CASE(anotherVersionThatDoesIsKept)
{
    Setup s;
    const std::string other = pattern(s.body(1).size(), 12);
    s.places[0].files[1].sha256Also = { Sha256::hex(other.data(), other.size()) };
    NIBBLER_VERIFY(writeFile(s.dest(1), other));

    const ModelInstallResult result = runJob(s.options());
    NIBBLER_VERIFY(result.ok);
    NIBBLER_COMPARE(result.kept, 1);
    NIBBLER_VERIFY(readFile(s.dest(1)) == other);
    NIBBLER_COMPARE(s.inspect().trusted, 3);
    NIBBLER_COMPARE(runJob(s.options()).kept, 3);
}

// The folder with the files, by their names and sizes, wherever it is
// under the one given; the one with most of them.
NIBBLER_TEST_CASE(findsTheFolderWithTheFiles)
{
    Setup s;
    const std::string top = s.base + "/downloads";
    NIBBLER_VERIFY(writeFile(top + "/a/" + s.file(1).name, s.body(1)));
    NIBBLER_VERIFY(writeFile(top + "/b/c/" + s.file(0).name, s.body(0)));
    NIBBLER_VERIFY(writeFile(top + "/b/c/" + s.file(1).name, s.body(1)));
    NIBBLER_VERIFY(writeFile(top + "/d/" + s.file(0).name, "too short"));

    const std::vector<ModelFile>& files = s.places[0].files;
    NIBBLER_COMPARE(ModelInstaller::findFolder(top, files), top + "/b/c");
    NIBBLER_COMPARE(ModelInstaller::findFolder(top + "/b/c", files), top + "/b/c");
    NIBBLER_COMPARE(ModelInstaller::findFolder(top + "/d", files), std::string());
    NIBBLER_COMPARE(ModelInstaller::findFolder(s.base + "/nowhere", files), std::string());
    NIBBLER_COMPARE(ModelInstaller::findFolder(top, files, [] { return true; }), std::string());
}
