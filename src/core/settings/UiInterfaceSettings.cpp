#include "UiInterfaceSettings.h"

#include <algorithm>

namespace nibbler {

namespace {

// The least a kept size may be: anything smaller is a broken value, not a
// window someone made.
constexpr int kMinWindowExtent = 100;

} // namespace

void UiInterfaceSettings::setWindowX(int value)
{
    value = std::clamp(value, -MaxWindowCoordinate, MaxWindowCoordinate);
    if (m_windowX == value)
        return;
    m_windowX = value;
    settingChanged.emit("Settings/UiInterface/windowX", value);
}

void UiInterfaceSettings::setWindowY(int value)
{
    value = std::clamp(value, -MaxWindowCoordinate, MaxWindowCoordinate);
    if (m_windowY == value)
        return;
    m_windowY = value;
    settingChanged.emit("Settings/UiInterface/windowY", value);
}

void UiInterfaceSettings::setWindowWidth(int value)
{
    value = std::clamp(value, kMinWindowExtent, MaxWindowCoordinate);
    if (m_windowWidth == value)
        return;
    m_windowWidth = value;
    settingChanged.emit("Settings/UiInterface/windowWidth", value);
}

void UiInterfaceSettings::setWindowHeight(int value)
{
    value = std::clamp(value, kMinWindowExtent, MaxWindowCoordinate);
    if (m_windowHeight == value)
        return;
    m_windowHeight = value;
    settingChanged.emit("Settings/UiInterface/windowHeight", value);
}

void UiInterfaceSettings::setWindowState(int value)
{
    if (m_windowState == value)
        return;
    m_windowState = value;
    settingChanged.emit("Settings/UiInterface/windowState", value);
}

void UiInterfaceSettings::setTrayNoticeShown(bool value)
{
    if (m_trayNoticeShown == value)
        return;
    m_trayNoticeShown = value;
    settingChanged.emit("Settings/UiInterface/trayNoticeShown", value);
}

} // namespace nibbler
