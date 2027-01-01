// A stand-in for the server, for the tests: the real one takes the GPU, and
// a test must never start it. None of the application's code is in it.
//
// The tests copy it to <root>/bin/nibbler(.exe) (FakeInstallation.h). It
// takes the server's --settings, --kernels, --describe, --plan and
// --[no-]load-at-start, and ends with 2 at any other argument. Its kernels
// are the folders under bin/kernels that hold a fake.json:
//
//   { "version": "1.0.0", "options": [ ... as --describe prints them ... ],
//     "detail": { ... as --plan prints it ... },
//     "abilities": ["routes"], "loadMs": 300, "context": 8192, "slots": 4,
//     "fixedGib": 2, "poolGib": 0.5, "pinnedGib": 0.25,
//     "layers": 2, "experts": 8, "topK": 2 }
//
// A model with an option "loadFail" fails to load with that text; one with
// "loadMs" takes that long. The server's counters move while a model is
// loaded, so that speeds come out. With "sideBySide" in the settings a model
// is loaded beside the others.
//
//   FAKE_NIBBLER_FAIL=<message>      prints "error: <message>", ends with 1
//   FAKE_NIBBLER_DELAY_MS=<ms>       waits before it listens
//   FAKE_NIBBLER_EXIT_AFTER_MS=<ms>  ends with 3 this long after
//   FAKE_NIBBLER_STOP=ignore         ignores the clean stop
//   FAKE_NIBBLER_STOP_MS=<ms>        lives on this long after it, silent

#ifdef _WIN32
#define NOMINMAX
#endif
#include "../LoopbackHttpServer.h"

#include <nlohmann/json.hpp>

#include <atomic>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <future>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>

using nlohmann::json;
using nibbler::test::LoopbackHttpServer;
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

namespace {

constexpr double kGiB = 1073741824.0;

int environmentNumber(const char* name)
{
    const char* text = std::getenv(name);
    return text ? std::atoi(text) : 0;
}

// Told to stop: it answers nothing any more.
std::atomic<bool> g_ending { false };

json readJson(const fs::path& path)
{
    std::ifstream file(path, std::ios::binary);
    return json::parse(file, nullptr, false);
}

fs::path u8(const std::string& text)
{
    return fs::path(std::u8string(text.begin(), text.end()));
}

std::string text(const json& value)
{
    if (value.is_string())
        return value.get<std::string>();
    return value.is_boolean() ? (value.get<bool>() ? "on" : "off") : value.dump();
}

int number(const json& options, const char* key, int fallback)
{
    return options.contains(key) ? std::atoi(text(options.at(key)).c_str()) : fallback;
}

struct Model {
    std::string name;
    std::string dir;
    std::string kernel;
    json options = json::object();
    json its = json::object();
    std::string error;
    enum State { Unloaded, Loading, Loaded } state = Unloaded;
    Clock::time_point since;

    int context() const { return number(options, "context", its.value("context", 4096)); }
    int slots() const { return number(options, "slots", its.value("slots", 2)); }
    int loadMs() const { return number(options, "loadMs", its.value("loadMs", 0)); }
};

[[noreturn]] void fail(const std::string& message)
{
    std::fprintf(stderr, "error: %s\n", message.c_str());
    std::exit(1);
}

struct Server {
    json settings = json::object();
    std::map<std::string, json> kernels;
    std::vector<Model> models;
    std::string defaultModel;
    std::mutex mutex;
    Clock::time_point born = Clock::now();

    // Those made for another interface than this server's are left out.
    void readKernels(const fs::path& root, const fs::path& folder)
    {
        const auto interfaceOf = [](const fs::path& of) {
            const json package = readJson(of / "package.json");
            return package.is_object() ? package.value("interface", 1) : 1;
        };
        std::error_code error;
        for (const auto& entry : fs::directory_iterator(folder, error)) {
            const json its = readJson(entry.path() / "fake.json");
            if (its.is_object() && interfaceOf(entry.path()) == interfaceOf(root))
                kernels[its.value("name", entry.path().filename().string())] = its;
        }
    }

    void readSettings(const std::string& path)
    {
        settings = readJson(u8(path));
        if (!settings.is_object())
            fail("cannot read " + path);
        static const std::set<std::string> kKnown { "host", "port", "apiKey", "allowedHosts", "trustedOrigins", "store",
                                                    "defaultModel", "unknownModel", "switchOnRequest", "loadAtStart",
                                                    "imageFetch", "imageFetchPrivate", "answerRoom", "thinkingLoop",
                                                    "models", "sideBySide", "freeRamGib", "keepDisplayOn",
                                                    "newerSetting" };
        for (const auto& [key, value] : settings.items())
            if (!kKnown.contains(key))
                fail("settings.json: unknown setting '" + key + "'");
        for (const json& entry : settings.value("models", json::array())) {
            Model model;
            model.name = entry.value("name", "");
            model.dir = entry.value("dir", "");
            model.kernel = entry.value("kernel", "");
            model.options = entry.value("options", json::object());
            if (model.kernel.empty() && kernels.size() == 1)
                model.kernel = kernels.begin()->first;
            if (!kernels.contains(model.kernel))
                model.error = "no kernel can load " + model.dir;
            else if (!fs::exists(u8(model.dir) / "config.json"))
                model.error = model.dir + " has no config.json";
            else
                model.its = kernels[model.kernel];
            models.push_back(std::move(model));
        }
        if (models.empty())
            fail("no models in the settings");
        defaultModel = settings.value("defaultModel", models.front().name);
    }

    Model* find(const std::string& name)
    {
        for (Model& m : models)
            if (m.name == name)
                return &m;
        return nullptr;
    }

    // Under the lock: loads that are through.
    void settle()
    {
        for (Model& m : models) {
            if (m.state != Model::Loading || Clock::now() - m.since < std::chrono::milliseconds(m.loadMs()))
                continue;
            if (m.options.contains("loadFail")) {
                m.state = Model::Unloaded;
                m.error = text(m.options.at("loadFail"));
            } else {
                m.state = Model::Loaded;
                m.since = Clock::now();
                std::printf("%s is loaded\n", m.name.c_str());
            }
        }
    }

    // The one loaded; of that name, where one is given.
    Model* loaded(const std::string& name = {})
    {
        for (Model& m : models)
            if (m.state == Model::Loaded && (name.empty() || m.name == name))
                return &m;
        return nullptr;
    }

    // "" once it is loaded, else why not.
    std::string load(const std::string& name)
    {
        {
            const std::lock_guard lock(mutex);
            settle();
            Model* its = find(name);
            if (!its)
                return "there is no model '" + name + "': GET /v1/models lists them";
            if (its->its.empty())
                return its->error;
            if (its->state == Model::Unloaded) {
                if (!settings.value("sideBySide", false))
                    for (Model& m : models)
                        m.state = Model::Unloaded;
                its->error.clear();
                its->state = Model::Loading;
                its->since = Clock::now();
            }
        }
        for (;;) {
            {
                const std::lock_guard lock(mutex);
                settle();
                const Model* its = find(name);
                if (its->state != Model::Loading)
                    return its->error;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    }

    json modelsJson()
    {
        json list = json::array();
        for (const Model& m : models) {
            const double seconds = std::chrono::duration<double>(Clock::now() - m.since).count();
            list.push_back({ { "id", m.name },
                             { "path", m.dir },
                             { "kernel", { { "name", m.its.empty() ? "" : m.kernel } } },
                             { "state", m.state == Model::Loaded ? "loaded" : m.state == Model::Loading ? "loading" : "unloaded" },
                             { "failed", !m.error.empty() },
                             { "error", m.error.empty() ? json(nullptr) : json(m.error) },
                             { "context", m.its.empty() ? 0 : m.context() },
                             { "slots", m.its.empty() ? 0 : m.slots() },
                             { "abilities", m.its.value("abilities", json::array()) },
                             { "running", m.state == Model::Loaded ? 1 : 0 },
                             { "waiting", 0 },
                             { "loading_seconds", m.state == Model::Loading ? json(seconds) : json(nullptr) },
                             { "load_estimate_seconds", m.loadMs() / 1000.0 } });
        }
        return { { "models", list } };
    }

    json metrics()
    {
        const Model* its = loaded();
        const double seconds = its ? std::chrono::duration<double>(Clock::now() - its->since).count() : 0.0;
        const auto finished = static_cast<long long>(seconds);
        json engine = json(nullptr);
        if (its)
            engine = { { "model", its->name },
                       { "slots", its->slots() },
                       { "queued", 0 },
                       { "cache", { { "conversations", 3 }, { "lookups", 4 }, { "hits", 3 }, { "tokens_reused", 1234 },
                                    { "evictions", 1 } } } };
        return { { "requests", json::array() },
                 { "totals", { { "since", 1 }, { "requests", finished }, { "prompt", 1000 * finished },
                               { "reused", 200 * finished }, { "written", 100 * finished } } },
                 { "engine", engine } };
    }

    // One request after the other, a second each: read in its first third,
    // written at 100 tokens a second.
    json slots(const Model* its)
    {
        json list = json::array();
        if (!its)
            return list;
        const double seconds = std::chrono::duration<double>(Clock::now() - its->since).count();
        const double into = seconds - std::floor(seconds);
        const bool reads = into < 0.3;
        for (int i = 0; i < its->slots(); ++i) {
            const bool works = i == 0;
            list.push_back({ { "id", i }, { "n_ctx", its->context() }, { "is_processing", works },
                             { "state", !works ? "idle" : reads ? "prefill" : "decoding" },
                             { "tok_s", works && !reads ? 100.0 : 0.0 },
                             { "generated", works && !reads ? static_cast<int>(100 * (into - 0.3) / 0.7) : 0 },
                             { "prompt_tokens", works ? 1000 : 0 },
                             { "prefill_done", !works ? 0 : reads ? 200 + static_cast<int>(800 * into / 0.3) : 1000 },
                             { "reused", works ? json(200) : json(nullptr) } });
        }
        return list;
    }

    LoopbackHttpServer::Reply answer(const LoopbackHttpServer::Request& request)
    {
        LoopbackHttpServer::Reply reply;
        reply.contentType = "application/json";
        const auto refuse = [&](int status, const std::string& message) {
            reply.status = status;
            reply.body = json { { "error", { { "message", message } } } }.dump();
            return reply;
        };
        if (g_ending)
            return refuse(503, "the server is stopping");
        const std::string path = request.path.substr(0, request.path.find('?'));
        const std::string key = settings.value("apiKey", "");
        if (path != "/health" && !key.empty() && request.header("authorization") != "Bearer " + key)
            return refuse(401, "invalid api key");
        if (path == "/models/load" || path == "/models/unload") {
            const std::string name = json::parse(request.body, nullptr, false).value("model", "");
            if (path == "/models/load") {
                const std::string error = load(name);
                if (!error.empty())
                    return refuse(500, error);
            } else {
                const std::lock_guard lock(mutex);
                Model* its = find(name);
                if (!its)
                    return refuse(404, "there is no model '" + name + "'");
                its->state = Model::Unloaded;
            }
            reply.body = "{\"success\":true}";
            return reply;
        }
        if (path == "/v1/chat/completions") {
            // One word, and the timings of a fast read; the model is loaded
            // for it.
            const std::string error = load(json::parse(request.body, nullptr, false).value("model", defaultModel));
            if (!error.empty())
                return refuse(500, error);
            reply.contentType = "text/event-stream";
            reply.body = "data: {\"choices\":[{\"index\":0,\"delta\":{\"content\":\"ok\"}}],\"timings\":{\"cache_n\":0,"
                         "\"prompt_n\":100000,\"prompt_ms\":3000,\"prompt_per_second\":33333.3,\"predicted_n\":1,"
                         "\"predicted_per_second\":50}}\n\n"
                         "data: {\"choices\":[{\"index\":0,\"delta\":{},\"finish_reason\":\"length\"}]}\n\n"
                         "data: [DONE]\n\n";
            return reply;
        }
        const std::lock_guard lock(mutex);
        settle();
        const size_t named = request.path.find("model=");
        const Model* its = loaded(named == std::string::npos ? std::string()
                                                             : request.path.substr(named + 6, request.path.find('&', named) - named - 6));
        if (path == "/health") {
            reply.body = json { { "status", "ok" }, { "service", "nibbler" }, { "version", "1.0.0" },
                                { "model", defaultModel }, { "loaded", its != nullptr } }.dump();
        } else if (path == "/api/models") {
            reply.body = modelsJson().dump();
        } else if (path == "/metrics") {
            reply.body = metrics().dump();
        } else if (path == "/props") {
            const Model* of = its ? its : find(defaultModel);
            reply.body = json { { "default_generation_settings", { { "n_ctx", of->context() } } },
                                { "total_slots", of->slots() }, { "build_info", "1.0.0" }, { "nibbler", json::object() } }.dump();
        } else if (path == "/slots") {
            reply.body = slots(its).dump();
        } else if (path == "/api/routes" && its && its->its.contains("layers")) {
            const int layers = its->its["layers"], experts = its->its["experts"], topK = its->its["topK"];
            json picked = json::array();
            for (int layer = 0; layer < layers; ++layer)
                for (int k = 0; k < topK; ++k)
                    picked.push_back((layer + k) % experts);
            reply.body = json { { "model", its->name }, { "layers", layers }, { "experts", experts }, { "top_k", topK },
                                { "next", 1 }, { "dropped", false }, { "tokens", json::array() } }.dump();
        } else {
            return refuse(404, "there is no such route");
        }
        return reply;
    }
};

int describe(const Server& server)
{
    json list = json::array();
    for (const auto& [name, its] : server.kernels)
        list.push_back({ { "name", name }, { "version", its.value("version", "1.0.0") }, { "commit", "" },
                         { "gpu", nullptr }, { "options", its.value("options", json::array()) } });
    std::printf("%s\n", json { { "kernels", list } }.dump().c_str());
    return 0;
}

int plan(const Server& server)
{
    json list = json::array();
    bool failed = false;
    for (const Model& m : server.models) {
        if (m.its.empty()) {
            list.push_back({ { "model", m.name }, { "kernel", m.kernel }, { "error", m.error } });
            failed = true;
            continue;
        }
        const double perToken = m.its.value("poolGib", 0.0) * kGiB / m.its.value("context", 4096);
        const double pool = perToken * m.context();
        list.push_back({ { "model", m.name }, { "kernel", m.kernel }, { "context", m.context() }, { "slots", m.slots() },
                         { "device_fixed", m.its.value("fixedGib", 0.0) * kGiB }, { "pool_min", pool / 4 },
                         { "pool_want", pool }, { "pool_per_token", perToken },
                         { "pinned", m.its.value("pinnedGib", 0.0) * kGiB }, { "load_seconds", m.loadMs() / 1000.0 },
                         { "detail", m.its.value("detail", json::object()) } });
    }
    std::printf("%s\n", list.dump().c_str());
    return failed ? 1 : 0;
}

bool ignoresStop()
{
    const char* stop = std::getenv("FAKE_NIBBLER_STOP");
    return stop && std::string(stop) == "ignore";
}

#ifndef _WIN32
int g_stopMs = 0;

void onStop(int)
{
    g_ending = true;
    const timespec wait { g_stopMs / 1000, (g_stopMs % 1000) * 1000000L };
    nanosleep(&wait, nullptr);
    static const char kLine[] = "fake: clean stop\n";
    const ssize_t written = write(STDOUT_FILENO, kLine, sizeof(kLine) - 1);
    (void)written;
    _exit(0);
}
#endif

void armCleanStop()
{
#ifdef _WIN32
    const std::wstring name = L"Local\\nibbler-stop-" + std::to_wstring(GetCurrentProcessId());
    const HANDLE stop = CreateEventW(nullptr, TRUE, FALSE, name.c_str());
    if (!stop || ignoresStop())
        return;
    // A process that ends while a thread of it is just starting crashes now and
    // then, and a start that fails ends at once.
    const auto running = std::make_shared<std::promise<void>>();
    std::thread([stop, running] {
        running->set_value();
        WaitForSingleObject(stop, INFINITE);
        g_ending = true;
        Sleep(static_cast<DWORD>(environmentNumber("FAKE_NIBBLER_STOP_MS")));
        std::printf("fake: clean stop\n");
        ExitProcess(0);
    }).detach();
    running->get_future().wait();
#else
    g_stopMs = environmentNumber("FAKE_NIBBLER_STOP_MS");
    std::signal(SIGTERM, ignoresStop() ? SIG_IGN : onStop);
#endif
}

fs::path ownFolder()
{
#ifdef _WIN32
    wchar_t path[32768];
    GetModuleFileNameW(nullptr, path, 32768);
    return fs::path(path).parent_path();
#else
    return fs::read_symlink("/proc/self/exe").parent_path();
#endif
}

int run(const std::vector<std::string>& arguments)
{
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::string settings;
    fs::path kernels = ownFolder() / "kernels";
    bool describes = false;
    bool plans = false;
    int loadAtStart = -1;
    std::string shown = "fake: arguments:";
    for (size_t i = 0; i < arguments.size(); ++i) {
        const std::string& a = arguments[i];
        shown += " " + a;
        if (a == "--settings" && i + 1 < arguments.size()) {
            settings = arguments[++i];
            shown += " " + settings;
        } else if (a == "--kernels" && i + 1 < arguments.size()) {
            kernels = u8(arguments[++i]);
        } else if (a == "--describe") {
            describes = true;
        } else if (a == "--plan") {
            plans = true;
        } else if (a == "--load-at-start" || a == "--no-load-at-start") {
            loadAtStart = a == "--load-at-start";
        } else {
            std::fprintf(stderr, "error: unknown argument %s\n", a.c_str());
            return 2;
        }
    }
    Server server;
    server.readKernels(ownFolder().parent_path(), kernels);
    if (describes)
        return describe(server);
    server.readSettings(settings);
    if (plans)
        return plan(server);
    std::printf("%s\n", shown.c_str());

    armCleanStop();
    if (const char* message = std::getenv("FAKE_NIBBLER_FAIL"); message && *message)
        fail(message);
    std::this_thread::sleep_for(std::chrono::milliseconds(environmentNumber("FAKE_NIBBLER_DELAY_MS")));
    LoopbackHttpServer http([&server](const LoopbackHttpServer::Request& request) { return server.answer(request); },
                            server.settings.value("port", 8080));
    if (!http.isListening())
        fail("the port is taken");
    std::printf("nibbler 1.0.0 is ready\n");
    if (loadAtStart < 0 ? server.settings.value("loadAtStart", true) : loadAtStart == 1)
        std::thread([&server] { server.load(server.defaultModel); }).detach();
    if (const int life = environmentNumber("FAKE_NIBBLER_EXIT_AFTER_MS")) {
        std::this_thread::sleep_for(std::chrono::milliseconds(life));
        std::printf("error: something broke\n");
        std::_Exit(3);
    }
    for (;;)
        std::this_thread::sleep_for(std::chrono::seconds(60));
}

} // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t** argv)
{
    std::vector<std::string> arguments;
    for (int i = 1; i < argc; ++i) {
        const int size = WideCharToMultiByte(CP_UTF8, 0, argv[i], -1, nullptr, 0, nullptr, nullptr);
        std::string narrow(static_cast<size_t>(std::max(1, size)), '\0');
        WideCharToMultiByte(CP_UTF8, 0, argv[i], -1, narrow.data(), size, nullptr, nullptr);
        narrow.pop_back();
        arguments.push_back(std::move(narrow));
    }
    return run(arguments);
}
#else
int main(int argc, char** argv)
{
    return run({ argv + 1, argv + argc });
}
#endif
