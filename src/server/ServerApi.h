#pragma once

// The running server's own list of its models, and loading and unloading
// them, over HTTP.

#include <atomic>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace nibbler {

// Where a server on this PC answers.
struct ServerEndpoint {
    // "127.0.0.1", or the one address the server listens on.
    std::string host = "127.0.0.1";
    int port = 0;
    std::string apiKey;

    std::string url(const std::string& path = {}) const;
    bool operator==(const ServerEndpoint&) const = default;

    // The address that reaches a server listening on `listen` from this PC.
    static std::string localHost(const std::string& listen);
};

// A model as the running server has it (GET /api/models).
struct ServerModel {
    enum class State { Unloaded, Loading, Loaded };

    std::string id;
    std::string kernel;
    State state = State::Unloaded;
    // Why it cannot be loaded, in the server's words; empty where nothing
    // is known against it.
    std::string error;
    int64_t context = 0;
    int slots = 0;
    std::vector<std::string> abilities;
    int running = 0;
    int waiting = 0;
    // How long its load has run, and about how long it takes.
    double loadingSeconds = 0;
    double loadEstimateSeconds = 0;

    bool operator==(const ServerModel&) const = default;
    bool can(std::string_view ability) const;
    // How far its load is, 0 to 0.99; -1 while it is not loading or the
    // time it takes is not known.
    double loadProgress() const;
};

namespace ServerApi {

// A model's name, or any text, as a query has it ("a%20b").
std::string inQuery(std::string_view text);

// The body of GET /api/models.
std::vector<ServerModel> parseModels(std::string_view json);

// The sentence of an error's body ({"error": {"message": ...}}); empty
// where it has none.
std::string errorMessage(std::string_view body);

// Asks the server to load or unload `model`, and waits until it has.
// Empty where it did, else why not, in the server's words. Blocking, for a
// worker thread; `abort` gives up the wait, not the load.
std::string load(const ServerEndpoint& server, const std::string& model, const std::atomic<bool>* abort = nullptr);
std::string unload(const ServerEndpoint& server, const std::string& model, const std::atomic<bool>* abort = nullptr);

} // namespace ServerApi
} // namespace nibbler
