#pragma once

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace nibbler {

// A model of the server's list.
struct ModelEntry {
    // What clients call it; unique in the list.
    std::string name;
    // Its folder, as the server is told it.
    std::string dir;
    // The kernel that loads it; empty: the server finds one.
    std::string kernel;
    // The kernel's options that differ from its defaults: the option's key
    // and the value as text ("on", "8192", "D:/x").
    std::map<std::string, std::string> options;
    // Not unloaded for another one; unloaded after so many seconds without
    // a request, 0 for never.
    bool keepLoaded = false;
    int unloadAfterS = 0;
    // The keys not known here, as ServerSettings::others.
    std::string others;

    bool operator==(const ModelEntry&) const = default;
};

// The server's settings.json, in the server's own form. The server refuses
// to start over a key it does not know, so nothing of the application's
// own is in it; a key this application does not know (a newer server's) is
// kept as it was.
struct ServerSettings {
    static constexpr int kDefaultPort = 8085;

    std::string host = "127.0.0.1";
    int port = kDefaultPort;
    std::string apiKey;
    std::vector<std::string> allowedHosts;
    std::vector<std::string> trustedOrigins;
    std::string store;
    std::string defaultModel;
    // Whether a request with a name the server does not know is an error
    // rather than the default model's.
    bool unknownModelFails = false;
    bool switchOnRequest = true;
    bool loadAtStart = true;
    // A model is loaded beside the others where the memory holds them, and
    // this much of the system's stays free.
    bool sideBySide = false;
    int freeRamGib = 8;
    // Windows: the display stays on while a model works. Servers up to
    // kLastWithoutDisplay do not know it, and do not start over it.
    bool keepDisplayOn = true;
    static constexpr const char* kLastWithoutDisplay = "1.0.1";
    bool imageFetch = true;
    bool imageFetchPrivate = false;
    int answerRoom = -1;
    int thinkingLoop = 256;
    std::vector<ModelEntry> models;
    // The keys not known here, as JSON of one object; empty for none.
    std::string others;

    bool operator==(const ServerSettings&) const = default;

    // The server answers other PCs too.
    bool onNetwork() const { return host != "127.0.0.1" && host != "localhost" && host != "::1"; }
    const ModelEntry* model(std::string_view name) const;
    ModelEntry* model(std::string_view name);
    // The model the server loads first: `defaultModel`, else the first.
    std::string defaultName() const;
    // `wanted`, or `wanted-2`, ... where a model has that name already.
    std::string freeName(const std::string& wanted) const;

    std::string toJson() const;
    // Nothing, and why, where the text is not a settings file.
    static std::optional<ServerSettings> parse(std::string_view json, std::string* error = nullptr);
    // The file's settings; the defaults where there is no file. Nothing,
    // and why, where there is one that cannot be read: it is then not to
    // be written over.
    static std::optional<ServerSettings> load(const std::string& path, std::string* error = nullptr);
    bool save(const std::string& path, std::string* error = nullptr) const;
};

} // namespace nibbler
