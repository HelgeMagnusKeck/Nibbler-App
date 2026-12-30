#pragma once

#include "core/Object.h"
#include "core/Signal.h"
#include "core/Variant.h"

#include <string>

namespace nibbler {

// What a version of the application that ran a server for each model kept
// of them, for OldInstallations. Read, never written.
struct EarlierServerSettings {
    struct Server {
        std::string folder;
        std::string modelFolder;
        // JSON, as that server's settings.json.
        std::string options;
    };
    // The one it ran last: "qwen", "mistral" or "cascade".
    std::string kind;
    Server qwen;
    Server mistral;
    Server cascade;
};

// What the application keeps about the server it installs and runs: where
// it is, and whether the setup has been through. The server's own settings
// -- port, models and their options -- are in its settings.json.
//
// A setter that changes a value emits settingChanged with the key it is
// stored under, and SettingsManager writes it to the database. Loading
// goes through the same setters.
class ServerAppSettings : public Object
{
public:
    // The folder the server is installed in, as the user chose it; empty
    // for the default one (ServerLayout::defaultRoot()).
    const std::string& folder() const { return m_folder; }
    void setFolder(const std::string& value);

    // Whether the setup has been through to the end. Until it has, the
    // window opens on it.
    bool setupDone() const { return m_setupDone; }
    void setSetupDone(bool value);

    // Whether the server is started as the application starts.
    bool startOnLaunch() const { return m_startOnLaunch; }
    void setStartOnLaunch(bool value);

    const EarlierServerSettings& earlier() const { return m_earlier; }
    void setEarlier(EarlierServerSettings value) { m_earlier = std::move(value); }

    // Any change: the key it is stored under and the new value.
    Signal<std::string, Variant> settingChanged;

private:
    std::string m_folder;
    bool m_setupDone = false;
    bool m_startOnLaunch = true;
    EarlierServerSettings m_earlier;
};

} // namespace nibbler
