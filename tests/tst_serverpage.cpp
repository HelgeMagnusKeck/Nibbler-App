#define NIBBLER_TEST_SUITE "TestServerPage"
// Before anything that brings in windows.h: winsock2 has to come first.
#include "PageFixture.h"

#include "NibblerTest.h"

#include "app/ServerPage.h"

using namespace nibbler;
using namespace nibbler::test;

// The server's own settings on their page: read, checked, saved, and the
// restart they ask for.

NIBBLER_INIT_TEST_CASE()
{
    startApplication();
}

NIBBLER_CLEANUP_TEST_CASE()
{
    nibbler::test::endApplication();
}

NIBBLER_TEST_CASE(whatIsTypedIsSaved)
{
    ServerFixture f;
    ServerPage page(f.controller.get(), nullptr);
    NIBBLER_COMPARE(page.value("port"), std::to_string(f.controller->settings().port));
    NIBBLER_COMPARE(page.value("host"), std::string("off"));
    NIBBLER_VERIFY(!page.canSave());
    const int port = freePort();
    const std::pair<const char*, std::string> values[] = {
        { "port", std::to_string(port) }, { "host", "on" }, { "apiKey", " secret " }, { "allowedHosts", "pc, , laptop" },
        { "trustedOrigins", "https://example.com" }, { "loadAtStart", "off" }, { "switchOnRequest", "off" },
        { "sideBySide", "on" }, { "freeRamGib", "12" }, { "unknownModel", "on" }, { "thinkingLoop", "0" },
        { "answerRoom", "100" }, { "imageFetch", "off" }, { "imageFetchPrivate", "on" },
        { "store", f.fake.dir.path() + "/kept" } };
    for (const auto& [key, value] : values)
        page.setValue(key, value);
    NIBBLER_VERIFY(page.save());
    std::string error;
    const std::optional<ServerSettings> read = ServerSettings::load(f.fake.layout.settingsFile(), &error);
    NIBBLER_COMPARE(error, std::string());
    const ServerSettings saved = read.value_or(ServerSettings());
    NIBBLER_COMPARE(saved.port, port);
    NIBBLER_COMPARE(saved.host, std::string("0.0.0.0"));
    NIBBLER_COMPARE(saved.apiKey, std::string("secret"));
    NIBBLER_VERIFY((saved.allowedHosts == std::vector<std::string> { "pc", "laptop" }));
    NIBBLER_COMPARE(saved.trustedOrigins.size(), 1u);
    NIBBLER_VERIFY(!saved.loadAtStart && !saved.switchOnRequest && saved.sideBySide && saved.unknownModelFails);
    NIBBLER_COMPARE(saved.freeRamGib, 12);
    NIBBLER_COMPARE(saved.thinkingLoop, 0);
    NIBBLER_COMPARE(saved.answerRoom, 100);
    NIBBLER_VERIFY(!saved.imageFetch && saved.imageFetchPrivate);
    NIBBLER_COMPARE(saved.store, f.fake.dir.path() + "/kept");
    // The models are untouched.
    NIBBLER_COMPARE(saved.models.size(), 2u);

    page.resetToDefaults();
    NIBBLER_COMPARE(page.value("port"), std::to_string(ServerSettings::kDefaultPort));
    NIBBLER_COMPARE(page.value("apiKey"), std::string("secret"));
    page.discard();
    NIBBLER_COMPARE(page.value("port"), std::to_string(port));
}

// A server that does not know the setting would not start over it.
NIBBLER_TEST_CASE(theDisplayNeedsANewerServer)
{
    ServerFixture f;
    const auto installed = [&](const char* version) {
        std::string text;
        Paths::readFile(f.fake.layout.packageFile(), &text);
        nlohmann::json package = nlohmann::json::parse(text);
        package["version"] = version;
        FakeInstallation::write(f.fake.layout.packageFile(), package.dump());
        f.controller->reinspect();
    };
    installed("1.0.1");
    ServerPage page(f.controller.get(), nullptr);
    NIBBLER_COMPARE(page.value("keepDisplayOn"), std::string("on"));
    NIBBLER_VERIFY(!page.isOffered("keepDisplayOn") && page.isOffered("imageFetch"));
    // Saving something else leaves it out of the file.
    page.setValue("thinkingLoop", "99");
    NIBBLER_VERIFY(page.save());
    std::string text;
    Paths::readFile(f.fake.layout.settingsFile(), &text);
    NIBBLER_VERIFY(!contains(text, "keepDisplayOn"));
#ifdef _WIN32
    NIBBLER_VERIFY(contains(page.rowLine("keepDisplayOn"), "newer server"));
#endif

    installed("1.0.2");
    NIBBLER_VERIFY(page.isOffered("keepDisplayOn"));
#ifdef _WIN32
    NIBBLER_VERIFY(contains(page.rowLine("keepDisplayOn"), "two minutes"));
#endif
    page.setValue("keepDisplayOn", "off");
    NIBBLER_VERIFY(page.save());
    NIBBLER_VERIFY(!f.controller->settings().keepDisplayOn);
    NIBBLER_COMPARE(page.value("keepDisplayOn"), std::string("off"));
    // The server takes it.
    NIBBLER_VERIFY(f.start());

    // Off with an older server: it can be turned on again.
    installed("1.0.1");
    NIBBLER_VERIFY(page.isOffered("keepDisplayOn"));
}

NIBBLER_TEST_CASE(aWrongNumberIsNotSaved)
{
    ServerFixture f;
    ServerPage page(f.controller.get(), nullptr);
    for (const auto& [key, value] : { std::pair("port", "0"), std::pair("port", "80 80"), std::pair("freeRamGib", "-1"),
                                      std::pair("thinkingLoop", ""), std::pair("answerRoom", "-2") }) {
        NIBBLER_DATA_ROW(std::string(key) + " = " + value);
        page.setValue(key, value);
        NIBBLER_COMPARE(page.rowLine(key), page.problem(key));
        NIBBLER_VERIFY(!page.problem(key).empty() && !page.canSave() && !page.save());
        page.discard();
    }
}

NIBBLER_TEST_CASE(theNetworkWithoutAKeyIsCautioned)
{
    ServerFixture f;
    ServerPage page(f.controller.get(), nullptr);
    const std::string usual = page.rowLine("host");
    page.setValue("host", "on");
    NIBBLER_VERIFY(contains(page.rowLine("host"), "Without an API key"));
    NIBBLER_VERIFY(page.canSave());
    page.setValue("apiKey", "secret");
    NIBBLER_COMPARE(page.rowLine("host"), usual);
}

NIBBLER_TEST_CASE(whatThePageDoesNotKnowStays)
{
    ServerFixture f;
    ServerSettings settings = f.controller->settings();
    settings.others = "{\"laterThing\":7}";
    settings.host = "192.168.0.9";
    NIBBLER_VERIFY(f.controller->saveSettings(settings));
    ServerPage page(f.controller.get(), nullptr);
    NIBBLER_COMPARE(page.value("host"), std::string("on"));
    page.setValue("thinkingLoop", "99");
    NIBBLER_VERIFY(page.save());
    NIBBLER_COMPARE(f.controller->settings().host, std::string("192.168.0.9"));
    std::string text;
    Paths::readFile(f.fake.layout.settingsFile(), &text);
    NIBBLER_VERIFY(contains(text, "laterThing"));
}

NIBBLER_TEST_CASE(aSaveBesideARunningServerOffersTheRestart)
{
    ServerFixture f;
    ServerPage page(f.controller.get(), nullptr);
    NIBBLER_VERIFY(f.start());
    NIBBLER_COMPARE(page.stateText(), std::string());
    const int port = freePort();
    page.setValue("port", std::to_string(port));
    NIBBLER_VERIFY(page.save());
    NIBBLER_COMPARE(page.stateAction(), std::string("Restart now"));
    // The server is still where it was.
    NIBBLER_VERIFY(f.controller->endpoint().port != port);
    page.clickStateAction();
    NIBBLER_VERIFY(waitFor([&] { return f.controller->running() && f.controller->endpoint().port == port; }));
    NIBBLER_VERIFY(answersHealth(port));
    NIBBLER_VERIFY(waitFor([&] { return page.stateAction().empty(); }));
}
