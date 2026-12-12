#pragma once

#include <cmath>
#include <cstdio>
#include <limits>
#include <string>

#include <nlohmann/json.hpp>

namespace nibbler {

// The value a setting holds, as the settings database stores and reads it:
// null for "none", a bool, a number or a string.
//
// A JSON value already is that union, so it is used directly. The helpers
// below read one leniently: a number held as a string still converts, and
// a missing value yields the fallback.
using Variant = nlohmann::json;
using VariantMap = nlohmann::json;   // always an object

// Saturates rather than wrapping or going undefined.
//
// The values reaching this come out of the settings database, a file
// outside the process, so "1e300" and "9e18" are inputs to expect rather
// than impossibilities. Narrowing those with a plain cast is undefined
// behaviour; in practice it yields INT_MIN, which then passes a range
// check that was written to catch large numbers.
template <typename T>
T saturating(double value)
{
    if (std::isnan(value))
        return 0;
    if (value <= static_cast<double>(std::numeric_limits<T>::min()))
        return std::numeric_limits<T>::min();
    if (value >= static_cast<double>(std::numeric_limits<T>::max()))
        return std::numeric_limits<T>::max();
    return static_cast<T>(value);
}

inline int toInt(const Variant& v, int fallback = 0)
{
    if (v.is_number_integer())
        return saturating<int>(static_cast<double>(v.get<long long>()));
    if (v.is_number())
        return saturating<int>(v.get<double>());
    if (v.is_boolean())
        return v.get<bool>() ? 1 : 0;
    if (v.is_string()) {
        try {
            return std::stoi(v.get<std::string>());
        } catch (...) {
            return fallback;
        }
    }
    return fallback;
}

inline std::string toString(const Variant& v, const std::string& fallback = {})
{
    if (v.is_string())
        return v.get<std::string>();
    if (v.is_boolean())
        return v.get<bool>() ? "true" : "false";
    if (v.is_number_integer())
        return std::to_string(v.get<long long>());
    if (v.is_number()) {
        // Seventeen significant digits: any double reads back as itself.
        char buffer[32];
        std::snprintf(buffer, sizeof(buffer), "%.17g", v.get<double>());
        return buffer;
    }
    return fallback;
}

// The value under `key`; null when there is none.
inline Variant valueOf(const VariantMap& map, const std::string& key)
{
    if (!map.is_object())
        return nullptr;
    const auto it = map.find(key);
    return it == map.end() ? Variant(nullptr) : *it;
}

inline bool contains(const VariantMap& map, const std::string& key)
{
    return map.is_object() && map.find(key) != map.end();
}

// The type name settings rows carry: "bool", "int", "double" or
// "string", which is what SettingsManager writes into the `type` column.
inline const char* variantTypeName(const Variant& v)
{
    if (v.is_boolean())
        return "bool";
    if (v.is_number_integer())
        return "int";
    if (v.is_number())
        return "double";
    return "string";
}

} // namespace nibbler
