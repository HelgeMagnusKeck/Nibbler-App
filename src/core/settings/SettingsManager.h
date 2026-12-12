#pragma once

#include "DatabaseManager.h"
#include "PersonalizationSettings.h"
#include "ServerAppSettings.h"
#include "UiInterfaceSettings.h"
#include "core/Object.h"
#include "core/Variant.h"

#include <string>

namespace nibbler {

// Owns every settings store and keeps them in the settings database.
//
// Each store is plain state with signals; this class loads them from the
// database once, as it is built, and from then on writes every change a
// store announces (settingChanged) back under the key it names. A key the
// database does not have yet is written with the store's default, so the
// file always lists every setting there is.
//
// The database is <app data>/settings.db (Paths::appData()). A path of its
// own can be given instead -- the tests use a temporary one.
class SettingsManager : public Object
{
public:
    SettingsManager();
    explicit SettingsManager(const std::string& databasePath);
    ~SettingsManager() override;

    PersonalizationSettings* personalization() { return &m_personalization; }
    UiInterfaceSettings* uiInterface() { return &m_uiInterface; }
    ServerAppSettings* server() { return &m_server; }
    DatabaseManager* database() { return &m_db; }

private:
    void connectStores();
    void loadAll(const std::string& databasePath);
    void onSettingChanged(const std::string& key, const Variant& value);

    DatabaseManager m_db;
    PersonalizationSettings m_personalization;
    UiInterfaceSettings m_uiInterface;
    ServerAppSettings m_server;
    // True while loadAll() feeds the stores, whose setters announce what
    // they are given: that is no change to write back.
    bool m_loading = false;
};

} // namespace nibbler
