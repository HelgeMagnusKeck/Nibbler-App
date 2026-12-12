#include "ServerAppSettings.h"

#include <algorithm>

namespace nibbler {

void ServerAppSettings::setInstallFolder(const std::string& value)
{
    if (m_installFolder == value)
        return;
    m_installFolder = value;
    settingChanged.emit("Settings/Server/installFolder", value);
}

void ServerAppSettings::setSetupDone(bool value)
{
    if (m_setupDone == value)
        return;
    m_setupDone = value;
    settingChanged.emit("Settings/Server/setupDone", value);
}

void ServerAppSettings::setLoadMilliseconds(int value)
{
    value = std::clamp(value, 0, MaxLoadMilliseconds);
    if (m_loadMilliseconds == value)
        return;
    m_loadMilliseconds = value;
    settingChanged.emit("Settings/Server/loadMilliseconds", value);
}

void ServerAppSettings::setStartOnLaunch(bool value)
{
    if (m_startOnLaunch == value)
        return;
    m_startOnLaunch = value;
    settingChanged.emit("Settings/Server/startOnLaunch", value);
}

void ServerAppSettings::setServerOptions(const std::string& value)
{
    if (m_serverOptions == value)
        return;
    m_serverOptions = value;
    settingChanged.emit("Settings/Server/serverOptions", value);
}

void ServerAppSettings::setServerOptionsOf(const std::string& value)
{
    if (m_serverOptionsOf == value)
        return;
    m_serverOptionsOf = value;
    settingChanged.emit("Settings/Server/serverOptionsOf", value);
}

} // namespace nibbler
