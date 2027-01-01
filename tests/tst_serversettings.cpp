#define NIBBLER_TEST_SUITE "TestServerSettings"
#include "NibblerTest.h"
#include "TempDir.h"

#include "core/utils/Paths.h"
#include "server/ServerSettings.h"

#include <nlohmann/json.hpp>

using namespace nibbler;
using nibbler::test::TempDir;
using Json = nlohmann::json;

NIBBLER_TEST_CASE(theFormIsTheServers)
{
    ServerSettings settings;
    settings.store = "D:/store";
    settings.answerRoom = 4096;
    settings.models = { { .name = "a", .dir = "D:/a", .kernel = "first" }, { .name = "b", .dir = "D:/b", .kernel = "second" } };
    settings.sideBySide = true;
    settings.freeRamGib = 12;
    settings.keepDisplayOn = false;
    settings.models[1].keepLoaded = true;
    settings.models[1].unloadAfterS = 600;
    settings.models[0].options = { { "context", "131072" }, { "fast", "on" }, { "effort", "low" }, { "part", "0.5" } };
    settings.defaultModel = "b";
    const Json json = Json::parse(settings.toJson());
    NIBBLER_VERIFY((json == Json::parse(R"({"host":"127.0.0.1","port":8085,"store":"D:/store","defaultModel":"b",
        "answerRoom":4096,"sideBySide":true,"freeRamGib":12,"keepDisplayOn":false,"models":[
        {"name":"a","dir":"D:/a","kernel":"first","options":{"context":131072,"fast":true,"effort":"low","part":"0.5"}},
        {"name":"b","dir":"D:/b","kernel":"second","keepLoaded":true,"unloadAfterS":600}]})")));
    const std::optional<ServerSettings> read = ServerSettings::parse(settings.toJson());
    NIBBLER_VERIFY(read && *read == settings);
}

// Every way the server takes a value.
NIBBLER_TEST_CASE(valuesAreReadInEverySpelling)
{
    const auto read = ServerSettings::parse("\xEF\xBB\xBF" R"({"host":"0.0.0.0","port":"9000","loadAtStart":"off",
        "imageFetch":false,"imageFetchPrivate":"on","unknownModel":"error","switchOnRequest":0,"allowedHosts":["pc"],
        "thinkingLoop":0,"models":[{"dir":"D:/a/","kernel":"first","options":{"x":true,"y":1.5,"z":null}},
        {"dir":"D:/b","kernel":"first"},{"dir":"D:/folder name"}]})");
    NIBBLER_VERIFY(read.has_value());
    NIBBLER_COMPARE(read->port, 9000);
    NIBBLER_VERIFY(read->onNetwork());
    NIBBLER_VERIFY(!read->loadAtStart && !read->imageFetch && read->imageFetchPrivate && read->unknownModelFails
                   && !read->switchOnRequest);
    NIBBLER_COMPARE(read->thinkingLoop, 0);
    NIBBLER_COMPARE(read->allowedHosts.size(), 1u);
    NIBBLER_COMPARE(read->models[0].options.at("x"), "on");
    NIBBLER_COMPARE(read->models[0].options.at("y"), "1.5");
    NIBBLER_VERIFY(!read->models[0].options.contains("z"));
    // One without a name has its kernel's, as the server names it.
    NIBBLER_COMPARE(read->models[0].name, "first");
    NIBBLER_COMPARE(read->models[1].name, "first-2");
    NIBBLER_COMPARE(read->models[2].name, "folder name");
    NIBBLER_COMPARE(read->defaultName(), "first");
}

// What a newer server knows is kept, of the server and of a model.
NIBBLER_TEST_CASE(unknownSettingsAreKept)
{
    const char* const text = R"({"host":"127.0.0.1","port":8085,"newer":true,"newerList":[1,2],"models":[
        {"name":"a","dir":"D:/a","kernel":"first","newerNumber":600}]})";
    std::optional<ServerSettings> read = ServerSettings::parse(text);
    NIBBLER_VERIFY(read.has_value());
    NIBBLER_VERIFY(Json::parse(read->toJson()) == Json::parse(text));
    read->port = 9000;
    read->models[0].options["context"] = "4096";
    const Json changed = Json::parse(read->toJson());
    NIBBLER_COMPARE(changed["newer"].get<bool>(), true);
    NIBBLER_COMPARE(changed["newerList"].size(), 2u);
    NIBBLER_COMPARE(changed["models"][0]["newerNumber"].get<int>(), 600);
}

NIBBLER_TEST_CASE(aFileIsReadAndWritten)
{
    const TempDir dir("settings");
    const std::string path = dir.path() + "/new/settings.json";
    std::string error;
    std::optional<ServerSettings> read = ServerSettings::load(path, &error);
    NIBBLER_VERIFY(read && *read == ServerSettings() && error.empty());
    read->apiKey = "secret";
    NIBBLER_VERIFY(read->save(path, &error));
    const std::optional<ServerSettings> again = ServerSettings::load(path);
    NIBBLER_VERIFY(again && again->apiKey == "secret");
    Paths::writeFileAtomically(path, "{ broken");
    NIBBLER_VERIFY(!ServerSettings::load(path, &error));
    NIBBLER_COMPARE(error, "it is not a JSON object");
}
