#pragma once

#include <cstdint>
#include <optional>
#include <string>

namespace nibbler {

// A published release of the server, as GitHub's releases API describes
// it, and the one file of it this application installs: the package for
// this kind of PC.
struct ServerReleaseInfo {
    // "1.0.2": the tag without its "v".
    std::string version;
    // The release's page, for its notes.
    std::string pageUrl;
    // The package "Nibbler-<version>-<platform>.zip" (.tar.gz on
    // Linux), where to download it, and its SHA-256 as GitHub computed it;
    // empty where the release gives none.
    std::string packageName;
    std::string packageUrl;
    int64_t packageSize = 0;
    std::string packageSha256;
};

namespace ServerRelease {

// Where the server is published.
inline constexpr const char* kRepository = "HelgeMagnusKeck/Nibbler";
// Its first version. Releases before it are of a server for one model, which
// this application does not run.
inline constexpr const char* kFirstVersion = "1.0.0";

std::string latestUrl();

// A release from the API's JSON. Nothing, and `error` in words, where it
// is not a release, is one from before kFirstVersion, or has no package for
// this PC.
std::optional<ServerReleaseInfo> parse(const std::string& json, std::string* error);

// Asks GitHub for the latest release: drafts and pre-releases are never
// that. Blocking, for a worker thread. Unauthenticated: GitHub allows 60
// such requests an hour from one address, which the error then says.
std::optional<ServerReleaseInfo> fetchLatest(std::string* error, const std::string& url = latestUrl());

// Compares two versions part by part as numbers (GitHubRelease): negative
// when `a` is older.
int compareVersions(const std::string& a, const std::string& b);

} // namespace ServerRelease
} // namespace nibbler
