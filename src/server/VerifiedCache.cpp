#include "VerifiedCache.h"

#include "core/utils/Paths.h"
#include "core/utils/StringUtils.h"
#include "core/utils/WideString.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <set>
#include <string_view>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <sys/stat.h>
#endif

namespace nibbler {

namespace {

// .NET's ticks count from 0001-01-01, a FILETIME from 1601-01-01; this is
// the 1600 years between them in 100 ns steps (DateTime(1601, 1, 1).Ticks).
constexpr int64_t kTicksAt1601 = 504911232000000000LL;

// A value as the installer's [string] cast makes it, for the fields it
// writes as strings and another writer might not: a whole number in
// decimal. A fraction or a number too large for a double to hold exactly
// becomes nothing, which matches no file, as its PowerShell text
// ("6.4E+17") would not either.
std::string asText(const nlohmann::json& value)
{
    if (value.is_string())
        return value.get<std::string>();
    if (value.is_number_unsigned())
        return std::to_string(value.get<uint64_t>());
    if (value.is_number_integer())
        return std::to_string(value.get<int64_t>());
    if (value.is_number_float()) {
        const double d = value.get<double>();
        if (std::isfinite(d) && d == std::floor(d) && std::abs(d) < 9007199254740992.0)
            return std::to_string(static_cast<long long>(d));
    }
    return {};
}

std::string normalizedKey(const std::string& key)
{
    return toLower(replaceAll(key, "\\", "/"));
}

} // namespace

bool VerifiedCache::KeyLess::operator()(const std::string& a, const std::string& b) const
{
    return std::lexicographical_compare(a.begin(), a.end(), b.begin(), b.end(),
                                        [](unsigned char x, unsigned char y) {
                                            return std::tolower(x) < std::tolower(y);
                                        });
}

bool VerifiedCache::load(const std::string& path)
{
    m_entries.clear();
    std::string text;
    if (!Paths::readFile(path, &text))
        return !Paths::isFile(path);
    return parse(text);
}

bool VerifiedCache::parse(const std::string& json)
{
    m_entries.clear();
    std::string_view text(json);
    // Windows PowerShell's Set-Content and some editors put a byte-order
    // mark first.
    if (startsWith(text, "\xEF\xBB\xBF"))
        text.remove_prefix(3);
    if (trimmed(text).empty())
        return true;
    const nlohmann::json root = nlohmann::json::parse(text, nullptr, false);
    if (root.is_discarded() || !root.is_object())
        return false;
    for (const auto& [key, value] : root.items()) {
        if (!value.is_object())
            continue;
        Entry entry;
        if (const auto it = value.find("size"); it != value.end())
            entry.size = asText(*it);
        if (const auto it = value.find("mtime"); it != value.end())
            entry.mtime = asText(*it);
        if (const auto it = value.find("sha256"); it != value.end() && it->is_string())
            entry.sha256 = it->get<std::string>();
        // A later duplicate wins, as it does in the installer's hashtable.
        m_entries.erase(key);
        m_entries.emplace(key, std::move(entry));
    }
    return true;
}

std::string VerifiedCache::toJson() const
{
    // Ordered: the keys as the map sorts them, and each entry's fields in
    // the order the installer writes them.
    nlohmann::ordered_json root = nlohmann::ordered_json::object();
    for (const auto& [key, entry] : m_entries) {
        nlohmann::ordered_json value = nlohmann::ordered_json::object();
        value["size"] = entry.size;
        value["mtime"] = entry.mtime;
        value["sha256"] = entry.sha256;
        root[key] = std::move(value);
    }
    // CRLF, as the installer's ConvertTo-Json and WriteAllText leave it.
    const std::string text =
        root.dump(2, ' ', false, nlohmann::ordered_json::error_handler_t::replace);
#ifdef _WIN32
    return replaceAll(text, "\n", "\r\n") + "\r\n";
#else
    // LF, as install.sh's json.dump leaves it.
    return text + "\n";
#endif
}

bool VerifiedCache::save(const std::string& path, std::string* error) const
{
    return Paths::writeFileAtomically(path, toJson(), error);
}

bool VerifiedCache::isVerified(const std::string& key, const std::string& path,
                               const std::string& sha256) const
{
    const Entry* recorded = entry(key);
    if (!recorded || sha256.empty() || toLower(recorded->sha256) != toLower(sha256))
        return false;
#ifdef _WIN32
    int64_t size = 0;
    int64_t ticks = 0;
    if (!stamp(path, &size, &ticks))
        return false;
    return recorded->size == std::to_string(size) && recorded->mtime == std::to_string(ticks);
#else
    std::string size;
    std::string mtime;
    if (!stampText(path, &size, &mtime))
        return false;
    return recorded->size == size && recorded->mtime == mtime;
#endif
}

bool VerifiedCache::isVerified(const std::string& key, const std::string& path,
                               const std::vector<std::string>& sha256s) const
{
    const Entry* recorded = entry(key);
    if (!recorded)
        return false;
    // The one recorded, if it is among them: what the stamps then vouch for.
    for (const std::string& sha256 : sha256s)
        if (!sha256.empty() && toLower(recorded->sha256) == toLower(sha256))
            return isVerified(key, path, sha256);
    return false;
}

bool VerifiedCache::markVerified(const std::string& key, const std::string& path,
                                 const std::string& sha256)
{
#ifdef _WIN32
    int64_t size = 0;
    int64_t ticks = 0;
    if (!stamp(path, &size, &ticks))
        return false;
    // Erased first, so the key is kept as it is spelled now.
    m_entries.erase(key);
    m_entries.emplace(key, Entry { std::to_string(size), std::to_string(ticks), toLower(sha256) });
    return true;
#else
    std::string size;
    std::string mtime;
    if (!stampText(path, &size, &mtime))
        return false;
    // Erased first, so the key is kept as it is spelled now.
    m_entries.erase(key);
    m_entries.emplace(key, Entry { size, mtime, toLower(sha256) });
    return true;
#endif
}

void VerifiedCache::remove(const std::string& key)
{
    m_entries.erase(key);
}

int VerifiedCache::prune(const std::vector<std::string>& known)
{
    // As the installer matches them: case ignored, either separator.
    std::set<std::string> keep;
    for (const std::string& key : known)
        keep.insert(normalizedKey(key));
    int removed = 0;
    for (auto it = m_entries.begin(); it != m_entries.end();) {
        if (keep.count(normalizedKey(it->first)) == 0) {
            it = m_entries.erase(it);
            ++removed;
        } else {
            ++it;
        }
    }
    return removed;
}

bool VerifiedCache::contains(const std::string& key) const
{
    return m_entries.count(key) > 0;
}

const VerifiedCache::Entry* VerifiedCache::entry(const std::string& key) const
{
    const auto it = m_entries.find(key);
    return it == m_entries.end() ? nullptr : &it->second;
}

std::vector<std::string> VerifiedCache::keys() const
{
    std::vector<std::string> out;
    out.reserve(m_entries.size());
    for (const auto& [key, entry] : m_entries)
        out.push_back(key);
    return out;
}

int64_t VerifiedCache::ticksFromFileTime(uint64_t fileTime)
{
    return static_cast<int64_t>(fileTime) + kTicksAt1601;
}

uint64_t VerifiedCache::fileTimeFromTicks(int64_t ticks)
{
    return ticks <= kTicksAt1601 ? 0 : static_cast<uint64_t>(ticks - kTicksAt1601);
}

#ifdef _WIN32
bool VerifiedCache::stamp(const std::string& path, int64_t* size, int64_t* ticks)
{
    WIN32_FILE_ATTRIBUTE_DATA data {};
    if (!GetFileAttributesExW(toWide(path).c_str(), GetFileExInfoStandard, &data))
        return false;
    if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
        return false;
    *size = static_cast<int64_t>((static_cast<uint64_t>(data.nFileSizeHigh) << 32)
                                 | data.nFileSizeLow);
    const uint64_t fileTime = (static_cast<uint64_t>(data.ftLastWriteTime.dwHighDateTime) << 32)
                            | data.ftLastWriteTime.dwLowDateTime;
    *ticks = ticksFromFileTime(fileTime);
    return true;
}
#else
namespace {

// .NET's ticks at 1970-01-01, where a Linux time counts from.
constexpr int64_t kTicksAt1970 = 621355968000000000LL;

// The file a link points to, as install.sh's `stat -L` reads it.
bool statOf(const std::string& path, struct stat* info)
{
    return ::stat(path.c_str(), info) == 0 && !S_ISDIR(info->st_mode);
}

} // namespace

bool VerifiedCache::stamp(const std::string& path, int64_t* size, int64_t* ticks)
{
    struct stat info {};
    if (!statOf(path, &info))
        return false;
    *size = static_cast<int64_t>(info.st_size);
    *ticks = kTicksAt1970 + static_cast<int64_t>(info.st_mtim.tv_sec) * 10000000LL
           + static_cast<int64_t>(info.st_mtim.tv_nsec) / 100;
    return true;
}

bool VerifiedCache::stampText(const std::string& path, std::string* size, std::string* mtime)
{
    struct stat info {};
    if (!statOf(path, &info))
        return false;
    *size = std::to_string(static_cast<long long>(info.st_size));
    *mtime = format("%lld.%09ld", static_cast<long long>(info.st_mtim.tv_sec),
                    static_cast<long>(info.st_mtim.tv_nsec));
    return true;
}
#endif

} // namespace nibbler
