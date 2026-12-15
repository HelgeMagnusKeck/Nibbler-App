#pragma once

// A release on GitHub as its releases API describes it, and what the
// application's two updates -- the server's and its own -- both need of
// one: the latest release asked for, its files with their sizes and
// SHA-256s, and versions compared.

#include <atomic>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace nibbler {

namespace GitHubRelease {

// A file of a release.
struct Asset {
    std::string name;
    // Where to download it: its browser_download_url, which redirects to
    // the bytes.
    std::string url;
    int64_t size = 0;
    // Its SHA-256 as GitHub computed it on upload ("digest":
    // "sha256:<hex>"), 64 lower-case hex digits; empty where the release
    // does not give one, as releases from before GitHub kept digests do
    // not.
    std::string sha256;
};

struct Release {
    // "v0.1.2", and "0.1.2": the tag without its "v".
    std::string tag;
    std::string version;
    // The release's title; empty where it has none.
    std::string name;
    // The release's page on GitHub, for its notes.
    std::string pageUrl;
    // When it was published, as GitHub writes it: "2026-12-10T16:30:25Z".
    std::string publishedAt;
    std::vector<Asset> assets;
};

// A release from the API's JSON. Nothing, and `error` in words, where it
// is not one.
std::optional<Release> parse(const std::string& json, std::string* error);

// Asks GitHub for the latest release at `url`
// (https://api.github.com/repos/<owner>/<repo>/releases/latest): drafts
// and pre-releases are never that. Blocking, for a worker thread.
// Unauthenticated, as the application has no account to sign in with:
// GitHub allows 60 such requests an hour from one address, which the error
// then says. `product` names what is released, for the error where none
// is ("the Nibbler server"). `abort`, where given, breaks the request off
// once it is set.
std::optional<Release> fetchLatest(const std::string& url, const std::string& product,
                                   std::string* error, const std::atomic<bool>* abort = nullptr);

// The asset named `name`, any case; nothing where the release has none.
const Asset* findAsset(const Release& release, const std::string& name);

// "sha256:<64 hex digits>" -> the digits in lower case; empty for any
// other algorithm or shape.
std::string sha256OfDigest(const std::string& digest);

// The SHA-256 a SHA256SUMS file gives `fileName` -- lines of the digest's
// 64 hex digits, a space, and the name, "*" before it for a binary file,
// as sha256sum writes them -- in lower case; empty where it names none.
std::string sha256FromSums(const std::string& sums, const std::string& fileName);

// Compares two versions part by part as numbers, so "0.1.10" is newer
// than "0.1.2". A leading "v" is ignored, a missing part is 0 -- so
// "0.1.0" and "0.1.0.0" are the same -- and whatever follows a part's
// digits ("2-rc1") is not looked at. Negative when `a` is older, 0 when
// they are the same, positive when `a` is newer.
int compareVersions(const std::string& a, const std::string& b);

} // namespace GitHubRelease
} // namespace nibbler
