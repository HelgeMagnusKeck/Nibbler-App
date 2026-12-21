#include "SideFileCheck.h"

#include "DisplayText.h"
#include "core/utils/Paths.h"
#include "server/ModelManifest.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <system_error>

namespace nibbler {

namespace {

// File names compared as Windows compares them: without regard to case.
bool sameName(const std::string& a, const std::string& b)
{
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
               return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
           });
}

bool startsWithName(const std::string& name, const std::string& prefix)
{
    return name.size() >= prefix.size() && sameName(name.substr(0, prefix.size()), prefix);
}

bool isSafetensors(const std::string& name)
{
    static const std::string kExtension = ".safetensors";
    return name.size() > kExtension.size() && sameName(name.substr(name.size() - kExtension.size()), kExtension);
}

// `name` in `folder`, whichever separator the folder was written with,
// as the platform writes paths.
std::string joined(const std::string& folder, const std::string& name)
{
    const bool separated = !folder.empty() && (folder.back() == '/' || folder.back() == '\\');
    return Paths::toNative(separated ? folder + name : folder + "/" + name);
}

} // namespace

SideFileCheck SideFileCheck::onDisk(const std::vector<ModelFile>& sideFiles)
{
    SideFileCheck check;
    // models.json lists one; a list of several names no one file.
    if (sideFiles.size() == 1) {
        check.name = sideFiles.front().name;
        check.size = sideFiles.front().size;
    }
    check.fileSize = [](const std::string& path) -> std::optional<int64_t> {
        std::error_code ec;
        const std::filesystem::path native = Paths::toFsPath(path);
        if (native.empty() || !std::filesystem::is_regular_file(native, ec))
            return std::nullopt;
        const auto bytes = std::filesystem::file_size(native, ec);
        if (ec)
            return std::nullopt;
        return static_cast<int64_t>(bytes);
    };
    check.filesIn = [](const std::string& folder) -> std::optional<std::vector<std::string>> {
        std::error_code ec;
        const std::filesystem::path native = Paths::toFsPath(folder);
        if (native.empty() || !std::filesystem::is_directory(native, ec))
            return std::nullopt;
        std::vector<std::string> names;
        for (std::filesystem::directory_iterator it(native, ec), end; !ec && it != end; it.increment(ec)) {
            std::error_code kind;
            if (it->is_regular_file(kind))
                names.push_back(Paths::fromFsPath(it->path().filename()));
        }
        return names;
    };
    return check;
}

std::string SideFileCheck::wrongSizeProblem(int64_t bytes) const
{
    return "This is not the W4 side file: it has " + DisplayText::count(bytes) + " bytes; " + name + " has "
         + DisplayText::count(size) + ". Checkpoint files don't work here.";
}

SideFileCheck::Result SideFileCheck::check(const std::string& path) const
{
    Result result;
    if (!looks()) {
        result.verdict = Verdict::SideFile;
        result.file = path;
        return result;
    }
    if (const std::optional<int64_t> bytes = fileSize(path)) {
        if (size > 0 && *bytes != size) {
            result.verdict = Verdict::WrongSize;
            result.problem = wrongSizeProblem(*bytes);
            return result;
        }
        result.verdict = Verdict::SideFile;
        result.file = path;
        return result;
    }
    if (filesIn(path))
        return inFolder(path);
    result.verdict = Verdict::Nothing;
    result.problem = "There is no file at this path.";
    return result;
}

SideFileCheck::Result SideFileCheck::inFolder(const std::string& folder) const
{
    Result result;
    const std::optional<std::vector<std::string>> names = filesIn ? filesIn(folder) : std::nullopt;
    std::vector<std::string> sized;
    std::optional<std::string> named;
    std::optional<int64_t> namedBytes;
    bool checkpointFiles = false;
    for (const std::string& file : names.value_or(std::vector<std::string>())) {
        if (!isSafetensors(file))
            continue;
        const std::optional<int64_t> bytes = fileSize ? fileSize(joined(folder, file)) : std::nullopt;
        if (sameName(file, name)) {
            named = file;
            namedBytes = bytes;
        }
        if (size > 0 && bytes == size)
            sized.push_back(file);
        else if (startsWithName(file, "model-"))
            checkpointFiles = true;
    }
    // Its own name first, where the size is right (or not known); else the
    // one file of its size.
    std::optional<std::string> found;
    if (named && (size <= 0 || namedBytes == size))
        found = named;
    else if (sized.size() == 1)
        found = sized.front();
    if (found) {
        result.verdict = Verdict::SideFile;
        result.file = joined(folder, *found);
        return result;
    }
    if (sized.size() > 1) {
        std::sort(sized.begin(), sized.end());
        std::string list;
        for (const std::string& file : sized)
            list += (list.empty() ? "" : ", ") + file;
        result.verdict = Verdict::Ambiguous;
        result.problem = "More than one file in this folder has the W4 side file's size (" + list
                       + "): enter the full path of the one to use.";
        return result;
    }
    result.verdict = Verdict::NoneInFolder;
    if (named && namedBytes) {
        result.problem = "The " + *named + " in this folder has " + DisplayText::count(*namedBytes) + " bytes, not "
                       + DisplayText::count(size) + ": it is not the W4 side file, or not all of it.";
        return result;
    }
    result.problem = "No W4 side file in this folder: it is " + name
                   + (size > 0 ? " (" + DisplayText::bytes(size) + ")." : std::string("."));
    if (checkpointFiles)
        result.problem += " The checkpoint's model-*.safetensors files are not a side file.";
    return result;
}

} // namespace nibbler
