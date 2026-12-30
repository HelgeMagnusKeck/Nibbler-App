#include "OldInstallations.h"

#include "InPlaceUpdate.h"
#include "core/utils/Paths.h"
#include "core/utils/StringUtils.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>
#include <map>
#include <optional>
#include <set>

namespace nibbler::OldInstallations {

namespace {

namespace fs = std::filesystem;
using Json = nlohmann::ordered_json;

// The rules, one list for this and for the installers of the server: a file
// of the installation. What each entry means stands at its head.
Json rulesOf(const ServerLayout& layout)
{
    std::string text;
    Paths::readFile(layout.root + "/installer/earlier-settings.json", &text);
    Json rules = Json::parse(text, nullptr, false);
    return rules.is_object() ? std::move(rules) : Json::object();
}

const Json& at(const Json& object, const char* key)
{
    static const Json kNone;
    const auto it = object.is_object() ? object.find(key) : object.end();
    return object.is_object() && it != object.end() ? *it : kNone;
}

bool listed(const Json& list, const std::string& key)
{
    return std::find(list.begin(), list.end(), key) != list.end();
}

std::string textOf(const Json& value)
{
    if (value.is_string())
        return trimmed(value.get<std::string>());
    if (value.is_boolean())
        return value.get<bool>() ? "on" : "off";
    if (value.is_array()) {
        std::string list;
        for (const Json& entry : value)
            list += (list.empty() ? "" : ",") + textOf(entry);
        return list;
    }
    return value.is_number() ? value.dump() : std::string();
}

bool isOn(const Json& value)
{
    const std::string text = toLower(textOf(value));
    return text == "on" || text == "true" || text == "yes";
}

bool isOff(const Json& value)
{
    const std::string text = toLower(textOf(value));
    return text == "off" || text == "false" || text == "no";
}

std::string textAt(const Json& object, const std::string& key)
{
    return textOf(at(object, key.c_str()));
}

// What the application kept of the installation for this kernel's model.
const EarlierServerSettings::Server& keptOf(const std::string& kernel, const EarlierServerSettings& kept)
{
    static const EarlierServerSettings::Server kNone;
    return kernel == "qwen4" ? kept.qwen : kernel == "nano5" ? kept.mistral : kernel == "cascade3" ? kept.cascade : kNone;
}

// One installation: its rules and settings, its folder, and its model's
// where that is one of the user's.
struct Found {
    Json rule;
    std::string kernel;
    std::string title;
    std::string root;
    std::string modelFolder;
    // Used last, of those the application kept.
    bool last = false;
    Json settings = Json::object();
};

std::optional<Found> read(const Json& rule, const Json& rules, const ServerLayout& layout,
                          const EarlierServerSettings& kept)
{
#ifdef _WIN32
    const std::string folder = textAt(rule, "windows");
#else
    const std::string folder = textAt(rule, "linux");
#endif
    Found found;
    found.rule = rule;
    found.kernel = textAt(rule, "kernel");
    found.title = textAt(rule, "title");
    const EarlierServerSettings::Server& mine = keptOf(found.kernel, kept);
    if (found.kernel.empty() || (folder.empty() && mine.folder.empty()))
        return std::nullopt;
    found.root = mine.folder.empty() ? Paths::parentDir(layout.root) + "/" + folder
                                     : ServerLayout::normalized(mine.folder);
    found.last = &mine == &keptOf(kept.kind == "mistral" ? "nano5" : kept.kind == "cascade" ? "cascade3" : "qwen4", kept);
    // The application's own list, else the installation's file. In this
    // server's own folder that is the one kept of the server before it.
    std::string text = mine.options;
    std::string file = found.root + "/settings.json";
    if (ServerLayout::same(found.root, layout.root)) {
        file = InPlaceUpdate::keptSettings(layout, rules.dump());
        if (file.empty())
            return std::nullopt;
    }
    if (text.empty())
        Paths::readFile(file, &text);
    if (text.substr(0, 3) == "\xEF\xBB\xBF")
        text.erase(0, 3);
    Json settings = Json::parse(text, nullptr, false);
    if (settings.is_object())
        found.settings = std::move(settings);
    else if (mine.modelFolder.empty())
        return std::nullopt;
    found.modelFolder = ServerLayout::normalized(
        mine.modelFolder.empty() ? textAt(found.settings, textAt(rule, "modelDir")) : mine.modelFolder);
    return found;
}

std::vector<Found> readAll(const Json& rules, const ServerLayout& layout, const EarlierServerSettings& kept)
{
    std::vector<Found> all;
    for (const Json& rule : at(rules, "installations"))
        if (std::optional<Found> found = read(rule, rules, layout, kept))
            all.push_back(std::move(*found));
    return all;
}

bool holdsFiles(const std::string& folder, const ModelPart& part)
{
    return std::all_of(part.files.begin(), part.files.end(), [&](const ModelFile& file) {
        std::error_code error;
        const auto size = fs::file_size(Paths::toFsPath(folder + "/" + file.name), error);
        return !error && static_cast<int64_t>(size) == file.size;
    });
}

// The folder with the part's files: one in `places`, by its usual name or
// any other.
std::string placeOf(const ModelPart& part, const std::vector<std::string>& places)
{
    for (const std::string& place : places) {
        if (place.empty())
            continue;
        if (holdsFiles(place + "/" + part.folder, part))
            return place + "/" + part.folder;
        std::error_code error;
        fs::directory_iterator it(Paths::toFsPath(place), fs::directory_options::skip_permission_denied, error);
        for (const fs::directory_iterator end; !error && it != end; it.increment(error)) {
            const std::string folder = Paths::fromFsPath(it->path());
            std::error_code ignored;
            if (it->is_directory(ignored) && holdsFiles(folder, part))
                return ServerLayout::normalized(folder);
        }
    }
    return {};
}

void takeHost(const Json& names, const Json& old, ServerSettings& s)
{
    // Under the server's names, and read as the server's own file is.
    Json host = Json::object();
    for (const auto& [from, to] : names.items()) {
        const Json& value = at(old, from.c_str());
        const std::string text = textOf(value);
        const std::string key = textOf(to);
        if (text.empty())
            continue;
        const Json number = Json::parse(text, nullptr, false);
        if (key == "allowedHosts" || key == "trustedOrigins") {
            Json list = Json::array();
            for (const std::string& entry : split(text, ','))
                if (!trimmed(entry).empty())
                    list.push_back(trimmed(entry));
            host[key] = std::move(list);
        } else if (key == "host" || key == "apiKey") {
            host[key] = text;
        } else if (isOn(value) || isOff(value)) {
            host[key] = isOn(value);
        } else if (number.is_number_integer()) {
            host[key] = number;
        }
    }
    const std::optional<ServerSettings> read = ServerSettings::parse(host.dump());
    if (!read)
        return;
    s.host = read->host;
    s.port = read->port;
    s.apiKey = read->apiKey;
    s.allowedHosts = read->allowedHosts;
    s.trustedOrigins = read->trustedOrigins;
    s.imageFetch = read->imageFetch;
    s.imageFetchPrivate = read->imageFetchPrivate;
    s.thinkingLoop = read->thinkingLoop;
    s.answerRoom = read->answerRoom;
}

// `value` as the option takes it; nothing where it does not fit.
std::optional<std::string> fitted(const KernelOption& option, const Json& value)
{
    using Kind = KernelOption::Kind;
    const std::string text = textOf(value);
    const Json number = Json::parse(text, nullptr, false);
    switch (option.kind) {
    case Kind::Flag:
        if (isOn(value) || isOff(value))
            return isOn(value) ? "on" : "off";
        return std::nullopt;
    case Kind::Integer:
        return number.is_number_integer() ? std::optional(text) : std::nullopt;
    case Kind::Real:
        return number.is_number() ? std::optional(text) : std::nullopt;
    case Kind::Choice:
        if (std::find(option.choices.begin(), option.choices.end(), text) == option.choices.end())
            return std::nullopt;
        break;
    case Kind::Text:
    case Kind::Path:
        break;
    }
    return text;
}

struct Converted {
    // By the kernel's keys, the defaults among them.
    std::map<std::string, std::string> options;
    // What was not taken, a phrase each.
    std::vector<std::string> lost;
};

Converted convert(const Found& found, const Kernel& kernel, const Json& rules)
{
    Converted out;
    const Json& rule = found.rule;
    const Json& old = found.settings;
    const auto on = [&old](const std::string& key) { return isOn(at(old, key.c_str())); };
    const auto set = [&](const std::string& name, const Json& value) {
        const KernelOption* option = kernel.option(name);
        const std::optional<std::string> text = option ? fitted(*option, value) : std::nullopt;
        if (text)
            out.options[option->key] = *text;
        return text.has_value();
    };

    for (const auto& [key, brings] : at(rule, "with").items())
        if (on(key))
            for (const auto& [name, value] : brings.items())
                set(name, value);
    std::set<std::string> done { textAt(rules, "name"), textAt(rule, "modelDir") };
    for (const auto& [key, name] : at(rules, "host").items())
        done.insert(key);
    for (const Json& one : at(rule, "switched")) {
        const std::string key = textAt(one, "switch");
        const Json& given = at(old, textAt(one, "value").c_str());
        const Json& value = textOf(given).empty() ? at(one, "otherwise") : given;
        if (on(key) && !textOf(value).empty())
            set(textAt(one, "option"), value);
        done.insert({ key, textAt(one, "value") });
    }
    if (const Json& disk = at(rule, "disk"); disk.is_object()) {
        const std::string folder = textAt(disk, "folder");
        const std::string name = textAt(disk, "option");
        done.insert({ folder, name });
        if (!textAt(old, folder).empty() && kernel.option(name)) {
            const Json& gib = at(old, name.c_str());
            set(name, textOf(gib).empty() ? at(disk, "gib") : gib);
            out.lost.push_back("the conversations saved on the disk so far");
        }
    }

    for (const auto& [key, value] : old.items()) {
        const std::string text = textOf(value);
        if (done.contains(key) || text.empty())
            continue;
        if (const Json number = Json::parse(text, nullptr, false); number.is_number()) {
            const double amount = number.get<double>();
            if ((amount == 0 && listed(at(rule, "zeroIsUnset"), key))
                || (amount < 0 && listed(at(rule, "negativeIsUnset"), key)))
                continue;
        }
        // Without a word about its partner a switch that is on had its
        // effect.
        const std::string partner = textAt(at(rule, "onlyWith"), key);
        if (!partner.empty() && !on(partner) && (old.contains(partner) || !isOn(value)))
            continue;
        Json now = value;
        const Json& values = at(at(rule, "values"), key.c_str());
        const std::string spelled = isOn(value) ? "true" : isOff(value) ? "false" : toLower(text);
        if (values.is_object() && values.contains(spelled)) {
            now = values[spelled];
            if (now.is_null())
                continue;
        }
        const std::string renamed = textAt(at(rule, "options"), key);
        if (!set(renamed.empty() ? key : renamed, now) && !at(rule, "with").contains(key))
            out.lost.push_back(key);
    }
    return out;
}

} // namespace

bool any(const ServerLayout& layout, const EarlierServerSettings& kept)
{
    return !readAll(rulesOf(layout), layout, kept).empty();
}

std::vector<std::string> kernels(const ServerLayout& layout, const EarlierServerSettings& kept)
{
    std::vector<std::string> names;
    for (const Found& found : readAll(rulesOf(layout), layout, kept))
        names.push_back(found.kernel);
    return names;
}

TakenOver takeOver(const ServerLayout& layout, const EarlierServerSettings& kept, const std::vector<Kernel>& kernels,
                   const std::vector<ModelCard>& cards, const std::vector<std::string>& pcGpus, ServerSettings settings)
{
    TakenOver out;
    const bool first = settings.models.empty();
    const Json rules = rulesOf(layout);
    const std::vector<Found> all = readAll(rules, layout, kept);
    const Found* last = nullptr;
    for (const Found& found : all) {
        const auto kernel = std::find_if(kernels.begin(), kernels.end(),
                                         [&](const Kernel& k) { return k.name == found.kernel; });
        if (kernel == kernels.end()) {
            out.notes.push_back(found.title + ": its model is not among this server's.");
            continue;
        }
        const auto its = std::find_if(cards.begin(), cards.end(),
                                      [&](const ModelCard& c) { return c.kernel == found.kernel; });
        const ModelCard card = its == cards.end() ? ModelCard() : *its;
        const std::string models = found.root + "/models";
        ModelEntry entry;
        entry.kernel = kernel->name;
        entry.dir = found.modelFolder;
        if (const ModelPart* part = card.modelPart(); part && entry.dir.empty())
            entry.dir = placeOf(*part, { models });
        if (entry.dir.empty() || !Paths::isDir(entry.dir)) {
            out.notes.push_back(found.title + ": its model files were not found.");
            continue;
        }
        if (std::any_of(settings.models.begin(), settings.models.end(),
                        [&](const ModelEntry& m) { return ServerLayout::same(m.dir, entry.dir); }))
            continue;

        Converted converted = convert(found, *kernel, rules);
        for (const auto& [key, value] : card.options)
            entry.options[key] = value;
        std::set<std::string> given;
        for (const auto& [key, value] : converted.options) {
            entry.options[key] = value;
            given.insert(key);
        }
        // The parts beside the model: where the settings name them, else
        // where they usually lay.
        for (const ModelPart& part : card.partsFor(pcGpus)) {
            if (part.option.empty())
                continue;
            const auto named = converted.options.find(part.option);
            std::string path = named == converted.options.end() ? std::string() : named->second;
            if (path.empty() || (!Paths::isDir(path) && !Paths::isFile(path))) {
                path = placeOf(part, { models, Paths::parentDir(entry.dir) });
                if (!path.empty())
                    path = part.pathIn(path);
            }
            part.put(entry.options, path, given);
        }
        // What the kernel does anyway need not be said.
        std::erase_if(entry.options, [&](const auto& set) {
            const KernelOption* option = kernel->option(set.first);
            return option && set.second == option->defaultText;
        });

        const std::string alias = textAt(found.settings, textAt(rules, "name"));
        entry.name = settings.freeName(alias.empty() ? entry.kernel : alias);
        if (!converted.lost.empty()) {
            std::string list;
            for (const std::string& what : converted.lost)
                list += (list.empty() ? "" : ", ") + what;
            out.notes.push_back(found.title + ", not taken over: " + list + ".");
        }
        out.models.push_back(entry.name);
        if (!last || found.last) {
            last = &found;
            if (first)
                settings.defaultModel = entry.name;
        }
        settings.models.push_back(std::move(entry));
    }
    if (first && last)
        takeHost(at(rules, "host"), last->settings, settings);
    out.settings = std::move(settings);
    return out;
}

} // namespace nibbler::OldInstallations
