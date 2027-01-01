#include "ServerSettings.h"

#include "ServerLayout.h"

#include "core/utils/Paths.h"
#include "core/utils/StringUtils.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <charconv>

namespace nibbler {

namespace {

using Json = nlohmann::ordered_json;

// A value as the text it would be on the command line.
std::string textOf(const Json& value)
{
    if (value.is_string())
        return value.get<std::string>();
    if (value.is_boolean())
        return value.get<bool>() ? "on" : "off";
    if (value.is_number())
        return value.dump();
    return {};
}

// The other way: a switch and a whole number as what they are, so that the
// file reads well; the server takes a text as readily.
Json valueOf(const std::string& text)
{
    if (text == "on")
        return true;
    if (text == "off")
        return false;
    long long number = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), number);
    if (error == std::errc() && end == text.data() + text.size() && std::to_string(number) == text)
        return number;
    return text;
}

bool isOn(const Json& value, bool otherwise)
{
    const std::string text = toLower(textOf(value));
    if (text == "on" || text == "true" || text == "1" || text == "yes")
        return true;
    if (text == "off" || text == "false" || text == "0" || text == "no")
        return false;
    return otherwise;
}

int wholeOf(const Json& value, int otherwise)
{
    const std::string text = textOf(value);
    int number = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), number);
    return error == std::errc() && end == text.data() + text.size() ? number : otherwise;
}

std::vector<std::string> listOf(const Json& value)
{
    std::vector<std::string> list;
    if (value.is_array())
        for (const Json& entry : value)
            if (entry.is_string())
                list.push_back(entry.get<std::string>());
    return list;
}

void addOthers(Json& object, const std::string& others)
{
    const Json kept = others.empty() ? Json() : Json::parse(others, nullptr, false);
    if (kept.is_object())
        object.update(kept);
}

} // namespace

const ModelEntry* ServerSettings::model(std::string_view name) const
{
    const auto it = std::find_if(models.begin(), models.end(), [&](const ModelEntry& m) { return m.name == name; });
    return it == models.end() ? nullptr : &*it;
}

ModelEntry* ServerSettings::model(std::string_view name)
{
    return const_cast<ModelEntry*>(std::as_const(*this).model(name));
}

std::string ServerSettings::defaultName() const
{
    if (model(defaultModel))
        return defaultModel;
    return models.empty() ? std::string() : models.front().name;
}

std::string ServerSettings::freeName(const std::string& wanted) const
{
    std::string name = wanted;
    for (int i = 2; model(name); ++i)
        name = wanted + "-" + std::to_string(i);
    return name;
}

std::string ServerSettings::toJson() const
{
    const ServerSettings defaults;
    Json root = Json::object();
    root["host"] = host;
    root["port"] = port;
    if (!apiKey.empty())
        root["apiKey"] = apiKey;
    if (!allowedHosts.empty())
        root["allowedHosts"] = allowedHosts;
    if (!trustedOrigins.empty())
        root["trustedOrigins"] = trustedOrigins;
    if (!store.empty())
        root["store"] = store;
    if (!defaultModel.empty())
        root["defaultModel"] = defaultModel;
    if (unknownModelFails)
        root["unknownModel"] = "error";
    if (switchOnRequest != defaults.switchOnRequest)
        root["switchOnRequest"] = switchOnRequest;
    if (loadAtStart != defaults.loadAtStart)
        root["loadAtStart"] = loadAtStart;
    if (sideBySide != defaults.sideBySide)
        root["sideBySide"] = sideBySide;
    if (freeRamGib != defaults.freeRamGib)
        root["freeRamGib"] = freeRamGib;
    if (keepDisplayOn != defaults.keepDisplayOn)
        root["keepDisplayOn"] = keepDisplayOn;
    if (imageFetch != defaults.imageFetch)
        root["imageFetch"] = imageFetch;
    if (imageFetchPrivate != defaults.imageFetchPrivate)
        root["imageFetchPrivate"] = imageFetchPrivate;
    if (answerRoom != defaults.answerRoom)
        root["answerRoom"] = answerRoom;
    if (thinkingLoop != defaults.thinkingLoop)
        root["thinkingLoop"] = thinkingLoop;
    addOthers(root, others);
    Json list = Json::array();
    for (const ModelEntry& entry : models) {
        Json m = Json::object();
        if (!entry.name.empty())
            m["name"] = entry.name;
        m["dir"] = entry.dir;
        if (!entry.kernel.empty())
            m["kernel"] = entry.kernel;
        if (!entry.options.empty()) {
            Json options = Json::object();
            for (const auto& [key, value] : entry.options)
                options[key] = valueOf(value);
            m["options"] = std::move(options);
        }
        if (entry.keepLoaded)
            m["keepLoaded"] = true;
        if (entry.unloadAfterS > 0)
            m["unloadAfterS"] = entry.unloadAfterS;
        addOthers(m, entry.others);
        list.push_back(std::move(m));
    }
    root["models"] = std::move(list);
    return root.dump(2, ' ', false, Json::error_handler_t::replace) + "\n";
}

std::optional<ServerSettings> ServerSettings::parse(std::string_view json, std::string* error)
{
    if (json.substr(0, 3) == "\xEF\xBB\xBF")
        json.remove_prefix(3);
    const Json root = Json::parse(json, nullptr, false);
    if (!root.is_object()) {
        if (error)
            *error = "it is not a JSON object";
        return std::nullopt;
    }
    ServerSettings s;
    Json others = Json::object();
    for (const auto& [key, value] : root.items()) {
        if (value.is_null())
            continue;
        if (key == "host")
            s.host = textOf(value);
        else if (key == "port")
            s.port = wholeOf(value, s.port);
        else if (key == "apiKey")
            s.apiKey = textOf(value);
        else if (key == "allowedHosts")
            s.allowedHosts = listOf(value);
        else if (key == "trustedOrigins")
            s.trustedOrigins = listOf(value);
        else if (key == "store")
            s.store = textOf(value);
        else if (key == "defaultModel")
            s.defaultModel = textOf(value);
        else if (key == "unknownModel")
            s.unknownModelFails = textOf(value) == "error";
        else if (key == "switchOnRequest")
            s.switchOnRequest = isOn(value, s.switchOnRequest);
        else if (key == "loadAtStart")
            s.loadAtStart = isOn(value, s.loadAtStart);
        else if (key == "sideBySide")
            s.sideBySide = isOn(value, s.sideBySide);
        else if (key == "freeRamGib")
            s.freeRamGib = wholeOf(value, s.freeRamGib);
        else if (key == "keepDisplayOn")
            s.keepDisplayOn = isOn(value, s.keepDisplayOn);
        else if (key == "imageFetch")
            s.imageFetch = isOn(value, s.imageFetch);
        else if (key == "imageFetchPrivate")
            s.imageFetchPrivate = isOn(value, s.imageFetchPrivate);
        else if (key == "answerRoom")
            s.answerRoom = wholeOf(value, s.answerRoom);
        else if (key == "thinkingLoop")
            s.thinkingLoop = wholeOf(value, s.thinkingLoop);
        else if (key == "models") {
            if (!value.is_array())
                continue;
            for (const Json& m : value) {
                if (!m.is_object())
                    continue;
                ModelEntry entry;
                Json unknown = Json::object();
                for (const auto& [name, field] : m.items()) {
                    if (name == "name")
                        entry.name = textOf(field);
                    else if (name == "dir")
                        entry.dir = textOf(field);
                    else if (name == "kernel")
                        entry.kernel = textOf(field);
                    else if (name == "keepLoaded")
                        entry.keepLoaded = isOn(field, false);
                    else if (name == "unloadAfterS")
                        entry.unloadAfterS = wholeOf(field, 0);
                    else if (name == "options" && field.is_object()) {
                        for (const auto& [option, set] : field.items())
                            if (!set.is_null())
                                entry.options[option] = textOf(set);
                    } else if (!field.is_null())
                        unknown[name] = field;
                }
                if (!unknown.empty())
                    entry.others = unknown.dump();
                // The server names one without a name after its kernel.
                if (entry.name.empty())
                    entry.name = s.freeName(entry.kernel.empty() ? Paths::fileName(ServerLayout::normalized(entry.dir))
                                                                 : entry.kernel);
                s.models.push_back(std::move(entry));
            }
        } else {
            others[key] = value;
        }
    }
    if (s.port < 1 || s.port > 65535)
        s.port = kDefaultPort;
    if (!others.empty())
        s.others = others.dump();
    if (error)
        error->clear();
    return s;
}

std::optional<ServerSettings> ServerSettings::load(const std::string& path, std::string* error)
{
    if (error)
        error->clear();
    if (!Paths::isFile(path))
        return ServerSettings();
    std::string text;
    if (!Paths::readFile(path, &text)) {
        if (error)
            *error = "it could not be read";
        return std::nullopt;
    }
    return parse(text, error);
}

bool ServerSettings::save(const std::string& path, std::string* error) const
{
    if (!Paths::makePath(Paths::parentDir(path))) {
        if (error)
            *error = "its folder could not be made";
        return false;
    }
    return Paths::writeFileAtomically(path, toJson(), error);
}

} // namespace nibbler
