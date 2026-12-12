#pragma once

#include <optional>
#include <string>
#include <vector>

namespace nibbler {

// The Nibbler server as it is installed on this PC: a folder of its own,
// laid out exactly as the server's own installer lays it out, so that an
// installation made by either is one the other can repair, update, start
// and stop:
//
//     <root>\bin\nibbler.exe          the server
//     <root>\bin\*.dll                the libraries it needs (package.json's bin)
//     <root>\models\<dir>\<file>      the model files, by models.json
//     <root>\models\.verified.json    which of them have been hashed
//     <root>\models.json              the model files this version needs
//     <root>\package.json             the version installed
//     <root>\settings.json            the server's settings (ServerSettings)
//     <root>\logs\nibbler-<port>.log  the server's output
//     <root>\start-nibbler.ps1, ...   the server's own scripts
//
// The server finds its model files itself as <exe dir>\..\models, but is
// started here with --models all the same.
struct ServerLayout {
    // The installation's folder, absolute, forward slashes, no trailing
    // separator.
    std::string root;

    ServerLayout() = default;
    explicit ServerLayout(std::string folder);

    std::string binDir() const { return root + "/bin"; }
    std::string exe() const { return root + "/bin/nibbler.exe"; }
    std::string modelsDir() const { return root + "/models"; }
    std::string verifiedCacheFile() const { return root + "/models/.verified.json"; }
    std::string manifestFile() const { return root + "/models.json"; }
    std::string packageFile() const { return root + "/package.json"; }
    std::string settingsFile() const { return root + "/settings.json"; }
    std::string logsDir() const { return root + "/logs"; }
    std::string logFile(int port) const;

    // Where an installation goes unless the user picks another folder:
    // %LOCALAPPDATA%\Nibbler, as the server's own installer has it. No
    // administrator rights are needed there.
    //
    // NIBBLER_SERVER_ROOT, an absolute path where the environment sets one,
    // is used instead: the tests set it to a folder of their own.
    static std::string defaultRoot();
};

// The server's settings, as settings.json holds them; the defaults are
// the server installer's own.
//
// The first seven are the installer's. The rest are the server's other
// options, under the names its start script (start-nibbler.ps1) reads:
// each one at its default -- empty, unset, the server's own value -- is
// neither passed to the server nor kept in settings.json, so the server's
// own default holds.
struct ServerSettings {
    int port = 8085;
    // Context length in tokens: 192K, which fits a 32 GB GPU share with 8
    // slots.
    int ctx = 196608;
    // Requests at once.
    int slots = 8;
    // 127.0.0.1; 0.0.0.0 for the local network, then with an API key.
    std::string listen = "127.0.0.1";
    std::string apiKey;
    // The conversation cache in GiB; 0 lets the server size it.
    double kvGib = 0;
    // A W4 side file to use instead of the models folder's
    // (models\w4\dense-nvfp4.safetensors), as a full path; empty: the
    // models folder's. The server checks its sha256 against the files it
    // knows.
    std::string w4File;

    // The model's name in the API (alias, --alias); empty: the server's,
    // qwen4-35b-a3b-nibbler.
    std::string alias;
    // Pictures and video (images); false starts the server with
    // --no-vision, which leaves the vision tower out of the GPU's memory.
    bool images = true;
    // Pictures fetched from the web links of image parts, and refetched
    // where a web-fetch tool could return one only as text (imageFetch);
    // false starts the server with --no-image-fetch.
    bool imageFetch = true;
    // Larger pictures are made this small, in pixels (imageMaxPixels,
    // --image-max-pixels).
    std::optional<long long> imageMaxPixels;
    // The cache of pictures already read, in MiB (imageCacheMib,
    // --image-cache-mib).
    std::optional<int> imageCacheMib;
    // This many equal tokens in a row end the thinking; 0 never
    // (thinkingLoop, --thinking-loop).
    std::optional<int> thinkingLoop;
    // The tokens of a thinking request's cap kept for its answer; -1
    // the server's own rule, 0 none (answerRoom, --answer-room).
    std::optional<int> answerRoom;
    // System messages after the first become the user's
    // (lateSystemAsUser, --late-system-as-user).
    bool lateSystemAsUser = false;
    // Without an API key: more host names the server answers, and the web
    // pages that may send it requests; "*" for any (allowedHosts,
    // trustedOrigins: --allowed-host and --trusted-origin, once each).
    std::vector<std::string> allowedHosts;
    std::vector<std::string> trustedOrigins;
    // What /props says the server is (buildInfo, --build-info).
    std::string buildInfo;
    // The 8-bit prompt path: "on", "off", or empty for the build's own
    // choice (promptK8). Not an option: NIBBLER_PROMPT_K8, 1 or 0, in the
    // server's environment.
    std::string promptK8;

    bool operator==(const ServerSettings&) const = default;
};

// What the server takes for each setting, as its own checks and its
// --help have it: what settings.json is read against and what the
// settings page holds the user to.
namespace ServerLimits {

inline constexpr int kPortMin = 1;
inline constexpr int kPortMax = 65535;
// Rounded down to a multiple of 256 by the engine, which takes no less.
inline constexpr int kCtxMin = 256;
inline constexpr int kCtxMax = 1048576;
inline constexpr int kCtxStep = 256;
inline constexpr int kSlotsMin = 1;
inline constexpr int kSlotsMax = 32;
// Less than about 433 MiB the engine refuses: its expert re-layout
// borrows that much of the cache. 0 is automatic.
inline constexpr double kKvGibMin = 0.5;
inline constexpr double kKvGibMax = 64.0;
// The checkpoint's least picture, and the most the vision tower's
// workspace is sized for (2048 x 2048), which is the server's default.
inline constexpr long long kImagePixelsMin = 65536;
inline constexpr long long kImagePixelsMax = 4194304;
inline constexpr int kImageCacheMibMin = 16;
inline constexpr int kImageCacheMibMax = 65536;
inline constexpr int kImageCacheMibDefault = 512;
inline constexpr int kThinkingLoopMax = 65536;
inline constexpr int kThinkingLoopDefault = 256;
inline constexpr int kAnswerRoomMin = -1;
inline constexpr int kAnswerRoomMax = 1048576;
inline constexpr const char* kDefaultAlias = "qwen4-35b-a3b-nibbler";
// Text the server is given on its command line: a model name, a build
// line, a key, a host name. Longer is a mistake, not a setting.
inline constexpr int kTextMaxLength = 256;

} // namespace ServerLimits

} // namespace nibbler
