#include "SettingsManager.h"

#include "core/logging/LogCategories.h"
#include "core/utils/Paths.h"

#include <functional>
#include <vector>

namespace nibbler {

namespace {

// The category every row is stored under.
constexpr const char* kCategory = "Settings";

std::string defaultDatabasePath()
{
    return Paths::appData() + "/settings.db";
}

} // namespace

SettingsManager::SettingsManager()
    : SettingsManager(defaultDatabasePath())
{
}

SettingsManager::SettingsManager(const std::string& databasePath)
{
    connectStores();
    loadAll(databasePath);
}

SettingsManager::~SettingsManager() = default;

void SettingsManager::connectStores()
{
    const auto write = [this](const std::string& key, const Variant& value) {
        onSettingChanged(key, value);
    };
    m_personalization.settingChanged.connect(this, write);
    m_uiInterface.settingChanged.connect(this, write);
    m_server.settingChanged.connect(this, write);
}

void SettingsManager::loadAll(const std::string& databasePath)
{
    if (!m_db.open(databasePath)) {
        // The stores keep their defaults, and nothing is written: the
        // application runs, it just does not remember.
        logWarning(lcSettings) << "could not open database at" << loggablePath(databasePath);
        return;
    }

    const VariantMap stored = m_db.getAll();

    // Every setting there is: its key, the type it is stored as, its
    // default, and the setter a stored value is handed to. A row under a
    // key not listed here, which an earlier version may have kept, is read
    // with the rest and otherwise left alone.
    struct SettingDef {
        const char* key;
        const char* type;
        Variant defaultValue;
        std::function<void(const Variant&)> load;
    };

    PersonalizationSettings& p = m_personalization;
    UiInterfaceSettings& ui = m_uiInterface;
    ServerAppSettings& server = m_server;
    using P = PersonalizationSettings;
    using UI = UiInterfaceSettings;
    const std::vector<SettingDef> definitions = {
        { "Settings/Personalization/windowStyle", "int", P::DefaultWindowStyle,
          [&p](const Variant& v) { p.setWindowStyle(toInt(v)); } },
        { P::kBackgroundEffectKey, "int", P::DefaultBackgroundEffect,
          [&p](const Variant& v) { p.setBackgroundEffect(toInt(v)); } },
        { "Settings/Personalization/tintOpacity", "int", P::DefaultTintOpacity,
          [&p](const Variant& v) { p.setTintOpacity(toInt(v)); } },
        { "Settings/UiInterface/windowX", "int", -1,
          [&ui](const Variant& v) { ui.setWindowX(toInt(v)); } },
        { "Settings/UiInterface/windowY", "int", -1,
          [&ui](const Variant& v) { ui.setWindowY(toInt(v)); } },
        { "Settings/UiInterface/windowWidth", "int", UI::DefaultWindowWidth,
          [&ui](const Variant& v) { ui.setWindowWidth(toInt(v)); } },
        { "Settings/UiInterface/windowHeight", "int", UI::DefaultWindowHeight,
          [&ui](const Variant& v) { ui.setWindowHeight(toInt(v)); } },
        { "Settings/UiInterface/windowState", "int", UI::WindowStateNormal,
          [&ui](const Variant& v) { ui.setWindowState(toInt(v)); } },
        { "Settings/UiInterface/trayNoticeShown", "bool", false,
          [&ui](const Variant& v) { ui.setTrayNoticeShown(toInt(v) != 0); } },
        { "Settings/UiInterface/checkUpdatesOnStart", "bool", true,
          [&ui](const Variant& v) { ui.setCheckUpdatesOnStart(toInt(v, 1) != 0); } },
        { "Settings/UiInterface/flyoutGraph", "int", UI::FlyoutGraphSpeeds,
          [&ui](const Variant& v) { ui.setFlyoutGraph(toInt(v)); } },
        { "Settings/Server/installFolder", "string", "",
          [&server](const Variant& v) { server.setInstallFolder(toString(v)); } },
        { "Settings/Server/setupDone", "bool", false,
          [&server](const Variant& v) { server.setSetupDone(toInt(v) != 0); } },
        { "Settings/Server/loadMilliseconds", "int", 0,
          [&server](const Variant& v) { server.setLoadMilliseconds(toInt(v)); } },
        { "Settings/Server/serverOptions", "string", "",
          [&server](const Variant& v) { server.setServerOptions(toString(v)); } },
        { "Settings/Server/serverOptionsOf", "string", "",
          [&server](const Variant& v) { server.setServerOptionsOf(toString(v)); } },
        { "Settings/Server/startOnLaunch", "bool", true,
          [&server](const Variant& v) { server.setStartOnLaunch(toInt(v, 1) != 0); } },
        { "Settings/Server/kind", "string", "qwen",
          [&server](const Variant& v) { server.setServerKind(toString(v)); } },
        { "Settings/Mistral/serverFolder", "string", "",
          [&server](const Variant& v) { server.setMistralServerFolder(toString(v)); } },
        { "Settings/Mistral/modelFolder", "string", "",
          [&server](const Variant& v) { server.setMistralModelFolder(toString(v)); } },
        { "Settings/Mistral/options", "string", "",
          [&server](const Variant& v) { server.setMistralOptions(toString(v)); } },
        { "Settings/Mistral/serverOptions", "string", "",
          [&server](const Variant& v) { server.setMistralServerOptions(toString(v)); } },
        { "Settings/Mistral/serverOptionsOf", "string", "",
          [&server](const Variant& v) { server.setMistralServerOptionsOf(toString(v)); } },
        { "Settings/Mistral/loadMilliseconds", "int", 0,
          [&server](const Variant& v) { server.setMistralLoadMilliseconds(toInt(v)); } },
        { "Settings/Cascade/serverFolder", "string", "",
          [&server](const Variant& v) { server.setCascadeServerFolder(toString(v)); } },
        { "Settings/Cascade/modelFolder", "string", "",
          [&server](const Variant& v) { server.setCascadeModelFolder(toString(v)); } },
        { "Settings/Cascade/options", "string", "",
          [&server](const Variant& v) { server.setCascadeOptions(toString(v)); } },
        { "Settings/Cascade/serverOptions", "string", "",
          [&server](const Variant& v) { server.setCascadeServerOptions(toString(v)); } },
        { "Settings/Cascade/serverOptionsOf", "string", "",
          [&server](const Variant& v) { server.setCascadeServerOptionsOf(toString(v)); } },
        { "Settings/Cascade/loadMilliseconds", "int", 0,
          [&server](const Variant& v) { server.setCascadeLoadMilliseconds(toInt(v)); } },
    };

    m_loading = true;
    m_db.beginTransaction();
    for (const SettingDef& def : definitions) {
        if (contains(stored, def.key))
            def.load(valueOf(stored, def.key));
        else
            m_db.setValue(def.key, def.defaultValue, kCategory, def.type);
    }
    m_db.commitTransaction();
    m_loading = false;
}

void SettingsManager::onSettingChanged(const std::string& key, const Variant& value)
{
    if (m_loading || !m_db.isOpen())
        return;
    m_db.setValue(key, value, kCategory, variantTypeName(value));
}

} // namespace nibbler
