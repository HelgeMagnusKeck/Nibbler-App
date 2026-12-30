#define NIBBLER_TEST_SUITE "TestServerRelease"
// Before anything that brings in windows.h: winsock2 has to come first.
#include "LoopbackHttpServer.h"

#include "NibblerTest.h"

#include "server/Kernels.h"
#include "server/ServerRelease.h"

#include <optional>
#include <string>

using namespace nibbler;
using nibbler::test::LoopbackHttpServer;

namespace {

#ifdef _WIN32
const std::string kEnding = ".zip";
#else
const std::string kEnding = ".tar.gz";
#endif
const std::string kPackage = std::string("Nibbler-1.0.2-") + Kernels::platform() + kEnding;
const std::string kSha = "f878831436dbb7750011103ff5ddf78bee05460e075611eff8b207746fb5fa5a";

std::string asset(const std::string& name, const std::string& digest)
{
    return R"({"name": ")" + name + R"(", "content_type": "application/zip", "state": "uploaded", "size": 7865241,)"
         + (digest.empty() ? std::string() : R"( "digest": ")" + digest + R"(",)")
         + R"( "browser_download_url": "https://example.invalid/v1.0.2/)" + name + R"("})";
}

// GitHub's answer for the latest release, in its shape, with the packages
// of every kind of PC; `mine`: this one's.
std::string releaseJson(const std::string& mine, const std::string& tag = "v1.0.2")
{
    std::string assets = asset("SHA256SUMS", {});
    for (const char* other : { "win-arm64.zip", "win-x64.zip", "linux-arm64.tar.gz", "linux-x64.tar.gz" })
        if (const std::string name = std::string("Nibbler-1.0.2-") + other; name != kPackage)
            assets += ", " + asset(name, "sha256:" + std::string(64, '1'));
    if (!mine.empty())
        assets += ", " + mine;
    return R"({"html_url": "https://example.invalid/releases/tag/)" + tag + R"(", "tag_name": ")" + tag
         + R"(", "name": "Nibbler server", "draft": false, "prerelease": false, "assets": [)" + assets
         + R"(], "body": "## New"})";
}

const std::string kThisRelease = releaseJson(asset(kPackage, "sha256:" + kSha));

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

NIBBLER_TEST_CASE(takesThisPlatformsPackage)
{
    std::string error;
    const std::optional<ServerReleaseInfo> release = ServerRelease::parse(kThisRelease, &error);
    NIBBLER_VERIFY(release.has_value());
    NIBBLER_COMPARE(error, std::string());
    NIBBLER_COMPARE(release->version, std::string("1.0.2"));
    NIBBLER_COMPARE(release->pageUrl, std::string("https://example.invalid/releases/tag/v1.0.2"));
    NIBBLER_COMPARE(release->packageName, kPackage);
    NIBBLER_COMPARE(release->packageUrl, "https://example.invalid/v1.0.2/" + kPackage);
    NIBBLER_COMPARE(release->packageSize, int64_t(7865241));
    NIBBLER_COMPARE(release->packageSha256, kSha);
    // A tag without its "v" is the same version.
    const std::optional<ServerReleaseInfo> bare = ServerRelease::parse(releaseJson(asset(kPackage, {}), "1.0.2"), nullptr);
    NIBBLER_VERIFY(bare && bare->version == "1.0.2");
}

// No digest, one of another kind, or not 64 hex digits: no SHA-256; upper
// case is taken and given back in lower.
NIBBLER_TEST_CASE(takesOnlySha256Digests)
{
    const auto shaWith = [](const std::string& digest) {
        const std::optional<ServerReleaseInfo> release = ServerRelease::parse(releaseJson(asset(kPackage, digest)), nullptr);
        return release ? release->packageSha256 : std::string("(no release)");
    };
    NIBBLER_COMPARE(shaWith(""), std::string());
    NIBBLER_COMPARE(shaWith("md5:0123456789abcdef0123456789abcdef"), std::string());
    NIBBLER_COMPARE(shaWith("sha256:abc"), std::string());
    NIBBLER_COMPARE(shaWith("sha256:zz" + kSha.substr(2)), std::string());
    NIBBLER_COMPARE(shaWith("SHA256:F8" + kSha.substr(2)), kSha);
}

// A release without this PC's package has nothing to install: neither the
// one for another PC nor an older version's is taken for it.
NIBBLER_TEST_CASE(refusesAReleaseWithoutThePackage)
{
    std::string error;
    NIBBLER_VERIFY(!ServerRelease::parse(releaseJson({}), &error).has_value());
    NIBBLER_COMPARE(error, "Release v1.0.2 has no " + kPackage + ".");
    NIBBLER_VERIFY(!ServerRelease::parse(
                        releaseJson(asset("Nibbler-1.0.1-" + std::string(Kernels::platform()) + kEnding, {})),
                        &error).has_value());
    NIBBLER_VERIFY(!ServerRelease::parse(R"({"tag_name": "v0.3.0"})", &error).has_value());
    NIBBLER_VERIFY(!error.empty());
}

// Of the releases before the first version, whose server is another one,
// none is offered, whatever packages it has.
NIBBLER_TEST_CASE(refusesTheReleasesOfAnEarlierServer)
{
    const auto errorOf = [](const std::string& tag) {
        std::string error;
        const std::string name = "Nibbler-" + tag.substr(1) + "-" + Kernels::platform() + kEnding;
        const bool offered = ServerRelease::parse(releaseJson(asset(name, "sha256:" + kSha), tag), &error).has_value();
        return offered ? std::string("offered") : error;
    };
    NIBBLER_COMPARE(errorOf("v0.4.16"),
                    std::string("The server for this Nibbler has not been released yet; GitHub has the earlier version 0.4.16."));
    NIBBLER_COMPARE(errorOf("v0.99.0"),
                    std::string("The server for this Nibbler has not been released yet; GitHub has the earlier version 0.99.0."));
    NIBBLER_COMPARE(errorOf("v1.0.0"), std::string("offered"));
}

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
    NIBBLER_COMPARE(release->version, std::string("1.0.2"));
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
