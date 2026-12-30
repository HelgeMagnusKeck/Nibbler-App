#include "KernelList.h"

#include "core/logging/LogCategories.h"
#include "core/utils/Paths.h"
#include "core/utils/StringUtils.h"
#include "net/GitHubRelease.h"
#include "net/HttpClient.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <optional>

namespace nibbler {

namespace {

using Json = nlohmann::ordered_json;

constexpr const char* kAddress = "https://raw.githubusercontent.com/HelgeMagnusKeck/Nibbler/main/kernels.json";
// For each wait, and for all of it: pages stand open while it is read.
constexpr int kWaitMs = 4000;
constexpr int kAllMs = 10000;
constexpr size_t kMaxBytes = 4u << 20;
constexpr int64_t kMaxPackageBytes = int64_t { 4 } << 30;

const Json& at(const Json& object, const char* key)
{
    static const Json kNone;
    const auto it = object.is_object() ? object.find(key) : object.end();
    return object.is_object() && it != object.end() ? *it : kNone;
}

std::string textAt(const Json& object, const char* key)
{
    const Json& value = at(object, key);
    return value.is_string() ? value.get<std::string>() : std::string();
}

// A whole number above 0; 0 for anything else.
int64_t numberAt(const Json& object, const char* key, int64_t most)
{
    const Json& value = at(object, key);
    const double number = value.is_number_integer() ? value.get<double>() : 0;
    return number >= 1 && number <= static_cast<double>(most) ? static_cast<int64_t>(number) : 0;
}

bool holdsOnly(const std::string& text, std::string_view characters)
{
    return !text.empty() && text.find_first_not_of(characters) == std::string::npos;
}

// It becomes a folder's name.
bool isKernelName(const std::string& name)
{
    return name.size() <= 64 && Kernels::isPlainName(name)
        && holdsOnly(name, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-");
}

bool isVersion(const std::string& version)
{
    const std::vector<std::string> parts = split(version, '.');
    return parts.size() == 3 && std::all_of(parts.begin(), parts.end(), [](const std::string& part) {
               return part.size() <= 6 && holdsOnly(part, "0123456789");
           });
}

// What the log calls something of the list, which may hold anything.
std::string named(const std::string& text)
{
    std::string out;
    for (const char c : text.substr(0, 80))
        out += static_cast<unsigned char>(c) < 0x20 ? ' ' : c;
    return "'" + out + "'";
}

void leftOut(const std::string& what, const std::string& why)
{
    logWarning(lcServer) << "the list of kernels:" << what << "is left out:" << why;
}

std::optional<KernelRelease> releaseOf(const Json& json, const std::string& kernel)
{
    KernelRelease release;
    release.version = textAt(json, "version");
    release.api = static_cast<int>(numberAt(json, "interface", 1'000'000));
    const std::string what = kernel + " " + named(release.version);
    if (!isVersion(release.version) || release.api == 0) {
        leftOut(what, "its version or interface is none");
        return std::nullopt;
    }
    std::string why;
    std::optional<ModelCard> card = ModelCard::parse(at(json, "model").dump(), &why);
    if (!card || card->kernel != kernel) {
        leftOut(what, card ? std::string("its model is another kernel's") : "its model: " + why);
        return std::nullopt;
    }
    release.card = std::move(*card);
    if (const Json& packages = at(json, "packages"); packages.is_object()) {
        for (const auto& [platform, entry] : packages.items()) {
            KernelPackage package;
            package.url = textAt(entry, "url");
            package.size = numberAt(entry, "size", kMaxPackageBytes);
            package.sha256 = toLower(textAt(entry, "sha256"));
            if (!KernelList::isAddress(package.url) || package.size == 0 || !Kernels::isSha256(package.sha256))
                leftOut(what + " for " + named(platform), "its address, size or checksum is none");
            else
                release.packages[platform] = std::move(package);
        }
    }
    return release;
}

} // namespace

const KernelPackage* KernelRelease::package() const
{
    const auto it = packages.find(Kernels::platform());
    return it == packages.end() ? nullptr : &it->second;
}

const KernelRelease* ListedKernel::releaseFor(int api) const
{
    const auto it = std::find_if(releases.begin(), releases.end(),
                                 [api](const KernelRelease& r) { return r.api == api && r.package(); });
    return api == 0 || it == releases.end() ? nullptr : &*it;
}

const KernelRelease* ListedKernel::updateFor(const Kernels::Installed& installed, int api) const
{
    const KernelRelease* release = releaseFor(api);
    if (!release || installed.version.empty())
        return release;
    const int newer = GitHubRelease::compareVersions(release->version, installed.version);
    return newer > 0 || (newer == 0 && installed.api != 0 && installed.api != api) ? release : nullptr;
}

const ListedKernel* KernelList::kernel(const std::string& name) const
{
    const auto it = std::find_if(kernels.begin(), kernels.end(),
                                 [&](const ListedKernel& k) { return toLower(k.name) == toLower(name); });
    return it == kernels.end() ? nullptr : &*it;
}

std::optional<KernelList> KernelList::parse(std::string_view json, std::string* error)
{
    const auto fail = [error](std::string why) -> std::optional<KernelList> {
        if (error)
            *error = std::move(why);
        return std::nullopt;
    };
    const Json root = Json::parse(json, nullptr, false);
    if (!root.is_object() || !at(root, "kernels").is_array())
        return fail("it is not a list of kernels");
    if (at(root, "format") != 1)
        return fail("it is of a format this version of Nibbler does not know");
    KernelList list;
    for (const Json& entry : at(root, "kernels")) {
        ListedKernel kernel;
        kernel.name = textAt(entry, "name");
        if (!isKernelName(kernel.name)) {
            leftOut("the kernel " + named(kernel.name), "that is no plain name");
            continue;
        }
        if (list.kernel(kernel.name)) {
            leftOut("the second " + kernel.name, "a name stands for one kernel");
            continue;
        }
        if (const Json& releases = at(entry, "releases"); releases.is_array())
            for (const Json& release : releases)
                if (std::optional<KernelRelease> read = releaseOf(release, kernel.name))
                    kernel.releases.push_back(std::move(*read));
        if (kernel.releases.empty())
            leftOut(kernel.name, "it has no release");
        else
            list.kernels.push_back(std::move(kernel));
    }
    if (error)
        error->clear();
    return list;
}

bool KernelList::isAddress(const std::string& url)
{
    if (std::any_of(url.begin(), url.end(), [](char c) {
            const auto u = static_cast<unsigned char>(c);
            return u <= 0x20 || u >= 0x7f || c == '\\' || c == '"';
        }))
        return false;
    if (startsWith(url, "https://"))
        return url.size() > 8 && url[8] != '/';
    for (const std::string host : { "http://127.0.0.1", "http://localhost", "http://[::1]" }) {
        if (!startsWith(url, host))
            continue;
        std::string rest = url.substr(host.size());
        if (startsWith(rest, ":"))
            rest.erase(0, std::min(rest.find_first_not_of("0123456789", 1), rest.size()));
        return startsWith(rest, "/");
    }
    return false;
}

KernelList::Source KernelList::source()
{
    const char* own = std::getenv("NIBBLER_KERNEL_LIST");
    if (own && *own)
        return { Paths::asUtf8(own), false };
    return { kAddress, true };
}

KernelList KernelList::read(const Source& source, const std::string& copy, std::string* error,
                            const std::atomic<bool>* abort)
{
    std::string text;
    std::string why;
    if (isAddress(source.address)) {
        Http::Options options;
        options.timeoutMs = kWaitMs;
        options.maxBodyBytes = kMaxBytes;
        options.abort = abort;
        const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(kAllMs);
        options.cancelled = [end] { return std::chrono::steady_clock::now() > end; };
        const Http::Response response = Http::get(source.address, options);
        if (response.ok())
            text = response.body;
        else
            why = response.cancelled       ? std::string("it took too long")
                : !response.error.empty() ? response.error
                                          : format("the server answered %d", response.status);
    } else if (source.address.find("://") != std::string::npos) {
        why = "it is not at an address that starts with https://";
    } else if (!Paths::readFile(source.address, &text)) {
        why = "the file cannot be read";
    }

    KernelList list;
    if (why.empty()) {
        if (std::optional<KernelList> read = parse(text, &why)) {
            list = std::move(*read);
            list.origin = Origin::Current;
        }
    }
    if (error)
        *error = why;
    if (list.origin == Origin::Current)
        return list;
    logInfo(lcServer) << "the list of kernels could not be read:" << loggablePath(source.address) << why;
    if (source.useCopy && Paths::readFile(copy, &text)) {
        if (std::optional<KernelList> read = parse(text, &why)) {
            list = std::move(*read);
            list.origin = Origin::Copy;
        } else {
            logWarning(lcServer) << "not used:" << loggablePath(copy) << "-" << why;
        }
    }
    return list;
}

} // namespace nibbler
