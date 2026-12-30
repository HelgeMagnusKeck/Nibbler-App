#include "Kernels.h"

#include "ConsoleProgram.h"
#include "Gpus.h"
#include "PackageFiles.h"
#include "core/Machine.h"
#include "core/logging/LogCategories.h"
#include "core/utils/Paths.h"
#include "core/utils/StringUtils.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>

namespace nibbler {

namespace {

using Json = nlohmann::ordered_json;

std::string textAt(const Json& object, const char* key)
{
    const auto it = object.is_object() ? object.find(key) : object.end();
    return object.is_object() && it != object.end() && it->is_string() ? it->get<std::string>() : std::string();
}

bool flagAt(const Json& object, const char* key)
{
    const auto it = object.is_object() ? object.find(key) : object.end();
    return object.is_object() && it != object.end() && it->is_boolean() && it->get<bool>();
}

double numberAt(const Json& object, const char* key)
{
    const auto it = object.is_object() ? object.find(key) : object.end();
    return object.is_object() && it != object.end() && it->is_number() ? it->get<double>() : 0.0;
}

// A file's size; 0 where it is none.
int64_t sizeAt(const Json& object)
{
    const double size = numberAt(object, "size");
    return size >= 1 && size < 1e15 ? static_cast<int64_t>(size) : 0;
}

std::vector<std::string> textsAt(const Json& object, const char* key)
{
    std::vector<std::string> texts;
    const auto it = object.is_object() ? object.find(key) : object.end();
    if (object.is_object() && it != object.end() && it->is_array())
        for (const Json& entry : *it)
            if (entry.is_string())
                texts.push_back(entry.get<std::string>());
    return texts;
}

bool holds(const std::vector<std::string>& list, const std::string& value)
{
    return std::find(list.begin(), list.end(), value) != list.end();
}

ModelLicense licenseAt(const Json& object)
{
    const auto it = object.find("license");
    if (it == object.end())
        return {};
    return { textAt(*it, "name"), textAt(*it, "url") };
}

std::optional<ModelFile> fileOf(const Json& json)
{
    ModelFile file;
    file.name = textAt(json, "name");
    file.size = sizeAt(json);
    file.sha256 = toLower(textAt(json, "sha256"));
    for (const std::string& also : textsAt(json, "sha256_also"))
        file.sha256Also.push_back(toLower(also));
    file.repo = textAt(json, "repo");
    file.commit = textAt(json, "commit");
    file.path = textAt(json, "path");
    // It may lie in a folder of the part's: "encoder/weights.safetensors".
    const std::vector<std::string> names = split(file.name, '/');
    if (names.empty() || !std::all_of(names.begin(), names.end(), &Kernels::isPlainName) || file.size <= 0
        || !Kernels::isSha256(file.sha256))
        return std::nullopt;
    return file;
}

KernelOption::Kind kindOf(const std::string& text)
{
    using Kind = KernelOption::Kind;
    return text == "integer" ? Kind::Integer
         : text == "real"    ? Kind::Real
         : text == "path"    ? Kind::Path
         : text == "choice"  ? Kind::Choice
         : text == "flag"    ? Kind::Flag
                             : Kind::Text;
}

std::vector<std::pair<std::string, std::string>> optionsAt(const Json& object, const char* key)
{
    std::vector<std::pair<std::string, std::string>> out;
    if (!object.is_object())
        return out;
    if (const auto options = object.find(key); options != object.end() && options->is_object())
        for (const auto& [name, value] : options->items())
            out.emplace_back(name, value.is_string()    ? value.get<std::string>()
                                   : value.is_boolean() ? std::string(value.get<bool>() ? "on" : "off")
                                                        : value.dump());
    return out;
}

} // namespace

const KernelOption* Kernel::option(std::string_view nameOrKey) const
{
    const auto it = std::find_if(options.begin(), options.end(), [&](const KernelOption& o) {
        return o.key == nameOrKey || o.name == nameOrKey;
    });
    return it == options.end() ? nullptr : &*it;
}

const KernelOption* Kernel::sectionOf(const KernelOption& option) const
{
    const KernelOption* flag = option.section.empty() ? nullptr : this->option(option.section);
    // Sections hold no sections.
    return flag && flag->kind == KernelOption::Kind::Flag && flag->section.empty() ? flag : nullptr;
}

bool Kernel::isSection(const KernelOption& option) const
{
    return std::any_of(options.begin(), options.end(), [&](const KernelOption& o) {
        const KernelOption* flag = sectionOf(o);
        return flag && flag->key == option.key;
    });
}

bool ModelFile::accepts(const std::string& digest) const
{
    return !digest.empty() && (digest == sha256 || holds(sha256Also, digest));
}

std::vector<std::string> ModelFile::digests() const
{
    std::vector<std::string> all { sha256 };
    all.insert(all.end(), sha256Also.begin(), sha256Also.end());
    return all;
}

std::string ModelFile::url(const std::string& base) const
{
    if (repo.empty() || commit.empty() || path.empty())
        return {};
    return base + "/" + repo + "/resolve/" + commit + "/" + path;
}

int64_t ModelPart::bytes() const
{
    int64_t sum = 0;
    for (const ModelFile& entry : files)
        sum += entry.size;
    return sum;
}

void ModelPart::put(std::map<std::string, std::string>& options, const std::string& path,
                    const std::set<std::string>& kept) const
{
    if (path.empty())
        options.erase(option);
    else
        options[option] = path;
    for (const auto& [key, value] : path.empty() ? with : without)
        if (!kept.contains(key))
            options.erase(key);
    for (const auto& [key, value] : path.empty() ? without : with)
        if (!kept.contains(key))
            options[key] = value;
}

void ModelCard::startOptions(std::map<std::string, std::string>& into, const std::vector<std::string>& pcGpus) const
{
    for (const auto& [key, value] : options)
        into[key] = value;
    for (const ModelPart& part : partsFor(pcGpus))
        if (!part.option.empty()) {
            const auto it = into.find(part.option);
            part.put(into, it == into.end() ? std::string() : std::string(it->second));
        }
}

const ModelPart* ModelCard::modelPart() const
{
    const auto it = std::find_if(parts.begin(), parts.end(), [](const ModelPart& p) { return p.option.empty(); });
    return it == parts.end() ? nullptr : &*it;
}

std::string ModelCard::gpuOf(const std::vector<std::string>& pcGpus) const
{
    const auto it = std::find_if(pcGpus.begin(), pcGpus.end(), [this](const std::string& gpu) { return holds(gpus, gpu); });
    return it == pcGpus.end() ? std::string() : *it;
}

std::string ModelCard::unsureOf(const std::vector<std::string>& pcGpus) const
{
    if (!gpuOf(pcGpus).empty())
        return {};
    const auto it = std::find_if(pcGpus.begin(), pcGpus.end(), [this](const std::string& gpu) {
        return gpu.ends_with(':') && std::any_of(gpus.begin(), gpus.end(), [&gpu](const std::string& its) {
            return Gpus::makerOf(its) == Gpus::makerOf(gpu);
        });
    });
    return it == pcGpus.end() ? std::string() : *it;
}

std::vector<ModelPart> ModelCard::partsFor(const std::vector<std::string>& pcGpus) const
{
    // By the model's own GPU, whatever else is in the PC.
    const std::string its = gpuOf(pcGpus);
    const bool known = !pcGpus.empty() && unsureOf(pcGpus).empty();
    std::vector<ModelPart> out;
    for (const ModelPart& part : parts) {
        if (!part.platforms.empty() && !holds(part.platforms, Kernels::platform()))
            continue;
        if (!part.gpus.empty() && known && !holds(part.gpus, its))
            continue;
        out.push_back(part);
    }
    return out;
}

bool ModelCard::runsOn(const std::vector<std::string>& pcGpus) const
{
    return gpus.empty() || pcGpus.empty() || !gpuOf(pcGpus).empty() || !unsureOf(pcGpus).empty();
}

const ModelCard::Memory& ModelCard::memoryFor(const std::vector<std::string>& pcGpus) const
{
    const auto it = memoryOn.find(gpuOf(pcGpus));
    return it == memoryOn.end() ? memory : it->second;
}

std::optional<ModelCard> ModelCard::parse(std::string_view json, std::string* error)
{
    const auto fail = [error](std::string why) -> std::optional<ModelCard> {
        if (error)
            *error = std::move(why);
        return std::nullopt;
    };
    const Json root = Json::parse(json, nullptr, false);
    if (!root.is_object())
        return fail("it is not a JSON object");
    if (numberAt(root, "format") != 1)
        return fail("it is of a format this version of Nibbler does not know");
    ModelCard card;
    card.kernel = textAt(root, "kernel");
    card.title = textAt(root, "title");
    card.about = textAt(root, "about");
    card.license = licenseAt(root);
    card.gpus = textsAt(root, "gpus");
    card.platforms = textsAt(root, "platforms");
    const auto memoryOf = [](const Json& json) { return Memory { numberAt(json, "gpu_gib"), numberAt(json, "ram_gib") }; };
    if (const auto memory = root.find("memory"); memory != root.end())
        card.memory = memoryOf(*memory);
    if (const auto on = root.find("memory_on"); on != root.end() && on->is_object())
        for (const auto& [gpu, memory] : on->items())
            card.memoryOn[gpu] = memoryOf(memory);
    card.options = optionsAt(root, "options");
    if (card.kernel.empty())
        return fail("it names no kernel");
    if (card.title.empty())
        card.title = card.kernel;
    if (const auto parts = root.find("parts"); parts != root.end() && parts->is_array()) {
        for (const Json& p : *parts) {
            ModelPart part;
            part.name = textAt(p, "name");
            part.title = textAt(p, "title");
            part.about = textAt(p, "about");
            part.folder = textAt(p, "folder");
            part.required = flagAt(p, "required");
            part.recommended = flagAt(p, "recommended");
            part.with = optionsAt(p, "with");
            part.without = optionsAt(p, "without");
            part.option = textAt(p, "option");
            part.file = textAt(p, "file");
            part.platforms = textsAt(p, "platforms");
            part.gpus = textsAt(p, "gpus");
            if (p.is_object())
                part.license = licenseAt(p);
            if (part.title.empty())
                part.title = part.name;
            if (!Kernels::isPlainName(part.folder))
                return fail("a part has no folder");
            if (!part.file.empty() && !Kernels::isPlainName(part.file))
                return fail("the file of the part " + part.name + " is no name");
            const auto files = p.find("files");
            if (files == p.end() || !files->is_array() || files->empty())
                return fail("the part " + part.name + " has no files");
            for (const Json& f : *files) {
                std::optional<ModelFile> file = fileOf(f);
                if (!file)
                    return fail("a file of the part " + part.name + " lacks its name, size or SHA-256");
                part.files.push_back(std::move(*file));
            }
            card.parts.push_back(std::move(part));
        }
    }
    if (error)
        error->clear();
    return card;
}

namespace Kernels {

namespace {

std::string& platformName()
{
#ifdef _WIN32
    static std::string name = std::string("win-") + Machine::kArchitecture;
#else
    static std::string name = std::string("linux-") + Machine::kArchitecture;
#endif
    return name;
}

} // namespace

std::string platform()
{
    return platformName();
}

void setPlatform(std::string name)
{
    static const std::string kOwn = platformName();
    platformName() = name.empty() ? kOwn : std::move(name);
}

bool isPlainName(const std::string& name)
{
    // Windows drops a dot or a space at the end of a name.
    return !name.empty() && name.back() != '.' && name.back() != ' '
        && name.find_first_of("\\/:*?\"<>|") == std::string::npos
        && std::none_of(name.begin(), name.end(), [](char c) { return static_cast<unsigned char>(c) < 0x20; });
}

bool isSha256(const std::string& text)
{
    return text.size() == 64 && text.find_first_not_of("0123456789abcdef") == std::string::npos;
}

std::vector<Kernel> parse(std::string_view json, std::string* error)
{
    std::vector<Kernel> kernels;
    const Json root = Json::parse(json, nullptr, false);
    const auto list = root.is_object() ? root.find("kernels") : root.end();
    if (!root.is_object() || list == root.end() || !list->is_array()) {
        if (error)
            *error = "the answer is not a list of kernels";
        return kernels;
    }
    for (const Json& k : *list) {
        Kernel kernel;
        kernel.name = textAt(k, "name");
        kernel.version = textAt(k, "version");
        kernel.commit = textAt(k, "commit");
        if (kernel.name.empty())
            continue;
        const auto options = k.find("options");
        if (options != k.end() && options->is_array()) {
            for (const Json& o : *options) {
                KernelOption option;
                option.name = textAt(o, "name");
                option.key = textAt(o, "key");
                option.title = textAt(o, "title");
                option.help = textAt(o, "help");
                option.kind = kindOf(textAt(o, "kind"));
                option.defaultText = textAt(o, "default");
                option.choices = textsAt(o, "choices");
                option.changesOutput = flagAt(o, "changes_output");
                option.section = textAt(o, "section");
                if (option.key.empty())
                    option.key = option.name;
                if (!option.name.empty())
                    kernel.options.push_back(std::move(option));
            }
        }
        kernels.push_back(std::move(kernel));
    }
    if (error)
        error->clear();
    return kernels;
}

std::vector<Kernel> describe(const ServerLayout& layout, std::string* error, std::function<bool()> cancelled)
{
    if (!Paths::isFile(layout.exe())) {
        if (error)
            *error = "the server is not installed";
        return {};
    }
    return describeIn(layout.exe(), {}, error, std::move(cancelled));
}

std::vector<Kernel> describeIn(const std::string& exe, const std::string& folder, std::string* error,
                               std::function<bool()> cancelled)
{
    ConsoleProgram::Options options;
    options.workingDir = Paths::parentDir(exe);
    options.timeoutMs = 30000;
    options.cancelled = std::move(cancelled);
    std::vector<std::string> arguments { "--describe" };
    if (!folder.empty())
        arguments = { "--kernels", Paths::toNative(folder), "--describe" };
    const ConsoleProgram::Result result = ConsoleProgram::run(exe, arguments, options);
    if (!result.ok()) {
        if (error)
            *error = result.error.empty() ? format("the server ended with exit code %lu", result.exitCode)
                                          : result.error;
        return {};
    }
    return parse(result.output, error);
}

std::optional<Installed> inspect(const std::string& folder)
{
    if (!Paths::isFile(folder + "/" + kKernelFileName))
        return std::nullopt;
    Installed kernel;
    kernel.folder = folder;
    kernel.name = Paths::fileName(folder);
    std::string text;
    if (!Paths::readFile(folder + "/package.json", &text))
        return kernel;
    const Json root = Json::parse(text, nullptr, false);
    if (textAt(root, "name") != "nibbler-kernel")
        return kernel;
    if (std::string name = textAt(root, "kernel"); isPlainName(name))
        kernel.name = std::move(name);
    kernel.version = textAt(root, "version");
    kernel.platform = textAt(root, "platform");
    if (const double api = numberAt(root, "interface"); api >= 1 && api <= 1e6)
        kernel.api = static_cast<int>(api);
    return kernel;
}

std::vector<Installed> installed(const ServerLayout& layout)
{
    std::vector<Installed> kernels;
    for (const std::string& name : PackageFiles::folderNamesIn(layout.kernelsDir()))
        if (std::optional<Installed> kernel = inspect(layout.kernelsDir() + "/" + name))
            kernels.push_back(std::move(*kernel));
    return kernels;
}

bool put(const ServerLayout& layout, const std::string& name, const std::string& from, std::string* error)
{
    const std::string to = layout.kernelsDir() + "/" + name;
    if (!PackageFiles::replaceFolder(from, to, error))
        return false;
    // One by that name in a folder that is called otherwise: the server
    // would find two.
    for (const Installed& other : installed(layout)) {
        std::string why;
        if (other.name == name && toLower(other.folder) != toLower(to) && !PackageFiles::removeFolder(other.folder, &why))
            logWarning(lcServer) << "not removed:" << loggablePath(other.folder) << why;
    }
    return true;
}

std::vector<ModelCard> cards(const ServerLayout& layout)
{
    std::vector<ModelCard> cards;
    std::error_code ec;
    namespace fs = std::filesystem;
    for (fs::directory_iterator it(Paths::toFsPath(layout.kernelsDir()), ec), end; !ec && it != end;
         it.increment(ec)) {
        const std::string file = Paths::fromFsPath(it->path()) + "/model.json";
        std::string text;
        if (!Paths::isFile(file) || !Paths::readFile(file, &text))
            continue;
        std::string why;
        if (std::optional<ModelCard> card = ModelCard::parse(text, &why))
            cards.push_back(std::move(*card));
        else
            logWarning(lcServer) << "not used:" << loggablePath(file) << "-" << why;
    }
    std::sort(cards.begin(), cards.end(), [](const ModelCard& a, const ModelCard& b) { return a.title < b.title; });
    return cards;
}

} // namespace Kernels
} // namespace nibbler
