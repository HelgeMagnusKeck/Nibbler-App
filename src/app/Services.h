#pragma once

#include <memory>

namespace nibbler {

class SettingsManager;
class SingleInstanceGuard;

// The application's long-lived services, brought up in order by main()
// before the window exists and taken down after it is gone.
//
// initialize() brings up, in this order: the logger, so what follows has
// its start-up lines captured; then the settings, which the theme and the
// window read as they are built.
class Services
{
public:
    static Services& instance();

    Services(const Services&) = delete;
    Services& operator=(const Services&) = delete;

    void initialize();
    void shutdown();

    SettingsManager* settings() const;

    // The guard main() acquired, for the window to follow its activation
    // requests. Not owned.
    void setSingleInstanceGuard(SingleInstanceGuard* guard) { m_singleInstance = guard; }
    SingleInstanceGuard* singleInstance() const { return m_singleInstance; }

private:
    Services();
    ~Services();

    struct Data;
    std::unique_ptr<Data> m_data;
    SingleInstanceGuard* m_singleInstance = nullptr;
};

// The settings, short for Services::instance().settings().
SettingsManager* settings();

} // namespace nibbler
