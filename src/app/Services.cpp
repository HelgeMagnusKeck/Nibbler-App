#include "Services.h"

#include "core/logging/LogCategories.h"
#include "core/logging/LogManager.h"
#include "core/settings/SettingsManager.h"
#include "core/utils/Paths.h"

#include <cassert>
#include <memory>

namespace nibbler {

struct Services::Data {
    LogManager logger;
    // Built by initialize(), after the logger: it logs as it opens the
    // database.
    std::unique_ptr<SettingsManager> settings;
};

Services::Services() = default;
Services::~Services() = default;

Services& Services::instance()
{
    static Services services;
    return services;
}

void Services::initialize()
{
    assert(!m_data && "Services::initialize called twice");
    m_data = std::make_unique<Data>();

    // Logging first, so the settings have their start-up messages
    // captured. LogManager::initialize() makes the folder.
    m_data->logger.initialize(Paths::appData() + "/logs");
    logInfo(lcApp) << "Nibbler" << APP_VERSION << "starting";

    m_data->settings = std::make_unique<SettingsManager>();
}

void Services::shutdown()
{
    if (!m_data)
        return;
    logInfo(lcApp) << "shutting down";
    // The settings first: their last writes are logged.
    m_data->settings.reset();
    m_data.reset();
}

SettingsManager* Services::settings() const
{
    return m_data ? m_data->settings.get() : nullptr;
}

SettingsManager* settings()
{
    return Services::instance().settings();
}

} // namespace nibbler
