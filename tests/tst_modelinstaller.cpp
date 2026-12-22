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

// The number of names the file has: 2 for a hard link and its source.
#ifdef _WIN32
int linkCount(const std::string& path)
{
    HANDLE h = CreateFileW(toWide(path).c_str(), 0,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE)
        return 0;
    BY_HANDLE_FILE_INFORMATION info = {};
    GetFileInformationByHandle(h, &info);
    CloseHandle(h);
    return static_cast<int>(info.nNumberOfLinks);
}

bool removeFile(const std::string& path)
{
    return DeleteFileW(toWide(path).c_str()) != 0;
}
#else
int linkCount(const std::string& path)
{
    struct stat info {};
    return stat(path.c_str(), &info) == 0 ? static_cast<int>(info.st_nlink) : 0;
}

bool removeFile(const std::string& path)
{
    return unlink(path.c_str()) == 0;
}
#endif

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
    file.dir = dir;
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

// One test's installation: a temporary root, a host, and a manifest of a
// few files of a few kilobytes to a megabyte or two.
struct Setup {
    TempDir temp { "nibbler-models" };
    Host host;
    std::string base = slashed(temp.path());
    ServerLayout layout { base + "/Nibbler" };
    ModelManifest manifest;
    std::vector<std::string> bodies;

    Setup()
    {
        manifest.format = 1;
        add("m", "model-00001-of-00002.safetensors", pattern(1200 * 1024 + 3, 1));
        add("m", "config.json", pattern(5 * 1024, 2));
        add("d", "model.safetensors", pattern(300 * 1024 + 11, 3));
    }

    void add(const std::string& dir, const std::string& name, const std::string& body)
    {
        manifest.files.push_back(makeFile(dir, name, body));
        bodies.push_back(body);
        host.serve(manifest.files.back(), body);
    }

    ModelInstallOptions options() const
    {
        ModelInstallOptions o;
        o.layout = layout;
        o.manifest = manifest;
        o.baseUrl = host.baseUrl();
        return o;
    }

    const ModelFile& file(size_t i) const { return manifest.files[i]; }
    std::string dest(size_t i) const
    {
        return layout.modelsDir() + "/" + file(i).dir + "/" + file(i).name;
    }
    bool isInPlace(size_t i) const
    {
        return Paths::isFile(dest(i)) && readFile(dest(i)) == bodies[i];
    }
    bool isCached(size_t i) const
    {
        VerifiedCache cache;
        cache.load(layout.verifiedCacheFile());
        return cache.isVerified(file(i).key(), dest(i), file(i).sha256);
    }
    int64_t totalBytes() const { return manifest.totalBytes(); }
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
    NIBBLER_VERIFY(recorder.saw(Phase::Downloading, s.file(0).key()));
    NIBBLER_VERIFY(recorder.saw(Phase::Downloading, s.file(2).key()));
}

// A rerun keeps what the cache vouches for without a request or a byte
// read; -Verify's equivalent reads them all but fetches nothing; a file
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
    NIBBLER_VERIFY(all.saw(Phase::Checking, s.file(0).key()));

    // The cache lost: every file hashed once, kept, and the cache written
    // again.
    NIBBLER_VERIFY(removeFile(s.layout.verifiedCacheFile()));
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
    NIBBLER_VERIFY(writeFile(s.dest(0), pattern(s.bodies[0].size(), 9)));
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
                    s.totalBytes() + static_cast<int64_t>(s.bodies[0].size()));
}

// What an earlier run left in the .part is hashed, the rest asked for
// with a range, and the file comes out whole.
NIBBLER_TEST_CASE(resumesAPartialDownload)
{
    Setup s;
    const size_t have = 500 * 1024;
    NIBBLER_VERIFY(writeFile(s.dest(0) + ".part", s.bodies[0].substr(0, have)));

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
    NIBBLER_VERIFY(recorder.saw(Phase::Checking, s.file(0).key()));
}

// A server that answers a range with the whole file: the hash starts over
// with the file, and the bar grows by what is fetched twice.
NIBBLER_TEST_CASE(copesWithAServerIgnoringRanges)
{
    Setup s;
    const size_t have = 400 * 1024;
    NIBBLER_VERIFY(writeFile(s.dest(0) + ".part", s.bodies[0].substr(0, have)));
    s.host.serve(s.file(0), s.bodies[0]).honourRange = false;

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
    s.host.serve(s.file(0), s.bodies[0]).dropFirstAfter = 300 * 1024;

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
    s.host.serveRedirected(s.file(0), s.bodies[0], "/storage/blob-1");
    const size_t have = 200 * 1024;
    NIBBLER_VERIFY(writeFile(s.dest(0) + ".part", s.bodies[0].substr(0, have)));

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
    s.host.serve(s.file(2), s.bodies[2]).failFirstWith = 503;

    const ModelInstallResult result = runJob(s.options());
    NIBBLER_VERIFY(result.ok);
    NIBBLER_VERIFY(s.isInPlace(2));
    NIBBLER_COMPARE(s.host.requestsFor(s.file(2)).size(), size_t(2));
}

// A server whose file is not the size models.json gives is stopped at
// once, not left to fill the disk; nothing of it is kept.
NIBBLER_TEST_CASE(stopsAFileOfAnotherSize)
{
    Setup s;
    s.host.serve(s.file(0), s.bodies[0] + pattern(2 * 1024 * 1024, 5));

    const ModelInstallResult result = runJob(s.options());
    NIBBLER_VERIFY(!result.ok);
    NIBBLER_COMPARE(result.failed, std::vector<std::string> { s.file(0).key() });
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
    s.host.serve(s.file(1), pattern(s.bodies[1].size(), 42));
    ModelFile missing = makeFile("d", "gone.json", "not on the server");
    s.manifest.files.push_back(missing);
    s.bodies.push_back("not on the server");

    Recorder recorder;
    const ModelInstallResult result = runJob(s.options(), &recorder);
    NIBBLER_VERIFY(!result.ok);
    NIBBLER_VERIFY(!result.cancelled);
    NIBBLER_VERIFY(!result.error.empty());
    NIBBLER_COMPARE(result.failed, (std::vector<std::string> { s.file(1).key(), missing.key() }));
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

// Good files in a source folder on the target's volume are hard linked,
// wherever under it they are; nothing is downloaded.
NIBBLER_TEST_CASE(hardLinksFromASourceFolder)
{
    Setup s;
    const std::string source = s.base + "/source";
    NIBBLER_VERIFY(writeFile(source + "/a/" + s.file(0).name, s.bodies[0]));
    NIBBLER_VERIFY(writeFile(source + "/b/c/" + s.file(1).name, s.bodies[1]));
    NIBBLER_VERIFY(writeFile(source + "/" + s.file(2).name, s.bodies[2]));

    ModelInstallOptions options = s.options();
    options.sourceFolder = source;
    Recorder recorder;
    const ModelInstallResult result = runJob(options, &recorder);
    NIBBLER_VERIFY(result.ok);
    NIBBLER_COMPARE(result.linked, 3);
    NIBBLER_COMPARE(result.copied, 0);
    NIBBLER_COMPARE(s.host.requestCount(), 0);
    for (size_t i = 0; i < 3; ++i) {
        NIBBLER_VERIFY(s.isInPlace(i));
        NIBBLER_VERIFY(s.isCached(i));
        NIBBLER_COMPARE(linkCount(s.dest(i)), 2);
    }
    NIBBLER_VERIFY(recorder.saw(Phase::Linking, s.file(0).key()));
    checkProgress(recorder, true);
    NIBBLER_COMPARE(recorder.reports.back().bytesTotal, s.totalBytes());
}

// Without linking, the same files are copied: names of their own.
NIBBLER_TEST_CASE(copiesFromASourceFolder)
{
    Setup s;
    const std::string source = s.base + "/source";
    for (size_t i = 0; i < 3; ++i)
        NIBBLER_VERIFY(writeFile(source + "/" + s.file(i).dir + "/" + s.file(i).name, s.bodies[i]));

    ModelInstallOptions options = s.options();
    options.sourceFolder = Paths::toNative(source);
    options.link = false;
    Recorder recorder;
    const ModelInstallResult result = runJob(options, &recorder);
    NIBBLER_VERIFY(result.ok);
    NIBBLER_COMPARE(result.copied, 3);
    NIBBLER_COMPARE(result.linked, 0);
    NIBBLER_COMPARE(s.host.requestCount(), 0);
    for (size_t i = 0; i < 3; ++i) {
        NIBBLER_VERIFY(s.isInPlace(i));
        NIBBLER_VERIFY(s.isCached(i));
        NIBBLER_COMPARE(linkCount(s.dest(i)), 1);
        NIBBLER_VERIFY(!Paths::isFile(s.dest(i) + ".part"));
    }
    NIBBLER_VERIFY(recorder.saw(Phase::Copying, s.file(0).key()));
    checkProgress(recorder, true);
}

// A candidate of the right name and size but the wrong bytes is passed
// over -- linked, hashed, unlinked -- and the file downloaded; the source
// file is left as it was.
NIBBLER_TEST_CASE(skipsAWrongCandidate)
{
    Setup s;
    const std::string source = s.base + "/source";
    const std::string wrong = pattern(s.bodies[0].size(), 7);
    const std::string candidate = source + "/" + s.file(0).name;
    NIBBLER_VERIFY(writeFile(candidate, wrong));

    ModelInstallOptions options = s.options();
    options.sourceFolder = source;
    Recorder recorder;
    const ModelInstallResult result = runJob(options, &recorder);
    NIBBLER_VERIFY(result.ok);
    NIBBLER_COMPARE(result.linked, 0);
    NIBBLER_COMPARE(result.downloaded, 3);
    NIBBLER_VERIFY(s.isInPlace(0));
    NIBBLER_COMPARE(linkCount(s.dest(0)), 1);
    NIBBLER_VERIFY(readFile(candidate) == wrong);
    checkProgress(recorder, true);
    // The candidate's hashing, then the download.
    NIBBLER_COMPARE(recorder.reports.back().bytesTotal,
                    s.totalBytes() + static_cast<int64_t>(s.bodies[0].size()));

    // The same with copying: the copy goes, the file is downloaded.
    Setup t;
    const std::string other = t.base + "/source/" + t.file(1).name;
    NIBBLER_VERIFY(writeFile(other, pattern(t.bodies[1].size(), 8)));
    ModelInstallOptions copying = t.options();
    copying.sourceFolder = t.base + "/source";
    copying.link = false;
    const ModelInstallResult copied = runJob(copying);
    NIBBLER_VERIFY(copied.ok);
    NIBBLER_COMPARE(copied.copied, 0);
    NIBBLER_COMPARE(copied.downloaded, 3);
    NIBBLER_VERIFY(t.isInPlace(1));
}

// Files the manifest marks bundled come from the package's models folder;
// one that is not there fails without a download.
NIBBLER_TEST_CASE(takesBundledFilesFromThePackage)
{
    Setup s;
    ModelFile bundled = makeFile("w", "extra.json", "bundled bytes");
    bundled.bundled = true;
    bundled.repo.clear();
    bundled.commit.clear();
    bundled.path.clear();
    s.manifest.files.push_back(bundled);
    s.bodies.push_back("bundled bytes");
    const std::string package = s.base + "/package/models";
    NIBBLER_VERIFY(writeFile(package + "/w/extra.json", "bundled bytes"));

    ModelInstallOptions options = s.options();
    options.bundleFolder = package;
    options.link = false;
    const ModelInstallResult result = runJob(options);
    NIBBLER_VERIFY(result.ok);
    NIBBLER_COMPARE(result.copied, 1);
    NIBBLER_COMPARE(result.downloaded, 3);
    NIBBLER_VERIFY(s.isInPlace(3));

    ModelFile absent = makeFile("w", "absent.json", "nowhere");
    absent.bundled = true;
    absent.repo.clear();
    s.manifest.files.push_back(absent);
    s.bodies.push_back("nowhere");
    const int requests = s.host.requestCount();
    ModelInstallOptions again = s.options();
    again.bundleFolder = package;
    const ModelInstallResult missing = runJob(again);
    NIBBLER_VERIFY(!missing.ok);
    NIBBLER_COMPARE(missing.failed, std::vector<std::string> { absent.key() });
    NIBBLER_COMPARE(missing.kept, 4);
    NIBBLER_COMPARE(s.host.requestCount(), requests);
}

// What the manifest does not name goes from its folders when it is a
// .safetensors the server would load; anything else, and other folders,
// stay. The cache forgets files the manifest no longer has.
NIBBLER_TEST_CASE(removesStaleWeights)
{
    Setup s;
    const std::string m = s.layout.modelsDir() + "/m/";
    NIBBLER_VERIFY(writeFile(m + "model-00001-of-00003.safetensors", "old weights"));
    NIBBLER_VERIFY(writeFile(m + "Old.SafeTensors", "old weights"));
    NIBBLER_VERIFY(writeFile(m + "older.safetensors.part", "old part"));
    NIBBLER_VERIFY(writeFile(m + "notes.txt", "kept"));
    NIBBLER_VERIFY(writeFile(s.layout.modelsDir() + "/other/x.safetensors", "not ours"));
    NIBBLER_VERIFY(Paths::writeFileAtomically(s.layout.verifiedCacheFile(), R"({
        "m/model-00001-of-00003.safetensors": {"size": "11", "mtime": "1", "sha256": "ab"}
    })"));

    const ModelInstallResult result = runJob(s.options());
    NIBBLER_VERIFY(result.ok);
    NIBBLER_VERIFY(!Paths::isFile(m + "model-00001-of-00003.safetensors"));
    NIBBLER_VERIFY(!Paths::isFile(m + "Old.SafeTensors"));
    NIBBLER_VERIFY(!Paths::isFile(m + "older.safetensors.part"));
    NIBBLER_VERIFY(Paths::isFile(m + "notes.txt"));
    NIBBLER_VERIFY(Paths::isFile(s.layout.modelsDir() + "/other/x.safetensors"));
    for (size_t i = 0; i < 3; ++i)
        NIBBLER_VERIFY(s.isInPlace(i));

    VerifiedCache cache;
    NIBBLER_VERIFY(cache.load(s.layout.verifiedCacheFile()));
    NIBBLER_COMPARE(cache.size(), size_t(3));
    NIBBLER_VERIFY(!cache.contains("m/model-00001-of-00003.safetensors"));
}

// Cancelled part way through a slow download: the files before it are
// kept and cached, nothing half-written is under a final name, and the
// next run resumes where it stopped.
NIBBLER_TEST_CASE(cancelsPartWay)
{
    Setup s;
    Host::File& slow = s.host.serve(s.file(0), s.bodies[0]);
    // Move the large file to the middle, so one finishes before it.
    std::swap(s.manifest.files[0], s.manifest.files[1]);
    std::swap(s.bodies[0], s.bodies[1]);
    slow.chunkSize = 16 * 1024;
    slow.delayMs = 15;

    bool cancel = false;
    Recorder recorder;
    const ModelInstallResult result = ModelInstaller::run(
        s.options(),
        [&](const ModelInstallProgress& p) {
            recorder.reports.push_back(p);
            recorder.times.push_back(Clock::now());
            if (p.file == s.file(1).key() && p.phase == Phase::Downloading
                && p.fileDone > 64 * 1024)
                cancel = true;
        },
        [&] { return cancel; });
    NIBBLER_VERIFY(!result.ok);
    NIBBLER_VERIFY(result.cancelled);
    NIBBLER_VERIFY(!result.error.empty());
    NIBBLER_COMPARE(result.downloaded, 1);
    NIBBLER_COMPARE(result.failed, (std::vector<std::string> { s.file(1).key(), s.file(2).key() }));
    NIBBLER_VERIFY(s.isInPlace(0) && s.isCached(0));
    NIBBLER_VERIFY(!Paths::isFile(s.dest(1)));
    NIBBLER_VERIFY(!Paths::isFile(s.dest(2)));
    checkProgress(recorder, false);

    // The part left is the start of the file, and the next run asks for
    // the rest.
    const std::string part = readFile(s.dest(1) + ".part");
    NIBBLER_VERIFY(part.size() > 64 * 1024);
    NIBBLER_VERIFY(part.size() < s.bodies[1].size());
    NIBBLER_VERIFY(s.bodies[1].compare(0, part.size(), part) == 0);

    slow.delayMs = 0;
    const ModelInstallResult resumed = runJob(s.options());
    NIBBLER_VERIFY(resumed.ok);
    NIBBLER_COMPARE(resumed.kept, 1);
    NIBBLER_COMPARE(resumed.downloaded, 2);
    NIBBLER_VERIFY(s.isInPlace(1));
    const auto requests = s.host.requestsFor(s.file(1));
    NIBBLER_COMPARE(requests.back().header("range"), "bytes=" + std::to_string(part.size()) + "-");
}

// Cancelled while copying from a source folder: no .part and nothing
// under the final name.
NIBBLER_TEST_CASE(cancelsACopyCleanly)
{
    Setup s;
    const std::string source = s.base + "/source";
    NIBBLER_VERIFY(writeFile(source + "/" + s.file(0).name, s.bodies[0]));
    ModelInstallOptions options = s.options();
    options.sourceFolder = source;
    options.link = false;
    bool cancel = false;
    const ModelInstallResult result = ModelInstaller::run(
        options,
        [&](const ModelInstallProgress& p) {
            if (p.phase == Phase::Copying)
                cancel = true;
        },
        [&] { return cancel; });
    NIBBLER_VERIFY(result.cancelled);
    NIBBLER_VERIFY(!Paths::isFile(s.dest(0)));
    NIBBLER_VERIFY(!Paths::isFile(s.dest(0) + ".part"));
    NIBBLER_COMPARE(s.host.requestCount(), 0);
}

// A job that cannot fit on the volume says so before it fetches anything.
NIBBLER_TEST_CASE(refusesWhenTheDiskIsTooSmall)
{
    Setup s;
    ModelFile huge = makeFile("m", "huge.safetensors", "x");
    huge.size = int64_t(1) << 50;
    s.manifest.files.push_back(huge);

    Recorder recorder;
    const ModelInstallResult result = runJob(s.options(), &recorder);
    NIBBLER_VERIFY(!result.ok);
    NIBBLER_VERIFY(result.error.find("not enough free space") != std::string::npos);
    NIBBLER_COMPARE(s.host.requestCount(), 0);
    NIBBLER_COMPARE(result.failed.size(), size_t(4));
    NIBBLER_COMPARE(recorder.reports.back().phase, Phase::Done);
}

// A source folder that is not there is an error, not a silent download.
NIBBLER_TEST_CASE(refusesAMissingSourceFolder)
{
    Setup s;
    ModelInstallOptions options = s.options();
    options.sourceFolder = s.base + "/nowhere";
    const ModelInstallResult result = runJob(options);
    NIBBLER_VERIFY(!result.ok);
    NIBBLER_VERIFY(!result.error.empty());
    NIBBLER_COMPARE(s.host.requestCount(), 0);
}

// inspect(): what is there and what the cache vouches for, without
// hashing.
NIBBLER_TEST_CASE(inspectCountsPresentAndTrustedFiles)
{
    Setup s;
    ModelInstaller::Status before = ModelInstaller::inspect(s.layout, s.manifest);
    NIBBLER_COMPARE(before.files, 3);
    NIBBLER_COMPARE(before.present, 0);
    NIBBLER_COMPARE(before.bytesTotal, s.totalBytes());
    NIBBLER_VERIFY(!before.complete());

    NIBBLER_VERIFY(runJob(s.options()).ok);
    const ModelInstaller::Status after = ModelInstaller::inspect(s.layout, s.manifest);
    NIBBLER_COMPARE(after.present, 3);
    NIBBLER_COMPARE(after.trusted, 3);
    NIBBLER_COMPARE(after.bytesPresent, s.totalBytes());
    NIBBLER_COMPARE(after.bytesTrusted, s.totalBytes());
    NIBBLER_VERIFY(after.complete());

    // Rewritten with the same bytes: there, but no longer vouched for.
    NIBBLER_VERIFY(Paths::writeFileAtomically(s.dest(2), s.bodies[2]));
    NIBBLER_VERIFY(moveWriteTimeOn(s.dest(2)));
    const ModelInstaller::Status touched = ModelInstaller::inspect(s.layout, s.manifest);
    NIBBLER_COMPARE(touched.present, 3);
    NIBBLER_COMPARE(touched.trusted, 2);
    NIBBLER_COMPARE(touched.bytesTrusted,
                    s.totalBytes() - static_cast<int64_t>(s.bodies[2].size()));
    NIBBLER_VERIFY(!touched.complete());
}

// inspect() counts what a stopped download left in its .part, as the
// download resumes from it -- but not a .part longer than its file, which
// the download starts over.
NIBBLER_TEST_CASE(inspectCountsTheStoppedDownloads)
{
    Setup s;
    const size_t have = s.bodies[0].size() / 2;
    NIBBLER_VERIFY(have > 0);
    NIBBLER_VERIFY(writeFile(s.dest(0) + ".part", s.bodies[0].substr(0, have)));
    NIBBLER_VERIFY(writeFile(s.dest(1) + ".part", s.bodies[1] + "too long"));

    const ModelInstaller::Status status = ModelInstaller::inspect(s.layout, s.manifest);
    NIBBLER_COMPARE(status.present, 0);
    NIBBLER_COMPARE(status.bytesPresent, int64_t(0));
    NIBBLER_COMPARE(status.bytesPartial, static_cast<int64_t>(have));

    // A file that is there counts as there, whatever .part lies beside it.
    NIBBLER_VERIFY(writeFile(s.dest(0), s.bodies[0]));
    const ModelInstaller::Status whole = ModelInstaller::inspect(s.layout, s.manifest);
    NIBBLER_COMPARE(whole.present, 1);
    NIBBLER_COMPARE(whole.bytesPartial, int64_t(0));
}

// scanSource(): by name and size, anywhere under the folder, never inside
// the target's own models folder.
NIBBLER_TEST_CASE(scanSourceFindsFilesByNameAndSize)
{
    Setup s;
    const std::string source = s.base + "/source";
    NIBBLER_VERIFY(writeFile(source + "/deep/er/" + s.file(0).name, s.bodies[0]));
    // Another case of the name is the same file on Windows.
    std::string upper = s.file(1).name;
    for (char& c : upper)
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    NIBBLER_VERIFY(writeFile(source + "/" + upper, s.bodies[1]));
    // The wrong size: no candidate.
    NIBBLER_VERIFY(writeFile(source + "/" + s.file(2).name, "too short"));

    ModelInstaller::SourceScan scan = ModelInstaller::scanSource(source, s.manifest, s.layout);
    NIBBLER_COMPARE(scan.found, 2);
    NIBBLER_COMPARE(scan.bytes, static_cast<int64_t>(s.bodies[0].size() + s.bodies[1].size()));
    NIBBLER_COMPARE(scan.sameVolume, 2);
    NIBBLER_COMPARE(scan.missing, std::vector<std::string> { s.file(2).key() });
    // Nothing is in place: what was found is what a job would take.
    NIBBLER_COMPARE(scan.inPlace, 0);
    NIBBLER_COMPARE(scan.toTake, 2);
    NIBBLER_COMPARE(scan.bytesToTake, scan.bytes);

    // The target's own files, under a folder picked above them, do not
    // count as found: they are in place.
    NIBBLER_VERIFY(writeFile(s.dest(2), s.bodies[2]));
    scan = ModelInstaller::scanSource(s.base, s.manifest, s.layout);
    NIBBLER_COMPARE(scan.found, 2);
    NIBBLER_COMPARE(scan.missing, std::vector<std::string> { s.file(2).key() });
    NIBBLER_COMPARE(scan.inPlace, 1);
    NIBBLER_COMPARE(scan.toTake, 2);

    // A file in place that the folder has too is not taken from it.
    NIBBLER_VERIFY(writeFile(s.dest(0), s.bodies[0]));
    scan = ModelInstaller::scanSource(source, s.manifest, s.layout);
    NIBBLER_COMPARE(scan.found, 2);
    NIBBLER_COMPARE(scan.inPlace, 2);
    NIBBLER_COMPARE(scan.toTake, 1);
    NIBBLER_COMPARE(scan.bytesToTake, static_cast<int64_t>(s.bodies[1].size()));

    const ModelInstaller::SourceScan none =
        ModelInstaller::scanSource(s.base + "/nowhere", s.manifest, s.layout);
    NIBBLER_COMPARE(none.found, 0);
    NIBBLER_COMPARE(none.missing.size(), size_t(3));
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
    Host::File& slow = s.host.serve(s.file(0), s.bodies[0]);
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

namespace {

ModelFile servedFile(Setup& s, const std::string& repo, const std::string& name,
                     const std::string& body)
{
    ModelFile file = makeFile("m", name, body);
    file.repo = repo;
    s.host.serve(file, body);
    return file;
}

// The Setup's manifest with a choice of checkpoint for its folder m, as the
// server's models.json has one: "rx" -- what "files" has for m, and a
// second shard -- and "nv", the default and first, with a config.json of
// another size and one shard of its own. Every file is served.
ModelManifest withCheckpoints(Setup& s)
{
    ModelManifest manifest = s.manifest;
    ModelCheckpoints choice;
    choice.dir = "m";
    choice.defaultId = "nv";
    ModelCheckpoint nv;
    nv.id = "nv";
    nv.name = "NV";
    nv.files.push_back(servedFile(s, "nv/m", "config.json", pattern(5 * 1024 + 1, 7)));
    nv.files.push_back(
        servedFile(s, "nv/m", "model-00001-of-00001.safetensors", pattern(900 * 1024 + 5, 8)));
    ModelCheckpoint rx;
    rx.id = "rx";
    rx.name = "RX";
    rx.files.push_back(s.file(1));
    rx.files.push_back(s.file(0));
    rx.files.push_back(
        servedFile(s, "org/m", "model-00002-of-00002.safetensors", pattern(200 * 1024 + 9, 9)));
    choice.choices = { nv, rx };
    manifest.checkpoints = choice;
    return manifest;
}

// Writes a file of `file`'s size (not its bytes) where it goes.
bool writeOfSize(const Setup& s, const ModelFile& file)
{
    return writeFile(s.layout.modelsDir() + "/" + file.dir + "/" + file.name,
                     std::string(static_cast<size_t>(file.size), 'x'));
}

} // namespace

// The checkpoint to keep is the first whose files are all there with
// their size, as install.ps1 picks it; with none, the default; with no
// choice offered, none.
NIBBLER_TEST_CASE(preselectsTheCheckpointInPlace)
{
    Setup s;
    const ModelManifest manifest = withCheckpoints(s);
    const ModelCheckpoint& nv = manifest.checkpoints->choices[0];
    const ModelCheckpoint& rx = manifest.checkpoints->choices[1];

    NIBBLER_COMPARE(ModelInstaller::checkpointInPlace(s.layout, manifest), std::string());
    NIBBLER_COMPARE(ModelInstaller::preferredCheckpoint(s.layout, manifest), std::string("nv"));
    NIBBLER_COMPARE(ModelInstaller::preferredCheckpoint(s.layout, s.manifest), std::string());

    // Half of rx: still the default.
    NIBBLER_VERIFY(writeOfSize(s, rx.files[0]));
    NIBBLER_VERIFY(writeOfSize(s, rx.files[1]));
    NIBBLER_COMPARE(ModelInstaller::checkpointInPlace(s.layout, manifest), std::string());
    NIBBLER_COMPARE(ModelInstaller::preferredCheckpoint(s.layout, manifest), std::string("nv"));

    // All of rx, though not checked: rx.
    NIBBLER_VERIFY(writeOfSize(s, rx.files[2]));
    NIBBLER_COMPARE(ModelInstaller::checkpointInPlace(s.layout, manifest), std::string("rx"));
    NIBBLER_COMPARE(ModelInstaller::preferredCheckpoint(s.layout, manifest), std::string("rx"));
    // A shard of the wrong size is not there.
    NIBBLER_VERIFY(writeFile(s.dest(0), "short"));
    NIBBLER_COMPARE(ModelInstaller::preferredCheckpoint(s.layout, manifest), std::string("nv"));

    // All of nv, whose config.json is not rx's: nv, and rx no longer.
    for (const ModelFile& file : nv.files)
        NIBBLER_VERIFY(writeOfSize(s, file));
    NIBBLER_VERIFY(writeOfSize(s, rx.files[1]));
    NIBBLER_COMPARE(ModelInstaller::checkpointInPlace(s.layout, manifest), std::string("nv"));
    NIBBLER_COMPARE(ModelInstaller::preferredCheckpoint(s.layout, manifest), std::string("nv"));
}

// Installing the other checkpoint gets its files and, once all of them
// are in place, removes the first one's shards and the cache's word on
// them; the files outside the checkpoint folder are kept. A switch that
// fails part way removes nothing.
NIBBLER_TEST_CASE(switchingCheckpointsRemovesTheOtherShards)
{
    Setup s;
    const ModelManifest manifest = withCheckpoints(s);
    const std::string m = s.layout.modelsDir() + "/m/";
    ModelInstallOptions options = s.options();

    options.manifest = manifest.withCheckpoint("rx");
    const ModelInstallResult rx = runJob(options);
    NIBBLER_VERIFY(rx.ok);
    NIBBLER_COMPARE(rx.downloaded, 4);
    NIBBLER_COMPARE(ModelInstaller::checkpointInPlace(s.layout, manifest), std::string("rx"));
    NIBBLER_VERIFY(ModelInstaller::inspect(s.layout, manifest.withCheckpoint("rx")).complete());
    NIBBLER_VERIFY(!ModelInstaller::inspect(s.layout, manifest.withCheckpoint("nv")).complete());

    options.manifest = manifest.withCheckpoint("nv");
    Recorder recorder;
    const ModelInstallResult nv = runJob(options, &recorder);
    NIBBLER_VERIFY(nv.ok);
    // The drafter's file stays; config.json is nv's own.
    NIBBLER_COMPARE(nv.kept, 1);
    NIBBLER_COMPARE(nv.downloaded, 2);
    NIBBLER_COMPARE(recorder.reports.back().fileCount, 3);
    NIBBLER_VERIFY(Paths::isFile(m + "model-00001-of-00001.safetensors"));
    NIBBLER_COMPARE(readFile(m + "config.json"), pattern(5 * 1024 + 1, 7));
    NIBBLER_VERIFY(!Paths::isFile(m + "model-00001-of-00002.safetensors"));
    NIBBLER_VERIFY(!Paths::isFile(m + "model-00002-of-00002.safetensors"));
    NIBBLER_VERIFY(s.isInPlace(2));
    NIBBLER_COMPARE(ModelInstaller::checkpointInPlace(s.layout, manifest), std::string("nv"));
    NIBBLER_VERIFY(ModelInstaller::inspect(s.layout, manifest.withCheckpoint("nv")).complete());
    VerifiedCache cache;
    NIBBLER_VERIFY(cache.load(s.layout.verifiedCacheFile()));
    NIBBLER_COMPARE(cache.size(), size_t(3));
    NIBBLER_VERIFY(!cache.contains("m/model-00001-of-00002.safetensors"));

    // Back to rx, its second shard served wrong: nv's shard stays, and the
    // cache still vouches for it.
    s.host.serve(manifest.checkpoints->choices[1].files[2],
                 pattern(200 * 1024 + 9, 10));
    options.manifest = manifest.withCheckpoint("rx");
    const ModelInstallResult back = runJob(options);
    NIBBLER_VERIFY(!back.ok);
    NIBBLER_COMPARE(back.failed,
                    std::vector<std::string> { "m/model-00002-of-00002.safetensors" });
    NIBBLER_VERIFY(Paths::isFile(m + "model-00001-of-00001.safetensors"));
    NIBBLER_VERIFY(Paths::isFile(m + "model-00001-of-00002.safetensors"));
    VerifiedCache after;
    NIBBLER_VERIFY(after.load(s.layout.verifiedCacheFile()));
    NIBBLER_VERIFY(after.contains("m/model-00001-of-00001.safetensors"));
}

// The room a job needs is that of the checkpoint chosen: a checkpoint too
// large for the disk is refused, the other one installs.
NIBBLER_TEST_CASE(theSpaceCheckCountsTheChosenCheckpoint)
{
    Setup s;
    ModelManifest manifest = withCheckpoints(s);
    ModelFile huge = makeFile("m", "model-00002-of-00002.safetensors", "x");
    huge.size = int64_t(1) << 50;
    manifest.checkpoints->choices[0].files.push_back(huge);
    ModelInstallOptions options = s.options();

    options.manifest = manifest.withCheckpoint("nv");
    const ModelInstallResult refused = runJob(options);
    NIBBLER_VERIFY(!refused.ok);
    NIBBLER_VERIFY(refused.error.find("not enough free space") != std::string::npos);
    NIBBLER_COMPARE(s.host.requestCount(), 0);

    options.manifest = manifest.withCheckpoint("rx");
    NIBBLER_VERIFY(runJob(options).ok);
}

// ---------------------------------------------------------------------
// The checkpoint's files in a folder of the user's own (the model folder)
// ---------------------------------------------------------------------

namespace {

// The Setup's folder m (files 0 and 1) in `folder`.
ModelFolder modelFolder(const std::string& folder)
{
    ModelFolder place;
    place.dir = "m";
    place.folder = folder;
    return place;
}

bool isCachedAt(const Setup& s, size_t i, const std::string& path)
{
    VerifiedCache cache;
    cache.load(s.layout.verifiedCacheFile());
    return cache.isVerified(s.file(i).key(), path, s.file(i).sha256);
}

#ifdef _WIN32
bool isDirectoryAt(const std::string& path)
{
    const DWORD attributes = GetFileAttributesW(toWide(path).c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY);
}
#else
bool isDirectoryAt(const std::string& path)
{
    struct stat info {};
    return stat(path.c_str(), &info) == 0 && S_ISDIR(info.st_mode);
}
#endif

} // namespace

// Files that are in the model folder already are checked where they are:
// nothing is copied into the models folder, nothing downloaded that the
// folder has, the cache vouches for the folder's files, and what else is
// in the folder is not touched. The files outside the checkpoint's folder
// go to the models folder as ever.
NIBBLER_TEST_CASE(aModelFolderIsUsedWhereItIs)
{
    Setup s;
    const std::string mine = s.base + "/mine/checkpoint";
    NIBBLER_VERIFY(writeFile(mine + "/" + s.file(0).name, s.bodies[0]));
    NIBBLER_VERIFY(writeFile(mine + "/" + s.file(1).name, s.bodies[1]));
    NIBBLER_VERIFY(writeFile(mine + "/README.md", "the user's"));
    NIBBLER_VERIFY(writeFile(mine + "/sub/notes.safetensors", "below, not beside"));
    const ModelFolder place = modelFolder(mine);

    ModelInstaller::Status before = ModelInstaller::inspect(s.layout, s.manifest, place);
    NIBBLER_COMPARE(before.files, 3);
    NIBBLER_COMPARE(before.present, 2);
    NIBBLER_COMPARE(before.trusted, 0);
    NIBBLER_VERIFY(!before.complete());
    NIBBLER_COMPARE(ModelInstaller::inspect(s.layout, s.manifest).present, 0);

    ModelInstallOptions options = s.options();
    options.modelFolder = place;
    Recorder recorder;
    const ModelInstallResult result = runJob(options, &recorder);
    NIBBLER_VERIFY(result.ok);
    NIBBLER_COMPARE(result.kept, 2);
    NIBBLER_COMPARE(result.copied, 0);
    NIBBLER_COMPARE(result.linked, 0);
    NIBBLER_COMPARE(result.downloaded, 1);
    NIBBLER_COMPARE(s.host.requestCount(), 1);
    NIBBLER_COMPARE(s.host.requestsFor(s.file(2)).size(), size_t(1));
    checkProgress(recorder, true);
    // The folder's two files hashed, the third downloaded.
    NIBBLER_COMPARE(recorder.reports.back().bytesTotal, s.totalBytes());
    NIBBLER_VERIFY(recorder.saw(Phase::Checking, s.file(0).key()));

    // Nothing of the checkpoint in the models folder; the drafter is.
    NIBBLER_VERIFY(!Paths::isFile(s.dest(0)));
    NIBBLER_VERIFY(!Paths::isFile(s.dest(1)));
    NIBBLER_VERIFY(s.isInPlace(2));
    // One name each: used, not linked.
    NIBBLER_COMPARE(linkCount(mine + "/" + s.file(0).name), 1);
    NIBBLER_COMPARE(readFile(mine + "/" + s.file(0).name), s.bodies[0]);
    NIBBLER_COMPARE(readFile(mine + "/README.md"), std::string("the user's"));
    NIBBLER_COMPARE(readFile(mine + "/sub/notes.safetensors"), std::string("below, not beside"));

    // The cache: the same keys, the stamps those of the folder's files.
    NIBBLER_VERIFY(isCachedAt(s, 0, mine + "/" + s.file(0).name));
    NIBBLER_VERIFY(isCachedAt(s, 1, mine + "/" + s.file(1).name));
    NIBBLER_VERIFY(s.isCached(2));
    const ModelInstaller::Status after = ModelInstaller::inspect(s.layout, s.manifest, place);
    NIBBLER_VERIFY(after.complete());
    NIBBLER_COMPARE(after.trusted, 3);
    NIBBLER_VERIFY(!ModelInstaller::inspect(s.layout, s.manifest).complete());

    // Again: nothing is read.
    Recorder again;
    const ModelInstallResult kept = runJob(options, &again);
    NIBBLER_VERIFY(kept.ok);
    NIBBLER_COMPARE(kept.kept, 3);
    NIBBLER_COMPARE(s.host.requestCount(), 1);
    NIBBLER_COMPARE(again.reports.back().bytesTotal, int64_t(0));

    // The models folder's own, named as the model folder, is no model
    // folder: the files go where they always went.
    ModelInstallOptions own = s.options();
    own.modelFolder = modelFolder(s.layout.modelsDir() + "/m");
    NIBBLER_VERIFY(runJob(own).ok);
    NIBBLER_VERIFY(s.isInPlace(0));
    NIBBLER_VERIFY(s.isInPlace(1));
}

// A model folder that is not there is made, and its files downloaded into
// it, the .part beside each; a stopped download resumes there; a wrong
// file there is the user's, left as it is and named, and replaced there
// only with the user's word.
NIBBLER_TEST_CASE(aModelFolderTakesItsDownloads)
{
    Setup s;
    const std::string mine = s.base + "/other drive/models/chosen";
    const std::string first = mine + "/" + s.file(0).name;
    const std::string second = mine + "/" + s.file(1).name;
    const size_t have = 500 * 1024;
    NIBBLER_VERIFY(writeFile(first + ".part", s.bodies[0].substr(0, have)));
    ModelInstallOptions options = s.options();
    options.modelFolder = modelFolder(mine);

    // The stopped download counts for the look, as in the models folder.
    NIBBLER_COMPARE(ModelInstaller::inspect(s.layout, s.manifest, options.modelFolder).bytesPartial,
                    static_cast<int64_t>(have));

    Recorder recorder;
    const ModelInstallResult result = runJob(options, &recorder);
    NIBBLER_VERIFY(result.ok);
    NIBBLER_COMPARE(result.downloaded, 3);
    NIBBLER_COMPARE(readFile(first), s.bodies[0]);
    NIBBLER_COMPARE(readFile(second), s.bodies[1]);
    NIBBLER_VERIFY(!Paths::isFile(first + ".part"));
    NIBBLER_VERIFY(!Paths::isFile(second + ".part"));
    NIBBLER_VERIFY(!isDirectoryAt(s.layout.modelsDir() + "/m"));
    NIBBLER_VERIFY(s.isInPlace(2));
    const auto requests = s.host.requestsFor(s.file(0));
    NIBBLER_COMPARE(requests.size(), size_t(1));
    NIBBLER_COMPARE(requests.front().header("range"), "bytes=" + std::to_string(have) + "-");
    checkProgress(recorder, true);
    NIBBLER_VERIFY(isCachedAt(s, 0, first));
    NIBBLER_VERIFY(ModelInstaller::inspect(s.layout, s.manifest, options.modelFolder).complete());

    // The right size with the wrong bytes, and the wrong size: both are
    // the user's now, left as they are and named; nothing is fetched for
    // them, and the rest is done.
    const std::string wrong = pattern(s.bodies[0].size(), 9);
    NIBBLER_VERIFY(writeFile(first, wrong));
    NIBBLER_VERIFY(moveWriteTimeOn(first));
    NIBBLER_VERIFY(writeFile(second, "short"));
    const int asked = s.host.requestCount();
    Recorder leaving;
    const ModelInstallResult left = runJob(options, &leaving);
    NIBBLER_VERIFY(!left.ok);
    NIBBLER_VERIFY(!left.cancelled);
    NIBBLER_COMPARE(left.differing, (std::vector<std::string> { s.file(0).key(), s.file(1).key() }));
    NIBBLER_COMPARE(left.failed, left.differing);
    NIBBLER_COMPARE(left.kept, 1);
    NIBBLER_COMPARE(left.downloaded, 0);
    NIBBLER_COMPARE(readFile(first), wrong);
    NIBBLER_COMPARE(readFile(second), std::string("short"));
    NIBBLER_VERIFY(!Paths::isFile(first + ".part"));
    NIBBLER_VERIFY(!Paths::isFile(second + ".part"));
    NIBBLER_COMPARE(s.host.requestCount(), asked);
    NIBBLER_VERIFY(!isCachedAt(s, 0, first));
    NIBBLER_VERIFY(left.error.find("2 files in") != std::string::npos);
    NIBBLER_VERIFY(left.error.find(s.file(0).name) != std::string::npos);
    NIBBLER_VERIFY(left.error.find("chosen") != std::string::npos);
    checkProgress(leaving, true);
    NIBBLER_VERIFY(!ModelInstaller::inspect(s.layout, s.manifest, options.modelFolder).complete());

    // The user's word for one of them: that one is replaced, the other
    // still left.
    options.replaceInModelFolder = { s.file(1).key() };
    const ModelInstallResult one = runJob(options);
    NIBBLER_VERIFY(!one.ok);
    NIBBLER_COMPARE(one.differing, std::vector<std::string> { s.file(0).key() });
    NIBBLER_COMPARE(one.downloaded, 1);
    NIBBLER_COMPARE(readFile(first), wrong);
    NIBBLER_COMPARE(readFile(second), s.bodies[1]);
    NIBBLER_VERIFY(one.error.find(s.file(0).name) != std::string::npos);

    // For both, a key spelled in another case as well: both replaced,
    // there.
    options.replaceInModelFolder = { "M/" + s.file(0).name, s.file(1).key() };
    NIBBLER_VERIFY(writeFile(second, "short"));
    const ModelInstallResult repaired = runJob(options);
    NIBBLER_VERIFY(repaired.ok);
    NIBBLER_COMPARE(repaired.downloaded, 2);
    NIBBLER_COMPARE(repaired.kept, 1);
    NIBBLER_COMPARE(readFile(first), s.bodies[0]);
    NIBBLER_COMPARE(readFile(second), s.bodies[1]);
    NIBBLER_VERIFY(isCachedAt(s, 0, first));
    NIBBLER_VERIFY(isCachedAt(s, 1, second));
    NIBBLER_VERIFY(!isDirectoryAt(s.layout.modelsDir() + "/m"));
}

// A folder that holds a *.safetensors the checkpoint does not name is no
// model folder: the server would load that file too, and it is the
// user's, not the job's to delete. The job is refused before it touches
// anything, there or in the installation.
NIBBLER_TEST_CASE(aModelFolderWithOtherWeightsIsRefused)
{
    Setup s;
    const ModelManifest manifest = withCheckpoints(s);
    const ModelManifest nv = manifest.withCheckpoint("nv");
    const std::string mine = s.base + "/mine";
    // nv's two files, and rx's shard beside them.
    NIBBLER_VERIFY(writeFile(mine + "/config.json", pattern(5 * 1024 + 1, 7)));
    NIBBLER_VERIFY(writeFile(mine + "/model-00001-of-00001.safetensors", pattern(900 * 1024 + 5, 8)));
    NIBBLER_VERIFY(writeFile(mine + "/Model-00001-of-00002.SafeTensors", s.bodies[0]));
    NIBBLER_VERIFY(writeFile(mine + "/zz.safetensors.part", "a download of the user's"));

    NIBBLER_COMPARE(ModelInstaller::foreignWeights(mine, nv, "m"),
                    std::string("Model-00001-of-00002.SafeTensors"));
    // A .part is not loaded, and the folder's own files are no strangers.
    NIBBLER_COMPARE(ModelInstaller::foreignWeights(mine, manifest.withCheckpoint("rx"), "m"),
                    std::string("model-00001-of-00001.safetensors"));
    NIBBLER_COMPARE(ModelInstaller::foreignWeights(s.base + "/nowhere", nv, "m"), std::string());

    ModelInstallOptions options = s.options();
    options.manifest = nv;
    options.modelFolder = modelFolder(mine);
    Recorder recorder;
    const ModelInstallResult result = runJob(options, &recorder);
    NIBBLER_VERIFY(!result.ok);
    NIBBLER_VERIFY(!result.cancelled);
    NIBBLER_VERIFY(result.error.find("Model-00001-of-00002.SafeTensors") != std::string::npos);
    NIBBLER_VERIFY(result.error.find("mine") != std::string::npos);
    NIBBLER_COMPARE(recorder.reports.back().phase, Phase::Done);
    NIBBLER_COMPARE(s.host.requestCount(), 0);
    // Nothing deleted there, nothing fetched here.
    NIBBLER_COMPARE(readFile(mine + "/Model-00001-of-00002.SafeTensors"), s.bodies[0]);
    NIBBLER_VERIFY(Paths::isFile(mine + "/zz.safetensors.part"));
    NIBBLER_VERIFY(Paths::isFile(mine + "/model-00001-of-00001.safetensors"));
    NIBBLER_VERIFY(!Paths::isFile(s.dest(2)));

    // Without the stranger the same folder is taken, and the user's .part
    // stays where it is.
    NIBBLER_VERIFY(removeFile(mine + "/Model-00001-of-00002.SafeTensors"));
    const ModelInstallResult taken = runJob(options);
    NIBBLER_VERIFY(taken.ok);
    NIBBLER_COMPARE(taken.kept, 2);
    NIBBLER_COMPARE(taken.downloaded, 1);
    NIBBLER_VERIFY(Paths::isFile(mine + "/zz.safetensors.part"));
}

// The copy of the checkpoint in the models folder goes once every file of
// the model folder is in place and checked, and not before: a job that
// fails part way leaves the copy whole. What is not a file of a
// checkpoint stays there. The copy's files are taken rather than
// downloaded again where the folder lacks them.
NIBBLER_TEST_CASE(theCopyInTheModelsFolderGoesOnceTheFolderIsRight)
{
    Setup s;
    const ModelManifest manifest = withCheckpoints(s);
    const ModelCheckpoint& nvChoice = manifest.checkpoints->choices[0];
    const std::string m = s.layout.modelsDir() + "/m/";
    std::vector<std::string> names;
    for (const ModelCheckpoint& choice : manifest.checkpoints->choices)
        for (const ModelFile& file : choice.files)
            names.push_back(file.name);

    // nv installed the usual way, with what a stopped switch to rx left.
    ModelInstallOptions options = s.options();
    options.manifest = manifest.withCheckpoint("nv");
    NIBBLER_VERIFY(runJob(options).ok);
    NIBBLER_VERIFY(writeFile(m + "model-00002-of-00002.safetensors.part", "half of rx"));
    NIBBLER_VERIFY(writeFile(m + "config.json.part", "half a config"));
    NIBBLER_VERIFY(writeFile(m + "notes.txt", "kept"));
    const int64_t copyBytes = nvChoice.totalBytes() + 10 + 13;
    NIBBLER_COMPARE(ModelInstaller::ownCopyBytes(s.layout, "m", names), copyBytes);
    const int requests = s.host.requestCount();

    // The folder has nv's config.json only; the shard would come from the
    // copy, but the copy's shard is not right and neither is the host's:
    // the job fails, and the copy is as it was.
    const std::string mine = s.base + "/mine";
    NIBBLER_VERIFY(writeFile(mine + "/config.json", pattern(5 * 1024 + 1, 7)));
    const std::string shardBody = pattern(900 * 1024 + 5, 8);
    NIBBLER_VERIFY(writeFile(m + "model-00001-of-00001.safetensors", pattern(shardBody.size(), 99)));
    s.host.serve(nvChoice.files[1], pattern(shardBody.size(), 98));
    options.modelFolder = modelFolder(mine);
    options.ownCopyNames = names;
    const ModelInstallResult failed = runJob(options);
    NIBBLER_VERIFY(!failed.ok);
    NIBBLER_COMPARE(failed.failed, std::vector<std::string> { "m/model-00001-of-00001.safetensors" });
    NIBBLER_VERIFY(Paths::isFile(m + "config.json"));
    NIBBLER_VERIFY(Paths::isFile(m + "model-00001-of-00001.safetensors"));
    NIBBLER_VERIFY(Paths::isFile(m + "model-00002-of-00002.safetensors.part"));
    NIBBLER_VERIFY(!Paths::isFile(mine + "/model-00001-of-00001.safetensors"));

    // The copy's shard right again: it is taken from there (a hard link,
    // on one volume), nothing is downloaded, and then the copy goes --
    // its files, the stopped downloads, not the notes.
    NIBBLER_VERIFY(writeFile(m + "model-00001-of-00001.safetensors", shardBody));
    const int before = s.host.requestCount();
    NIBBLER_VERIFY(before > requests);
    const ModelInstallResult moved = runJob(options);
    NIBBLER_VERIFY(moved.ok);
    NIBBLER_COMPARE(moved.kept, 2);
    NIBBLER_COMPARE(moved.linked, 1);
    NIBBLER_COMPARE(moved.downloaded, 0);
    NIBBLER_COMPARE(s.host.requestCount(), before);
    NIBBLER_COMPARE(readFile(mine + "/model-00001-of-00001.safetensors"), shardBody);
    NIBBLER_COMPARE(linkCount(mine + "/model-00001-of-00001.safetensors"), 1);
    NIBBLER_VERIFY(!Paths::isFile(m + "config.json"));
    NIBBLER_VERIFY(!Paths::isFile(m + "model-00001-of-00001.safetensors"));
    NIBBLER_VERIFY(!Paths::isFile(m + "model-00002-of-00002.safetensors.part"));
    NIBBLER_VERIFY(!Paths::isFile(m + "config.json.part"));
    NIBBLER_COMPARE(readFile(m + "notes.txt"), std::string("kept"));
    NIBBLER_COMPARE(ModelInstaller::ownCopyBytes(s.layout, "m", names), int64_t(0));
    NIBBLER_VERIFY(s.isInPlace(2));
    NIBBLER_COMPARE(ModelInstaller::checkpointInPlace(s.layout, manifest), std::string());
    NIBBLER_COMPARE(ModelInstaller::checkpointInPlace(s.layout, manifest, mine), std::string("nv"));
    NIBBLER_COMPARE(ModelInstaller::preferredCheckpoint(s.layout, manifest, mine),
                    std::string("nv"));
    NIBBLER_VERIFY(ModelInstaller::inspect(s.layout, options.manifest, options.modelFolder).complete());

    // With nothing else in it, the folder goes too.
    NIBBLER_VERIFY(removeFile(m + "notes.txt"));
    NIBBLER_VERIFY(writeFile(m + "config.json", "a copy again"));
    NIBBLER_VERIFY(runJob(options).ok);
    NIBBLER_VERIFY(!isDirectoryAt(s.layout.modelsDir() + "/m"));
    NIBBLER_VERIFY(isDirectoryAt(s.layout.modelsDir() + "/d"));
}

// Back to the models folder: its files are taken from the model folder,
// given as the source, and the model folder's files stay as they are.
NIBBLER_TEST_CASE(backToTheModelsFolderLeavesTheModelFolderAlone)
{
    Setup s;
    const std::string mine = s.base + "/mine";
    ModelInstallOptions options = s.options();
    options.modelFolder = modelFolder(mine);
    NIBBLER_VERIFY(runJob(options).ok);
    NIBBLER_VERIFY(writeFile(mine + "/README.md", "the user's"));
    const int requests = s.host.requestCount();

    ModelInstallOptions back = s.options();
    back.sourceFolder = mine;
    back.link = false;
    const ModelInstallResult result = runJob(back);
    NIBBLER_VERIFY(result.ok);
    NIBBLER_COMPARE(result.copied, 2);
    NIBBLER_COMPARE(result.kept, 1);
    NIBBLER_COMPARE(s.host.requestCount(), requests);
    for (size_t i = 0; i < 3; ++i) {
        NIBBLER_VERIFY(s.isInPlace(i));
        NIBBLER_VERIFY(s.isCached(i));
    }
    NIBBLER_COMPARE(readFile(mine + "/" + s.file(0).name), s.bodies[0]);
    NIBBLER_COMPARE(readFile(mine + "/" + s.file(1).name), s.bodies[1]);
    NIBBLER_COMPARE(readFile(mine + "/README.md"), std::string("the user's"));
    NIBBLER_VERIFY(ModelInstaller::inspect(s.layout, s.manifest).complete());
}

// The look through a folder names the model folder in it: the one folder
// that holds the most of the checkpoint's files, however deep, with how
// many it has, and a file that rules it out.
NIBBLER_TEST_CASE(scanSourceFindsTheModelFolder)
{
    Setup s;
    const std::string picked = s.base + "/Models";
    const std::string whole = picked + "/vendor-checkpoint";
    NIBBLER_VERIFY(writeFile(whole + "/" + s.file(0).name, s.bodies[0]));
    NIBBLER_VERIFY(writeFile(whole + "/" + s.file(1).name, s.bodies[1]));
    // Another folder with one of them, and the drafter's file elsewhere.
    NIBBLER_VERIFY(writeFile(picked + "/a/" + s.file(1).name, s.bodies[1]));
    NIBBLER_VERIFY(writeFile(picked + "/drafter/" + s.file(2).name, s.bodies[2]));

    ModelInstaller::SourceScan scan =
        ModelInstaller::scanSource(picked, s.manifest, s.layout, {}, "m");
    NIBBLER_COMPARE(scan.found, 3);
    NIBBLER_COMPARE(scan.modelFolder, whole);
    NIBBLER_COMPARE(scan.modelFiles, 2);
    NIBBLER_COMPARE(scan.modelFound, 2);
    NIBBLER_COMPARE(scan.modelBytes, static_cast<int64_t>(s.bodies[0].size() + s.bodies[1].size()));
    NIBBLER_COMPARE(scan.foreign, std::string());

    // Asked about no folder, it names none.
    NIBBLER_COMPARE(ModelInstaller::scanSource(picked, s.manifest, s.layout).modelFolder,
                    std::string());

    // The folder itself picked: the same answer.
    scan = ModelInstaller::scanSource(whole, s.manifest, s.layout, {}, "m");
    NIBBLER_COMPARE(scan.modelFolder, whole);
    NIBBLER_COMPARE(scan.modelFound, 2);

    // Some of the files: the folder with them, and how many.
    NIBBLER_VERIFY(removeFile(whole + "/" + s.file(1).name));
    NIBBLER_VERIFY(removeFile(picked + "/a/" + s.file(1).name));
    scan = ModelInstaller::scanSource(picked, s.manifest, s.layout, {}, "m");
    NIBBLER_COMPARE(scan.modelFolder, whole);
    NIBBLER_COMPARE(scan.modelFound, 1);
    NIBBLER_COMPARE(scan.modelBytes, static_cast<int64_t>(s.bodies[0].size()));

    // Weights beside them that are not the checkpoint's.
    NIBBLER_VERIFY(writeFile(whole + "/other.safetensors", "another model"));
    scan = ModelInstaller::scanSource(picked, s.manifest, s.layout, {}, "m");
    NIBBLER_COMPARE(scan.foreign, std::string("other.safetensors"));

    // None of the checkpoint's files anywhere: no model folder.
    scan = ModelInstaller::scanSource(picked + "/drafter", s.manifest, s.layout, {}, "m");
    NIBBLER_COMPARE(scan.found, 1);
    NIBBLER_COMPARE(scan.modelFolder, std::string());
    NIBBLER_COMPARE(scan.modelFound, 0);
    NIBBLER_COMPARE(scan.modelFiles, 2);
}

// The side file left out (settings.json "w4": false): a job without it
// neither fetches nor removes it, the cache keeps its word on the copy
// that is there, and the model counts as in place without it. On again,
// that copy is kept as it is: no download and no hashing.
NIBBLER_TEST_CASE(aSideFileLeftOutStaysAndIsNotFetched)
{
    Setup s;
    s.add("w4", "dense-nvfp4.safetensors", pattern(200 * 1024 + 5, 4));
    NIBBLER_COMPARE(s.manifest.sideFiles().size(), size_t(1));

    // Turned off before anything is there: nothing of it is fetched.
    ModelInstallOptions off = s.options();
    off.manifest = s.manifest.withoutSideFile();
    off.leftOut = { s.file(3).key() };
    const ModelInstallResult first = runJob(off);
    NIBBLER_VERIFY(first.ok);
    NIBBLER_COMPARE(first.downloaded, 3);
    NIBBLER_VERIFY(!Paths::isFile(s.dest(3)));
    NIBBLER_COMPARE(static_cast<int>(s.host.requestsFor(s.file(3)).size()), 0);
    NIBBLER_VERIFY(ModelInstaller::inspect(s.layout, off.manifest).complete());
    NIBBLER_VERIFY(!ModelInstaller::inspect(s.layout, s.manifest).complete());
    const ModelInstaller::Status absent = ModelInstaller::inspect(s.layout, s.manifest.sideFileOnly());
    NIBBLER_COMPARE(absent.files, 1);
    NIBBLER_COMPARE(absent.present, 0);

    // On: the job of the whole list fetches only it.
    const int before = s.host.requestCount();
    const ModelInstallResult on = runJob(s.options());
    NIBBLER_VERIFY(on.ok);
    NIBBLER_COMPARE(on.downloaded, 1);
    NIBBLER_COMPARE(on.kept, 3);
    NIBBLER_COMPARE(s.host.requestCount(), before + 1);
    NIBBLER_VERIFY(s.isInPlace(3));
    NIBBLER_VERIFY(s.isCached(3));

    // Off again: the file stays, and so does the cache's word on it --
    // and on what else is not the job's, it does not.
    NIBBLER_VERIFY(writeFile(s.layout.modelsDir() + "/w4/other.safetensors", "not the job's"));
    const ModelInstallResult offAgain = runJob(off);
    NIBBLER_VERIFY(offAgain.ok);
    NIBBLER_COMPARE(offAgain.kept, 3);
    NIBBLER_VERIFY(s.isInPlace(3));
    NIBBLER_VERIFY(s.isCached(3));
    NIBBLER_VERIFY(Paths::isFile(s.layout.modelsDir() + "/w4/other.safetensors"));

    // Without `leftOut` the cache forgets it (the file itself stays: its
    // folder is not the job's either).
    ModelInstallOptions forgetful = off;
    forgetful.leftOut.clear();
    NIBBLER_VERIFY(runJob(forgetful).ok);
    NIBBLER_VERIFY(s.isInPlace(3));
    NIBBLER_VERIFY(!s.isCached(3));

    // On once more: kept after a hash, nothing downloaded.
    Recorder recorder;
    const ModelInstallResult back = runJob(s.options(), &recorder);
    NIBBLER_VERIFY(back.ok);
    NIBBLER_COMPARE(back.downloaded, 0);
    NIBBLER_COMPARE(back.kept, 4);
    NIBBLER_VERIFY(recorder.saw(Phase::Checking, s.file(3).key()));
    NIBBLER_VERIFY(s.isCached(3));
}

// ---------------------------------------------------------------------
// Files that differ from the manifest's: the user's are left, others
// accepted, and nothing is lost on the way to a replacement
// ---------------------------------------------------------------------

namespace {

// Whether the cache vouches for `path` as the version of file `i` whose
// digest is `digest`.
bool isCachedAs(const Setup& s, size_t i, const std::string& path, const std::string& digest)
{
    VerifiedCache cache;
    cache.load(s.layout.verifiedCacheFile());
    return cache.isVerified(s.file(i).key(), path, digest);
}

std::string digestOf(const std::string& body)
{
    return Sha256::hex(body.data(), body.size());
}

// The Setup's manifest as models.json writes it, with `also` as the first
// file's "sha256Also" where it is not empty, and no such key at all where
// it is.
std::string manifestJson(const Setup& s, const std::string& also)
{
    std::string files;
    for (size_t i = 0; i < s.manifest.files.size(); ++i) {
        const ModelFile& f = s.file(i);
        files += (i ? ", " : "") + std::string("{\"dir\": \"") + f.dir + "\", \"name\": \"" + f.name
               + "\", \"size\": " + std::to_string(f.size) + ", \"sha256\": \"" + f.sha256 + "\""
               + (i == 0 && !also.empty() ? ", \"sha256Also\": [\"" + also + "\"]" : std::string())
               + ", \"source\": {\"repo\": \"" + f.repo + "\", \"commit\": \"" + f.commit
               + "\", \"path\": \"" + f.path + "\"}}";
    }
    return "{\"format\": 1, \"files\": [" + files + "]}";
}

} // namespace

// The case of a checkpoint revised upstream: every file is in the model
// folder, one of the right size with other bytes, and the cache knows
// none of them. That one is left as it is and named; nothing is fetched
// for it; the rest is done. A word for another file does not touch it;
// the word for it replaces it there.
NIBBLER_TEST_CASE(aWrongFileInTheModelFolderIsLeftAndNamed)
{
    Setup s;
    const std::string mine = s.base + "/Models/checkpoint";
    const std::string first = mine + "/" + s.file(0).name;
    const std::string theirs = pattern(s.bodies[0].size(), 21);
    NIBBLER_VERIFY(writeFile(first, theirs));
    NIBBLER_VERIFY(writeFile(mine + "/" + s.file(1).name, s.bodies[1]));
    ModelInstallOptions options = s.options();
    options.modelFolder = modelFolder(mine);

    Recorder recorder;
    const ModelInstallResult left = runJob(options, &recorder);
    NIBBLER_VERIFY(!left.ok);
    NIBBLER_VERIFY(!left.cancelled);
    NIBBLER_COMPARE(left.differing, std::vector<std::string> { s.file(0).key() });
    NIBBLER_COMPARE(left.failed, left.differing);
    NIBBLER_COMPARE(left.kept, 1);
    NIBBLER_COMPARE(left.downloaded, 1);
    NIBBLER_COMPARE(readFile(first), theirs);
    NIBBLER_COMPARE(linkCount(first), 1);
    NIBBLER_VERIFY(!Paths::isFile(first + ".part"));
    NIBBLER_COMPARE(s.host.requestsFor(s.file(0)).size(), size_t(0));
    NIBBLER_VERIFY(!isCachedAt(s, 0, first));
    NIBBLER_VERIFY(!isCachedAs(s, 0, first, digestOf(theirs)));
    NIBBLER_VERIFY(isCachedAt(s, 1, mine + "/" + s.file(1).name));
    // The message names the file and the folder and says it was left.
    NIBBLER_VERIFY(left.error.find(s.file(0).name + " in ") != std::string::npos);
    NIBBLER_VERIFY(left.error.find(Paths::toNative(mine)) != std::string::npos);
    NIBBLER_VERIFY(left.error.find("left as it is") != std::string::npos);
    NIBBLER_VERIFY(left.error.find("could not be installed") == std::string::npos);
    checkProgress(recorder, true);
    NIBBLER_VERIFY(recorder.saw(Phase::Checking, s.file(0).key()));
    const ModelInstaller::Status status = ModelInstaller::inspect(s.layout, s.manifest, options.modelFolder);
    NIBBLER_COMPARE(status.present, 3);
    NIBBLER_COMPARE(status.trusted, 2);
    NIBBLER_VERIFY(!status.complete());

    // A word for another file only: left again, hashed again, kept.
    options.replaceInModelFolder = { s.file(1).key(), "m/another.safetensors" };
    const ModelInstallResult still = runJob(options);
    NIBBLER_VERIFY(!still.ok);
    NIBBLER_COMPARE(still.differing, std::vector<std::string> { s.file(0).key() });
    NIBBLER_COMPARE(still.kept, 2);
    NIBBLER_COMPARE(readFile(first), theirs);
    NIBBLER_COMPARE(s.host.requestsFor(s.file(0)).size(), size_t(0));

    // The word for it: downloaded there, in its place once checked.
    options.replaceInModelFolder = { s.file(0).key() };
    Recorder replacing;
    const ModelInstallResult replaced = runJob(options, &replacing);
    NIBBLER_VERIFY(replaced.ok);
    NIBBLER_VERIFY(replaced.differing.empty());
    NIBBLER_COMPARE(replaced.downloaded, 1);
    NIBBLER_COMPARE(replaced.kept, 2);
    NIBBLER_COMPARE(readFile(first), s.bodies[0]);
    NIBBLER_VERIFY(!Paths::isFile(first + ".part"));
    NIBBLER_VERIFY(isCachedAt(s, 0, first));
    NIBBLER_VERIFY(!isDirectoryAt(s.layout.modelsDir() + "/m"));
    checkProgress(replacing, true);
    NIBBLER_VERIFY(ModelInstaller::inspect(s.layout, s.manifest, options.modelFolder).complete());
}

// A file whose digest is one of the manifest's "sha256Also" is that file:
// kept where it is, in the models folder and in a model folder, recorded
// in the cache as the version it is, and not read again. A download still
// fetches the version of "sha256"; a candidate in a source folder may be
// the other one.
NIBBLER_TEST_CASE(anotherVersionTheManifestAcceptsIsKept)
{
    Setup s;
    const std::string other = pattern(s.bodies[0].size(), 23);
    s.manifest.files[0].sha256Also = { digestOf(other) };
    NIBBLER_VERIFY(writeFile(s.dest(0), other));

    Recorder recorder;
    const ModelInstallResult result = runJob(s.options(), &recorder);
    NIBBLER_VERIFY(result.ok);
    NIBBLER_COMPARE(result.kept, 1);
    NIBBLER_COMPARE(result.downloaded, 2);
    NIBBLER_COMPARE(s.host.requestsFor(s.file(0)).size(), size_t(0));
    NIBBLER_COMPARE(readFile(s.dest(0)), other);
    NIBBLER_VERIFY(isCachedAs(s, 0, s.dest(0), digestOf(other)));
    NIBBLER_VERIFY(!s.isCached(0));
    checkProgress(recorder, true);
    const ModelInstaller::Status status = ModelInstaller::inspect(s.layout, s.manifest);
    NIBBLER_VERIFY(status.complete());
    NIBBLER_COMPARE(status.trusted, 3);
    // Again: nothing read, nothing fetched.
    const int requests = s.host.requestCount();
    Recorder again;
    const ModelInstallResult kept = runJob(s.options(), &again);
    NIBBLER_VERIFY(kept.ok);
    NIBBLER_COMPARE(kept.kept, 3);
    NIBBLER_COMPARE(again.reports.back().bytesTotal, int64_t(0));
    NIBBLER_COMPARE(s.host.requestCount(), requests);
    // The manifest without it: the file is no longer one it accepts.
    ModelManifest pinned = s.manifest;
    pinned.files[0].sha256Also.clear();
    NIBBLER_VERIFY(!ModelInstaller::inspect(s.layout, pinned).complete());

    // In a model folder: the same, and the folder is complete.
    Setup t;
    const std::string mine = t.base + "/mine";
    const std::string otherThere = pattern(t.bodies[0].size(), 23);
    t.manifest.files[0].sha256Also = { digestOf(otherThere) };
    NIBBLER_VERIFY(writeFile(mine + "/" + t.file(0).name, otherThere));
    NIBBLER_VERIFY(writeFile(mine + "/" + t.file(1).name, t.bodies[1]));
    ModelInstallOptions options = t.options();
    options.modelFolder = modelFolder(mine);
    const ModelInstallResult there = runJob(options);
    NIBBLER_VERIFY(there.ok);
    NIBBLER_VERIFY(there.differing.empty());
    NIBBLER_COMPARE(there.kept, 2);
    NIBBLER_COMPARE(there.downloaded, 1);
    NIBBLER_COMPARE(readFile(mine + "/" + t.file(0).name), otherThere);
    NIBBLER_VERIFY(isCachedAs(t, 0, mine + "/" + t.file(0).name, digestOf(otherThere)));
    NIBBLER_VERIFY(ModelInstaller::inspect(t.layout, t.manifest, options.modelFolder).complete());

    // Nothing there: the download is the version of "sha256", and so is
    // what the cache records.
    Setup u;
    u.manifest.files[0].sha256Also = { digestOf(pattern(u.bodies[0].size(), 23)) };
    const ModelInstallResult fetched = runJob(u.options());
    NIBBLER_VERIFY(fetched.ok);
    NIBBLER_COMPARE(fetched.downloaded, 3);
    NIBBLER_VERIFY(u.isInPlace(0));
    NIBBLER_VERIFY(u.isCached(0));

    // The other version in a source folder: linked, and recorded as it is.
    Setup v;
    const std::string otherSource = pattern(v.bodies[0].size(), 23);
    v.manifest.files[0].sha256Also = { digestOf(otherSource) };
    NIBBLER_VERIFY(writeFile(v.base + "/source/" + v.file(0).name, otherSource));
    ModelInstallOptions linking = v.options();
    linking.sourceFolder = v.base + "/source";
    const ModelInstallResult linked = runJob(linking);
    NIBBLER_VERIFY(linked.ok);
    NIBBLER_COMPARE(linked.linked, 1);
    NIBBLER_COMPARE(linked.downloaded, 2);
    NIBBLER_COMPARE(v.host.requestsFor(v.file(0)).size(), size_t(0));
    NIBBLER_COMPARE(readFile(v.dest(0)), otherSource);
    NIBBLER_VERIFY(isCachedAs(v, 0, v.dest(0), digestOf(otherSource)));
}

// A file that is to be replaced stays until its replacement is in place:
// a download that is refused, one with the wrong bytes, and one that is
// cancelled leave the old file as it was; the next run replaces it.
NIBBLER_TEST_CASE(aFailedReplacementKeepsTheOldFile)
{
    Setup s;
    const std::string wrong = pattern(s.bodies[0].size(), 9);
    NIBBLER_VERIFY(writeFile(s.dest(0), wrong));
    NIBBLER_VERIFY(writeFile(s.dest(1), "short"));
    s.host.serve(s.file(0), s.bodies[0]).failFirstWith = 404;
    s.host.serve(s.file(1), pattern(s.bodies[1].size(), 42));

    const ModelInstallResult failed = runJob(s.options());
    NIBBLER_VERIFY(!failed.ok);
    NIBBLER_VERIFY(failed.differing.empty());
    NIBBLER_COMPARE(failed.failed, (std::vector<std::string> { s.file(0).key(), s.file(1).key() }));
    NIBBLER_COMPARE(failed.downloaded, 1);
    NIBBLER_COMPARE(readFile(s.dest(0)), wrong);
    NIBBLER_COMPARE(readFile(s.dest(1)), std::string("short"));
    NIBBLER_VERIFY(!Paths::isFile(s.dest(1) + ".part"));
    NIBBLER_VERIFY(!s.isCached(0));
    NIBBLER_VERIFY(!s.isCached(1));

    s.host.serve(s.file(0), s.bodies[0]);
    s.host.serve(s.file(1), s.bodies[1]);
    const ModelInstallResult repaired = runJob(s.options());
    NIBBLER_VERIFY(repaired.ok);
    NIBBLER_COMPARE(repaired.downloaded, 2);
    NIBBLER_VERIFY(s.isInPlace(0) && s.isCached(0));
    NIBBLER_VERIFY(s.isInPlace(1) && s.isCached(1));

    // Cancelled part way through the replacement, in the models folder
    // and, with the user's word, in a model folder: the old file is there
    // as it was, beside the .part, and the next run resumes and replaces.
    for (const bool inModelFolder : { false, true }) {
        Setup c;
        const std::string mine = c.base + "/mine";
        const std::string target = inModelFolder ? mine + "/" + c.file(0).name : c.dest(0);
        const std::string old = pattern(c.bodies[0].size(), 9);
        NIBBLER_VERIFY(writeFile(target, old));
        ModelInstallOptions options = c.options();
        if (inModelFolder) {
            options.modelFolder = modelFolder(mine);
            options.replaceInModelFolder = { c.file(0).key() };
        }
        Host::File& slow = c.host.serve(c.file(0), c.bodies[0]);
        slow.chunkSize = 16 * 1024;
        slow.delayMs = 15;
        bool cancel = false;
        const ModelInstallResult cancelled = ModelInstaller::run(
            options,
            [&](const ModelInstallProgress& p) {
                if (p.file == c.file(0).key() && p.phase == Phase::Downloading
                    && p.fileDone > 64 * 1024)
                    cancel = true;
            },
            [&] { return cancel; });
        NIBBLER_VERIFY(cancelled.cancelled);
        NIBBLER_COMPARE(readFile(target), old);
        const std::string part = readFile(target + ".part");
        NIBBLER_VERIFY(part.size() > 64 * 1024);
        NIBBLER_VERIFY(part.size() < c.bodies[0].size());
        NIBBLER_VERIFY(c.bodies[0].compare(0, part.size(), part) == 0);

        slow.delayMs = 0;
        const ModelInstallResult resumed = runJob(options);
        NIBBLER_VERIFY(resumed.ok);
        NIBBLER_COMPARE(readFile(target), c.bodies[0]);
        NIBBLER_VERIFY(!Paths::isFile(target + ".part"));
        NIBBLER_VERIFY(isCachedAt(c, 0, target));
        const auto requests = c.host.requestsFor(c.file(0));
        NIBBLER_COMPARE(requests.back().header("range"), "bytes=" + std::to_string(part.size()) + "-");
    }
}

// A replacement taken from a file on the same volume is linked to the
// .part and renamed over the old file: the old one is never deleted
// first, and the new name is a link of the source's. In a model folder
// the copy in the models folder is that source, once the user agrees,
// and the copy stays until then.
NIBBLER_TEST_CASE(aLinkReplacesAWrongFileThroughItsPart)
{
    Setup s;
    const std::string wrong = pattern(s.bodies[0].size(), 9);
    NIBBLER_VERIFY(writeFile(s.dest(0), wrong));
    NIBBLER_VERIFY(writeFile(s.base + "/source/" + s.file(0).name, s.bodies[0]));
    ModelInstallOptions options = s.options();
    options.sourceFolder = s.base + "/source";
    const ModelInstallResult result = runJob(options);
    NIBBLER_VERIFY(result.ok);
    NIBBLER_COMPARE(result.linked, 1);
    NIBBLER_COMPARE(result.downloaded, 2);
    NIBBLER_COMPARE(s.host.requestsFor(s.file(0)).size(), size_t(0));
    NIBBLER_VERIFY(s.isInPlace(0) && s.isCached(0));
    NIBBLER_COMPARE(linkCount(s.dest(0)), 2);
    NIBBLER_VERIFY(!Paths::isFile(s.dest(0) + ".part"));

    Setup t;
    NIBBLER_VERIFY(runJob(t.options()).ok);
    const int requests = t.host.requestCount();
    const std::string mine = t.base + "/mine";
    const std::string first = mine + "/" + t.file(0).name;
    NIBBLER_VERIFY(writeFile(first, wrong));
    // The cache's stamp is the copy's, which a file written within the
    // same tick would match.
    NIBBLER_VERIFY(moveWriteTimeOn(first));
    NIBBLER_VERIFY(writeFile(mine + "/" + t.file(1).name, t.bodies[1]));
    ModelInstallOptions there = t.options();
    there.modelFolder = modelFolder(mine);
    const ModelInstallResult left = runJob(there);
    NIBBLER_VERIFY(!left.ok);
    NIBBLER_COMPARE(left.differing, std::vector<std::string> { t.file(0).key() });
    NIBBLER_COMPARE(readFile(first), wrong);
    NIBBLER_VERIFY(t.isInPlace(0));
    NIBBLER_VERIFY(t.isInPlace(1));

    there.replaceInModelFolder = { t.file(0).key() };
    const ModelInstallResult replaced = runJob(there);
    NIBBLER_VERIFY(replaced.ok);
    NIBBLER_COMPARE(replaced.linked, 1);
    NIBBLER_COMPARE(replaced.downloaded, 0);
    NIBBLER_COMPARE(t.host.requestCount(), requests);
    NIBBLER_COMPARE(readFile(first), t.bodies[0]);
    NIBBLER_VERIFY(!Paths::isFile(first + ".part"));
    NIBBLER_VERIFY(isCachedAt(t, 0, first));
    // The copy went once the folder was right; the link is the one name.
    NIBBLER_VERIFY(!Paths::isFile(t.dest(0)));
    NIBBLER_COMPARE(linkCount(first), 1);
}

// models.json as it was before "sha256Also": a file of other bytes in the
// models folder is replaced as ever. The same manifest naming those bytes
// in "sha256Also" keeps them.
NIBBLER_TEST_CASE(aManifestWithoutOtherVersionsIsReadAsBefore)
{
    Setup s;
    const std::string other = pattern(s.bodies[0].size(), 23);
    std::string error;
    const std::optional<ModelManifest> old = ModelManifest::parse(manifestJson(s, ""), &error);
    NIBBLER_VERIFY(old.has_value());
    NIBBLER_COMPARE(error, std::string());
    NIBBLER_VERIFY(old->files[0].sha256Also.empty());
    NIBBLER_VERIFY(!old->files[0].accepts(digestOf(other)));

    NIBBLER_VERIFY(writeFile(s.dest(0), other));
    ModelInstallOptions options = s.options();
    options.manifest = *old;
    const ModelInstallResult replaced = runJob(options);
    NIBBLER_VERIFY(replaced.ok);
    NIBBLER_COMPARE(replaced.downloaded, 3);
    NIBBLER_VERIFY(s.isInPlace(0) && s.isCached(0));

    const std::optional<ModelManifest> later =
        ModelManifest::parse(manifestJson(s, digestOf(other)), &error);
    NIBBLER_VERIFY(later.has_value());
    NIBBLER_COMPARE(later->files[0].sha256Also, std::vector<std::string> { digestOf(other) });
    NIBBLER_VERIFY(writeFile(s.dest(0), other));
    NIBBLER_VERIFY(moveWriteTimeOn(s.dest(0)));
    options.manifest = *later;
    const int requests = s.host.requestCount();
    const ModelInstallResult kept = runJob(options);
    NIBBLER_VERIFY(kept.ok);
    NIBBLER_COMPARE(kept.kept, 3);
    NIBBLER_COMPARE(s.host.requestCount(), requests);
    NIBBLER_COMPARE(readFile(s.dest(0)), other);
}
