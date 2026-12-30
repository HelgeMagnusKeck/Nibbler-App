#include "ServerAppSettings.h"

namespace nibbler {

void ServerAppSettings::setFolder(const std::string& value)
{
    if (m_folder == value)
        return;
    m_folder = value;
    settingChanged.emit("Settings/Server/folder", value);
}

void ServerAppSettings::setSetupDone(bool value)
{
    if (m_setupDone == value)
        return;
    m_setupDone = value;
    settingChanged.emit("Settings/Server/ready", value);
}

void ServerAppSettings::setStartOnLaunch(bool value)
{
    if (m_startOnLaunch == value)
        return;
    m_startOnLaunch = value;
    settingChanged.emit("Settings/Server/startOnLaunch", value);
}

} // namespace nibbler
