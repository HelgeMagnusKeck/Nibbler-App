#define NIBBLER_TEST_SUITE "TestHttpClient"
// Before anything that brings in windows.h: winsock2 has to come first.
#include "LoopbackHttpServer.h"

#include "NibblerTest.h"
#include "TempDir.h"

#include "core/utils/Paths.h"
#include "core/utils/Sha256.h"
#include "net/HttpClient.h"

#include <atomic>
#include <chrono>
#include <string>
#include <thread>

using namespace nibbler;
using nibbler::test::LoopbackHttpServer;
using nibbler::test::TempDir;

namespace {

// A body that tells its bytes apart, so a resume that lands one byte off
// is a different file.
std::string pattern(size_t size)
{
    std::string s(size, '\0');
    for (size_t i = 0; i < size; ++i)
        s[i] = static_cast<char>((i * 131 + i / 251) & 0xff);
    return s;
}

std::string fileText(const std::string& path)
{
    std::string out;
    Paths::readFile(path, &out);
    return out;
}

} // namespace

// A GET keeps the status, the body and the headers.
NIBBLER_TEST_CASE(getKeepsStatusBodyAndHeaders)
{
    LoopbackHttpServer server([](const LoopbackHttpServer::Request& r) {
        LoopbackHttpServer::Reply reply;
        reply.contentType = "application/json";
        reply.body = r.path == "/health" ? R"({"status": "ok"})" : "";
        reply.status = r.path == "/health" ? 200 : 404;
        reply.headers.push_back({ "X-Test", "yes" });
        return reply;
    });
    NIBBLER_VERIFY(server.isListening());

    const Http::Response ok = Http::get(server.url("/health"));
    NIBBLER_COMPARE(ok.status, 200);
    NIBBLER_VERIFY(ok.ok());
    NIBBLER_COMPARE(ok.body, std::string(R"({"status": "ok"})"));
    NIBBLER_COMPARE(ok.header("x-test"), std::string("yes"));
    NIBBLER_COMPARE(ok.header("content-type"), std::string("application/json"));

    const Http::Response missing = Http::get(server.url("/nothing"));
    NIBBLER_COMPARE(missing.status, 404);
    NIBBLER_VERIFY(!missing.ok());

    // Every request says who is asking.
    NIBBLER_VERIFY(server.requests().front().header("user-agent").rfind("Nibbler/", 0) == 0);
}

// Nothing listening: no status, and a reason in words.
NIBBLER_TEST_CASE(getWithoutServerFails)
{
    int port = 0;
    {
        LoopbackHttpServer gone([](const LoopbackHttpServer::Request&) { return LoopbackHttpServer::Reply(); });
        port = gone.port();
    }
    Http::Options options;
    options.timeoutMs = 2000;
    const Http::Response r = Http::get("http://127.0.0.1:" + std::to_string(port) + "/health", options);
    NIBBLER_COMPARE(r.status, 0);
    NIBBLER_VERIFY(!r.error.empty());

    const Http::Response bad = Http::get("not a url");
    NIBBLER_COMPARE(bad.status, 0);
    NIBBLER_VERIFY(!bad.error.empty());
}

// A redirect is followed to where the body is.
NIBBLER_TEST_CASE(getFollowsRedirects)
{
    LoopbackHttpServer server([](const LoopbackHttpServer::Request& r) {
        LoopbackHttpServer::Reply reply;
        if (r.path == "/from") {
            reply.status = 302;
            reply.redirectTo = "/to";
        } else {
            reply.body = "arrived";
        }
        return reply;
    });
    const Http::Response r = Http::get(server.url("/from"));
    NIBBLER_COMPARE(r.status, 200);
    NIBBLER_COMPARE(r.body, std::string("arrived"));
}

// A whole download: the file, its progress and the bytes as they came.
NIBBLER_TEST_CASE(downloadWritesTheFile)
{
    const std::string body = pattern(3 * 1024 * 1024 + 17);
    LoopbackHttpServer server([&](const LoopbackHttpServer::Request&) {
        LoopbackHttpServer::Reply reply;
        reply.body = body;
        return reply;
    });
    TempDir dir("nibbler-http");
    const std::string path = Paths::fromFsPath(Paths::toFsPath(dir.filePath("file.bin")));

    Sha256 hash;
    int64_t lastDone = -1;
    int64_t lastTotal = -2;
    Http::DownloadOptions options;
    options.onData = [&](const char* data, size_t size) { hash.update(data, size); };
    options.onProgress = [&](int64_t done, int64_t total) {
        lastDone = done;
        lastTotal = total;
    };
    const Http::DownloadResult r = Http::download(server.url("/file"), path, options);
    NIBBLER_VERIFY(r.ok);
    NIBBLER_COMPARE(r.status, 200);
    NIBBLER_COMPARE(r.size, static_cast<int64_t>(body.size()));
    NIBBLER_COMPARE(r.total, static_cast<int64_t>(body.size()));
    NIBBLER_COMPARE(lastDone, static_cast<int64_t>(body.size()));
    NIBBLER_COMPARE(lastTotal, static_cast<int64_t>(body.size()));
    NIBBLER_VERIFY(fileText(path) == body);
    NIBBLER_COMPARE(hash.finishHex(), Sha256::hex(body.data(), body.size()));
}

// A connection that breaks off leaves what came; the next call asks for
// the rest with a range and the file comes out whole.
NIBBLER_TEST_CASE(downloadResumesAfterABrokenConnection)
{
    const std::string body = pattern(2 * 1024 * 1024 + 5);
    std::atomic<int> calls { 0 };
    LoopbackHttpServer server([&](const LoopbackHttpServer::Request&) {
        LoopbackHttpServer::Reply reply;
        reply.body = body;
        if (calls++ == 0)
            reply.dropAfter = 700000;
        return reply;
    });
    TempDir dir("nibbler-http");
    const std::string path = dir.filePath("part.bin");

    const Http::DownloadResult first = Http::download(server.url("/file"), path);
    NIBBLER_VERIFY(!first.ok);
    NIBBLER_VERIFY(!first.error.empty());
    NIBBLER_VERIFY(first.size > 0 && first.size <= 700000);
    const std::string kept = fileText(path);
    NIBBLER_COMPARE(static_cast<int64_t>(kept.size()), first.size);
    NIBBLER_VERIFY(body.compare(0, kept.size(), kept) == 0);

    Http::DownloadOptions resume;
    resume.offset = first.size;
    bool restarted = false;
    resume.onRestart = [&] { restarted = true; };
    const Http::DownloadResult second = Http::download(server.url("/file"), path, resume);
    NIBBLER_VERIFY(second.ok);
    NIBBLER_COMPARE(second.status, 206);
    NIBBLER_VERIFY(!restarted);
    NIBBLER_COMPARE(second.total, static_cast<int64_t>(body.size()));
    NIBBLER_VERIFY(fileText(path) == body);

    const auto requests = server.requests();
    NIBBLER_COMPARE(requests.size(), static_cast<size_t>(2));
    NIBBLER_COMPARE(requests[1].header("range"), "bytes=" + std::to_string(first.size) + "-");
}

// A server that ignores ranges sends the whole body again: the file is
// written from its start, and the caller hears so.
NIBBLER_TEST_CASE(downloadRestartsWhereRangesAreIgnored)
{
    const std::string body = pattern(100000);
    LoopbackHttpServer server([&](const LoopbackHttpServer::Request&) {
        LoopbackHttpServer::Reply reply;
        reply.body = body;
        reply.honourRange = false;
        return reply;
    });
    TempDir dir("nibbler-http");
    const std::string path = dir.filePath("file.bin");
    // A stale start, longer than nothing and different from the body.
    std::FILE* f = Paths::openFile(path, "wb");
    std::fputs("stale bytes", f);
    std::fclose(f);

    Http::DownloadOptions options;
    options.offset = 11;
    bool restarted = false;
    options.onRestart = [&] { restarted = true; };
    const Http::DownloadResult r = Http::download(server.url("/file"), path, options);
    NIBBLER_VERIFY(r.ok);
    NIBBLER_COMPARE(r.status, 200);
    NIBBLER_VERIFY(restarted);
    NIBBLER_VERIFY(fileText(path) == body);
}

// An error status writes nothing: the file that was there stays.
NIBBLER_TEST_CASE(downloadErrorLeavesTheFile)
{
    LoopbackHttpServer server([](const LoopbackHttpServer::Request&) {
        LoopbackHttpServer::Reply reply;
        reply.status = 404;
        reply.body = "not here";
        return reply;
    });
    TempDir dir("nibbler-http");
    const std::string path = dir.filePath("file.bin");
    std::FILE* f = Paths::openFile(path, "wb");
    std::fputs("kept", f);
    std::fclose(f);

    Http::DownloadOptions options;
    options.offset = 4;
    const Http::DownloadResult r = Http::download(server.url("/file"), path, options);
    NIBBLER_VERIFY(!r.ok);
    NIBBLER_COMPARE(r.status, 404);
    NIBBLER_COMPARE(fileText(path), std::string("kept"));
}

// Cancelled part way: it ends early, says so, and keeps what came.
NIBBLER_TEST_CASE(aSlowBodyReportsAsItArrives)
{
    // Pieces of 16 KB with pauses between: progress for each, rather than
    // once a megabyte has gathered.
    const std::string body = pattern(256 * 1024);
    LoopbackHttpServer server([&](const LoopbackHttpServer::Request&) {
        LoopbackHttpServer::Reply reply;
        reply.body = body;
        reply.chunkSize = 16 * 1024;
        reply.delayMs = 20;
        return reply;
    });
    TempDir dir("nibbler-http");
    int reports = 0;
    Http::DownloadOptions options;
    options.onProgress = [&reports](int64_t, int64_t) { ++reports; };
    const Http::DownloadResult r = Http::download(server.url("/file"), dir.filePath("f"), options);
    NIBBLER_VERIFY(r.ok);
    NIBBLER_COMPARE(r.size, static_cast<int64_t>(body.size()));
    NIBBLER_VERIFY(reports >= 8);
}

NIBBLER_TEST_CASE(aStalledDownloadIsBrokenOffAtOnce)
{
    // The server sends a piece, then nothing for seconds: a read waiting
    // for data, which `cancelled` cannot reach between reads.
    const std::string body = pattern(4 * 1024);
    LoopbackHttpServer server([&](const LoopbackHttpServer::Request&) {
        LoopbackHttpServer::Reply reply;
        reply.body = body;
        reply.chunkSize = 1024;
        reply.delayMs = 3000;
        return reply;
    });
    TempDir dir("nibbler-http");
    const std::string path = dir.filePath("file.bin");

    std::atomic<bool> abort { false };
    std::thread canceller([&abort] {
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        abort = true;
    });
    Http::DownloadOptions options;
    options.abort = &abort;
    const auto started = std::chrono::steady_clock::now();
    const Http::DownloadResult r = Http::download(server.url("/file"), path, options);
    const auto took = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - started);
    canceller.join();

    NIBBLER_VERIFY(!r.ok);
    NIBBLER_VERIFY(r.cancelled);
    NIBBLER_COMPARE(r.error, std::string("cancelled"));
    // Well before the server's next piece.
    NIBBLER_VERIFY(took.count() < 2000);
    // What came is kept, for a resume.
    NIBBLER_COMPARE(static_cast<int64_t>(fileText(path).size()), r.size);
}

NIBBLER_TEST_CASE(aStalledAnswerIsBrokenOffAtOnce)
{
    // The answer's head comes, its body does not.
    LoopbackHttpServer server([&](const LoopbackHttpServer::Request&) {
        LoopbackHttpServer::Reply reply;
        reply.body = pattern(2048);
        reply.chunkSize = 1024;
        reply.delayMs = 3000;
        return reply;
    });
    std::atomic<bool> abort { false };
    std::thread canceller([&abort] {
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        abort = true;
    });
    Http::Options options;
    options.abort = &abort;
    const auto started = std::chrono::steady_clock::now();
    const Http::Response r = Http::get(server.url("/slow"), options);
    const auto took = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - started);
    canceller.join();
    NIBBLER_VERIFY(r.cancelled);
    NIBBLER_COMPARE(r.status, 0);
    NIBBLER_VERIFY(took.count() < 2000);
}

NIBBLER_TEST_CASE(anAbortFlagSetBeforehandSendsNothing)
{
    std::atomic<bool> abort { true };
    LoopbackHttpServer server([&](const LoopbackHttpServer::Request&) {
        LoopbackHttpServer::Reply reply;
        reply.body = "never";
        return reply;
    });
    TempDir dir("nibbler-http");
    Http::DownloadOptions options;
    options.abort = &abort;
    const Http::DownloadResult r = Http::download(server.url("/file"), dir.filePath("f"), options);
    NIBBLER_VERIFY(!r.ok);
    NIBBLER_VERIFY(r.cancelled);
}

NIBBLER_TEST_CASE(aPartFromElsewhereInTheFileIsRefused)
{
    // Asked for the file from byte 50, the server sends a part that starts
    // at 0, saying so.
    const std::string body = pattern(100);
    LoopbackHttpServer server([&](const LoopbackHttpServer::Request&) {
        LoopbackHttpServer::Reply reply;
        reply.status = 206;
        reply.honourRange = false;
        reply.body = body;
        reply.headers.push_back({ "Content-Range", "bytes 0-99/100" });
        return reply;
    });
    TempDir dir("nibbler-http");
    const std::string path = dir.filePath("file.bin");
    std::FILE* f = Paths::openFile(path, "wb");
    std::fwrite(body.data(), 1, 50, f);
    std::fclose(f);

    Http::DownloadOptions options;
    options.offset = 50;
    const Http::DownloadResult r = Http::download(server.url("/file"), path, options);
    NIBBLER_VERIFY(!r.ok);
    NIBBLER_VERIFY(!r.cancelled);
    NIBBLER_VERIFY(!r.error.empty());
    // Nothing written.
    NIBBLER_COMPARE(fileText(path), body.substr(0, 50));
}

NIBBLER_TEST_CASE(downloadCanBeCancelled)
{
    const std::string body = pattern(4 * 1024 * 1024);
    LoopbackHttpServer server([&](const LoopbackHttpServer::Request&) {
        LoopbackHttpServer::Reply reply;
        reply.body = body;
        reply.chunkSize = 64 * 1024;
        reply.delayMs = 5;
        return reply;
    });
    TempDir dir("nibbler-http");
    const std::string path = dir.filePath("file.bin");

    std::atomic<int64_t> seen { 0 };
    Http::DownloadOptions options;
    options.onProgress = [&](int64_t done, int64_t) { seen = done; };
    options.cancelled = [&] { return seen.load() > 256 * 1024; };
    const Http::DownloadResult r = Http::download(server.url("/file"), path, options);
    NIBBLER_VERIFY(!r.ok);
    NIBBLER_VERIFY(r.cancelled);
    NIBBLER_VERIFY(r.size > 0 && r.size < static_cast<int64_t>(body.size()));
    NIBBLER_COMPARE(static_cast<int64_t>(fileText(path).size()), r.size);
}
