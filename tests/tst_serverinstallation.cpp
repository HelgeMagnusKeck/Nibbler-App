#define NIBBLER_TEST_SUITE "TestServerInstallation"
#include "NibblerTest.h"
#include "TempDir.h"

#include "core/utils/Paths.h"
#include "server/ServerInstallation.h"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <string>
#include <vector>

using namespace nibbler;
using nibbler::test::TempDir;

namespace {

// An installation's folder inside a scratch directory, with a space and a
// letter beyond ASCII in its name: where a user's own name puts them.
std::string rootIn(const TempDir& dir)
{
    return Paths::fromFsPath(std::filesystem::path(dir.path())) + "/Nibbler J\xc3\xb6rg";
}

std::string fileText(const std::string& path)
{
    std::string out;
    Paths::readFile(path, &out);
    return out;
}

bool writeText(const std::string& path, const std::string& text)
{
    return Paths::makePath(Paths::parentDir(path)) && Paths::writeFileAtomically(path, text);
}

// The keys of a JSON object, in the file's order.
std::vector<std::string> keysOf(const std::string& text)
{
    std::vector<std::string> keys;
    const nlohmann::ordered_json json = nlohmann::ordered_json::parse(text, nullptr, false);
    if (json.is_object())
        for (const auto& item : json.items())
            keys.push_back(item.key());
    return keys;
}

// package.json as the server's release script writes it: ASCII, Windows
// line ends, PowerShell's spacing.
const char* kPackageJson =
    "{\r\n    \"name\":  \"Nibbler\",\r\n    \"version\":  \"0.1.2\",\r\n"
    "    \"commit\":  \"8950e38\",\r\n    \"build\":  \"relbuild\",\r\n"
    "    \"vcRuntime\":  \"\"\r\n}\r\n";

} // namespace

// ---------------------------------------------------------------------
// inspect()
// ---------------------------------------------------------------------

NIBBLER_TEST_CASE(inspectEmptyFolder)
{
    TempDir dir("nibbler-installation");
    NIBBLER_VERIFY(dir.isValid());
    const InstalledServer server = ServerInstallation::inspect(ServerLayout(rootIn(dir)));
    NIBBLER_VERIFY(!server.present);
    NIBBLER_VERIFY(!server.hasManifest);
    NIBBLER_COMPARE(server.version, std::string());
    NIBBLER_COMPARE(server.commit, std::string());
}

NIBBLER_TEST_CASE(inspectReadsPackageJson)
{
    TempDir dir("nibbler-installation");
    NIBBLER_VERIFY(dir.isValid());
    const ServerLayout layout(rootIn(dir));
    NIBBLER_VERIFY(writeText(layout.exe(), "MZ"));
    NIBBLER_VERIFY(writeText(layout.manifestFile(), "{\"files\": []}"));
    NIBBLER_VERIFY(writeText(layout.packageFile(), kPackageJson));

    const InstalledServer server = ServerInstallation::inspect(layout);
    NIBBLER_VERIFY(server.present);
    NIBBLER_VERIFY(server.hasManifest);
    NIBBLER_COMPARE(server.version, std::string("0.1.2"));
    NIBBLER_COMPARE(server.commit, std::string("8950e38"));
    NIBBLER_COMPARE(server.vcRuntime, std::string());
}

// A byte order mark, as an editor may leave, and a runtime asked for.
NIBBLER_TEST_CASE(inspectReadsPackageJsonWithBom)
{
    TempDir dir("nibbler-installation");
    NIBBLER_VERIFY(dir.isValid());
    const ServerLayout layout(rootIn(dir));
    NIBBLER_VERIFY(writeText(layout.packageFile(),
                             "\xef\xbb\xbf{\"version\": \"0.2.0\", \"vcRuntime\": \"14.44\"}"));
    const InstalledServer server = ServerInstallation::inspect(layout);
    NIBBLER_VERIFY(!server.present);
    NIBBLER_COMPARE(server.version, std::string("0.2.0"));
    NIBBLER_COMPARE(server.vcRuntime, std::string("14.44"));
}

NIBBLER_TEST_CASE(inspectIgnoresBrokenPackageJson)
{
    TempDir dir("nibbler-installation");
    NIBBLER_VERIFY(dir.isValid());
    const ServerLayout layout(rootIn(dir));
    NIBBLER_VERIFY(writeText(layout.exe(), "MZ"));
    NIBBLER_VERIFY(writeText(layout.packageFile(), "{ \"version\": "));
    const InstalledServer server = ServerInstallation::inspect(layout);
    NIBBLER_VERIFY(server.present);
    NIBBLER_COMPARE(server.version, std::string());
}

// ---------------------------------------------------------------------
// readSettings()
// ---------------------------------------------------------------------

NIBBLER_TEST_CASE(missingSettingsAreTheDefaults)
{
    TempDir dir("nibbler-installation");
    NIBBLER_VERIFY(dir.isValid());
    std::string warning = "stale";
    const ServerSettings settings = ServerInstallation::readSettings(ServerLayout(rootIn(dir)), &warning);
    NIBBLER_VERIFY(settings == ServerSettings());
    NIBBLER_COMPARE(warning, std::string());
    // The defaults are the server installer's own.
    NIBBLER_COMPARE(settings.port, 8085);
    NIBBLER_COMPARE(settings.ctx, 196608);
    NIBBLER_COMPARE(settings.slots, 8);
    NIBBLER_COMPARE(settings.listen, std::string("127.0.0.1"));
    NIBBLER_COMPARE(settings.apiKey, std::string());
    NIBBLER_COMPARE(settings.kvGib, 0.0);
}

// Keys that are there are read; the others keep their defaults.
NIBBLER_TEST_CASE(partialSettingsMergeIntoTheDefaults)
{
    TempDir dir("nibbler-installation");
    NIBBLER_VERIFY(dir.isValid());
    const ServerLayout layout(rootIn(dir));
    NIBBLER_VERIFY(writeText(layout.settingsFile(),
                             "{\r\n  \"port\": 9000,\r\n  \"apiKey\": \"s3cret\",\r\n  \"kvGib\": 4.5\r\n}\r\n"));
    std::string warning;
    const ServerSettings settings = ServerInstallation::readSettings(layout, &warning);
    NIBBLER_COMPARE(warning, std::string());
    NIBBLER_COMPARE(settings.port, 9000);
    NIBBLER_COMPARE(settings.ctx, 196608);
    NIBBLER_COMPARE(settings.slots, 8);
    NIBBLER_COMPARE(settings.listen, std::string("127.0.0.1"));
    NIBBLER_COMPARE(settings.apiKey, std::string("s3cret"));
    NIBBLER_COMPARE(settings.kvGib, 4.5);
}

// As the start script reads them: a number in a string is the number, and
// 0, null and "" are the default.
NIBBLER_TEST_CASE(settingsReadAsTheStartScriptReadsThem)
{
    TempDir dir("nibbler-installation");
    NIBBLER_VERIFY(dir.isValid());
    const ServerLayout layout(rootIn(dir));
    NIBBLER_VERIFY(writeText(layout.settingsFile(),
                             R"({"port": "8090", "ctx": 0, "slots": null, "listen": "", )"
                             R"("apiKey": null, "kvGib": "2"})"));
    std::string warning;
    const ServerSettings settings = ServerInstallation::readSettings(layout, &warning);
    NIBBLER_COMPARE(warning, std::string());
    NIBBLER_COMPARE(settings.port, 8090);
    NIBBLER_COMPARE(settings.ctx, 196608);
    NIBBLER_COMPARE(settings.slots, 8);
    NIBBLER_COMPARE(settings.listen, std::string("127.0.0.1"));
    NIBBLER_COMPARE(settings.apiKey, std::string());
    NIBBLER_COMPARE(settings.kvGib, 2.0);
}

// A value that is no number takes its default alone, and the warning
// names it.
NIBBLER_TEST_CASE(badValuesTakeTheirDefaults)
{
    TempDir dir("nibbler-installation");
    NIBBLER_VERIFY(dir.isValid());
    const ServerLayout layout(rootIn(dir));
    NIBBLER_VERIFY(writeText(layout.settingsFile(),
                             R"({"port": "eighty", "slots": 4, "listen": 7, "ctx": 99999999999})"));
    std::string warning;
    const ServerSettings settings = ServerInstallation::readSettings(layout, &warning);
    NIBBLER_COMPARE(settings.port, 8085);
    NIBBLER_COMPARE(settings.slots, 4);
    NIBBLER_COMPARE(settings.ctx, 196608);
    NIBBLER_COMPARE(settings.listen, std::string("127.0.0.1"));
    NIBBLER_VERIFY(warning.find("port") != std::string::npos);
    NIBBLER_VERIFY(warning.find("listen") != std::string::npos);
    NIBBLER_VERIFY(warning.find("ctx") != std::string::npos);
    NIBBLER_VERIFY(warning.find("slots") == std::string::npos);
}

NIBBLER_TEST_CASE(settingsThatAreNotJsonAreTheDefaults)
{
    TempDir dir("nibbler-installation");
    NIBBLER_VERIFY(dir.isValid());
    const ServerLayout layout(rootIn(dir));

    NIBBLER_VERIFY(writeText(layout.settingsFile(), "port = 9000\r\n"));
    std::string warning;
    NIBBLER_VERIFY(ServerInstallation::readSettings(layout, &warning) == ServerSettings());
    NIBBLER_VERIFY(warning.find("not valid JSON") != std::string::npos);

    NIBBLER_VERIFY(writeText(layout.settingsFile(), "[8085]"));
    warning.clear();
    NIBBLER_VERIFY(ServerInstallation::readSettings(layout, &warning) == ServerSettings());
    NIBBLER_VERIFY(!warning.empty());

    // Without a place for the warning, too.
    NIBBLER_VERIFY(ServerInstallation::readSettings(layout) == ServerSettings());
}

// ---------------------------------------------------------------------
// writeSettings()
// ---------------------------------------------------------------------

// A new file: the five keys in the server installer's order, no kvGib at
// 0, UTF-8 without a byte order mark, Windows line ends; and it reads back.
NIBBLER_TEST_CASE(writeNewSettings)
{
    TempDir dir("nibbler-installation");
    NIBBLER_VERIFY(dir.isValid());
    const ServerLayout layout(rootIn(dir));

    std::string error;
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, ServerSettings(), &error));
    NIBBLER_COMPARE(error, std::string());
    const std::string text = fileText(layout.settingsFile());
    NIBBLER_COMPARE(keysOf(text),
                    (std::vector<std::string>{ "port", "ctx", "slots", "listen", "apiKey" }));
    NIBBLER_VERIFY(text.rfind("{\r\n", 0) == 0);
    NIBBLER_VERIFY(text.size() >= 4 && text.substr(text.size() - 3) == "}\r\n");
    NIBBLER_VERIFY(text.find("\r\n") != std::string::npos);
    NIBBLER_VERIFY(text.find('\n') == text.find("\r\n") + 1);
    NIBBLER_VERIFY(text.find("\"port\": 8085") != std::string::npos);
    NIBBLER_VERIFY(text.find("\"listen\": \"127.0.0.1\"") != std::string::npos);

    // Every line break is a Windows one.
    for (size_t at = text.find('\n'); at != std::string::npos; at = text.find('\n', at + 1))
        NIBBLER_VERIFY(at > 0 && text[at - 1] == '\r');

    NIBBLER_VERIFY(ServerInstallation::readSettings(layout) == ServerSettings());
}

NIBBLER_TEST_CASE(writtenSettingsReadBack)
{
    TempDir dir("nibbler-installation");
    NIBBLER_VERIFY(dir.isValid());
    const ServerLayout layout(rootIn(dir));

    ServerSettings settings;
    settings.port = 8123;
    settings.ctx = 65536;
    settings.slots = 2;
    settings.listen = "0.0.0.0";
    settings.apiKey = "k\xc3\xa9y \"quoted\"";
    settings.kvGib = 6;
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, settings));
    NIBBLER_VERIFY(ServerInstallation::readSettings(layout) == settings);
    // kvGib, not 0, is written, and as a whole number.
    const std::string text = fileText(layout.settingsFile());
    NIBBLER_VERIFY(text.find("\"kvGib\": 6\r\n") != std::string::npos);
    const std::vector<std::string> keys = keysOf(text);
    NIBBLER_VERIFY(!keys.empty());
    NIBBLER_COMPARE(keys.back(), std::string("kvGib"));
}

// w4File: a path, read as it is; written back in its place with the new
// value, or after the others when the file had none; not text is the
// default (none), named in the warning.
NIBBLER_TEST_CASE(w4FileIsReadAndWritten)
{
    TempDir dir("nibbler-installation");
    NIBBLER_VERIFY(dir.isValid());
    const ServerLayout layout(rootIn(dir));
    NIBBLER_VERIFY(writeText(layout.settingsFile(),
                             R"({"port": 8085, "w4File": "C:\\models\\w4-own\\dense-nvfp4.safetensors", "kvGib": 3})"));

    std::string warning;
    ServerSettings settings = ServerInstallation::readSettings(layout, &warning);
    NIBBLER_COMPARE(warning, std::string());
    NIBBLER_COMPARE(settings.w4File, std::string("C:\\models\\w4-own\\dense-nvfp4.safetensors"));

    settings.w4File = "D:\\other.safetensors";
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, settings));
    const std::string text = fileText(layout.settingsFile());
    NIBBLER_VERIFY(text.find(R"("w4File": "D:\\other.safetensors")") != std::string::npos);
    NIBBLER_COMPARE(keysOf(text), (std::vector<std::string>{ "port", "ctx", "slots", "listen", "apiKey",
                                                              "w4File", "kvGib" }));
    NIBBLER_VERIFY(ServerInstallation::readSettings(layout) == settings);

    TempDir fresh("nibbler-installation");
    NIBBLER_VERIFY(fresh.isValid());
    const ServerLayout newLayout(rootIn(fresh));
    ServerSettings withFile;
    withFile.w4File = "E:\\w4.safetensors";
    NIBBLER_VERIFY(ServerInstallation::writeSettings(newLayout, withFile));
    const std::vector<std::string> keys = keysOf(fileText(newLayout.settingsFile()));
    NIBBLER_VERIFY(!keys.empty());
    NIBBLER_COMPARE(keys.back(), std::string("w4File"));
    NIBBLER_VERIFY(ServerInstallation::readSettings(newLayout) == withFile);

    NIBBLER_VERIFY(writeText(layout.settingsFile(), R"({"w4File": 5})"));
    warning.clear();
    settings = ServerInstallation::readSettings(layout, &warning);
    NIBBLER_COMPARE(settings.w4File, std::string());
    NIBBLER_VERIFY(warning.find("w4File") != std::string::npos);
}

// A key this application does not know is kept, with its value and in its
// place after the known ones; the known ones take the new values.
NIBBLER_TEST_CASE(writeKeepsUnknownKeys)
{
    TempDir dir("nibbler-installation");
    NIBBLER_VERIFY(dir.isValid());
    const ServerLayout layout(rootIn(dir));
    NIBBLER_VERIFY(writeText(layout.settingsFile(),
                             R"({"future": {"a": [1, 2]}, "port": 9000, "kvGib": 0, )"
                             R"("note": "keep me", "ctx": 4096})"));

    ServerSettings settings = ServerInstallation::readSettings(layout);
    NIBBLER_COMPARE(settings.port, 9000);
    NIBBLER_COMPARE(settings.ctx, 4096);
    settings.slots = 3;
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, settings));

    const std::string text = fileText(layout.settingsFile());
    NIBBLER_COMPARE(keysOf(text), (std::vector<std::string>{ "port", "ctx", "slots", "listen",
                                                              "apiKey", "future", "kvGib", "note" }));
    const nlohmann::json json = nlohmann::json::parse(text);
    NIBBLER_COMPARE(json["future"]["a"][1].get<int>(), 2);
    NIBBLER_COMPARE(json["note"].get<std::string>(), std::string("keep me"));
    // A kvGib the file had stays, even at 0.
    NIBBLER_COMPARE(json["kvGib"].get<double>(), 0.0);
    NIBBLER_COMPARE(json["slots"].get<int>(), 3);
    NIBBLER_COMPARE(json["port"].get<int>(), 9000);
    NIBBLER_COMPARE(json["ctx"].get<int>(), 4096);
}

// A file that is not JSON is kept as settings.json.bad before it is
// written anew.
NIBBLER_TEST_CASE(writeKeepsABrokenFileAsBad)
{
    TempDir dir("nibbler-installation");
    NIBBLER_VERIFY(dir.isValid());
    const ServerLayout layout(rootIn(dir));
    const std::string broken = "{ \"port\": 9000, oops\r\n";
    NIBBLER_VERIFY(writeText(layout.settingsFile(), broken));

    std::string warning;
    const ServerSettings settings = ServerInstallation::readSettings(layout, &warning);
    NIBBLER_VERIFY(!warning.empty());
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, settings));

    NIBBLER_COMPARE(fileText(layout.settingsFile() + ".bad"), broken);
    NIBBLER_VERIFY(ServerInstallation::readSettings(layout, &warning) == ServerSettings());
    NIBBLER_COMPARE(warning, std::string());
}

// ---------------------------------------------------------------------
// The server's options, as the settings page sets them
// ---------------------------------------------------------------------

// Every option the start script maps, under its own name, read back as
// written; an option at the server's default is no key at all.
NIBBLER_TEST_CASE(everyOptionRoundTrips)
{
    TempDir dir("nibbler-installation");
    NIBBLER_VERIFY(dir.isValid());
    const ServerLayout layout(rootIn(dir));

    ServerSettings settings;
    settings.alias = "my-model";
    settings.images = false;
    settings.imageFetch = false;
    settings.imageMaxPixels = 1048576;
    settings.imageCacheMib = 256;
    settings.thinkingLoop = 0;
    settings.answerRoom = -1;
    settings.lateSystemAsUser = true;
    settings.allowedHosts = { "nibbler.local", "*" };
    settings.trustedOrigins = { "https://example.com" };
    settings.buildInfo = "my build";
    settings.promptK8 = "off";
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, settings));

    const std::string text = fileText(layout.settingsFile());
    const nlohmann::json json = nlohmann::json::parse(text);
    NIBBLER_COMPARE(json["alias"].get<std::string>(), std::string("my-model"));
    NIBBLER_COMPARE(json["images"].get<bool>(), false);
    NIBBLER_COMPARE(json["imageFetch"].get<bool>(), false);
    NIBBLER_COMPARE(json["imageMaxPixels"].get<long long>(), 1048576LL);
    NIBBLER_COMPARE(json["imageCacheMib"].get<int>(), 256);
    // Nought is a value, written as one.
    NIBBLER_COMPARE(json["thinkingLoop"].get<int>(), 0);
    NIBBLER_COMPARE(json["answerRoom"].get<int>(), -1);
    NIBBLER_COMPARE(json["lateSystemAsUser"].get<bool>(), true);
    NIBBLER_COMPARE(json["allowedHosts"].size(), size_t(2));
    NIBBLER_COMPARE(json["allowedHosts"][1].get<std::string>(), std::string("*"));
    NIBBLER_COMPARE(json["trustedOrigins"][0].get<std::string>(), std::string("https://example.com"));
    NIBBLER_COMPARE(json["buildInfo"].get<std::string>(), std::string("my build"));
    NIBBLER_COMPARE(json["promptK8"].get<std::string>(), std::string("off"));

    std::string warning;
    NIBBLER_VERIFY(ServerInstallation::readSettings(layout, &warning) == settings);
    NIBBLER_COMPARE(warning, std::string());

    // Back at the defaults, the keys go: the server's defaults are its own.
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, ServerSettings()));
    NIBBLER_COMPARE(keysOf(fileText(layout.settingsFile())),
                    (std::vector<std::string>{ "port", "ctx", "slots", "listen", "apiKey" }));
    NIBBLER_VERIFY(ServerInstallation::readSettings(layout) == ServerSettings());
}

// The file's own keys keep their places, options among them, and keys the
// application does not know stay; a new option goes at the end.
NIBBLER_TEST_CASE(optionsKeepTheFilesOrderAndItsOtherKeys)
{
    TempDir dir("nibbler-installation");
    NIBBLER_VERIFY(dir.isValid());
    const ServerLayout layout(rootIn(dir));
    NIBBLER_VERIFY(writeText(layout.settingsFile(),
                             R"({"thinkingLoop": 64, "port": 9000, "mine": [1, "two"], )"
                             R"("alias": "first", "images": true, "imageFetch": false, )"
                             R"("later": {"x": 1}})"));

    ServerSettings settings = ServerInstallation::readSettings(layout);
    NIBBLER_COMPARE(settings.thinkingLoop.value_or(-5), 64);
    NIBBLER_COMPARE(settings.alias, std::string("first"));
    NIBBLER_VERIFY(settings.images);
    NIBBLER_VERIFY(!settings.imageFetch);
    settings.alias = "second";
    // Pictures from links back on, the default: its key goes.
    settings.imageFetch = true;
    settings.buildInfo = "new";
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, settings));

    const std::string text = fileText(layout.settingsFile());
    // "images": true is the default, so it goes, and so does imageFetch,
    // on again; the rest where it was.
    NIBBLER_COMPARE(keysOf(text),
                    (std::vector<std::string>{ "port", "ctx", "slots", "listen", "apiKey",
                                               "thinkingLoop", "mine", "alias", "later",
                                               "buildInfo" }));
    const nlohmann::json json = nlohmann::json::parse(text);
    NIBBLER_COMPARE(json["mine"][1].get<std::string>(), std::string("two"));
    NIBBLER_COMPARE(json["later"]["x"].get<int>(), 1);
    NIBBLER_COMPARE(json["alias"].get<std::string>(), std::string("second"));
    NIBBLER_COMPARE(json["thinkingLoop"].get<int>(), 64);
}

// As the start script reads them: words for true and false, numbers as
// text, a key left null for its default; what it could not use, the
// default, said in the warning.
NIBBLER_TEST_CASE(optionsReadAsTheStartScriptReadsThem)
{
    TempDir dir("nibbler-installation");
    NIBBLER_VERIFY(dir.isValid());
    const ServerLayout layout(rootIn(dir));
    NIBBLER_VERIFY(writeText(layout.settingsFile(),
                             R"({"images": "false", "lateSystemAsUser": "True", )"
                             R"("imageCacheMib": "128", "answerRoom": null, "alias": "  spaced  ", )"
                             R"("promptK8": "ON", "allowedHosts": "one", "imageFetch": "false"})"));
    std::string warning;
    const ServerSettings settings = ServerInstallation::readSettings(layout, &warning);
    NIBBLER_COMPARE(warning, std::string());
    NIBBLER_VERIFY(!settings.images);
    NIBBLER_VERIFY(settings.lateSystemAsUser);
    NIBBLER_VERIFY(!settings.imageFetch);
    NIBBLER_COMPARE(settings.imageCacheMib.value_or(0), 128);
    NIBBLER_VERIFY(!settings.answerRoom);
    NIBBLER_COMPARE(settings.alias, std::string("spaced"));
    NIBBLER_COMPARE(settings.promptK8, std::string("on"));
    // One name is a list of one, as PowerShell walks it.
    NIBBLER_VERIFY(settings.allowedHosts == std::vector<std::string>{ "one" });

    NIBBLER_VERIFY(writeText(layout.settingsFile(),
                             R"({"imageMaxPixels": 12, "thinkingLoop": -1, "images": "maybe", )"
                             R"("allowedHosts": [5], "promptK8": "fast", "answerRoom": 1.5, )"
                             R"("imageFetch": 3})"));
    const ServerSettings bad = ServerInstallation::readSettings(layout, &warning);
    NIBBLER_VERIFY(!bad.imageMaxPixels);
    NIBBLER_VERIFY(!bad.thinkingLoop);
    NIBBLER_VERIFY(bad.images);
    NIBBLER_VERIFY(bad.imageFetch);
    NIBBLER_VERIFY(bad.allowedHosts.empty());
    NIBBLER_COMPARE(bad.promptK8, std::string());
    NIBBLER_VERIFY(!bad.answerRoom);
    for (const char* key : { "imageMaxPixels", "thinkingLoop", "images", "allowedHosts", "promptK8",
                             "answerRoom", "imageFetch" }) {
        NIBBLER_DATA_ROW(key);
        NIBBLER_VERIFY(warning.find(key) != std::string::npos);
    }
}
