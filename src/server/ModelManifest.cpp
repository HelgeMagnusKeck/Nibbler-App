#include "ModelManifest.h"

#include "core/utils/Paths.h"
#include "core/utils/StringUtils.h"

#include <nlohmann/json.hpp>

#include <algorithm>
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

// A SHA-256 as hex: 64 digits, either case.
bool isSha256(const std::string& text)
{
    return text.size() == 64 && std::all_of(text.begin(), text.end(), isHexDigit);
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
    if (!isSha256(file->sha256))
        return fail(error, named + ": \"sha256\" is not 64 hex digits");
    // The server's installer compares lower-case hex, as Sha256 writes it.
    file->sha256 = toLower(file->sha256);

    // Other versions of the file that serve as well; older manifests have
    // none, and older applications pass the key over.
    if (const auto also = entry.find("sha256Also"); also != entry.end()) {
        if (!also->is_array())
            return fail(error, named + ": \"sha256Also\" is not a list");
        for (const Json& item : *also) {
            if (!item.is_string() || !isSha256(item.get<std::string>()))
                return fail(error, named + ": \"sha256Also\" holds something that is not 64 hex digits");
            const std::string digest = toLower(item.get<std::string>());
            if (digest != file->sha256
                && std::find(file->sha256Also.begin(), file->sha256Also.end(), digest)
                       == file->sha256Also.end())
                file->sha256Also.push_back(digest);
        }
    }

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

bool ModelFile::accepts(const std::string& digest) const
{
    if (digest.empty())
        return false;
    const std::string lower = toLower(digest);
    return lower == toLower(sha256)
        || std::any_of(sha256Also.begin(), sha256Also.end(),
                       [&](const std::string& other) { return lower == toLower(other); });
}

std::vector<std::string> ModelFile::digests() const
{
    std::vector<std::string> all { sha256 };
    all.insert(all.end(), sha256Also.begin(), sha256Also.end());
    return all;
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

namespace {

int64_t sumOf(const std::vector<ModelFile>& files)
{
    int64_t total = 0;
    for (const ModelFile& file : files)
        total += file.size;
    return total;
}

// Folder names as Windows compares them, and as install.ps1's -ne does.
bool sameDir(const std::string& a, const std::string& b)
{
    return toLower(a) == toLower(b);
}

// A string member that may be left out, but is a string where it is there.
bool readOptionalString(const Json& object, const char* name, std::string* out)
{
    const auto it = object.find(name);
    if (it == object.end())
        return true;
    if (!it->is_string())
        return false;
    *out = it->get<std::string>();
    return true;
}

// "checkpoints", as strictly as "files": a manifest whose choice is half
// understood would install half a checkpoint.
bool readCheckpoints(const Json& object, ModelCheckpoints* out, std::string* error)
{
    if (!object.is_object())
        return fail(error, "models.json's \"checkpoints\" is not an object");
    if (!readString(object, "dir", &out->dir) || !isPlainName(out->dir))
        return fail(error, "models.json's \"checkpoints\" has no plain folder name as \"dir\"");
    if (!readString(object, "default", &out->defaultId) || out->defaultId.empty())
        return fail(error, "models.json's \"checkpoints\" has no \"default\"");
    const auto list = object.find("choices");
    if (list == object.end() || !list->is_array() || list->empty())
        return fail(error, "models.json's \"checkpoints\" has no \"choices\"");

    std::set<std::string> ids;
    for (size_t i = 0; i < list->size(); ++i) {
        const Json& entry = (*list)[i];
        std::string where = nibbler::format("checkpoint %zu", i + 1);
        if (!entry.is_object())
            return fail(error, where + " is not an object");
        ModelCheckpoint choice;
        if (!readString(entry, "id", &choice.id) || choice.id.empty())
            return fail(error, where + " has no \"id\"");
        where += " (" + choice.id + ")";
        // As install.ps1's -eq compares them: case aside.
        if (!ids.insert(toLower(choice.id)).second)
            return fail(error, "models.json offers the checkpoint " + choice.id + " twice");
        if (!readString(entry, "name", &choice.name) || choice.name.empty())
            return fail(error, where + " has no \"name\"");
        if (!readOptionalString(entry, "repo", &choice.repo))
            return fail(error, where + ": \"repo\" is not text");
        if (!readOptionalString(entry, "detail", &choice.detail))
            return fail(error, where + ": \"detail\" is not text");
        const auto files = entry.find("files");
        if (files == entry.end() || !files->is_array() || files->empty())
            return fail(error, where + " lists no files");
        std::set<std::string> seen;
        for (size_t f = 0; f < files->size(); ++f) {
            ModelFile file;
            if (!readEntry((*files)[f], where + nibbler::format(", file %zu", f + 1), &file, error))
                return false;
            if (!sameDir(file.dir, out->dir))
                return fail(error, where + ": " + file.key() + " is not in the folder "
                                       + out->dir);
            if (!seen.insert(toLower(file.key())).second)
                return fail(error, where + " lists " + file.key() + " twice");
            choice.files.push_back(std::move(file));
        }
        out->choices.push_back(std::move(choice));
    }
    if (!out->find(out->defaultId))
        return fail(error, "models.json's checkpoint default, " + out->defaultId
                               + ", is none of its choices");
    return true;
}

} // namespace

int64_t ModelCheckpoint::totalBytes() const
{
    return sumOf(files);
}

const ModelCheckpoint* ModelCheckpoints::find(const std::string& id) const
{
    for (const ModelCheckpoint& choice : choices)
        if (choice.id == id)
            return &choice;
    return nullptr;
}

std::vector<ModelFile> ModelManifest::filesFor(const std::string& id) const
{
    const ModelCheckpoint* choice = checkpoints ? checkpoints->find(id) : nullptr;
    if (!choice)
        return files;
    std::vector<ModelFile> list;
    for (const ModelFile& file : files)
        if (!sameDir(file.dir, checkpoints->dir))
            list.push_back(file);
    list.insert(list.end(), choice->files.begin(), choice->files.end());
    return list;
}

ModelManifest ModelManifest::withCheckpoint(const std::string& id) const
{
    ModelManifest one;
    one.format = format;
    one.files = filesFor(id);
    return one;
}

ModelManifest ModelManifest::defaultCheckpointOnly() const
{
    ModelManifest one = *this;
    if (const ModelCheckpoint* choice = checkpoints ? checkpoints->find(checkpoints->defaultId) : nullptr)
        one.checkpoints->choices = {*choice};
    return one;
}

int64_t ModelManifest::totalBytes() const
{
    return sumOf(files);
}

int64_t ModelManifest::totalBytes(const std::string& id) const
{
    return sumOf(filesFor(id));
}

namespace {

bool isSideFile(const ModelManifest& manifest, const ModelFile& file)
{
    if (!sameDir(file.dir, ModelManifest::kSideFileDir))
        return false;
    return !manifest.checkpoints || !sameDir(manifest.checkpoints->dir, ModelManifest::kSideFileDir);
}

} // namespace

std::vector<ModelFile> ModelManifest::sideFiles() const
{
    std::vector<ModelFile> list;
    for (const ModelFile& file : files)
        if (isSideFile(*this, file))
            list.push_back(file);
    return list;
}

int64_t ModelManifest::sideFileBytes() const
{
    return sumOf(sideFiles());
}

ModelManifest ModelManifest::withoutSideFile() const
{
    ModelManifest rest = *this;
    rest.files.clear();
    for (const ModelFile& file : files)
        if (!isSideFile(*this, file))
            rest.files.push_back(file);
    return rest;
}

ModelManifest ModelManifest::sideFileOnly() const
{
    ModelManifest only;
    only.format = format;
    only.files = sideFiles();
    return only;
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

    // Older packages have none; older applications ignore it and install
    // "files", which names one of the choices.
    if (const auto checkpoints = root.find("checkpoints"); checkpoints != root.end()) {
        ModelCheckpoints choice;
        if (!readCheckpoints(*checkpoints, &choice, error))
            return std::nullopt;
        manifest.checkpoints = std::move(choice);
    }
    return manifest;
}

ModelManifest ModelManifest::ofRepo(const char* dir, const char* repo, const char* commit,
                                    std::initializer_list<RepoFile> files)
{
    ModelManifest manifest;
    manifest.format = 1;
    for (const RepoFile& entry : files) {
        ModelFile file;
        file.dir = dir;
        file.name = entry.name;
        file.size = entry.size;
        file.sha256 = entry.sha256;
        file.repo = repo;
        file.commit = commit;
        file.path = entry.name;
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
