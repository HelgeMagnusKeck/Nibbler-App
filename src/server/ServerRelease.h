#pragma once

#include <cstdint>
#include <optional>
#include <string>

namespace nibbler {

// A published release of the Nibbler server, as GitHub's releases API
// describes it, and the one file of it this application installs: the
// package for Windows on Arm.
struct ServerReleaseInfo {
    // "0.1.2": the tag without its "v".
    std::string version;
    // "v0.1.2".
    std::string tag;
    // "Nibbler 0.1.2"; the tag's version where the release has no name.
    std::string name;
    // The release's page on GitHub, for its notes.
    std::string pageUrl;
    // The asset "Nibbler-<version>-win-arm64.zip", and where to download
    // it (its browser_download_url, which redirects to the bytes). On
    // Linux the asset "Nibbler-<version>-linux-arm64.tar.gz", in the same
    // fields.
    std::string zipName;
    std::string zipUrl;
    int64_t zipSize = 0;
    // The asset's SHA-256 as GitHub computed it on upload ("digest":
    // "sha256:<hex>"), 64 lower-case hex digits; empty where the release
    // does not give one, as releases from before GitHub kept digests do
    // not.
    std::string zipSha256;
    // The Mistral 5 Nano server's package: the program, its licenses,
    // INSTALL.txt and package.json, without the Qwen server's scripts and
    // models.json (the application starts that server itself, and its
    // model files come from Mistral's repository).
    bool programOnly = false;
};

namespace ServerRelease {

inline constexpr const char* kLatestUrl =
    "https://api.github.com/repos/HelgeMagnusKeck/Nibbler/releases/latest";

// A release from the API's JSON. Nothing, and `error` in words, where it
// is not a release or has no package for Windows on Arm.
std::optional<ServerReleaseInfo> parse(const std::string& json, std::string* error);

// Asks GitHub for the latest release: drafts and pre-releases are never
// that. Blocking, for a worker thread. Unauthenticated, as the
// application has no account to sign in with: GitHub allows 60 such
// requests an hour from one address, which the error then says.
std::optional<ServerReleaseInfo> fetchLatest(std::string* error,
                                             const std::string& url = kLatestUrl);

// Compares two versions part by part as numbers, so "0.1.10" is newer
// than "0.1.2". A leading "v" is ignored, a missing part is 0, and
// whatever follows a part's digits ("2-rc1") is not looked at.
// Negative when `a` is older, 0 when they are the same, positive when
// `a` is newer.
int compareVersions(const std::string& a, const std::string& b);

} // namespace ServerRelease
} // namespace nibbler
