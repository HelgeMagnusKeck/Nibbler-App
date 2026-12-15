// GitHub's releases API, read for the server's update and the
// application's own: the latest release, its files, versions compared.

#include "GitHubRelease.h"

#include "core/utils/StringUtils.h"
#include "net/HttpClient.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>

namespace nibbler::GitHubRelease {

namespace {

using Json = nlohmann::json;

std::string textOf(const Json& object, const char* key)
{
    const auto it = object.find(key);
    return it != object.end() && it->is_string() ? it->get<std::string>() : std::string();
}

bool isHex(std::string_view text)
{
    for (const char c : text)
        if (!std::isxdigit(static_cast<unsigned char>(c)))
            return false;
    return true;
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

std::optional<Release> parse(const std::string& json, std::string* error)
{
    const auto fail = [error](std::string why) -> std::optional<Release> {
        if (error)
            *error = std::move(why);
        return std::nullopt;
    };

    const Json release = Json::parse(json, nullptr, false);
    if (release.is_discarded() || !release.is_object())
        return fail("GitHub's answer is not a release (not JSON).");

    Release info;
    info.tag = trimmed(textOf(release, "tag_name"));
    if (info.tag.empty())
        return fail("GitHub's answer is not a release (it has no tag).");
    info.version = info.tag;
    if (info.version.front() == 'v' || info.version.front() == 'V')
        info.version.erase(0, 1);
    info.name = trimmed(textOf(release, "name"));
    info.pageUrl = textOf(release, "html_url");
    info.publishedAt = trimmed(textOf(release, "published_at"));

    const auto assets = release.find("assets");
    if (assets != release.end() && assets->is_array()) {
        for (const Json& item : *assets) {
            if (!item.is_object())
                continue;
            Asset asset;
            asset.name = textOf(item, "name");
            if (asset.name.empty())
                continue;
            asset.url = textOf(item, "browser_download_url");
            const auto size = item.find("size");
            if (size != item.end() && size->is_number_integer())
                asset.size = std::max<int64_t>(0, size->get<int64_t>());
            asset.sha256 = sha256OfDigest(textOf(item, "digest"));
            info.assets.push_back(std::move(asset));
        }
    }
    if (error)
        error->clear();
    return info;
}

std::optional<Release> fetchLatest(const std::string& url, const std::string& product,
                                   std::string* error, const std::atomic<bool>* abort)
{
    const auto fail = [error](std::string why) -> std::optional<Release> {
        if (error)
            *error = std::move(why);
        return std::nullopt;
    };

    Http::Options options;
    options.headers = { { "Accept", "application/vnd.github+json" },
                        { "X-GitHub-Api-Version", "2022-11-28" } };
    // A release's description is a few kilobytes; this is only a bound.
    options.maxBodyBytes = 4u << 20;
    options.abort = abort;
    const Http::Response response = Http::get(url, options);

    if (response.cancelled)
        return fail("The check was cancelled.");
    if (response.status == 0)
        return fail("GitHub could not be reached: " + response.error + ".");
    if (response.status == 404)
        return fail("No release of " + product + " has been published yet.");
    if ((response.status == 403 || response.status == 429)
        && trimmed(response.header("x-ratelimit-remaining")) == "0")
        return fail("GitHub allows only so many requests an hour from one address, and this "
                    "one has had them. Try again in an hour.");
    if (!response.ok())
        return fail(format("GitHub answered %d.", response.status));
    return parse(response.body, error);
}

const Asset* findAsset(const Release& release, const std::string& name)
{
    const std::string wanted = toLower(name);
    for (const Asset& asset : release.assets)
        if (toLower(asset.name) == wanted)
            return &asset;
    return nullptr;
}

std::string sha256OfDigest(const std::string& digest)
{
    const std::string prefix = "sha256:";
    if (toLower(digest.substr(0, prefix.size())) != prefix)
        return {};
    const std::string hex = toLower(trimmed(std::string_view(digest).substr(prefix.size())));
    return hex.size() == 64 && isHex(hex) ? hex : std::string();
}

std::string sha256FromSums(const std::string& sums, const std::string& fileName)
{
    const std::string wanted = toLower(trimmed(fileName));
    if (wanted.empty())
        return {};
    for (const std::string& raw : split(sums, '\n')) {
        const std::string line = trimmed(raw);
        if (line.size() < 66 || !isHex(std::string_view(line).substr(0, 64))
            || !std::isspace(static_cast<unsigned char>(line[64])))
            continue;
        std::string name = trimmed(std::string_view(line).substr(65));
        // sha256sum's mark of a file read in binary mode.
        if (!name.empty() && name.front() == '*')
            name.erase(0, 1);
        if (toLower(name) == wanted)
            return toLower(line.substr(0, 64));
    }
    return {};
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

} // namespace nibbler::GitHubRelease
