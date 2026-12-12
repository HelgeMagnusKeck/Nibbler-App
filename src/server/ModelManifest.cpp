#include "ModelManifest.h"

#include "core/utils/Paths.h"
#include "core/utils/StringUtils.h"

#include <nlohmann/json.hpp>

#include <limits>
#include <set>
#include <string_view>

namespace nibbler {

namespace {

using Json = nlohmann::json;

// The newest models.json format this code understands. A newer one may
// mean something this code would get wrong, so it is refused rather than
// half read.
constexpr int kSupportedFormat = 1;

bool isHexDigit(char c)
{
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

// A device name Windows reserves in every folder: CON, NUL, COM1 and so
// on, with or without an extension. A file of that name would be the
// device, not a file.
bool isDeviceName(const std::string& name)
{
    const std::string stem = toLower(name.substr(0, name.find('.')));
    static const std::set<std::string> devices = {
        "con", "prn", "aux", "nul",
        "com1", "com2", "com3", "com4", "com5", "com6", "com7", "com8", "com9",
        "lpt1", "lpt2", "lpt3", "lpt4", "lpt5", "lpt6", "lpt7", "lpt8", "lpt9",
    };
    return devices.count(stem) > 0;
}

// One plain file or folder name, safe to join under the models folder:
// not empty, not "." or "..", no separator, drive colon, wildcard or
// control character, no trailing dot or space (which Windows strips, so
// two names would be one file), no device name.
bool isPlainName(const std::string& name)
{
    if (name.empty() || name.size() > 255 || name == "." || name == "..")
        return false;
    for (const char c : name) {
        const auto u = static_cast<unsigned char>(c);
        if (u < 0x20 || u == 0x7f)
            return false;
        if (std::string_view("<>:\"/\\|?*").find(c) != std::string_view::npos)
            return false;
    }
    if (name.back() == '.' || name.back() == ' ')
        return false;
    return isValidUtf8(name) && !isDeviceName(name);
}

// A path on Hugging Face (a repository, a revision or a file in it): one
// or more segments joined by '/', none of them empty, "." or "..", and no
// backslash or control character. What else a segment holds is
// percent-encoded when the URL is made.
bool isUrlPath(const std::string& text, bool allowSlash)
{
    if (text.empty() || !isValidUtf8(text))
        return false;
    for (const std::string& segment : split(text, '/')) {
        if (segment.empty() || segment == "." || segment == "..")
            return false;
    }
    for (const char c : text) {
        const auto u = static_cast<unsigned char>(c);
        if (u < 0x20 || u == 0x7f || c == '\\')
            return false;
        if (c == '/' && !allowSlash)
            return false;
    }
    return true;
}

// Each byte of `segment` outside RFC 3986's unreserved set as %XX, so a
// name with a space or a '#' still addresses that file.
std::string percentEncoded(const std::string& segment)
{
    static const char digits[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(segment.size());
    for (const char c : segment) {
        const auto u = static_cast<unsigned char>(c);
        const bool unreserved = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')
                             || (c >= '0' && c <= '9') || c == '-' || c == '.' || c == '_'
                             || c == '~';
        if (unreserved) {
            out += c;
        } else {
            out += '%';
            out += digits[u >> 4];
            out += digits[u & 0x0f];
        }
    }
    return out;
}

std::string encodedPath(const std::string& path)
{
    std::string out;
    for (const std::string& segment : split(path, '/')) {
        if (!out.empty())
            out += '/';
        out += percentEncoded(segment);
    }
    return out;
}

// A string member that has to be there.
bool readString(const Json& object, const char* name, std::string* out)
{
    const auto it = object.find(name);
    if (it == object.end() || !it->is_string())
        return false;
    *out = it->get<std::string>();
    return true;
}

bool fail(std::string* error, const std::string& message)
{
    if (error)
        *error = message;
    return false;
}

// One entry of "files"; `where` names it in an error.
bool readEntry(const Json& entry, const std::string& where, ModelFile* file, std::string* error)
{
    if (!entry.is_object())
        return fail(error, where + " is not an object");
    if (!readString(entry, "dir", &file->dir))
        return fail(error, where + " has no \"dir\"");
    if (!readString(entry, "name", &file->name))
        return fail(error, where + " has no \"name\"");
    if (!isPlainName(file->dir))
        return fail(error, where + ": \"dir\" is not a plain folder name");
    if (!isPlainName(file->name))
        return fail(error, where + ": \"name\" is not a plain file name");
    const std::string named = where + " (" + file->key() + ")";

    const auto size = entry.find("size");
    if (size == entry.end() || !size->is_number_integer())
        return fail(error, named + " has no whole-number \"size\"");
    if (size->is_number_unsigned()) {
        const auto value = size->get<uint64_t>();
        if (value > static_cast<uint64_t>(std::numeric_limits<int64_t>::max()))
            return fail(error, named + ": \"size\" is too large");
        file->size = static_cast<int64_t>(value);
    } else {
        file->size = size->get<int64_t>();
        if (file->size < 0)
            return fail(error, named + ": \"size\" is negative");
    }

    if (!readString(entry, "sha256", &file->sha256))
        return fail(error, named + " has no \"sha256\"");
    if (file->sha256.size() != 64)
        return fail(error, named + ": \"sha256\" is not 64 hex digits");
    for (const char c : file->sha256) {
        if (!isHexDigit(c))
            return fail(error, named + ": \"sha256\" is not 64 hex digits");
    }
    // The server's installer compares lower-case hex, as Sha256 writes it.
    file->sha256 = toLower(file->sha256);

    const auto source = entry.find("source");
    if (source == entry.end())
        return fail(error, named + " has no \"source\"");
    if (source->is_string()) {
        if (source->get<std::string>() != "bundled")
            return fail(error, named + ": \"source\" is neither \"bundled\" nor a repository");
        file->bundled = true;
        return true;
    }
    if (!source->is_object())
        return fail(error, named + ": \"source\" is neither \"bundled\" nor a repository");
    if (!readString(*source, "repo", &file->repo) || !isUrlPath(file->repo, true))
        return fail(error, named + ": \"source\" has no valid \"repo\"");
    if (!readString(*source, "commit", &file->commit) || !isUrlPath(file->commit, false))
        return fail(error, named + ": \"source\" has no valid \"commit\"");
    if (!readString(*source, "path", &file->path) || !isUrlPath(file->path, true))
        return fail(error, named + ": \"source\" has no valid \"path\"");
    return true;
}

} // namespace

std::string ModelFile::key() const
{
    return dir + "/" + name;
}

std::string ModelFile::url(const std::string& base) const
{
    if (bundled || repo.empty())
        return {};
    std::string root = base;
    while (!root.empty() && root.back() == '/')
        root.pop_back();
    return root + "/" + encodedPath(repo) + "/resolve/" + encodedPath(commit) + "/"
         + encodedPath(path);
}

int64_t ModelManifest::totalBytes() const
{
    int64_t total = 0;
    for (const ModelFile& file : files)
        total += file.size;
    return total;
}

std::optional<ModelManifest> ModelManifest::parse(const std::string& json, std::string* error)
{
    // A byte-order mark, as some editors and Windows PowerShell write one,
    // is not JSON.
    std::string_view text(json);
    if (startsWith(text, "\xEF\xBB\xBF"))
        text.remove_prefix(3);
    const Json root = Json::parse(text, nullptr, false);
    if (root.is_discarded()) {
        fail(error, "models.json is not valid JSON");
        return std::nullopt;
    }
    if (!root.is_object()) {
        fail(error, "models.json is not a JSON object");
        return std::nullopt;
    }

    ModelManifest manifest;
    const auto formatField = root.find("format");
    if (formatField == root.end() || !formatField->is_number_integer()) {
        fail(error, "models.json has no \"format\"");
        return std::nullopt;
    }
    const int64_t declared = formatField->get<int64_t>();
    if (declared < 1 || declared > kSupportedFormat) {
        // Inside ModelManifest, a bare format is the member.
        fail(error, nibbler::format("models.json is format %lld; this version of Nibbler "
                                    "reads format %d",
                                    static_cast<long long>(declared), kSupportedFormat));
        return std::nullopt;
    }
    manifest.format = static_cast<int>(declared);

    const auto list = root.find("files");
    if (list == root.end() || !list->is_array()) {
        fail(error, "models.json has no \"files\" list");
        return std::nullopt;
    }
    if (list->empty()) {
        fail(error, "models.json lists no files");
        return std::nullopt;
    }

    // Keys as Windows compares names: two entries that differ only in case
    // are one file.
    std::set<std::string> seen;
    for (size_t i = 0; i < list->size(); ++i) {
        ModelFile file;
        if (!readEntry((*list)[i], nibbler::format("file %zu", i + 1), &file, error))
            return std::nullopt;
        if (!seen.insert(toLower(file.key())).second) {
            fail(error, "models.json lists " + file.key() + " twice");
            return std::nullopt;
        }
        manifest.files.push_back(std::move(file));
    }
    return manifest;
}

std::optional<ModelManifest> ModelManifest::load(const std::string& path, std::string* error)
{
    std::string text;
    if (!Paths::readFile(path, &text)) {
        fail(error, "models.json could not be read");
        return std::nullopt;
    }
    return parse(text, error);
}

} // namespace nibbler
