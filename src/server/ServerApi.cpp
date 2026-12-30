#include "ServerApi.h"

#include "core/utils/StringUtils.h"
#include "net/HttpClient.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>

namespace nibbler {

namespace {

using Json = nlohmann::json;

// A load takes seconds to minutes.
constexpr int kLoadTimeoutMs = 30 * 60 * 1000;

std::string textOf(const Json& object, const char* key)
{
    const auto it = object.find(key);
    return it != object.end() && it->is_string() ? it->get<std::string>() : std::string();
}

double numberOf(const Json& object, const char* key)
{
    const auto it = object.find(key);
    return it != object.end() && it->is_number() ? it->get<double>() : 0.0;
}

std::string post(const ServerEndpoint& server, const std::string& path, const std::string& model,
                 const std::atomic<bool>* abort)
{
    Http::StreamOptions options;
    options.timeoutMs = kLoadTimeoutMs;
    options.abort = abort;
    if (!server.apiKey.empty())
        options.headers.push_back({ "Authorization", "Bearer " + server.apiKey });
    const Http::Response response = Http::postStream(server.url(path + "?wait=1"), Json { { "model", model } }.dump(),
                                                     options);
    if (response.ok())
        return {};
    if (response.status == 0)
        return "The server does not answer: " + response.error + ".";
    const std::string why = ServerApi::errorMessage(response.body);
    return why.empty() ? format("The server answered %d.", response.status) : why;
}

} // namespace

std::string ServerEndpoint::url(const std::string& path) const
{
    return format("http://%s:%d", host.c_str(), port) + path;
}

std::string ServerEndpoint::localHost(const std::string& listen)
{
    if (listen.empty() || listen == "0.0.0.0" || listen == "localhost")
        return "127.0.0.1";
    if (listen == "::" || listen == "[::]")
        return "[::1]";
    if (listen.find(':') != std::string::npos && listen.front() != '[')
        return "[" + listen + "]";
    return listen;
}

bool ServerModel::can(std::string_view ability) const
{
    return std::find(abilities.begin(), abilities.end(), ability) != abilities.end();
}

double ServerModel::loadProgress() const
{
    if (state != State::Loading || loadEstimateSeconds <= 0)
        return -1;
    return std::clamp(loadingSeconds / loadEstimateSeconds, 0.0, 0.99);
}

namespace ServerApi {

std::vector<ServerModel> parseModels(std::string_view json)
{
    std::vector<ServerModel> models;
    const Json root = Json::parse(json, nullptr, false);
    const auto list = root.is_object() ? root.find("models") : root.end();
    if (!root.is_object() || list == root.end() || !list->is_array())
        return models;
    for (const Json& m : *list) {
        if (!m.is_object())
            continue;
        ServerModel model;
        model.id = textOf(m, "id");
        if (const auto kernel = m.find("kernel"); kernel != m.end() && kernel->is_object())
            model.kernel = textOf(*kernel, "name");
        const std::string state = textOf(m, "state");
        model.state = state == "loaded"    ? ServerModel::State::Loaded
                    : state == "loading" ? ServerModel::State::Loading
                                         : ServerModel::State::Unloaded;
        model.error = asSentence(textOf(m, "error"));
        model.context = static_cast<int64_t>(numberOf(m, "context"));
        model.slots = static_cast<int>(numberOf(m, "slots"));
        if (const auto can = m.find("abilities"); can != m.end() && can->is_array())
            for (const Json& a : *can)
                if (a.is_string())
                    model.abilities.push_back(a.get<std::string>());
        model.running = static_cast<int>(numberOf(m, "running"));
        model.waiting = static_cast<int>(numberOf(m, "waiting"));
        model.loadingSeconds = numberOf(m, "loading_seconds");
        model.loadEstimateSeconds = numberOf(m, "load_estimate_seconds");
        models.push_back(std::move(model));
    }
    return models;
}

std::string errorMessage(std::string_view body)
{
    const Json root = Json::parse(body, nullptr, false);
    if (!root.is_object())
        return {};
    const auto error = root.find("error");
    if (error == root.end())
        return {};
    // A sentence of its own on the page.
    return asSentence(error->is_object() ? textOf(*error, "message")
                      : error->is_string() ? error->get<std::string>()
                                           : std::string());
}

std::string inQuery(std::string_view text)
{
    std::string out;
    for (const char c : text)
        out += std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '.' || c == '_' || c == '~'
            ? std::string(1, c)
            : format("%%%02X", static_cast<unsigned char>(c));
    return out;
}

std::string load(const ServerEndpoint& server, const std::string& model, const std::atomic<bool>* abort)
{
    return post(server, "/models/load", model, abort);
}

std::string unload(const ServerEndpoint& server, const std::string& model, const std::atomic<bool>* abort)
{
    return post(server, "/models/unload", model, abort);
}

} // namespace ServerApi
} // namespace nibbler
