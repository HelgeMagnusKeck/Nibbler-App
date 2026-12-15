#define NIBBLER_TEST_SUITE "TestSettingsManager"
#include "NibblerTest.h"
#include "TempDir.h"

#include "core/settings/SettingsManager.h"
#include "core/utils/Paths.h"

using namespace nibbler;
using nibbler::test::TempDir;

// The settings Nibbler keeps between runs: written as they change, read back
// by the next SettingsManager on the same database, defaults where nothing
// was kept.

NIBBLER_TEST_CASE(defaultsWithNoDatabase)
{
    TempDir dir("nibbler-settings");
    SettingsManager settings(dir.path() + "/settings.db");
    NIBBLER_VERIFY(settings.database()->isOpen());
    NIBBLER_COMPARE(settings.uiInterface()->windowX(), -1);
    NIBBLER_COMPARE(settings.uiInterface()->windowWidth(), UiInterfaceSettings::DefaultWindowWidth);
    NIBBLER_COMPARE(settings.uiInterface()->windowState(), 0);
    NIBBLER_COMPARE(settings.personalization()->windowStyle(),
                  PersonalizationSettings::WindowStyleDark);
    NIBBLER_COMPARE(settings.personalization()->backgroundEffect(),
                  PersonalizationSettings::BackgroundEffectMica);
    // Every key is written with its default, so the file lists them all.
    const VariantMap stored = settings.database()->getAll();
    for (const char* key : { "Settings/Personalization/windowStyle",
                             "Settings/Personalization/windowBackdrop",
                             "Settings/Personalization/tintOpacity",
                             "Settings/UiInterface/windowWidth" })
        NIBBLER_VERIFY(contains(stored, key));
    // Direct3D 11 is the only renderer, so there is no choice to keep.
    NIBBLER_VERIFY(!contains(stored, "Settings/UiInterface/renderer"));
    NIBBLER_COMPARE(toInt(valueOf(stored, "Settings/Personalization/windowStyle")), 0);
    NIBBLER_COMPARE(toInt(valueOf(stored, "Settings/Personalization/windowBackdrop")), 1);
}

NIBBLER_TEST_CASE(unknownStyleFallsBackToDark)
{
    // A style number there is no style for -- a database edited by hand,
    // or one a later version wrote -- reads as Dark.
    TempDir dir("nibbler-settings");
    const std::string path = dir.path() + "/settings.db";
    {
        SettingsManager settings(path);
        settings.database()->setValue("Settings/Personalization/windowStyle", 7, "Settings", "int");
    }
    SettingsManager again(path);
    NIBBLER_COMPARE(again.personalization()->windowStyle(),
                  PersonalizationSettings::WindowStyleDark);
}

NIBBLER_TEST_CASE(windowGeometryRoundTrips)
{
    TempDir dir("nibbler-settings");
    const std::string path = dir.path() + "/settings.db";
    {
        SettingsManager settings(path);
        UiInterfaceSettings* ui = settings.uiInterface();
        ui->setWindowX(120);
        ui->setWindowY(-40);
        ui->setWindowWidth(1500);
        ui->setWindowHeight(900);
        ui->setWindowState(4);
    }
    SettingsManager again(path);
    const UiInterfaceSettings* ui = again.uiInterface();
    NIBBLER_COMPARE(ui->windowX(), 120);
    NIBBLER_COMPARE(ui->windowY(), -40);
    NIBBLER_COMPARE(ui->windowWidth(), 1500);
    NIBBLER_COMPARE(ui->windowHeight(), 900);
    NIBBLER_COMPARE(ui->windowState(), 4);
}

NIBBLER_TEST_CASE(theTrayNoticeIsShownOnce)
{
    // The first start's notification that the application is in the
    // notification area: not yet shown on a fresh profile, and remembered
    // once it has been.
    TempDir dir("nibbler-settings");
    const std::string path = dir.path() + "/settings.db";
    {
        SettingsManager settings(path);
        NIBBLER_VERIFY(!settings.uiInterface()->trayNoticeShown());
        NIBBLER_VERIFY(contains(settings.database()->getAll(), "Settings/UiInterface/trayNoticeShown"));
        settings.uiInterface()->setTrayNoticeShown(true);
    }
    SettingsManager again(path);
    NIBBLER_VERIFY(again.uiInterface()->trayNoticeShown());
}

NIBBLER_TEST_CASE(theCheckForUpdatesAtStartIsOnUntilTurnedOff)
{
    // Home's "Check for updates when Nibbler starts": on with a fresh
    // profile, stored as such, and off for good once turned off.
    TempDir dir("nibbler-settings");
    const std::string path = dir.path() + "/settings.db";
    {
        SettingsManager settings(path);
        NIBBLER_VERIFY(settings.uiInterface()->checkUpdatesOnStart());
        NIBBLER_VERIFY(contains(settings.database()->getAll(), "Settings/UiInterface/checkUpdatesOnStart"));
        settings.uiInterface()->setCheckUpdatesOnStart(false);
    }
    {
        SettingsManager again(path);
        NIBBLER_VERIFY(!again.uiInterface()->checkUpdatesOnStart());
        again.uiInterface()->setCheckUpdatesOnStart(true);
    }
    SettingsManager third(path);
    NIBBLER_VERIFY(third.uiInterface()->checkUpdatesOnStart());
}

NIBBLER_TEST_CASE(whatIsKeptAboutTheServerRoundTrips)
{
    TempDir dir("nibbler-settings");
    const std::string path = dir.path() + "/settings.db";
    {
        SettingsManager settings(path);
        ServerAppSettings* server = settings.server();
        // A fresh profile: the default folder, the setup still to run, no
        // load measured, and the model loaded as the application starts.
        NIBBLER_COMPARE(server->installFolder(), std::string());
        NIBBLER_VERIFY(!server->setupDone());
        NIBBLER_COMPARE(server->loadMilliseconds(), 0);
        NIBBLER_VERIFY(server->startOnLaunch());
        // Not asked yet what the server takes.
        NIBBLER_COMPARE(server->serverOptions(), std::string());
        NIBBLER_COMPARE(server->serverOptionsOf(), std::string());
        const VariantMap stored = settings.database()->getAll();
        for (const char* key : { "Settings/Server/installFolder", "Settings/Server/setupDone",
                                 "Settings/Server/loadMilliseconds",
                                 "Settings/Server/startOnLaunch", "Settings/Server/serverOptions",
                                 "Settings/Server/serverOptionsOf" })
            NIBBLER_VERIFY(contains(stored, key));

        server->setInstallFolder("D:/AI/Nibbler \xc3\xa9");
        server->setSetupDone(true);
        server->setLoadMilliseconds(12345);
        server->setStartOnLaunch(false);
        // What the server's --help listed, and of which program.
        server->setServerOptions("--alias --no-vision --port");
        server->setServerOptionsOf("0.2.1|1234|5678");
    }
    SettingsManager again(path);
    NIBBLER_COMPARE(again.server()->installFolder(), std::string("D:/AI/Nibbler \xc3\xa9"));
    NIBBLER_VERIFY(again.server()->setupDone());
    NIBBLER_COMPARE(again.server()->loadMilliseconds(), 12345);
    NIBBLER_VERIFY(!again.server()->startOnLaunch());
    NIBBLER_COMPARE(again.server()->serverOptions(), std::string("--alias --no-vision --port"));
    NIBBLER_COMPARE(again.server()->serverOptionsOf(), std::string("0.2.1|1234|5678"));
}

NIBBLER_TEST_CASE(aLoadTimeOutOfRangeIsClamped)
{
    TempDir dir("nibbler-settings");
    SettingsManager settings(dir.path() + "/settings.db");
    settings.server()->setLoadMilliseconds(-5);
    NIBBLER_COMPARE(settings.server()->loadMilliseconds(), 0);
    settings.server()->setLoadMilliseconds(1 << 30);
    NIBBLER_COMPARE(settings.server()->loadMilliseconds(), ServerAppSettings::MaxLoadMilliseconds);
}

NIBBLER_TEST_CASE(aLeftoverRendererChoiceIsHarmless)
{
    // A database from a version that kept the renderer it was told to use:
    // the row is no setting any more, and the ones beside it still read.
    TempDir dir("nibbler-settings");
    const std::string path = dir.path() + "/settings.db";
    {
        SettingsManager settings(path);
        settings.uiInterface()->setWindowWidth(1500);
        NIBBLER_VERIFY(settings.database()->setValue("Settings/UiInterface/renderer", "Direct3D 11",
                                                     "Settings", "string"));
    }
    SettingsManager again(path);
    NIBBLER_VERIFY(again.database()->isOpen());
    NIBBLER_COMPARE(again.uiInterface()->windowWidth(), 1500);
    NIBBLER_COMPARE(again.personalization()->windowStyle(),
                  PersonalizationSettings::WindowStyleDark);
}

NIBBLER_TEST_CASE(themeRoundTrips)
{
    TempDir dir("nibbler-settings");
    const std::string path = dir.path() + "/settings.db";
    {
        SettingsManager settings(path);
        settings.personalization()->setWindowStyle(1);
        settings.personalization()->setTintOpacity(40);
        settings.personalization()->setBackgroundEffect(
            PersonalizationSettings::BackgroundEffectMica);
    }
    SettingsManager again(path);
    NIBBLER_COMPARE(again.personalization()->windowStyle(), 1);
    NIBBLER_COMPARE(again.personalization()->tintOpacity(), 40);
    NIBBLER_COMPARE(again.personalization()->backgroundEffect(),
                  PersonalizationSettings::BackgroundEffectMica);
}

NIBBLER_TEST_CASE(outOfRangeGeometryIsClamped)
{
    TempDir dir("nibbler-settings");
    SettingsManager settings(dir.path() + "/settings.db");
    UiInterfaceSettings* ui = settings.uiInterface();
    ui->setWindowX(10'000'000);
    ui->setWindowWidth(3);
    NIBBLER_COMPARE(ui->windowX(), UiInterfaceSettings::MaxWindowCoordinate);
    NIBBLER_VERIFY(ui->windowWidth() >= 100);
}

NIBBLER_TEST_CASE(unopenableDatabaseKeepsDefaults)
{
    TempDir dir("nibbler-settings");
    // A directory where the file should be: SQLite cannot open it.
    const std::string path = dir.path() + "/taken";
    Paths::makePath(path);
    SettingsManager settings(path);
    NIBBLER_VERIFY(!settings.database()->isOpen());
    // Changes are taken in memory and not written anywhere.
    settings.uiInterface()->setWindowWidth(1000);
    NIBBLER_COMPARE(settings.uiInterface()->windowWidth(), 1000);
}

