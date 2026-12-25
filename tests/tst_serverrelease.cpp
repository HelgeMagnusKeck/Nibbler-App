#define NIBBLER_TEST_SUITE "TestServerRelease"
// Before anything that brings in windows.h: winsock2 has to come first.
#include "LoopbackHttpServer.h"

#include "NibblerTest.h"

#include "core/Machine.h"
#include "core/utils/StringUtils.h"
#include "server/ServerRelease.h"

#include <iostream>
#include <optional>
#include <string>

using namespace nibbler;
using nibbler::test::LoopbackHttpServer;

namespace {

// GitHub's answer for the latest release, as it came on 2026-12-10,
// trimmed of the uploader's details and the notes' text.
const char* kLatestRelease = R"json({
  "url": "https://api.github.com/repos/HelgeMagnusKeck/Nibbler/releases/476974844",
  "assets_url": "https://api.github.com/repos/HelgeMagnusKeck/Nibbler/releases/476974844/assets",
  "html_url": "https://github.com/HelgeMagnusKeck/Nibbler/releases/tag/v0.1.2",
  "id": 476974844,
  "node_id": "RE_kwDOWOXY3M4cbg78",
  "tag_name": "v0.1.2",
  "target_commitish": "main",
  "name": "Nibbler 0.1.2",
  "draft": false,
  "immutable": false,
  "prerelease": false,
  "created_at": "2026-12-10T16:29:01Z",
  "updated_at": "2026-12-10T16:30:25Z",
  "published_at": "2026-12-10T16:30:25Z",
  "assets": [
    {
      "url": "https://api.github.com/repos/HelgeMagnusKeck/Nibbler/releases/assets/861251577",
      "id": 861251577,
      "node_id": "RA_kwDOWOXY3M4zVaf5",
      "name": "Nibbler-0.1.2-win-arm64.zip",
      "label": "",
      "uploader": { "type": "User", "site_admin": false },
      "content_type": "application/zip",
      "state": "uploaded",
      "size": 7865241,
      "digest": "sha256:f878831436dbb7750011103ff5ddf78bee05460e075611eff8b207746fb5fa5a",
      "download_count": 2,
      "created_at": "2026-12-10T16:30:23Z",
      "updated_at": "2026-12-10T16:30:25Z",
      "browser_download_url": "https://github.com/HelgeMagnusKeck/Nibbler/releases/download/v0.1.2/Nibbler-0.1.2-win-arm64.zip"
    }
  ],
  "tarball_url": "https://api.github.com/repos/HelgeMagnusKeck/Nibbler/tarball/v0.1.2",
  "zipball_url": "https://api.github.com/repos/HelgeMagnusKeck/Nibbler/zipball/v0.1.2",
  "body": "## What's new\n\n- The shortcuts show Nibbler's icon."
})json";

// The same release as it would be for this platform: on Linux with the
// Linux package in place of the Windows one, and on x64 with that
// machine's, so that the tests below read the same for all. Windows on Arm
// takes it as it came.
#ifdef _WIN32
std::string forThisPlatform(std::string json)
{
    if (!Machine::kX64)
        return json;
    json = replaceAll(json, "win-arm64.zip", "win-x64.zip");
    return replaceAll(json, "WIN-ARM64.zip", "WIN-X64.zip");
}
#else
std::string forThisPlatform(std::string json)
{
    json = replaceAll(json, "win-arm64.zip", "linux-arm64.tar.gz");
    return replaceAll(json, "WIN-ARM64.zip", "LINUX-ARM64.TAR.GZ");
}
#endif

const std::string kThisRelease = forThisPlatform(kLatestRelease);

// A release with the packages of all platforms, as the server's releases
// have them since 0.4.4 and the Nemotron Cascade-3 server's have for x64
// too (sizes and digests made up).
const char* kAllPackages = R"json({
  "html_url": "https://github.com/HelgeMagnusKeck/Nibbler/releases/tag/v0.4.4",
  "tag_name": "v0.4.4",
  "name": "Nibbler 0.4.4",
  "assets": [
    {
      "name": "Nibbler-0.4.4-win-x64.zip",
      "size": 5900000,
      "digest": "sha256:3333333333333333333333333333333333333333333333333333333333333333",
      "browser_download_url": "https://github.com/HelgeMagnusKeck/Nibbler/releases/download/v0.4.4/Nibbler-0.4.4-win-x64.zip"
    },
    {
      "name": "Nibbler-0.4.4-win-arm64.zip",
      "size": 8123456,
      "digest": "sha256:1111111111111111111111111111111111111111111111111111111111111111",
      "browser_download_url": "https://github.com/HelgeMagnusKeck/Nibbler/releases/download/v0.4.4/Nibbler-0.4.4-win-arm64.zip"
    },
    {
      "name": "Nibbler-0.4.4-linux-arm64.tar.gz",
      "size": 6543210,
      "digest": "sha256:2222222222222222222222222222222222222222222222222222222222222222",
      "browser_download_url": "https://github.com/HelgeMagnusKeck/Nibbler/releases/download/v0.4.4/Nibbler-0.4.4-linux-arm64.tar.gz"
    }
  ]
})json";

std::string withoutDigest()
{
    return replaceAll(kThisRelease,
                      "\"digest\": \"sha256:f878831436dbb7750011103ff5ddf78bee05460e075611eff8b207746fb5fa5a\",",
                      "");
}

void checkComparison(const char* a, const char* b, int expected)
{
    NIBBLER_DATA_ROW(std::string(a) + " vs " + b);
    const int result = ServerRelease::compareVersions(a, b);
    NIBBLER_COMPARE(result < 0 ? -1 : result > 0 ? 1 : 0, expected);
    // And the other way round.
    const int reverse = ServerRelease::compareVersions(b, a);
    NIBBLER_COMPARE(reverse < 0 ? -1 : reverse > 0 ? 1 : 0, -expected);
}

} // namespace

// ---------------------------------------------------------------------
// parse()
// ---------------------------------------------------------------------

NIBBLER_TEST_CASE(parsesTheRealShape)
{
    std::string error;
    const std::optional<ServerReleaseInfo> release = ServerRelease::parse(kThisRelease, &error);
    NIBBLER_VERIFY(release.has_value());
    NIBBLER_COMPARE(error, std::string());
    NIBBLER_COMPARE(release->version, std::string("0.1.2"));
    NIBBLER_COMPARE(release->tag, std::string("v0.1.2"));
    NIBBLER_COMPARE(release->name, std::string("Nibbler 0.1.2"));
    NIBBLER_COMPARE(release->pageUrl,
                    std::string("https://github.com/HelgeMagnusKeck/Nibbler/releases/tag/v0.1.2"));
    NIBBLER_COMPARE(release->zipName, forThisPlatform("Nibbler-0.1.2-win-arm64.zip"));
    NIBBLER_COMPARE(release->zipUrl,
                    forThisPlatform("https://github.com/HelgeMagnusKeck/Nibbler/releases/download/v0.1.2/"
                                    "Nibbler-0.1.2-win-arm64.zip"));
    NIBBLER_COMPARE(release->zipSize, int64_t(7865241));
    NIBBLER_COMPARE(release->zipSha256,
                    std::string("f878831436dbb7750011103ff5ddf78bee05460e075611eff8b207746fb5fa5a"));
}

// A release from before GitHub kept digests: everything but the hash.
NIBBLER_TEST_CASE(parsesWithoutDigest)
{
    std::string error;
    const std::optional<ServerReleaseInfo> release = ServerRelease::parse(withoutDigest(), &error);
    NIBBLER_VERIFY(release.has_value());
    NIBBLER_COMPARE(release->zipSha256, std::string());
    NIBBLER_COMPARE(release->zipSize, int64_t(7865241));
    NIBBLER_VERIFY(!release->zipUrl.empty());
}

// A digest of another kind, or not 64 hex digits, is no SHA-256; upper
// case is taken and given back in lower.
NIBBLER_TEST_CASE(parsesOnlySha256Digests)
{
    const std::string original =
        "sha256:f878831436dbb7750011103ff5ddf78bee05460e075611eff8b207746fb5fa5a";
    // The hash read from the release with this digest; "(no release)"
    // where it was not read at all. A string of its own, which the
    // comparison can hold on to.
    const auto shaWith = [&original](const std::string& digest) {
        const std::optional<ServerReleaseInfo> release =
            ServerRelease::parse(replaceAll(kThisRelease, original, digest), nullptr);
        return release ? release->zipSha256 : std::string("(no release)");
    };
    NIBBLER_COMPARE(shaWith("md5:0123456789abcdef0123456789abcdef"), std::string());
    NIBBLER_COMPARE(shaWith("sha256:abc"), std::string());
    NIBBLER_COMPARE(shaWith("sha256:zz78831436dbb7750011103ff5ddf78bee05460e075611eff8b207746fb5fa5a"),
                    std::string());
    NIBBLER_COMPARE(shaWith("SHA256:F878831436DBB7750011103FF5DDF78BEE05460E075611EFF8B207746FB5FA5A"),
                    std::string("f878831436dbb7750011103ff5ddf78bee05460e075611eff8b207746fb5fa5a"));
}

#ifdef _WIN32
// A release without the package for this Windows has nothing to install:
// the one for the other processor is not taken for it.
NIBBLER_TEST_CASE(refusesAReleaseWithoutThePackage)
{
    const std::string name = forThisPlatform("\"name\": \"Nibbler-0.1.2-win-arm64.zip\"");
    std::string error;
    for (const char* other : { "linux-x64.tar.gz", Machine::kX64 ? "win-arm64.zip" : "win-x64.zip" }) {
        NIBBLER_DATA_ROW(other);
        error.clear();
        const std::string otherAsset =
            replaceAll(kThisRelease, name, std::string("\"name\": \"Nibbler-0.1.2-") + other + "\"");
        NIBBLER_VERIFY(!ServerRelease::parse(otherAsset, &error).has_value());
        NIBBLER_VERIFY(error.find(forThisPlatform("Nibbler-0.1.2-win-arm64.zip")) != std::string::npos);
        NIBBLER_VERIFY(error.find("v0.1.2") != std::string::npos);
    }

    // An asset of an older version is not this release's package either.
    error.clear();
    const std::string olderAsset = replaceAll(kThisRelease, name, replaceAll(name, "0.1.2", "0.1.1"));
    NIBBLER_VERIFY(!ServerRelease::parse(olderAsset, &error).has_value());
    NIBBLER_VERIFY(!error.empty());

    error.clear();
    NIBBLER_VERIFY(!ServerRelease::parse(R"({"tag_name": "v0.3.0", "assets": []})", &error).has_value());
    NIBBLER_VERIFY(error.find(forThisPlatform("Nibbler-0.3.0-win-arm64.zip")) != std::string::npos);

    error.clear();
    NIBBLER_VERIFY(!ServerRelease::parse(R"({"tag_name": "v0.3.0"})", &error).has_value());
    NIBBLER_VERIFY(!error.empty());
}
#else
// A release without the package for Arm Linux has nothing to install:
// the Windows package is not taken for it, nor a Linux one for another
// processor or version.
NIBBLER_TEST_CASE(refusesAReleaseWithoutThePackage)
{
    std::string error;
    NIBBLER_VERIFY(!ServerRelease::parse(kLatestRelease, &error).has_value());
    std::cout << "   " << error << '\n';
    NIBBLER_VERIFY(error.find("Nibbler-0.1.2-linux-arm64.tar.gz") != std::string::npos);
    NIBBLER_VERIFY(error.find("v0.1.2") != std::string::npos);

    error.clear();
    const std::string otherProcessor =
        replaceAll(kThisRelease, "Nibbler-0.1.2-linux-arm64.tar.gz", "Nibbler-0.1.2-linux-x64.tar.gz");
    NIBBLER_VERIFY(!ServerRelease::parse(otherProcessor, &error).has_value());
    NIBBLER_VERIFY(error.find("Nibbler-0.1.2-linux-arm64.tar.gz") != std::string::npos);

    error.clear();
    const std::string olderAsset =
        replaceAll(kThisRelease, "\"name\": \"Nibbler-0.1.2-linux-arm64.tar.gz\"",
                   "\"name\": \"Nibbler-0.1.1-linux-arm64.tar.gz\"");
    NIBBLER_VERIFY(!ServerRelease::parse(olderAsset, &error).has_value());
    NIBBLER_VERIFY(!error.empty());

    error.clear();
    NIBBLER_VERIFY(!ServerRelease::parse(R"({"tag_name": "v0.3.0", "assets": []})", &error).has_value());
    NIBBLER_VERIFY(error.find("Nibbler-0.3.0-linux-arm64.tar.gz") != std::string::npos);
}
#endif

NIBBLER_TEST_CASE(refusesWhatIsNotARelease)
{
    std::string error;
    NIBBLER_VERIFY(!ServerRelease::parse("<html>rate limited</html>", &error).has_value());
    NIBBLER_VERIFY(!error.empty());

    error.clear();
    NIBBLER_VERIFY(!ServerRelease::parse(R"({"message": "Not Found"})", &error).has_value());
    NIBBLER_VERIFY(!error.empty());

    error.clear();
    NIBBLER_VERIFY(!ServerRelease::parse("[]", &error).has_value());
    NIBBLER_VERIFY(!error.empty());

    NIBBLER_VERIFY(!ServerRelease::parse("", nullptr).has_value());
}

// A tag without its "v", and a release without a name.
NIBBLER_TEST_CASE(parsesATagWithoutV)
{
    const std::optional<ServerReleaseInfo> release = ServerRelease::parse(
        forThisPlatform(R"({"tag_name": "0.4.0", "assets": [{"name": "nibbler-0.4.0-WIN-ARM64.zip", "size": 10,
            "browser_download_url": "https://example.invalid/p.zip"}]})"),
        nullptr);
    NIBBLER_VERIFY(release.has_value());
    NIBBLER_COMPARE(release->version, std::string("0.4.0"));
    NIBBLER_COMPARE(release->tag, std::string("0.4.0"));
    NIBBLER_COMPARE(release->name, std::string("Nibbler 0.4.0"));
    // The asset's own spelling of its name.
    NIBBLER_COMPARE(release->zipName, forThisPlatform("nibbler-0.4.0-WIN-ARM64.zip"));
    NIBBLER_COMPARE(release->zipSize, int64_t(10));
}

// Of a release with all platforms' packages, this platform's is taken:
// an application for Windows on Arm passes over the one for x64.
NIBBLER_TEST_CASE(takesThisPlatformsPackage)
{
#ifdef _M_X64
    const std::string mine = "Nibbler-0.4.4-win-x64.zip";
    const std::string sha = "3333333333333333333333333333333333333333333333333333333333333333";
    const int64_t size = 5900000;
#elif defined(_WIN32)
    const std::string mine = "Nibbler-0.4.4-win-arm64.zip";
    const std::string sha = "1111111111111111111111111111111111111111111111111111111111111111";
    const int64_t size = 8123456;
#else
    const std::string mine = "Nibbler-0.4.4-linux-arm64.tar.gz";
    const std::string sha = "2222222222222222222222222222222222222222222222222222222222222222";
    const int64_t size = 6543210;
#endif
    std::string error;
    const std::optional<ServerReleaseInfo> release = ServerRelease::parse(kAllPackages, &error);
    NIBBLER_VERIFY(release.has_value());
    NIBBLER_COMPARE(error, std::string());
    NIBBLER_COMPARE(release->version, std::string("0.4.4"));
    NIBBLER_COMPARE(release->zipName, mine);
    NIBBLER_COMPARE(release->zipUrl,
                    "https://github.com/HelgeMagnusKeck/Nibbler/releases/download/v0.4.4/" + mine);
    NIBBLER_COMPARE(release->zipSize, size);
    NIBBLER_COMPARE(release->zipSha256, sha);
}

// ---------------------------------------------------------------------
// compareVersions()
// ---------------------------------------------------------------------

NIBBLER_TEST_CASE(comparesVersionsAsNumbers)
{
    checkComparison("0.1.10", "0.1.2", 1);
    checkComparison("0.1.2", "0.1.2", 0);
    checkComparison("v0.1.2", "0.1.2", 0);
    checkComparison("0.1", "0.1.0", 0);
    checkComparison("0.2", "0.1.9", 1);
    checkComparison("1.0.0", "0.99.99", 1);
    checkComparison("0.1.2", "0.1.3", -1);
    checkComparison("0.1.2-rc1", "0.1.2", 0);
    checkComparison("10.0", "9.9", 1);
    checkComparison("", "0", 0);
    checkComparison("0.0.1", "", 1);
}

// ---------------------------------------------------------------------
// fetchLatest(), against a server of the test's own
// ---------------------------------------------------------------------

NIBBLER_TEST_CASE(fetchesTheLatestRelease)
{
    LoopbackHttpServer server([](const LoopbackHttpServer::Request& request) {
        LoopbackHttpServer::Reply reply;
        reply.contentType = "application/json; charset=utf-8";
        reply.body = request.path == "/repos/x/releases/latest" ? kThisRelease : "";
        reply.status = reply.body.empty() ? 404 : 200;
        return reply;
    });
    NIBBLER_VERIFY(server.isListening());

    std::string error;
    const std::optional<ServerReleaseInfo> release =
        ServerRelease::fetchLatest(&error, server.url("/repos/x/releases/latest"));
    NIBBLER_VERIFY(release.has_value());
    NIBBLER_COMPARE(release->version, std::string("0.1.2"));
    NIBBLER_COMPARE(error, std::string());
    // GitHub's own media type, as its API asks for.
    NIBBLER_COMPARE(server.requests().front().header("accept"),
                    std::string("application/vnd.github+json"));
}

NIBBLER_TEST_CASE(fetchSaysWhenThereIsNoRelease)
{
    LoopbackHttpServer server([](const LoopbackHttpServer::Request&) {
        LoopbackHttpServer::Reply reply;
        reply.status = 404;
        reply.body = R"({"message": "Not Found"})";
        return reply;
    });
    std::string error;
    NIBBLER_VERIFY(!ServerRelease::fetchLatest(&error, server.url("/latest")).has_value());
    NIBBLER_VERIFY(error.find("No release") != std::string::npos);
}

NIBBLER_TEST_CASE(fetchSaysWhenRateLimited)
{
    LoopbackHttpServer server([](const LoopbackHttpServer::Request&) {
        LoopbackHttpServer::Reply reply;
        reply.status = 403;
        reply.body = R"({"message": "API rate limit exceeded"})";
        reply.headers.push_back({ "X-RateLimit-Remaining", "0" });
        return reply;
    });
    std::string error;
    NIBBLER_VERIFY(!ServerRelease::fetchLatest(&error, server.url("/latest")).has_value());
    NIBBLER_VERIFY(error.find("hour") != std::string::npos);
}

NIBBLER_TEST_CASE(fetchSaysWhenTheAnswerIsNoRelease)
{
    LoopbackHttpServer server([](const LoopbackHttpServer::Request&) {
        LoopbackHttpServer::Reply reply;
        reply.body = "<html>a captive portal</html>";
        return reply;
    });
    std::string error;
    NIBBLER_VERIFY(!ServerRelease::fetchLatest(&error, server.url("/latest")).has_value());
    NIBBLER_VERIFY(!error.empty());
}

NIBBLER_TEST_CASE(fetchSaysWhenNothingAnswers)
{
    int port = 0;
    {
        LoopbackHttpServer gone([](const LoopbackHttpServer::Request&) { return LoopbackHttpServer::Reply(); });
        port = gone.port();
    }
    std::string error;
    NIBBLER_VERIFY(!ServerRelease::fetchLatest(&error, "http://127.0.0.1:" + std::to_string(port) + "/latest")
                        .has_value());
    NIBBLER_VERIFY(error.find("GitHub could not be reached") != std::string::npos);
}
