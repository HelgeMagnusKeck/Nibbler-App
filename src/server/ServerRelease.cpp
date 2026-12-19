#include "ServerRelease.h"

#include "core/logging/LogCategories.h"
#include "core/utils/StringUtils.h"
#include "net/GitHubRelease.h"

namespace nibbler::ServerRelease {

namespace {

// The server's package of a release GitHub described.
std::optional<ServerReleaseInfo> fromRelease(const GitHubRelease::Release& release, std::string* error)
{
    ServerReleaseInfo info;
    info.tag = release.tag;
    info.version = release.version;
    info.name = release.name.empty() ? "Nibbler " + info.version : release.name;
    info.pageUrl = release.pageUrl;

    // The package's name is fixed by the server's release script; a
    // release with other files only, or none, has nothing to install.
#ifdef _WIN32
    const std::string wanted = "Nibbler-" + info.version + "-win-arm64.zip";
#else
    const std::string wanted = "Nibbler-" + info.version + "-linux-arm64.tar.gz";
#endif
    const GitHubRelease::Asset* zip = GitHubRelease::findAsset(release, wanted);
    const auto fail = [error](std::string why) -> std::optional<ServerReleaseInfo> {
        if (error)
            *error = std::move(why);
        return std::nullopt;
    };
    if (!zip)
        return fail(format("Release %s has no %s.", info.tag.c_str(), wanted.c_str()));
    if (zip->url.empty())
        return fail(format("Release %s gives no address for %s.", info.tag.c_str(), wanted.c_str()));
    info.zipName = zip->name;
    info.zipUrl = zip->url;
    info.zipSize = zip->size;
    info.zipSha256 = zip->sha256;
    if (error)
        error->clear();
    return info;
}

} // namespace

std::optional<ServerReleaseInfo> parse(const std::string& json, std::string* error)
{
    const std::optional<GitHubRelease::Release> release = GitHubRelease::parse(json, error);
    if (!release)
        return std::nullopt;
    return fromRelease(*release, error);
}

std::optional<ServerReleaseInfo> fetchLatest(std::string* error, const std::string& url)
{
    std::string why;
    std::optional<ServerReleaseInfo> info;
    if (const std::optional<GitHubRelease::Release> release =
            GitHubRelease::fetchLatest(url, "the Nibbler server", &why))
        info = fromRelease(*release, &why);
    if (info)
        logInfo(lcServer) << "the latest release is" << info->tag << "with" << info->zipName;
    else
        logWarning(lcServer) << "the latest release could not be read:" << why;
    if (error)
        *error = why;
    return info;
}

int compareVersions(const std::string& a, const std::string& b)
{
    return GitHubRelease::compareVersions(a, b);
}

} // namespace nibbler::ServerRelease
