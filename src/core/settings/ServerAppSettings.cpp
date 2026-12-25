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

void ServerAppSettings::setServerKind(const std::string& value)
{
    if (m_serverKind == value)
        return;
    m_serverKind = value;
    settingChanged.emit("Settings/Server/kind", value);
}

void ServerAppSettings::setMistralServerFolder(const std::string& value)
{
    if (m_mistralServerFolder == value)
        return;
    m_mistralServerFolder = value;
    settingChanged.emit("Settings/Mistral/serverFolder", value);
}

void ServerAppSettings::setMistralModelFolder(const std::string& value)
{
    if (m_mistralModelFolder == value)
        return;
    m_mistralModelFolder = value;
    settingChanged.emit("Settings/Mistral/modelFolder", value);
}

void ServerAppSettings::setMistralOptions(const std::string& value)
{
    if (m_mistralOptions == value)
        return;
    m_mistralOptions = value;
    settingChanged.emit("Settings/Mistral/options", value);
}

void ServerAppSettings::setMistralServerOptions(const std::string& value)
{
    if (m_mistralServerOptions == value)
        return;
    m_mistralServerOptions = value;
    settingChanged.emit("Settings/Mistral/serverOptions", value);
}

void ServerAppSettings::setMistralServerOptionsOf(const std::string& value)
{
    if (m_mistralServerOptionsOf == value)
        return;
    m_mistralServerOptionsOf = value;
    settingChanged.emit("Settings/Mistral/serverOptionsOf", value);
}

void ServerAppSettings::setMistralLoadMilliseconds(int value)
{
    value = std::clamp(value, 0, MaxLoadMilliseconds);
    if (m_mistralLoadMilliseconds == value)
        return;
    m_mistralLoadMilliseconds = value;
    settingChanged.emit("Settings/Mistral/loadMilliseconds", value);
}

void ServerAppSettings::setCascadeServerFolder(const std::string& value)
{
    if (m_cascadeServerFolder == value)
        return;
    m_cascadeServerFolder = value;
    settingChanged.emit("Settings/Cascade/serverFolder", value);
}

void ServerAppSettings::setCascadeModelFolder(const std::string& value)
{
    if (m_cascadeModelFolder == value)
        return;
    m_cascadeModelFolder = value;
    settingChanged.emit("Settings/Cascade/modelFolder", value);
}

void ServerAppSettings::setCascadeOptions(const std::string& value)
{
    if (m_cascadeOptions == value)
        return;
    m_cascadeOptions = value;
    settingChanged.emit("Settings/Cascade/options", value);
}

void ServerAppSettings::setCascadeServerOptions(const std::string& value)
{
    if (m_cascadeServerOptions == value)
        return;
    m_cascadeServerOptions = value;
    settingChanged.emit("Settings/Cascade/serverOptions", value);
}

void ServerAppSettings::setCascadeServerOptionsOf(const std::string& value)
{
    if (m_cascadeServerOptionsOf == value)
        return;
    m_cascadeServerOptionsOf = value;
    settingChanged.emit("Settings/Cascade/serverOptionsOf", value);
}

void ServerAppSettings::setCascadeLoadMilliseconds(int value)
{
    value = std::clamp(value, 0, MaxLoadMilliseconds);
    if (m_cascadeLoadMilliseconds == value)
        return;
    m_cascadeLoadMilliseconds = value;
    settingChanged.emit("Settings/Cascade/loadMilliseconds", value);
}

} // namespace nibbler
