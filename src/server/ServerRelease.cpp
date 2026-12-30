#include "ServerRelease.h"

#include "Kernels.h"
#include "core/logging/LogCategories.h"
#include "net/GitHubRelease.h"

namespace nibbler::ServerRelease {

namespace {

std::optional<ServerReleaseInfo> fromRelease(const GitHubRelease::Release& release, std::string* error)
{
#ifdef _WIN32
    constexpr const char* kEnding = ".zip";
#else
    constexpr const char* kEnding = ".tar.gz";
#endif
    if (compareVersions(release.version, kFirstVersion) < 0) {
        if (error)
            *error = "The server for this Nibbler has not been released yet; GitHub has the earlier version "
                   + release.version + ".";
        return std::nullopt;
    }
    ServerReleaseInfo info;
    info.version = release.version;
    info.pageUrl = release.pageUrl;
    info.packageName = "Nibbler-" + info.version + "-" + Kernels::platform() + kEnding;
    const GitHubRelease::Asset* asset = GitHubRelease::findAsset(release, info.packageName);
    if (!asset || asset->url.empty()) {
        if (error)
            *error = "Release " + release.tag + " has no " + info.packageName + ".";
        return std::nullopt;
    }
    info.packageUrl = asset->url;
    info.packageSize = asset->size;
    info.packageSha256 = asset->sha256;
    if (error)
        error->clear();
    return info;
}

} // namespace

std::string latestUrl()
{
    return std::string("https://api.github.com/repos/") + kRepository + "/releases/latest";
}

std::optional<ServerReleaseInfo> parse(const std::string& json, std::string* error)
{
    const std::optional<GitHubRelease::Release> release = GitHubRelease::parse(json, error);
    return release ? fromRelease(*release, error) : std::nullopt;
}

std::optional<ServerReleaseInfo> fetchLatest(std::string* error, const std::string& url)
{
    std::string why;
    std::optional<ServerReleaseInfo> info;
    if (const auto release = GitHubRelease::fetchLatest(url, "the Nibbler server", &why))
        info = fromRelease(*release, &why);
    if (info)
        logInfo(lcServer) << "the latest release is" << info->version;
    else
        logInfo(lcServer) << "the latest release could not be read:" << why;
    if (error)
        *error = why;
    return info;
}

int compareVersions(const std::string& a, const std::string& b)
{
    return GitHubRelease::compareVersions(a, b);
}

} // namespace nibbler::ServerRelease
