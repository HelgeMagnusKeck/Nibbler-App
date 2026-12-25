#pragma once

#include <nlohmann/json.hpp>

#include <algorithm>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// How the start options of a server without a settings.json are kept in the
// application's settings: a JSON object of those that are not the defaults
// (MistralSettings, CascadeSettings).
namespace nibbler::KeptSettings {

// Each setting once, for the file both ways: its key, how to write it where
// it is not the default, and how to read it.
struct Reader {
    const nlohmann::json& object;
    std::string* warning;
    // The keys read: the rest are others().
    std::vector<std::string> asked {};

    void warn(const char* key)
    {
        if (warning)
            *warning += (warning->empty() ? "" : ", ") + std::string(key);
    }
    // Missing or null: as it is.
    const nlohmann::json* find(const char* key)
    {
        asked.push_back(key);
        const auto it = object.find(key);
        if (it == object.end() || it->is_null())
            return nullptr;
        return &*it;
    }
    void read(const char* key, int& value)
    {
        if (const nlohmann::json* j = find(key)) {
            if (j->is_number_integer())
                value = j->get<int>();
            else
                warn(key);
        }
    }
    void read(const char* key, std::optional<int>& value)
    {
        if (const nlohmann::json* j = find(key)) {
            if (j->is_number_integer())
                value = j->get<int>();
            else if (j->is_string() && j->get<std::string>() == "auto")
                value.reset();
            else
                warn(key);
        }
    }
    void read(const char* key, bool& value)
    {
        if (const nlohmann::json* j = find(key)) {
            if (j->is_boolean())
                value = j->get<bool>();
            else
                warn(key);
        }
    }
    void read(const char* key, std::string& value)
    {
        if (const nlohmann::json* j = find(key)) {
            if (j->is_string())
                value = j->get<std::string>();
            else
                warn(key);
        }
    }
    void read(const char* key, std::vector<std::string>& value)
    {
        if (const nlohmann::json* j = find(key)) {
            if (!j->is_array()) {
                warn(key);
                return;
            }
            std::vector<std::string> list;
            for (const nlohmann::json& item : *j) {
                if (!item.is_string()) {
                    warn(key);
                    return;
                }
                list.push_back(item.get<std::string>());
            }
            value = std::move(list);
        }
    }
    // A key of an older application's, for a setting that is gone: no one's
    // to keep.
    void retire(const char* key) { asked.push_back(key); }
    // What is there besides the settings read, as a JSON object: a newer
    // application's, to be written back as they are (putOthers()). "" for
    // nothing.
    std::string others() const
    {
        nlohmann::ordered_json out = nlohmann::ordered_json::object();
        for (const auto& [key, value] : object.items())
            if (std::find(asked.begin(), asked.end(), key) == asked.end())
                out[key] = value;
        return out.empty() ? std::string() : out.dump();
    }
};

template <typename T>
void put(nlohmann::ordered_json& out, const char* key, const T& value, const T& defaultValue)
{
    if (value != defaultValue)
        out[key] = value;
}

inline void put(nlohmann::ordered_json& out, const char* key, const std::optional<int>& value, const std::optional<int>& defaultValue)
{
    if (value == defaultValue)
        return;
    // Unset against a set default: said as the server's own choice.
    if (value)
        out[key] = *value;
    else
        out[key] = "auto";
}

// Reader::others() back into the object; a key of its own stays.
inline void putOthers(nlohmann::ordered_json& out, const std::string& others)
{
    if (others.empty())
        return;
    const nlohmann::json object = nlohmann::json::parse(others, nullptr, false);
    if (!object.is_object())
        return;
    for (const auto& [key, value] : object.items())
        if (!out.contains(key))
            out[key] = value;
}

} // namespace nibbler::KeptSettings
