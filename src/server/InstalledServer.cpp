#include "InstalledServer.h"

#include "InPlaceUpdate.h"

#include "core/utils/Paths.h"
#include "core/utils/StringUtils.h"

#include <nlohmann/json.hpp>

namespace nibbler {

InstalledServer InstalledServer::inspect(const ServerLayout& layout)
{
    InstalledServer out;
    out.present = !layout.root.empty() && Paths::isFile(layout.exe());
    std::string text;
    if (layout.root.empty())
        return out;
    if (!Paths::readFile(layout.packageFile(), &text)) {
        // A very old one had no package.json, and some people deleted it.
        // This server has no models.json.
        out.earlier = out.present
            && (Paths::isFile(layout.root + "/models.json") || InPlaceUpdate::hasEarlierSettings(layout));
        out.present = out.present && !out.earlier;
        return out;
    }
    const nlohmann::json root = nlohmann::json::parse(text, nullptr, false);
    if (!root.is_object())
        return out;
    const auto textOf = [](const nlohmann::json& object, const char* key) {
        const auto it = object.find(key);
        return it != object.end() && it->is_string() ? it->get<std::string>() : std::string();
    };
    if (toLower(textOf(root, "name")) != "nibbler")
        return out;
    if (!root.contains("interface")) {
        out.present = false;
        out.earlier = true;
        return out;
    }
    out.version = textOf(root, "version");
    out.platform = textOf(root, "platform");
    if (const auto api = root.find("interface"); api != root.end() && api->is_number_integer()) {
        const int64_t number = api->get<int64_t>();
        out.api = number > 0 && number < 1'000'000 ? static_cast<int>(number) : 0;
    }
    if (const auto kernels = root.find("kernels"); kernels != root.end() && kernels->is_array())
        for (const nlohmann::json& k : *kernels)
            if (k.is_object() && !textOf(k, "name").empty())
                out.kernels.emplace_back(textOf(k, "name"), textOf(k, "version"));
    return out;
}

} // namespace nibbler
