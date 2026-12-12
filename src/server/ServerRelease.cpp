#include "ServerRelease.h"

#include "core/logging/LogCategories.h"
#include "core/utils/StringUtils.h"
#include "net/HttpClient.h"

#include <nlohmann/json.hpp>

#include <cctype>
#include <vector>

namespace nibbler::ServerRelease {

namespace {

using Json = nlohmann::json;

std::string textOf(const Json& object, const char* key)
{
    const auto it = object.find(key);
    return it != object.end() && it->is_string() ? it->get<std::string>() : std::string();
}

bool isHex(const std::string& text)
{
    for (const char c : text)
        if (!std::isxdigit(static_cast<unsigned char>(c)))
            return false;
    return true;
}

// "sha256:<64 hex digits>" -> the digits in lower case; empty for any
// other algorithm or shape.
std::string sha256Of(const std::string& digest)
{
    const std::string prefix = "sha256:";
    if (toLower(digest.substr(0, prefix.size())) != prefix)
        return {};
    const std::string hex = toLower(trimmed(std::string_view(digest).substr(prefix.size())));
    return hex.size() == 64 && isHex(hex) ? hex : std::string();
}

std::vector<long long> partsOf(const std::string& version)
{
    std::string_view text = version;
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front())))
        text.remove_prefix(1);
    if (!text.empty() && (text.front() == 'v' || text.front() == 'V'))
        text.remove_prefix(1);
    std::vector<long long> parts;
    for (const std::string& part : split(text, '.')) {
        long long number = 0;
        for (const char c : part) {
            if (!std::isdigit(static_cast<unsigned char>(c)))
                break;
            // Far beyond any real version; it only has to not overflow.
            if (number < 100000000000LL)
                number = number * 10 + (c - '0');
        }
        parts.push_back(number);
    }
    return parts;
}

} // namespace

std::optional<ServerReleaseInfo> parse(const std::string& json, std::string* error)
{
    const auto fail = [error](std::string why) -> std::optional<ServerReleaseInfo> {
        if (error)
            *error = std::move(why);
        return std::nullopt;
    };

    const Json release = Json::parse(json, nullptr, false);
    if (release.is_discarded() || !release.is_object())
        return fail("GitHub's answer is not a release (not JSON).");

    ServerReleaseInfo info;
    info.tag = trimmed(textOf(release, "tag_name"));
    if (info.tag.empty())
        return fail("GitHub's answer is not a release (it has no tag).");
    info.version = info.tag;
    if (info.version.front() == 'v' || info.version.front() == 'V')
        info.version.erase(0, 1);
    info.name = trimmed(textOf(release, "name"));
    if (info.name.empty())
        info.name = "Nibbler " + info.version;
    info.pageUrl = textOf(release, "html_url");

    // The package's name is fixed by the server's release script; a
    // release with other files only, or none, has nothing to install.
    const std::string wanted = "Nibbler-" + info.version + "-win-arm64.zip";
    const auto assets = release.find("assets");
    if (assets != release.end() && assets->is_array()) {
        for (const Json& asset : *assets) {
            if (!asset.is_object() || toLower(textOf(asset, "name")) != toLower(wanted))
                continue;
            info.zipName = textOf(asset, "name");
            info.zipUrl = textOf(asset, "browser_download_url");
            const auto size = asset.find("size");
            if (size != asset.end() && size->is_number_integer())
                info.zipSize = std::max<int64_t>(0, size->get<int64_t>());
            info.zipSha256 = sha256Of(textOf(asset, "digest"));
            break;
        }
    }
    if (info.zipName.empty())
        return fail(format("Release %s has no %s.", info.tag.c_str(), wanted.c_str()));
    if (info.zipUrl.empty())
        return fail(format("Release %s gives no address for %s.", info.tag.c_str(),
                           wanted.c_str()));
    return info;
}

std::optional<ServerReleaseInfo> fetchLatest(std::string* error, const std::string& url)
{
    const auto fail = [error](std::string why) -> std::optional<ServerReleaseInfo> {
        logWarning(lcServer) << "the latest release could not be read:" << why;
        if (error)
            *error = std::move(why);
        return std::nullopt;
    };

    Http::Options options;
    options.headers = { { "Accept", "application/vnd.github+json" },
                        { "X-GitHub-Api-Version", "2022-11-28" } };
    // A release's description is a few kilobytes; this is only a bound.
    options.maxBodyBytes = 4u << 20;
    const Http::Response response = Http::get(url, options);

    if (response.status == 0)
        return fail("GitHub could not be reached: " + response.error + ".");
    if (response.status == 404)
        return fail("No release of the Nibbler server has been published yet.");
    if ((response.status == 403 || response.status == 429)
        && trimmed(response.header("x-ratelimit-remaining")) == "0")
        return fail("GitHub allows only so many requests an hour from one address, and this "
                    "one has had them. Try again in an hour.");
    if (!response.ok())
        return fail(format("GitHub answered %d.", response.status));

    std::optional<ServerReleaseInfo> release = parse(response.body, error);
    if (release)
        logInfo(lcServer) << "the latest release is" << release->tag << "with" << release->zipName;
    else
        logWarning(lcServer) << "the latest release could not be read:" << (error ? *error : "");
    return release;
}

int compareVersions(const std::string& a, const std::string& b)
{
    const std::vector<long long> left = partsOf(a);
    const std::vector<long long> right = partsOf(b);
    for (size_t i = 0; i < std::max(left.size(), right.size()); ++i) {
        const long long l = i < left.size() ? left[i] : 0;
        const long long r = i < right.size() ? right[i] : 0;
        if (l != r)
            return l < r ? -1 : 1;
    }
    return 0;
}

} // namespace nibbler::ServerRelease
