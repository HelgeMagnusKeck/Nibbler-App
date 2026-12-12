#pragma once

#include "server/ServerLayout.h"

#include <functional>
#include <string>
#include <vector>

namespace nibbler {

// The settings page's fields, one for each row.
enum class SettingsField {
    Port,
    Lan,
    ApiKey,
    AllowedHosts,
    TrustedOrigins,
    Ctx,
    Slots,
    KvGib,
    W4File,
    PromptK8,
    Images,
    ImageFetch,
    ImageMaxPixels,
    ImageCacheMib,
    ThinkingLoop,
    AnswerRoom,
    Alias,
    BuildInfo,
    LateSystemAsUser,
};

// The server's settings as the settings page holds them while they are
// edited: what can be typed as the text typed, what is switched as a
// switch. It reads them from ServerSettings, says what is wrong with each
// field against what the server takes (ServerLimits), and makes
// ServerSettings of them again.
//
// An empty optional field is the server's own default, and leaves its key
// out of settings.json.
struct SettingsForm {
    // ---- network ----
    std::string port;
    // Answering the local network (0.0.0.0) rather than this PC only.
    bool lan = false;
    // The address the settings had, kept while `lan` says the same of it.
    std::string listen = "127.0.0.1";
    std::string apiKey;
    // Comma-separated.
    std::string allowedHosts;
    std::string trustedOrigins;
    // ---- the model and its memory ----
    std::string ctx;
    std::string slots;
    // The server sizes the cache; `kvGib` is kept for when it is off.
    bool kvAuto = true;
    std::string kvGib;
    std::string w4File;
    // "", "on" or "off".
    std::string promptK8;
    // ---- pictures ----
    bool images = true;
    bool imageFetch = true;
    std::string imageMaxPixels;
    std::string imageCacheMib;
    // ---- thinking ----
    std::string thinkingLoop;
    std::string answerRoom;
    // ---- compatibility ----
    std::string alias;
    std::string buildInfo;
    bool lateSystemAsUser = false;

    static SettingsForm fromSettings(const ServerSettings& settings);
    // What a settings.json with none of the keys gives.
    static SettingsForm defaults();

    // Whether `field` is at its default; puts it back to it.
    bool isDefault(SettingsField field) const;
    void resetField(SettingsField field);

    // What is wrong with `field` as it stands, in a sentence; empty where
    // nothing is. `fileExists` answers for the W4 file's path; without it
    // the path is not looked for.
    std::string problem(SettingsField field,
                        const std::function<bool(const std::string&)>& fileExists = {}) const;
    // What is worth saying of `field` though it can be saved so: the local
    // network without a key.
    std::string caution(SettingsField field) const;
    // Every field without a problem.
    bool valid(const std::function<bool(const std::string&)>& fileExists = {}) const;

    // The settings the form says. Of a valid form; a field with a problem
    // keeps what `base` has.
    ServerSettings toSettings(const ServerSettings& base = ServerSettings()) const;

    bool operator==(const SettingsForm&) const = default;

    // The server option `field` is passed as ("--no-vision"), for asking
    // whether the server takes it; empty for those every server takes and
    // for the one that is no option (PromptK8, an environment variable).
    static const char* optionOf(SettingsField field);
    // Every field, in the page's order.
    static const std::vector<SettingsField>& allFields();
};

} // namespace nibbler
