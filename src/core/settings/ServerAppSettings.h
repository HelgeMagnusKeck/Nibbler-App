#pragma once

#include "core/Object.h"
#include "core/Signal.h"
#include "core/Variant.h"

#include <string>

namespace nibbler {

// What the application keeps about the Nibbler server it installs and
// runs: where it is, whether the setup has been through, and what the
// last start of the model took. The server's own settings -- port,
// context, slots -- are the server's, in its settings.json.
//
// A setter that changes a value emits settingChanged with the key it is
// stored under, and SettingsManager writes it to the database. Loading
// goes through the same setters.
class ServerAppSettings : public Object
{
public:
    // The longest a load is taken to have run: anything longer is a value
    // gone wrong, not a model.
    static constexpr int MaxLoadMilliseconds = 30 * 60 * 1000;

    // The folder the server is installed in, as the user chose it; empty
    // for the default one (ServerLayout::defaultRoot()).
    const std::string& installFolder() const { return m_installFolder; }
    void setInstallFolder(const std::string& value);

    // Whether the setup -- the server installed, the model in place -- has
    // been through to the end. Until it has, the window opens on it.
    bool setupDone() const { return m_setupDone; }
    void setSetupDone(bool value);

    // How long the model took to load the last time it did, for the next
    // start's progress; 0 where it never has. Clamped to
    // [0, MaxLoadMilliseconds].
    int loadMilliseconds() const { return m_loadMilliseconds; }
    void setLoadMilliseconds(int value);

    // Whether the model is loaded as the application starts.
    bool startOnLaunch() const { return m_startOnLaunch; }
    void setStartOnLaunch(bool value);

    // The options the installed server takes, as its --help lists them
    // (ServerOptions::toText(): "--alias --api-key ..."), and the program
    // they were read from: its version, size and time
    // (ServerController), so that another server is asked again. Empty
    // before the first is asked.
    const std::string& serverOptions() const { return m_serverOptions; }
    void setServerOptions(const std::string& value);
    const std::string& serverOptionsOf() const { return m_serverOptionsOf; }
    void setServerOptionsOf(const std::string& value);

    // Any change: the key it is stored under and the new value.
    Signal<std::string, Variant> settingChanged;

private:
    std::string m_installFolder;
    bool m_setupDone = false;
    int m_loadMilliseconds = 0;
    bool m_startOnLaunch = true;
    std::string m_serverOptions;
    std::string m_serverOptionsOf;
};

} // namespace nibbler
