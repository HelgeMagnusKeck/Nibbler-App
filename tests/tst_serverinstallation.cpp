#define NIBBLER_TEST_SUITE "TestServerInstallation"
#include "NibblerTest.h"
#include "TempDir.h"

#include "core/utils/Paths.h"
#include "server/ServerInstallation.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>
#include <optional>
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

// The line end settings.json is written with: Windows' as install.ps1
// writes it, Linux's as install.sh does.
#ifdef _WIN32
const std::string kEol = "\r\n";
#else
const std::string kEol = "\n";
#endif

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
    NIBBLER_COMPARE(server.cuda, std::string());
}

// A byte order mark, as an editor may leave, and a runtime and a CUDA
// version asked for.
NIBBLER_TEST_CASE(inspectReadsPackageJsonWithBom)
{
    TempDir dir("nibbler-installation");
    NIBBLER_VERIFY(dir.isValid());
    const ServerLayout layout(rootIn(dir));
    NIBBLER_VERIFY(writeText(layout.packageFile(),
                             "\xef\xbb\xbf{\"version\": \"0.2.0\", \"vcRuntime\": \"14.44\", \"cuda\": \"13.5\"}"));
    const InstalledServer server = ServerInstallation::inspect(layout);
    NIBBLER_VERIFY(!server.present);
    NIBBLER_COMPARE(server.version, std::string("0.2.0"));
    NIBBLER_COMPARE(server.vcRuntime, std::string("14.44"));
    NIBBLER_COMPARE(server.cuda, std::string("13.5"));
}

#ifndef _WIN32
// The Linux package's package.json, as tools/release/package.sh writes it:
// the C library and the CUDA version the server needs; the program is
// bin/nibbler.
NIBBLER_TEST_CASE(inspectReadsTheLinuxPackageJson)
{
    TempDir dir("nibbler-installation");
    NIBBLER_VERIFY(dir.isValid());
    const ServerLayout layout(rootIn(dir));
    NIBBLER_VERIFY(layout.exe().ends_with("/bin/nibbler"));
    NIBBLER_VERIFY(writeText(layout.exe(), "\x7f" "ELF"));
    NIBBLER_VERIFY(writeText(layout.packageFile(),
                             "{\n  \"name\": \"Nibbler\",\n  \"version\": \"0.4.4\",\n  \"glibc\": \"2.39\",\n"
                             "  \"cuda\": \"13.5\",\n  \"bin\": [\"nibbler\"]\n}\n"));
    const InstalledServer server = ServerInstallation::inspect(layout);
    NIBBLER_VERIFY(server.present);
    NIBBLER_COMPARE(server.version, std::string("0.4.4"));
    NIBBLER_COMPARE(server.glibc, std::string("2.39"));
    NIBBLER_COMPARE(server.cuda, std::string("13.5"));
}
#endif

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
    NIBBLER_VERIFY(text.rfind("{" + kEol, 0) == 0);
    NIBBLER_VERIFY(text.size() >= 4 && text.substr(text.size() - 1 - kEol.size()) == "}" + kEol);
#ifdef _WIN32
    NIBBLER_VERIFY(text.find("\r\n") != std::string::npos);
    NIBBLER_VERIFY(text.find('\n') == text.find("\r\n") + 1);
#else
    NIBBLER_VERIFY(text.find('\r') == std::string::npos);
#endif
    NIBBLER_VERIFY(text.find("\"port\": 8085") != std::string::npos);
    NIBBLER_VERIFY(text.find("\"listen\": \"127.0.0.1\"") != std::string::npos);

#ifdef _WIN32
    // Every line break is a Windows one.
    for (size_t at = text.find('\n'); at != std::string::npos; at = text.find('\n', at + 1))
        NIBBLER_VERIFY(at > 0 && text[at - 1] == '\r');
#endif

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
    NIBBLER_VERIFY(text.find("\"kvGib\": 6" + kEol) != std::string::npos);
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

// modelDir: the folder the checkpoint is read from, a path read as it is;
// written back in its place, or after the others when the file had none;
// an empty one takes the key away (the models folder's own again), the
// file's other keys kept; not text is the default (none).
NIBBLER_TEST_CASE(modelDirIsReadAndWritten)
{
    TempDir dir("nibbler-installation");
    NIBBLER_VERIFY(dir.isValid());
    const ServerLayout layout(rootIn(dir));
    NIBBLER_VERIFY(writeText(
        layout.settingsFile(),
        R"({"port": 8085, "modelDir": " D:\\Models\\nvidia-Qwen4-35B-NVFP4 ", "mine": [1, 2], "kvGib": 3})"));

    std::string warning;
    ServerSettings settings = ServerInstallation::readSettings(layout, &warning);
    NIBBLER_COMPARE(warning, std::string());
    NIBBLER_COMPARE(settings.modelDir, std::string("D:\\Models\\nvidia-Qwen4-35B-NVFP4"));
    NIBBLER_COMPARE(ServerSettings().modelDir, std::string());

    settings.modelDir = "E:\\other folder";
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, settings));
    std::string text = fileText(layout.settingsFile());
    NIBBLER_VERIFY(text.find(R"("modelDir": "E:\\other folder")") != std::string::npos);
    NIBBLER_COMPARE(keysOf(text), (std::vector<std::string>{ "port", "ctx", "slots", "listen", "apiKey",
                                                              "modelDir", "mine", "kvGib" }));
    NIBBLER_VERIFY(ServerInstallation::readSettings(layout) == settings);

    // None: the key goes, the others stay.
    settings.modelDir.clear();
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, settings));
    text = fileText(layout.settingsFile());
    NIBBLER_VERIFY(text.find("modelDir") == std::string::npos);
    NIBBLER_COMPARE(keysOf(text), (std::vector<std::string>{ "port", "ctx", "slots", "listen", "apiKey",
                                                              "mine", "kvGib" }));
    NIBBLER_VERIFY(ServerInstallation::readSettings(layout) == settings);

    // A file without it: written after the others, and only when set.
    TempDir fresh("nibbler-installation");
    NIBBLER_VERIFY(fresh.isValid());
    const ServerLayout newLayout(rootIn(fresh));
    NIBBLER_VERIFY(ServerInstallation::writeSettings(newLayout, ServerSettings()));
    NIBBLER_VERIFY(fileText(newLayout.settingsFile()).find("modelDir") == std::string::npos);
    ServerSettings withFolder;
    withFolder.modelDir = "D:\\Models\\x";
    NIBBLER_VERIFY(ServerInstallation::writeSettings(newLayout, withFolder));
    const std::vector<std::string> keys = keysOf(fileText(newLayout.settingsFile()));
    NIBBLER_VERIFY(!keys.empty());
    NIBBLER_COMPARE(keys.back(), std::string("modelDir"));
    NIBBLER_VERIFY(ServerInstallation::readSettings(newLayout) == withFolder);

    NIBBLER_VERIFY(writeText(layout.settingsFile(), R"({"modelDir": 5})"));
    warning.clear();
    settings = ServerInstallation::readSettings(layout, &warning);
    NIBBLER_COMPARE(settings.modelDir, std::string());
    NIBBLER_VERIFY(warning.find("modelDir") != std::string::npos);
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
    settings.allowedHosts = { "nibbler.local", "*" };
    settings.trustedOrigins = { "https://example.com" };
    settings.promptK8 = "off";
    settings.promptChunk = 16384;
    settings.kv8 = true;
    settings.promptK8Min = 0;
    settings.copyWide = true;
    settings.snapStride = true;
    settings.hostCacheGib = 1.5;
    settings.qsaKey16 = true;
    settings.snapshots = 8;
    settings.tablesGpu = true;
    settings.promptSliceMs = 600;
    settings.w4 = false;
    settings.ngramSsd = true;
    settings.ngramCacheMib = 2048;
    settings.imageFetchPrivate = true;
    settings.unknownCallsAsText = true;
    settings.agentSliceMs = 900;
    settings.kvOnDemand = true;
    settings.kvDiskDir = "D:\\Kept\\kv-disk";
    settings.kvDiskGib = 12.5;
    // Ultra mode's parts, each turned off.
    settings.ultraParts = {};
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
    NIBBLER_COMPARE(json["allowedHosts"].size(), size_t(2));
    NIBBLER_COMPARE(json["allowedHosts"][1].get<std::string>(), std::string("*"));
    NIBBLER_COMPARE(json["trustedOrigins"][0].get<std::string>(), std::string("https://example.com"));
    NIBBLER_COMPARE(json["promptK8"].get<std::string>(), std::string("off"));
    // A number, as the start script's [int] takes it.
    NIBBLER_VERIFY(json["promptChunk"].is_number_integer());
    NIBBLER_COMPARE(json["promptChunk"].get<int>(), 16384);
    NIBBLER_VERIFY(json["kv8"].is_boolean());
    NIBBLER_COMPARE(json["kv8"].get<bool>(), true);
    // A number, nought, as the start script's [int] takes it.
    NIBBLER_VERIFY(json["promptK8Min"].is_number_integer());
    NIBBLER_COMPARE(json["promptK8Min"].get<int>(), 0);
    // A number of rows, as the start script's [int] takes it.
    NIBBLER_VERIFY(json["copyWide"].is_number_integer());
    NIBBLER_COMPARE(json["copyWide"].get<int>(), 128);
    // A number of tokens, as the start script's [int] takes it.
    NIBBLER_VERIFY(json["snapStride"].is_number_integer());
    NIBBLER_COMPARE(json["snapStride"].get<int>(), 8192);
    // A number of GiB, as the start script's [double] takes it.
    NIBBLER_VERIFY(json["hostCacheGib"].is_number());
    NIBBLER_COMPARE(json["hostCacheGib"].get<double>(), 1.5);
    NIBBLER_VERIFY(json["qsaKey16"].is_boolean());
    NIBBLER_COMPARE(json["qsaKey16"].get<bool>(), true);
    // A number, as the start scripts' [int] and int() take it.
    NIBBLER_VERIFY(json["snapshots"].is_number_integer());
    NIBBLER_COMPARE(json["snapshots"].get<int>(), 8);
    NIBBLER_VERIFY(json["tablesGpu"].is_boolean());
    NIBBLER_COMPARE(json["tablesGpu"].get<bool>(), true);
    // A number of ms, as the start scripts' [double] and float() take it.
    NIBBLER_VERIFY(json["promptSliceMs"].is_number_integer());
    NIBBLER_COMPARE(json["promptSliceMs"].get<int>(), 600);
    // On by default: written only when off, as false.
    NIBBLER_VERIFY(json["w4"].is_boolean());
    NIBBLER_COMPARE(json["w4"].get<bool>(), false);
    NIBBLER_VERIFY(json["ngramSsd"].is_boolean());
    NIBBLER_COMPARE(json["ngramSsd"].get<bool>(), true);
    // A number of MiB, as the start scripts' [int] and int() take it.
    NIBBLER_VERIFY(json["ngramCacheMib"].is_number_integer());
    NIBBLER_COMPARE(json["ngramCacheMib"].get<int>(), 2048);
    NIBBLER_VERIFY(json["imageFetchPrivate"].is_boolean() && json["imageFetchPrivate"].get<bool>());
    NIBBLER_VERIFY(json["unknownCallsAsText"].is_boolean() && json["unknownCallsAsText"].get<bool>());
    // A number of ms, as promptSliceMs.
    NIBBLER_VERIFY(json["agentSliceMs"].is_number_integer());
    NIBBLER_COMPARE(json["agentSliceMs"].get<int>(), 900);
    // Off: an acceptance as the text "0", as the start scripts pass it on;
    // the 16-bit state as false.
    NIBBLER_VERIFY(json["ultraAccept"].is_string());
    NIBBLER_COMPARE(json["ultraAccept"].get<std::string>(), std::string("0"));
    NIBBLER_VERIFY(json["ultraAcceptSampled"].is_string());
    NIBBLER_COMPARE(json["ultraAcceptSampled"].get<std::string>(), std::string("0"));
    NIBBLER_VERIFY(json["gdn16"].is_boolean());
    NIBBLER_COMPARE(json["gdn16"].get<bool>(), false);
    NIBBLER_VERIFY(json["kvOnDemand"].is_boolean() && json["kvOnDemand"].get<bool>());
    // The folder as text, native as kept; its size a number of GiB, as the
    // start scripts' [double] and float() take it.
    NIBBLER_COMPARE(json["kvDiskDir"].get<std::string>(), std::string("D:\\Kept\\kv-disk"));
    NIBBLER_VERIFY(json["kvDiskGib"].is_number());
    NIBBLER_COMPARE(json["kvDiskGib"].get<double>(), 12.5);

    std::string warning;
    NIBBLER_VERIFY(ServerInstallation::readSettings(layout, &warning) == settings);
    NIBBLER_COMPARE(warning, std::string());

    // Back at the defaults, the keys go: the server's defaults are its own.
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, ServerSettings()));
    NIBBLER_COMPARE(keysOf(fileText(layout.settingsFile())),
                    (std::vector<std::string>{ "port", "ctx", "slots", "listen", "apiKey" }));
    NIBBLER_VERIFY(ServerInstallation::readSettings(layout) == ServerSettings());
}

// ngramSsd: true or false, left out or null off; ngramCacheMib: a whole
// number of MiB from 64 to 65536, left out or null the server's own, and
// anything else the server's own, said. The cache's key is kept while the
// switch is off; the switch's key goes once it is off.
NIBBLER_TEST_CASE(theNgramTableOnTheSsdIsASwitchAndAPageCache)
{
    TempDir dir("nibbler-installation");
    NIBBLER_VERIFY(dir.isValid());
    const ServerLayout layout(rootIn(dir));

    struct Case {
        const char* json;
        bool ngramSsd;
        std::optional<int> cacheMib;
        const char* warned;
    };
    const Case cases[] = {
        { "{}", false, std::nullopt, "" },
        { R"({"ngramSsd": null, "ngramCacheMib": null})", false, std::nullopt, "" },
        { R"({"ngramSsd": true})", true, std::nullopt, "" },
        { R"({"ngramSsd": false, "ngramCacheMib": 512})", false, 512, "" },
        { R"({"ngramSsd": true, "ngramCacheMib": 64})", true, 64, "" },
        { R"({"ngramSsd": true, "ngramCacheMib": 65536})", true, 65536, "" },
        { R"({"ngramSsd": true, "ngramCacheMib": "2048"})", true, 2048, "" },
        { R"({"ngramSsd": "yes"})", false, std::nullopt, "ngramSsd" },
        { R"({"ngramSsd": true, "ngramCacheMib": 63})", true, std::nullopt, "ngramCacheMib" },
        { R"({"ngramSsd": true, "ngramCacheMib": 65537})", true, std::nullopt, "ngramCacheMib" },
        { R"({"ngramSsd": true, "ngramCacheMib": 1.5})", true, std::nullopt, "ngramCacheMib" },
        { R"({"ngramSsd": true, "ngramCacheMib": "lots"})", true, std::nullopt, "ngramCacheMib" },
    };
    for (const Case& c : cases) {
        NIBBLER_DATA_ROW(c.json);
        NIBBLER_VERIFY(writeText(layout.settingsFile(), c.json));
        std::string warning;
        const ServerSettings settings = ServerInstallation::readSettings(layout, &warning);
        NIBBLER_COMPARE(settings.ngramSsd, c.ngramSsd);
        NIBBLER_VERIFY(settings.ngramCacheMib == c.cacheMib);
        NIBBLER_COMPARE(warning.empty(), std::string(c.warned).empty());
        if (*c.warned)
            NIBBLER_VERIFY(warning.find(c.warned) != std::string::npos);
        // Nothing else read from them.
        ServerSettings others = settings;
        others.ngramSsd = false;
        others.ngramCacheMib.reset();
        NIBBLER_VERIFY(others == ServerSettings());
    }

    // Turned off, the switch's key goes and the cache's stays.
    NIBBLER_VERIFY(writeText(layout.settingsFile(), R"({"ngramSsd": true, "ngramCacheMib": 2048})"));
    ServerSettings settings = ServerInstallation::readSettings(layout);
    settings.ngramSsd = false;
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, settings));
    const nlohmann::json json = nlohmann::json::parse(fileText(layout.settingsFile()));
    NIBBLER_VERIFY(!json.contains("ngramSsd"));
    NIBBLER_COMPARE(json["ngramCacheMib"].get<int>(), 2048);
    NIBBLER_VERIFY(ServerInstallation::readSettings(layout) == settings);
}

// ngramBits: 5 or 4, 8 or 0 or left out or null the table as it is in the
// files, and anything else as that, said. With the table on the SSD, which
// the server refuses beside 5 and 4, it is read as 8, said, and not
// written: the start scripts pass whatever the file holds.
NIBBLER_TEST_CASE(theNgramTablesBitsAreEightFiveOrFour)
{
    TempDir dir("nibbler-installation");
    NIBBLER_VERIFY(dir.isValid());
    const ServerLayout layout(rootIn(dir));

    struct Case {
        const char* json;
        int bits;
        bool ngramSsd;
        const char* warned;
    };
    const char* const notBits = "ngramBits is not 8, 5 or 4";
    const char* const notBoth = "ngramBits does not go with ngramSsd";
    const Case cases[] = {
        { "{}", 8, false, "" },
        { R"({"ngramBits": null})", 8, false, "" },
        { R"({"ngramBits": ""})", 8, false, "" },
        { R"({"ngramBits": 0})", 8, false, "" },
        { R"({"ngramBits": 8})", 8, false, "" },
        { R"({"ngramBits": 5})", 5, false, "" },
        { R"({"ngramBits": 4})", 4, false, "" },
        { R"({"ngramBits": "5"})", 5, false, "" },
        { R"({"ngramBits": 6})", 8, false, notBits },
        { R"({"ngramBits": 4.5})", 8, false, notBits },
        { R"({"ngramBits": -4})", 8, false, notBits },
        { R"({"ngramBits": "few"})", 8, false, notBits },
        { R"({"ngramBits": true})", 8, false, notBits },
        { R"({"ngramBits": 5, "ngramSsd": false})", 5, false, "" },
        { R"({"ngramBits": 8, "ngramSsd": true})", 8, true, "" },
        { R"({"ngramBits": 5, "ngramSsd": true})", 8, true, notBoth },
        { R"({"ngramSsd": true, "ngramBits": 4})", 8, true, notBoth },
    };
    for (const Case& c : cases) {
        NIBBLER_DATA_ROW(c.json);
        NIBBLER_VERIFY(writeText(layout.settingsFile(), c.json));
        std::string warning;
        const ServerSettings settings = ServerInstallation::readSettings(layout, &warning);
        NIBBLER_COMPARE(settings.ngramBits, c.bits);
        NIBBLER_COMPARE(settings.ngramSsd, c.ngramSsd);
        NIBBLER_COMPARE(warning.empty(), std::string(c.warned).empty());
        if (*c.warned)
            NIBBLER_VERIFY(warning.find(c.warned) != std::string::npos);
        // Nothing else read from it.
        ServerSettings others = settings;
        others.ngramBits = ServerLimits::kNgramBitsDefault;
        others.ngramSsd = false;
        NIBBLER_VERIFY(others == ServerSettings());
    }

    // Written as a number, as the start scripts take it; at 8 its key goes.
    NIBBLER_VERIFY(writeText(layout.settingsFile(), "{}"));
    for (const int bits : { 5, 4 }) {
        NIBBLER_DATA_ROW(std::to_string(bits));
        ServerSettings settings;
        settings.ngramBits = bits;
        NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, settings));
        const nlohmann::json json = nlohmann::json::parse(fileText(layout.settingsFile()));
        NIBBLER_VERIFY(json["ngramBits"].is_number_integer());
        NIBBLER_COMPARE(json["ngramBits"].get<int>(), bits);
        std::string warning;
        NIBBLER_VERIFY(ServerInstallation::readSettings(layout, &warning) == settings);
        NIBBLER_COMPARE(warning, std::string());

        // The table moved to the SSD: the switch's key only.
        settings.ngramSsd = true;
        NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, settings));
        NIBBLER_COMPARE(keysOf(fileText(layout.settingsFile())),
                        (std::vector<std::string>{ "port", "ctx", "slots", "listen", "apiKey", "ngramSsd" }));

        NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, ServerSettings()));
        NIBBLER_COMPARE(keysOf(fileText(layout.settingsFile())),
                        (std::vector<std::string>{ "port", "ctx", "slots", "listen", "apiKey" }));
    }
}

// The ways back to the kernels before those of 2026-12-21 and to the
// experts' scales as loaded (k8Tma, qfuse, pickParts, sc5), which an older
// App wrote: not read, whatever they say -- the new kernels stay on -- and
// not said; a save drops them, the other keys staying where they were. A
// new file never has them.
NIBBLER_TEST_CASE(theRetiredKernelKeysAreIgnoredAndDroppedOnASave)
{
    TempDir dir("nibbler-installation");
    NIBBLER_VERIFY(dir.isValid());
    const ServerLayout layout(rootIn(dir));

    const char* const files[] = {
        R"({"k8Tma": false, "qfuse": false, "pickParts": false, "sc5": false})",
        R"({"k8Tma": true, "qfuse": true, "pickParts": true, "sc5": true})",
        R"({"k8Tma": "off", "qfuse": 0, "pickParts": "no", "sc5": null})",
    };
    for (const char* file : files) {
        NIBBLER_DATA_ROW(file);
        NIBBLER_VERIFY(writeText(layout.settingsFile(), file));
        std::string warning;
        NIBBLER_VERIFY(ServerInstallation::readSettings(layout, &warning) == ServerSettings());
        NIBBLER_COMPARE(warning, std::string());
    }

    // A save drops them where they were; the other keys stay.
    NIBBLER_VERIFY(writeText(layout.settingsFile(),
                             R"({"mine": 1, "k8Tma": false, "port": 9000, "qfuse": false, "pickParts": false, )"
                             R"("ultra": true, "sc5": false})"));
    const ServerSettings read = ServerInstallation::readSettings(layout);
    NIBBLER_VERIFY(read.ultra);
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, read));
    NIBBLER_COMPARE(keysOf(fileText(layout.settingsFile())),
                    (std::vector<std::string>{ "port", "ctx", "slots", "listen", "apiKey", "mine", "ultra" }));
    NIBBLER_VERIFY(ServerInstallation::readSettings(layout) == read);

    // A new file: none of them.
    std::error_code removed;
    std::filesystem::remove(Paths::toFsPath(layout.settingsFile()), removed);
    ServerSettings everything;
    everything.ultra = true;
    everything.ultraParts = {};
    everything.copyCorpusMib = 64;
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, everything));
    for (const char* key : { "k8Tma", "qfuse", "pickParts", "sc5" }) {
        NIBBLER_DATA_ROW(std::string("new file: ") + key);
        NIBBLER_VERIFY(fileText(layout.settingsFile()).find(key) == std::string::npos);
    }
}

// Ultra mode (the server's master of 2026-12-22): true or false, left out
// or null off, written only as true, a file's false kept as it is.
// Anything else is off, and said. Its parts, each on unless the file turns
// it off: the 16-bit state with "gdn16": false (anything but true or false
// read as on, and said); an acceptance with 0, the number or text with a
// top K of 0 ("0", "0,0.5"). Any other acceptance -- "K,A" an older App let
// the user type, or anything else -- is on, quietly: the server's own
// 3,0.1. A part off is written as the start scripts take it, "0" or false,
// after "ultra", and kept with Ultra mode off; on, its key goes.
NIBBLER_TEST_CASE(ultraModeAndItsPartsAreReadAsTheStartScriptsTakeThem)
{
    TempDir dir("nibbler-installation");
    NIBBLER_VERIFY(dir.isValid());
    const ServerLayout layout(rootIn(dir));

    const ServerSettings defaults;
    NIBBLER_VERIFY(!defaults.ultra);
    NIBBLER_VERIFY(defaults.ultraParts == kAllUltraPartsOn);

    struct Case {
        const char* json;
        bool ultra;
        bool greedy, sampled, state16;
        const char* warned;
    };
    const Case cases[] = {
        { "{}", false, true, true, true, "" },
        { R"({"ultra": null, "gdn16": null, "ultraAccept": null, "ultraAcceptSampled": ""})", false, true, true, true,
          "" },
        { R"({"ultra": true})", true, true, true, true, "" },
        { R"({"ultra": false})", false, true, true, true, "" },
        { R"({"gdn16": false})", false, true, true, false, "" },
        { R"({"ultra": true, "gdn16": false})", true, true, true, false, "" },
        // The 16-bit state without Ultra mode, which an older App passed:
        // on, the default, nothing more.
        { R"({"gdn16": true})", false, true, true, true, "" },
        { R"({"ultraAccept": "0"})", false, false, true, true, "" },
        { R"({"ultraAccept": " 0 ", "ultraAcceptSampled": 0})", false, false, false, true, "" },
        { R"({"ultraAcceptSampled": "0,0.5"})", false, true, false, true, "" },
        { R"({"ultraAccept": "00"})", false, false, true, true, "" },
        // An acceptance typed in an older App's field: on, the server's own.
        { R"({"ultra": true, "ultraAccept": "3,0.1", "ultraAcceptSampled": " 2 , 0.5 "})", true, true, true, true,
          "" },
        { R"({"ultraAccept": "4,0.2"})", false, true, true, true, "" },
        { R"({"ultraAccept": "lots", "ultraAcceptSampled": 3})", false, true, true, true, "" },
        { R"({"ultraAccept": true, "ultraAcceptSampled": [0]})", false, true, true, true, "" },
        { R"({"ultra": "on"})", false, true, true, true, "ultra" },
        { R"({"gdn16": "no"})", false, true, true, true, "gdn16" },
    };
    for (const Case& c : cases) {
        NIBBLER_DATA_ROW(c.json);
        NIBBLER_VERIFY(writeText(layout.settingsFile(), c.json));
        std::string warning;
        const ServerSettings settings = ServerInstallation::readSettings(layout, &warning);
        NIBBLER_COMPARE(settings.ultra, c.ultra);
        NIBBLER_COMPARE(settings.ultraPart(UltraPart::GreedyAcceptance), c.greedy);
        NIBBLER_COMPARE(settings.ultraPart(UltraPart::SampledAcceptance), c.sampled);
        NIBBLER_COMPARE(settings.ultraPart(UltraPart::State16), c.state16);
        NIBBLER_COMPARE(warning.empty(), std::string(c.warned).empty());
        if (*c.warned)
            NIBBLER_VERIFY(warning.find(c.warned) != std::string::npos);
        // Nothing else read from them.
        ServerSettings others = settings;
        others.ultra = false;
        others.ultraParts = kAllUltraPartsOn;
        NIBBLER_VERIFY(others == ServerSettings());
    }

    // Off, its parts on: none of the keys in a new file.
    std::error_code removed;
    std::filesystem::remove(Paths::toFsPath(layout.settingsFile()), removed);
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, ServerSettings()));
    for (const char* key : { "ultra", "ultraAccept", "ultraAcceptSampled", "gdn16" }) {
        NIBBLER_DATA_ROW(std::string("off, left out: ") + key);
        NIBBLER_VERIFY(fileText(layout.settingsFile()).find(key) == std::string::npos);
    }

    // On, every part off: each written as the start scripts read it, after
    // the others, the parts after "ultra" in their order.
    ServerSettings on;
    on.ultra = true;
    on.ultraParts = {};
    NIBBLER_VERIFY(writeText(layout.settingsFile(), R"({"mine": 1, "port": 9000})"));
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, on));
    {
        const std::string text = fileText(layout.settingsFile());
        NIBBLER_COMPARE(keysOf(text), (std::vector<std::string>{ "port", "ctx", "slots", "listen", "apiKey", "mine",
                                                                 "ultra", "ultraAccept", "ultraAcceptSampled",
                                                                 "gdn16" }));
        const nlohmann::json json = nlohmann::json::parse(text);
        NIBBLER_VERIFY(json["ultra"].is_boolean() && json["ultra"].get<bool>());
        NIBBLER_VERIFY(json["ultraAccept"].is_string() && json["ultraAccept"].get<std::string>() == "0");
        NIBBLER_VERIFY(json["ultraAcceptSampled"].is_string() && json["ultraAcceptSampled"].get<std::string>() == "0");
        NIBBLER_VERIFY(json["gdn16"].is_boolean() && !json["gdn16"].get<bool>());
    }
    std::string warning;
    NIBBLER_VERIFY(ServerInstallation::readSettings(layout, &warning) == on);
    NIBBLER_COMPARE(warning, std::string());
    // Ultra mode off: the parts kept.
    on.ultra = false;
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, on));
    NIBBLER_COMPARE(keysOf(fileText(layout.settingsFile())),
                    (std::vector<std::string>{ "port", "ctx", "slots", "listen", "apiKey", "mine", "ultraAccept",
                                               "ultraAcceptSampled", "gdn16" }));
    NIBBLER_VERIFY(ServerInstallation::readSettings(layout) == on);

    // A file an older App wrote, migrated by a save of what was read from
    // it (as every save of the application's is): its "K,A" and its
    // "gdn16": true are the parts on, and go; its "0" stays, as text.
    NIBBLER_VERIFY(writeText(layout.settingsFile(),
                             R"({"ultra": true, "port": 9001, "gdn16": true, "ultraAccept": "4,0.2", )"
                             R"("ultraAcceptSampled": 0})"));
    ServerSettings read = ServerInstallation::readSettings(layout, &warning);
    NIBBLER_COMPARE(warning, std::string());
    NIBBLER_VERIFY(read.ultra);
    NIBBLER_VERIFY(read.ultraPart(UltraPart::GreedyAcceptance) && read.ultraPart(UltraPart::State16));
    NIBBLER_VERIFY(!read.ultraPart(UltraPart::SampledAcceptance));
    read.ctx = 65536;
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, read));
    {
        const std::string text = fileText(layout.settingsFile());
        NIBBLER_COMPARE(keysOf(text), (std::vector<std::string>{ "port", "ctx", "slots", "listen", "apiKey", "ultra",
                                                                 "ultraAcceptSampled" }));
        NIBBLER_VERIFY(text.find("\"ultraAcceptSampled\": \"0\"") != std::string::npos);
    }
    NIBBLER_VERIFY(ServerInstallation::readSettings(layout) == read);

    // Off again, its parts on: those keys go.
    read.ultra = false;
    read.ultraParts = kAllUltraPartsOn;
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, read));
    NIBBLER_COMPARE(keysOf(fileText(layout.settingsFile())),
                    (std::vector<std::string>{ "port", "ctx", "slots", "listen", "apiKey" }));
}

// A settings.json written by hand for the start scripts, with Ultra mode's
// keys in any mix that says what the settings say (and an older App's
// blockVerify, now a key like any other the App does not know), comes
// through a save of what was read from it as it was: every key where it
// was, with its value -- a false that says the default included -- and the
// other keys after them.
NIBBLER_TEST_CASE(aHandWrittenUltraFileSurvivesASave)
{
    TempDir dir("nibbler-installation");
    NIBBLER_VERIFY(dir.isValid());
    const ServerLayout layout(rootIn(dir));
    const std::string head = R"({"port": 9001, "ctx": 65536, "slots": 4, "listen": "127.0.0.1", "apiKey": "", )";
    const char* const bodies[] = {
        R"("ultra": true, "gdn16": false, "blockVerify": true, "mine": "kept"})",
        R"("ultra": false, "gdn16": false, "blockVerify": false})",
        R"("ultra": true, "ultraAccept": "0", "blockVerify": false})",
        R"("blockVerify": true, "mine": 1, "ultra": false, "ultraAcceptSampled": "0"})",
        R"("gdn16": false, "ultraAcceptSampled": "0", "ultra": true, "ultraAccept": "0"})",
    };
    for (const char* body : bodies) {
        NIBBLER_DATA_ROW(body);
        const std::string text = head + body;
        NIBBLER_VERIFY(writeText(layout.settingsFile(), text));
        std::string warning;
        const ServerSettings read = ServerInstallation::readSettings(layout, &warning);
        NIBBLER_COMPARE(warning, std::string());
        NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, read));
        const nlohmann::ordered_json before = nlohmann::ordered_json::parse(text);
        const nlohmann::ordered_json after = nlohmann::ordered_json::parse(fileText(layout.settingsFile()));
        NIBBLER_COMPARE(after.dump(), before.dump());
        NIBBLER_VERIFY(ServerInstallation::readSettings(layout) == read);
    }
}

// The copy corpus (the server's master of 2026-12-22, after Ultra mode): a
// whole number of MiB from 0 to 4096, as a number or as text that is one,
// left out, null, empty or 0 off, written only above 0. Anything else is
// read as off, and said. A file's key survives a write of the settings read
// from it, and goes once back at off.
NIBBLER_TEST_CASE(theCopyCorpusIsKeptAsTheFileSetsIt)
{
    TempDir dir("nibbler-installation");
    NIBBLER_VERIFY(dir.isValid());
    const ServerLayout layout(rootIn(dir));

    const ServerSettings defaults;
    NIBBLER_COMPARE(defaults.copyCorpusMib, 0);

    struct Case {
        const char* json;
        int copyCorpusMib;
        const char* warned;
    };
    const Case cases[] = {
        { "{}", 0, "" },
        { R"({"copyCorpusMib": null})", 0, "" },
        { R"({"copyCorpusMib": ""})", 0, "" },
        { R"({"copyCorpusMib": 0})", 0, "" },
        { R"({"copyCorpusMib": 64})", 64, "" },
        { R"({"copyCorpusMib": "64"})", 64, "" },
        { R"({"copyCorpusMib": 4096})", 4096, "" },
        { R"({"copyCorpusMib": 4097})", 0, "copyCorpusMib" },
        { R"({"copyCorpusMib": -1})", 0, "copyCorpusMib" },
        { R"({"copyCorpusMib": 1.5})", 0, "copyCorpusMib" },
        { R"({"copyCorpusMib": true})", 0, "copyCorpusMib" },
        { R"({"copyCorpusMib": 128, "sc5": false})", 128, "" },
    };
    for (const Case& c : cases) {
        NIBBLER_DATA_ROW(c.json);
        NIBBLER_VERIFY(writeText(layout.settingsFile(), c.json));
        std::string warning;
        const ServerSettings settings = ServerInstallation::readSettings(layout, &warning);
        NIBBLER_COMPARE(settings.copyCorpusMib, c.copyCorpusMib);
        NIBBLER_COMPARE(warning.empty(), std::string(c.warned).empty());
        if (*c.warned)
            NIBBLER_VERIFY(warning.find(c.warned) != std::string::npos);
        // Nothing else read from them.
        ServerSettings others = settings;
        others.copyCorpusMib = 0;
        NIBBLER_VERIFY(others == ServerSettings());
    }

    // Off: no key in a new file.
    std::error_code removed;
    std::filesystem::remove(Paths::toFsPath(layout.settingsFile()), removed);
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, ServerSettings()));
    NIBBLER_VERIFY(fileText(layout.settingsFile()).find("copyCorpusMib") == std::string::npos);

    // Set: written as the start scripts read it, after the others.
    ServerSettings set;
    set.copyCorpusMib = 64;
    NIBBLER_VERIFY(writeText(layout.settingsFile(), R"({"mine": 1, "port": 9000})"));
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, set));
    {
        const std::string text = fileText(layout.settingsFile());
        NIBBLER_COMPARE(keysOf(text), (std::vector<std::string>{ "port", "ctx", "slots", "listen", "apiKey", "mine",
                                                                 "copyCorpusMib" }));
        const nlohmann::json json = nlohmann::json::parse(text);
        NIBBLER_VERIFY(json["copyCorpusMib"].is_number_integer() && json["copyCorpusMib"].get<int>() == 64);
    }
    std::string warning;
    NIBBLER_VERIFY(ServerInstallation::readSettings(layout, &warning) == set);
    NIBBLER_COMPARE(warning, std::string());

    // A file the server's installer or the user wrote: its keys where they
    // were, through a write of what was read from it (as every save of the
    // application's is), with Ultra mode's beside them; an older App's sc5
    // goes.
    NIBBLER_VERIFY(writeText(layout.settingsFile(),
                             R"({"sc5": false, "port": 9001, "copyCorpusMib": 128, "ultra": true})"));
    ServerSettings read = ServerInstallation::readSettings(layout);
    read.ctx = 65536;
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, read));
    NIBBLER_COMPARE(keysOf(fileText(layout.settingsFile())),
                    (std::vector<std::string>{ "port", "ctx", "slots", "listen", "apiKey", "copyCorpusMib", "ultra" }));
    NIBBLER_VERIFY(ServerInstallation::readSettings(layout) == read);

    // Back at off: that key goes, the rest stay; a 0 in the file is off,
    // and goes the same way.
    read.copyCorpusMib = 0;
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, read));
    NIBBLER_COMPARE(keysOf(fileText(layout.settingsFile())),
                    (std::vector<std::string>{ "port", "ctx", "slots", "listen", "apiKey", "ultra" }));
    NIBBLER_VERIFY(writeText(layout.settingsFile(), R"({"copyCorpusMib": 0, "port": 9002})"));
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, ServerInstallation::readSettings(layout)));
    NIBBLER_COMPARE(keysOf(fileText(layout.settingsFile())),
                    (std::vector<std::string>{ "port", "ctx", "slots", "listen", "apiKey" }));
}

// snapshots: a whole number from 0 (none) to the settings' most is kept,
// 0 as a value; left out, null, empty or "auto" is the server's own
// choice, quietly; anything else is the server's own choice, and said. At
// the server's own choice the key goes from the file.
NIBBLER_TEST_CASE(theResumePointsAreANumberOrTheServersChoice)
{
    TempDir dir("nibbler-installation");
    NIBBLER_VERIFY(dir.isValid());
    const ServerLayout layout(rootIn(dir));

    struct Case {
        const char* value;
        std::optional<int> expected;
        bool warned;
    };
    const Case cases[] = {
        { nullptr, std::nullopt, false }, { "null", std::nullopt, false },  { "\"\"", std::nullopt, false },
        { "\"auto\"", std::nullopt, false }, { "\" AUTO \"", std::nullopt, false },
        { "0", 0, false },                { "8", 8, false },               { "64", 64, false },
        { "\"16\"", 16, false },          { "256", 256, false },           { "257", std::nullopt, true },
        { "-1", std::nullopt, true },     { "8.5", std::nullopt, true },   { "true", std::nullopt, true },
        { "\"many\"", std::nullopt, true }, { "[8]", std::nullopt, true },
    };
    for (const Case& c : cases) {
        const std::string json = c.value ? "{\"snapshots\": " + std::string(c.value) + "}" : std::string("{}");
        NIBBLER_DATA_ROW(json);
        NIBBLER_VERIFY(writeText(layout.settingsFile(), json));
        std::string warning;
        const ServerSettings settings = ServerInstallation::readSettings(layout, &warning);
        NIBBLER_VERIFY(settings.snapshots == c.expected);
        NIBBLER_COMPARE(warning.find("snapshots") != std::string::npos, c.warned);
        ServerSettings others = settings;
        others.snapshots.reset();
        NIBBLER_VERIFY(others == ServerSettings());
    }

    // Written: the number where set, nought too; at the server's own choice
    // the key goes, other keys kept.
    ServerSettings set;
    set.snapshots = 0;
    NIBBLER_VERIFY(writeText(layout.settingsFile(), "{\"snapshots\": \"auto\", \"mine\": 1}"));
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, set));
    NIBBLER_VERIFY(fileText(layout.settingsFile()).find("\"snapshots\": 0") != std::string::npos);
    NIBBLER_VERIFY(ServerInstallation::readSettings(layout).snapshots == std::optional<int>(0));
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, ServerSettings()));
    NIBBLER_COMPARE(keysOf(fileText(layout.settingsFile())),
                    (std::vector<std::string>{ "port", "ctx", "slots", "listen", "apiKey", "mine" }));
}

// promptChunk: 16384, or a smaller chunk the server takes, is kept; left
// out, null, 0 or 8192 is the server's own 8192, quietly; anything else is
// that too, and said. At the server's own, the key goes from the file.
NIBBLER_TEST_CASE(thePromptChunkIsAChunkTheServerTakes)
{
    TempDir dir("nibbler-installation");
    NIBBLER_VERIFY(dir.isValid());
    const ServerLayout layout(rootIn(dir));

    struct Case {
        const char* json;
        int expected;
        bool warned;
    };
    const Case cases[] = {
        { R"({})", 0, false },
        { R"({"promptChunk": null})", 0, false },
        { R"({"promptChunk": ""})", 0, false },
        { R"({"promptChunk": 0})", 0, false },
        { R"({"promptChunk": "0"})", 0, false },
        { R"({"promptChunk": 16384})", 16384, false },
        { R"({"promptChunk": 16384.0})", 16384, false },
        // As PowerShell's [int] reads text that is a number.
        { R"({"promptChunk": " 16384 "})", 16384, false },
        // The server's own, said: no key needed.
        { R"({"promptChunk": 8192})", 0, false },
        // Smaller chunks the server takes, which the settings for 64 GB
        // may set: kept.
        { R"({"promptChunk": 4096})", 4096, false },
        { R"({"promptChunk": "1024"})", 1024, false },
        { R"({"promptChunk": 64})", 64, false },
        // Values the server refuses: off, and said.
        { R"({"promptChunk": 32768})", 0, true },
        { R"({"promptChunk": 2048})", 0, true },
        { R"({"promptChunk": -1})", 0, true },
        { R"({"promptChunk": 16384.5})", 0, true },
        { R"({"promptChunk": "large"})", 0, true },
        { R"({"promptChunk": true})", 0, true },
        { R"({"promptChunk": [16384]})", 0, true },
    };
    for (const Case& c : cases) {
        NIBBLER_DATA_ROW(c.json);
        NIBBLER_VERIFY(writeText(layout.settingsFile(), c.json));
        std::string warning;
        const ServerSettings settings = ServerInstallation::readSettings(layout, &warning);
        NIBBLER_COMPARE(settings.promptChunk, c.expected);
        NIBBLER_COMPARE(warning.find("promptChunk") != std::string::npos, c.warned);
        // Nothing else is touched by it.
        ServerSettings others = settings;
        others.promptChunk = 0;
        NIBBLER_VERIFY(others == ServerSettings());
    }

    // Written back at the server's own, whatever the file had, the key
    // goes; a smaller chunk stays where it was; on, it is 16384 where it
    // was.
    NIBBLER_VERIFY(writeText(layout.settingsFile(), R"({"promptChunk": 8192, "mine": 1})"));
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, ServerInstallation::readSettings(layout)));
    NIBBLER_COMPARE(keysOf(fileText(layout.settingsFile())),
                    (std::vector<std::string>{ "port", "ctx", "slots", "listen", "apiKey", "mine" }));
    NIBBLER_VERIFY(writeText(layout.settingsFile(), R"({"promptChunk": 4096, "mine": 1})"));
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, ServerInstallation::readSettings(layout)));
    NIBBLER_COMPARE(keysOf(fileText(layout.settingsFile())),
                    (std::vector<std::string>{ "port", "ctx", "slots", "listen", "apiKey", "promptChunk",
                                               "mine" }));
    NIBBLER_VERIFY(fileText(layout.settingsFile()).find("\"promptChunk\": 4096") != std::string::npos);
    NIBBLER_VERIFY(writeText(layout.settingsFile(), R"({"mine": 1})"));
    ServerSettings on;
    on.promptChunk = 16384;
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, on));
    NIBBLER_COMPARE(keysOf(fileText(layout.settingsFile())),
                    (std::vector<std::string>{ "port", "ctx", "slots", "listen", "apiKey", "mine",
                                               "promptChunk" }));
    NIBBLER_COMPARE(ServerInstallation::readSettings(layout).promptChunk, 16384);
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, ServerSettings()));
    NIBBLER_VERIFY(fileText(layout.settingsFile()).find("promptChunk") == std::string::npos);
}

// promptK8Min: 0 is on, every prompt on the 8-bit path; left out, null
// or empty is off, the server's own 4096, quietly; any other value --
// 4096 itself among them -- is off as well, and said. Off, the key goes
// from the file.
NIBBLER_TEST_CASE(shortPromptsOnTheEightBitPathAreOnOnlyAt0)
{
    TempDir dir("nibbler-installation");
    NIBBLER_VERIFY(dir.isValid());
    const ServerLayout layout(rootIn(dir));

    struct Case {
        const char* json;
        bool on;
        bool warned;
    };
    const Case cases[] = {
        { R"({})", false, false },
        { R"({"promptK8Min": null})", false, false },
        { R"({"promptK8Min": ""})", false, false },
        { R"({"promptK8Min": 0})", true, false },
        { R"({"promptK8Min": 0.0})", true, false },
        // As PowerShell's [int] reads text that is a number.
        { R"({"promptK8Min": "0"})", true, false },
        { R"({"promptK8Min": " 0 "})", true, false },
        // Values the server takes but the settings do not offer, and
        // values it would not: off, and said.
        { R"({"promptK8Min": 4096})", false, true },
        { R"({"promptK8Min": 1024})", false, true },
        { R"({"promptK8Min": -1})", false, true },
        { R"({"promptK8Min": 0.5})", false, true },
        { R"({"promptK8Min": "all"})", false, true },
        { R"({"promptK8Min": true})", false, true },
        { R"({"promptK8Min": false})", false, true },
        { R"({"promptK8Min": [0]})", false, true },
    };
    for (const Case& c : cases) {
        NIBBLER_DATA_ROW(c.json);
        NIBBLER_VERIFY(writeText(layout.settingsFile(), c.json));
        std::string warning;
        const ServerSettings settings = ServerInstallation::readSettings(layout, &warning);
        NIBBLER_COMPARE(settings.promptK8Min.has_value(), c.on);
        NIBBLER_COMPARE(settings.promptK8Min.value_or(0), 0);
        NIBBLER_COMPARE(warning.find("promptK8Min is not 0") != std::string::npos, c.warned);
        // Nothing else is touched by it.
        ServerSettings others = settings;
        others.promptK8Min.reset();
        NIBBLER_VERIFY(others == ServerSettings());
    }

    // Written back off, whatever the file had, the key goes; on, it is 0
    // at the end.
    NIBBLER_VERIFY(writeText(layout.settingsFile(), R"({"promptK8Min": 4096, "mine": 1})"));
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, ServerInstallation::readSettings(layout)));
    NIBBLER_COMPARE(keysOf(fileText(layout.settingsFile())),
                    (std::vector<std::string>{ "port", "ctx", "slots", "listen", "apiKey", "mine" }));
    ServerSettings on;
    on.promptK8Min = 0;
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, on));
    NIBBLER_COMPARE(keysOf(fileText(layout.settingsFile())),
                    (std::vector<std::string>{ "port", "ctx", "slots", "listen", "apiKey", "mine",
                                               "promptK8Min" }));
    NIBBLER_VERIFY(fileText(layout.settingsFile()).find("\"promptK8Min\": 0") != std::string::npos);
    NIBBLER_VERIFY(ServerInstallation::readSettings(layout) == on);
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, ServerSettings()));
    NIBBLER_VERIFY(fileText(layout.settingsFile()).find("promptK8Min") == std::string::npos);
}

// kv8: true is on; left out, null or false is off, quietly; anything
// else -- the words, numbers -- is off, and said. Off, the key goes.
NIBBLER_TEST_CASE(theEightBitCacheIsOnOnlyAtTrue)
{
    TempDir dir("nibbler-installation");
    NIBBLER_VERIFY(dir.isValid());
    const ServerLayout layout(rootIn(dir));

    struct Case {
        const char* json;
        bool expected;
        bool warned;
    };
    const Case cases[] = {
        { R"({})", false, false },
        { R"({"kv8": null})", false, false },
        { R"({"kv8": false})", false, false },
        { R"({"kv8": true})", true, false },
        { R"({"kv8": "true"})", false, true },
        { R"({"kv8": "false"})", false, true },
        { R"({"kv8": ""})", false, true },
        { R"({"kv8": 1})", false, true },
        { R"({"kv8": 0})", false, true },
        { R"({"kv8": "on"})", false, true },
        { R"({"kv8": [true]})", false, true },
        { R"({"kv8": {}})", false, true },
    };
    for (const Case& c : cases) {
        NIBBLER_DATA_ROW(c.json);
        NIBBLER_VERIFY(writeText(layout.settingsFile(), c.json));
        std::string warning;
        const ServerSettings settings = ServerInstallation::readSettings(layout, &warning);
        NIBBLER_COMPARE(settings.kv8, c.expected);
        NIBBLER_COMPARE(warning.find("kv8") != std::string::npos, c.warned);
        // Nothing else is touched by it.
        ServerSettings others = settings;
        others.kv8 = false;
        NIBBLER_VERIFY(others == ServerSettings());
    }

    // Written back off, whatever the file had, the key goes; on, it is
    // true where it was.
    NIBBLER_VERIFY(writeText(layout.settingsFile(), R"({"kv8": "yes", "mine": 1})"));
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, ServerInstallation::readSettings(layout)));
    NIBBLER_COMPARE(keysOf(fileText(layout.settingsFile())),
                    (std::vector<std::string>{ "port", "ctx", "slots", "listen", "apiKey", "mine" }));
    ServerSettings on;
    on.kv8 = true;
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, on));
    NIBBLER_COMPARE(keysOf(fileText(layout.settingsFile())),
                    (std::vector<std::string>{ "port", "ctx", "slots", "listen", "apiKey", "mine",
                                               "kv8" }));
    NIBBLER_VERIFY(fileText(layout.settingsFile()).find("\"kv8\": true") != std::string::npos);
    NIBBLER_VERIFY(ServerInstallation::readSettings(layout).kv8);
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, ServerSettings()));
    NIBBLER_VERIFY(fileText(layout.settingsFile()).find("kv8") == std::string::npos);
}

// qsaKey16 and tablesGpu, as kv8: true is on; left out, null or false is
// off, quietly; anything else is off, and said. Off, the key goes.
NIBBLER_TEST_CASE(theSwitchesAreOnOnlyAtTrue)
{
    TempDir dir("nibbler-installation");
    NIBBLER_VERIFY(dir.isValid());
    const ServerLayout layout(rootIn(dir));

    struct Key {
        const char* name;
        bool ServerSettings::* flag;
    };
    const Key keys[] = {
        { "qsaKey16", &ServerSettings::qsaKey16 },
        { "tablesGpu", &ServerSettings::tablesGpu },
    };
    struct Case {
        const char* value;
        bool expected;
        bool warned;
    };
    const Case cases[] = {
        { nullptr, false, false }, { "null", false, false },    { "false", false, false },
        { "true", true, false },   { "\"true\"", false, true }, { "\"false\"", false, true },
        { "\"\"", false, true },   { "1", false, true },        { "0", false, true },
        { "\"on\"", false, true },  { "[true]", false, true },   { "{}", false, true },
    };
    for (const Key& key : keys) {
        for (const Case& c : cases) {
            const std::string json = c.value
                ? "{\"" + std::string(key.name) + "\": " + c.value + "}"
                : std::string("{}");
            NIBBLER_DATA_ROW(json);
            NIBBLER_VERIFY(writeText(layout.settingsFile(), json));
            std::string warning;
            const ServerSettings settings = ServerInstallation::readSettings(layout, &warning);
            NIBBLER_COMPARE(settings.*key.flag, c.expected);
            NIBBLER_COMPARE(warning.find(key.name) != std::string::npos, c.warned);
            // Nothing else is touched by it.
            ServerSettings others = settings;
            others.*key.flag = false;
            NIBBLER_VERIFY(others == ServerSettings());
        }

        // Written back off, whatever the file had, the key goes; on, it is
        // true at the end.
        NIBBLER_DATA_ROW(key.name);
        NIBBLER_VERIFY(writeText(layout.settingsFile(),
                                 "{\"" + std::string(key.name) + "\": \"yes\", \"mine\": 1}"));
        NIBBLER_VERIFY(
            ServerInstallation::writeSettings(layout, ServerInstallation::readSettings(layout)));
        NIBBLER_COMPARE(keysOf(fileText(layout.settingsFile())),
                        (std::vector<std::string>{ "port", "ctx", "slots", "listen", "apiKey",
                                                   "mine" }));
        ServerSettings on;
        on.*key.flag = true;
        NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, on));
        NIBBLER_COMPARE(keysOf(fileText(layout.settingsFile())),
                        (std::vector<std::string>{ "port", "ctx", "slots", "listen", "apiKey",
                                                   "mine", key.name }));
        NIBBLER_VERIFY(fileText(layout.settingsFile()).find("\"" + std::string(key.name) + "\": true")
                       != std::string::npos);
        NIBBLER_VERIFY(ServerInstallation::readSettings(layout).*key.flag);
        NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, ServerSettings()));
        NIBBLER_VERIFY(fileText(layout.settingsFile()).find(key.name) == std::string::npos);
    }

    // The 8-bit cache, short prompts on the 8-bit path, wide copy rounds,
    // the snapshots, the RAM cache and the index copy: written in this
    // order, after the rest.
    ServerSettings all;
    all.kv8 = true;
    all.promptK8Min = 0;
    all.copyWide = true;
    all.snapStride = true;
    all.hostCacheGib = 8;
    all.qsaKey16 = true;
    NIBBLER_VERIFY(writeText(layout.settingsFile(), "{}"));
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, all));
    NIBBLER_COMPARE(keysOf(fileText(layout.settingsFile())),
                    (std::vector<std::string>{ "port", "ctx", "slots", "listen", "apiKey", "kv8", "promptK8Min",
                                               "copyWide", "snapStride", "hostCacheGib", "qsaKey16" }));
    NIBBLER_VERIFY(ServerInstallation::readSettings(layout) == all);
}

// The keys of the options the App no longer has, as an older App wrote
// them: read without a word and without effect, for either generation of
// server, and kept as they are -- values, places -- through a save.
NIBBLER_TEST_CASE(theKeysOfRemovedOptionsAreKeptButNotRead)
{
    TempDir dir("nibbler-installation");
    NIBBLER_VERIFY(dir.isValid());
    const ServerLayout layout(rootIn(dir));
    const std::string text =
        R"({"port": 9001, "ctx": 196608, "slots": 8, "listen": "127.0.0.1", "apiKey": "", "promptR16": false, )"
        R"("promptHc2": true, "promptGdnc": "maybe", "promptK4x2": false, "promptA16": 1, )"
        R"("lateSystemAsUser": true, "buildInfo": "mine", "hc2Level": 2, "sel8": "v1", "blockVerify": true})";
    for (const bool newer : { false, true }) {
        NIBBLER_DATA_ROW(newer ? "newer" : "older");
        NIBBLER_VERIFY(writeText(layout.settingsFile(), text));
        std::string warning;
        const ServerSettings read = ServerInstallation::readSettings(layout, &warning, newer);
        NIBBLER_COMPARE(warning, std::string());
        ServerSettings expected = ServerSettings::defaultsFor(newer);
        expected.port = 9001;
        NIBBLER_VERIFY(read == expected);
        NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, read));
        NIBBLER_COMPARE(nlohmann::ordered_json::parse(fileText(layout.settingsFile())).dump(),
                        nlohmann::ordered_json::parse(text).dump());
    }
}

// w4, the dense W4 side file, on by default as servers have always used
// it: false is off; left out, null or true is on, quietly; anything else
// is on, and said. Off is written as false; on, the key goes.
NIBBLER_TEST_CASE(theSideFileIsOffOnlyAtFalse)
{
    TempDir dir("nibbler-installation");
    NIBBLER_VERIFY(dir.isValid());
    const ServerLayout layout(rootIn(dir));
    NIBBLER_VERIFY(ServerSettings().w4);

    struct Case {
        const char* value;
        bool expected;
        bool warned;
    };
    const Case cases[] = {
        { nullptr, true, false }, { "null", true, false },    { "false", false, false },
        { "true", true, false },  { "\"false\"", true, true }, { "0", true, true },
        { "\"off\"", true, true }, { "[false]", true, true },
    };
    for (const Case& c : cases) {
        const std::string json = c.value ? std::string("{\"w4\": ") + c.value + "}" : std::string("{}");
        NIBBLER_DATA_ROW(json);
        NIBBLER_VERIFY(writeText(layout.settingsFile(), json));
        std::string warning;
        const ServerSettings settings = ServerInstallation::readSettings(layout, &warning);
        NIBBLER_COMPARE(settings.w4, c.expected);
        NIBBLER_COMPARE(warning.find("w4 is not") != std::string::npos, c.warned);
        ServerSettings others = settings;
        others.w4 = true;
        NIBBLER_VERIFY(others == ServerSettings());
    }

    // Off: written as false, where the file had the key, and read back.
    NIBBLER_VERIFY(writeText(layout.settingsFile(), R"({"w4": true, "mine": 1})"));
    ServerSettings off = ServerInstallation::readSettings(layout);
    off.w4 = false;
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, off));
    NIBBLER_COMPARE(keysOf(fileText(layout.settingsFile())),
                    (std::vector<std::string>{ "port", "ctx", "slots", "listen", "apiKey", "w4", "mine" }));
    NIBBLER_VERIFY(fileText(layout.settingsFile()).find("\"w4\": false") != std::string::npos);
    std::string warning;
    NIBBLER_VERIFY(ServerInstallation::readSettings(layout, &warning) == off);
    NIBBLER_COMPARE(warning, std::string());
    // The W4 file's path is another key, kept as it is.
    off.w4File = "D:\\Models\\dense-nvfp4.safetensors";
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, off));
    NIBBLER_VERIFY(ServerInstallation::readSettings(layout) == off);

    // Back on, the key goes.
    ServerSettings on = off;
    on.w4 = true;
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, on));
    NIBBLER_VERIFY(fileText(layout.settingsFile()).find("\"w4\"") == std::string::npos);
    NIBBLER_VERIFY(ServerInstallation::readSettings(layout).w4);
}

// copyWide, a number of rows as the start script reads it: above 0 is on
// (64 too), 0, null, empty or left out is off, quietly; anything else --
// true or false, other text, below 0 -- is off, and said. On is written
// as 128; off, the key goes.
namespace {

// The four switches whose defaults are the server generation's, as one
// value to compare.
std::vector<bool> fourOf(const ServerSettings& s)
{
    return { s.kv8, s.copyWide, s.snapStride, s.qsaKey16 };
}

nlohmann::ordered_json jsonOf(const std::string& text)
{
    return nlohmann::ordered_json::parse(text, nullptr, false);
}

} // namespace

// Read for a server with the newer defaults: each of the four on where
// the file leaves it out, off at false (copyWide, snapStride: 0); with
// the tables in the share the wide rounds and the index copy off unless
// the file turns them on. Read for an older server, the same files: off
// where left out, as before.
NIBBLER_TEST_CASE(theNewerDefaultsAreOnUnlessTheFileSaysOff)
{
    TempDir dir("nibbler-installation");
    NIBBLER_VERIFY(dir.isValid());
    const ServerLayout layout(rootIn(dir));
    const std::vector<bool> allOn(4, true);
    const std::vector<bool> allOff(4, false);
    const char* const offFile = R"({"kv8": false, "copyWide": 0, "snapStride": 0, "qsaKey16": false})";

    struct Case {
        const char* json;
        std::vector<bool> newer;
        std::vector<bool> older;
    };
    const Case cases[] = {
        { "{}", allOn, allOff },
        { offFile, allOff, allOff },
        { R"({"kv8": true, "copyWide": 128})", allOn, { true, true, false, false } },
        { R"({"kv8": false, "snapStride": 0})", { false, true, false, true }, allOff },
        { R"({"tablesGpu": true})", { true, false, true, false }, allOff },
        { R"({"tablesGpu": true, "copyWide": 128, "qsaKey16": true})", allOn, { false, true, false, true } },
    };
    for (const Case& c : cases) {
        NIBBLER_DATA_ROW(c.json);
        NIBBLER_VERIFY(writeText(layout.settingsFile(), c.json));
        std::string warning;
        const ServerSettings newer = ServerInstallation::readSettings(layout, &warning, true);
        NIBBLER_VERIFY(newer.newDefaults);
        NIBBLER_COMPARE(fourOf(newer), c.newer);
        NIBBLER_COMPARE(warning, std::string());
        const ServerSettings older = ServerInstallation::readSettings(layout, &warning, false);
        NIBBLER_VERIFY(!older.newDefaults);
        NIBBLER_COMPARE(fourOf(older), c.older);
        NIBBLER_COMPARE(warning, std::string());
    }
    // Nothing in the file: the defaults of either.
    NIBBLER_VERIFY(writeText(layout.settingsFile(), "{}"));
    NIBBLER_VERIFY(ServerInstallation::readSettings(layout, nullptr, true) == ServerSettings::defaultsFor(true));
    NIBBLER_VERIFY(ServerInstallation::readSettings(layout, nullptr, false) == ServerSettings::defaultsFor(false));
    NIBBLER_VERIFY(ServerSettings::defaultsFor(false) == ServerSettings());
}

// Written for a server with the newer defaults: off as false (copyWide,
// snapStride: 0), on -- the default -- by the key's leaving; the tables'
// exception both ways. Read back for it, the same settings.
NIBBLER_TEST_CASE(theNewerDefaultsAreWrittenAsOffSwitches)
{
    TempDir dir("nibbler-installation");
    NIBBLER_VERIFY(dir.isValid());
    const ServerLayout layout(rootIn(dir));
    const char* const keys[] = { "kv8", "copyWide", "snapStride", "qsaKey16" };

    NIBBLER_VERIFY(writeText(layout.settingsFile(), R"({"mine": 1})"));
    ServerSettings off = ServerInstallation::readSettings(layout, nullptr, true);
    off.kv8 = off.copyWide = off.snapStride = off.qsaKey16 = false;
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, off));
    {
        const nlohmann::ordered_json file = jsonOf(fileText(layout.settingsFile()));
        for (const char* key : keys) {
            NIBBLER_DATA_ROW(std::string("off ") + key);
            NIBBLER_VERIFY(file.contains(key));
            if (!file.contains(key))
                continue;
            if (std::string(key) == "copyWide" || std::string(key) == "snapStride")
                NIBBLER_VERIFY(file[key] == 0);
            else
                NIBBLER_VERIFY(file[key] == false);
        }
        NIBBLER_VERIFY(file["mine"] == 1);
    }
    NIBBLER_VERIFY(ServerInstallation::readSettings(layout, nullptr, true) == off);

    // On again: the keys leave.
    ServerSettings on = off;
    on.kv8 = on.copyWide = on.snapStride = on.qsaKey16 = true;
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, on));
    {
        const std::vector<std::string> written = keysOf(fileText(layout.settingsFile()));
        for (const char* key : keys) {
            NIBBLER_DATA_ROW(std::string("on ") + key);
            NIBBLER_VERIFY(std::find(written.begin(), written.end(), key) == written.end());
        }
    }
    NIBBLER_VERIFY(ServerInstallation::readSettings(layout, nullptr, true) == on);

    // The tables in the share: the wide rounds and the index copy off is
    // their default then, so nothing is written for them; on is.
    ServerSettings tables = on;
    tables.setTablesGpu(true);
    NIBBLER_VERIFY(!tables.copyWide && !tables.qsaKey16);
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, tables));
    {
        const nlohmann::ordered_json file = jsonOf(fileText(layout.settingsFile()));
        NIBBLER_VERIFY(file["tablesGpu"] == true);
        NIBBLER_VERIFY(!file.contains("copyWide"));
        NIBBLER_VERIFY(!file.contains("qsaKey16"));
    }
    NIBBLER_VERIFY(ServerInstallation::readSettings(layout, nullptr, true) == tables);
    ServerSettings tablesOn = tables;
    tablesOn.copyWide = tablesOn.qsaKey16 = true;
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, tablesOn));
    {
        const nlohmann::ordered_json file = jsonOf(fileText(layout.settingsFile()));
        NIBBLER_VERIFY(file["copyWide"] == 128);
        NIBBLER_VERIFY(file["qsaKey16"] == true);
    }
    NIBBLER_VERIFY(ServerInstallation::readSettings(layout, nullptr, true) == tablesOn);
    // Out of the share again: on is the default once more.
    ServerSettings back = tablesOn;
    back.setTablesGpu(false);
    NIBBLER_VERIFY(back.copyWide && back.qsaKey16);
    ServerSettings backOff = tables;
    backOff.setTablesGpu(false);
    NIBBLER_VERIFY(backOff.copyWide && backOff.qsaKey16);
}

// Settings read for an older server and written back lose nothing the
// file says for a newer one: a key that says what the settings say stays
// as it is. Read for a newer one, its defaults leave the file, its offs
// stay. An older server's settings, written, still write on as true and
// nothing for off, as before.
NIBBLER_TEST_CASE(aFileOfOneGenerationRoundTripsThroughTheOther)
{
    TempDir dir("nibbler-installation");
    NIBBLER_VERIFY(dir.isValid());
    const ServerLayout layout(rootIn(dir));
    const std::string text = R"({"kv8": false, "copyWide": 0, "snapStride": 8192, "qsaKey16": true, "w4": true})";

    for (const bool newer : { false, true }) {
        NIBBLER_DATA_ROW(newer ? "newer" : "older");
        NIBBLER_VERIFY(writeText(layout.settingsFile(), text));
        const ServerSettings read = ServerInstallation::readSettings(layout, nullptr, newer);
        NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, read));
        const nlohmann::ordered_json file = jsonOf(fileText(layout.settingsFile()));
        NIBBLER_VERIFY(file["kv8"] == false);
        NIBBLER_VERIFY(file["copyWide"] == 0);
        NIBBLER_VERIFY(file["w4"] == true);
        if (newer) {
            NIBBLER_VERIFY(!file.contains("snapStride"));
            NIBBLER_VERIFY(!file.contains("qsaKey16"));
        } else {
            NIBBLER_VERIFY(file["snapStride"] == 8192);
            NIBBLER_VERIFY(file["qsaKey16"] == true);
        }
        // And read for either, the same as before.
        NIBBLER_VERIFY(ServerInstallation::readSettings(layout, nullptr, newer) == read);
    }

    // An older server's: on written as true, off as nothing.
    NIBBLER_VERIFY(writeText(layout.settingsFile(), "{}"));
    ServerSettings older = ServerInstallation::readSettings(layout, nullptr, false);
    older.kv8 = true;
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, older));
    {
        const nlohmann::ordered_json file = jsonOf(fileText(layout.settingsFile()));
        NIBBLER_VERIFY(file["kv8"] == true);
        NIBBLER_VERIFY(!file.contains("copyWide"));
    }
    older.kv8 = false;
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, older));
    NIBBLER_VERIFY(!jsonOf(fileText(layout.settingsFile())).contains("kv8"));
}

NIBBLER_TEST_CASE(wideCopyRoundsAreOnAtAPositiveNumber)
{
    TempDir dir("nibbler-installation");
    NIBBLER_VERIFY(dir.isValid());
    const ServerLayout layout(rootIn(dir));

    struct Case {
        const char* json;
        bool expected;
        bool warned;
    };
    const Case cases[] = {
        { R"({})", false, false },
        { R"({"copyWide": null})", false, false },
        { R"({"copyWide": 0})", false, false },
        { R"({"copyWide": ""})", false, false },
        { R"({"copyWide": "0"})", false, false },
        { R"({"copyWide": 128})", true, false },
        { R"({"copyWide": 64})", true, false },
        { R"({"copyWide": "128"})", true, false },
        { R"({"copyWide": -1})", false, true },
        { R"({"copyWide": true})", false, true },
        { R"({"copyWide": false})", false, true },
        { R"({"copyWide": "on"})", false, true },
        { R"({"copyWide": [128]})", false, true },
        { R"({"copyWide": {}})", false, true },
    };
    for (const Case& c : cases) {
        NIBBLER_DATA_ROW(c.json);
        NIBBLER_VERIFY(writeText(layout.settingsFile(), c.json));
        std::string warning;
        const ServerSettings settings = ServerInstallation::readSettings(layout, &warning);
        NIBBLER_COMPARE(settings.copyWide, c.expected);
        NIBBLER_COMPARE(warning.find("copyWide") != std::string::npos, c.warned);
        // Nothing else is touched by it.
        ServerSettings others = settings;
        others.copyWide = false;
        NIBBLER_VERIFY(others == ServerSettings());
    }

    // Written back off, whatever the file had, the key goes; on, 64 in the
    // file is written as the settings' 128, where it was.
    NIBBLER_VERIFY(writeText(layout.settingsFile(), R"({"copyWide": "yes", "mine": 1})"));
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, ServerInstallation::readSettings(layout)));
    NIBBLER_COMPARE(keysOf(fileText(layout.settingsFile())),
                    (std::vector<std::string>{ "port", "ctx", "slots", "listen", "apiKey", "mine" }));
    NIBBLER_VERIFY(writeText(layout.settingsFile(), R"({"copyWide": 64, "mine": 1})"));
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, ServerInstallation::readSettings(layout)));
    NIBBLER_COMPARE(keysOf(fileText(layout.settingsFile())),
                    (std::vector<std::string>{ "port", "ctx", "slots", "listen", "apiKey",
                                               "copyWide", "mine" }));
    NIBBLER_VERIFY(fileText(layout.settingsFile()).find("\"copyWide\": 128") != std::string::npos);
    NIBBLER_VERIFY(ServerInstallation::readSettings(layout).copyWide);
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, ServerSettings()));
    NIBBLER_VERIFY(fileText(layout.settingsFile()).find("copyWide") == std::string::npos);
}

// snapStride, a number of tokens as the start script reads it, as
// copyWide's rows: above 0 is on, 0, null, empty or left out is off,
// quietly; anything else -- true or false, other text, below 0 -- is off,
// and said. On is written as 8192; off, the key goes.
NIBBLER_TEST_CASE(snapshotsAlongLongReadsAreOnAtAPositiveNumber)
{
    TempDir dir("nibbler-installation");
    NIBBLER_VERIFY(dir.isValid());
    const ServerLayout layout(rootIn(dir));

    struct Case {
        const char* json;
        bool expected;
        bool warned;
    };
    const Case cases[] = {
        { R"({})", false, false },
        { R"({"snapStride": null})", false, false },
        { R"({"snapStride": 0})", false, false },
        { R"({"snapStride": ""})", false, false },
        { R"({"snapStride": "0"})", false, false },
        { R"({"snapStride": 8192})", true, false },
        { R"({"snapStride": 4096})", true, false },
        { R"({"snapStride": "16384"})", true, false },
        { R"({"snapStride": -1})", false, true },
        { R"({"snapStride": true})", false, true },
        { R"({"snapStride": false})", false, true },
        { R"({"snapStride": "on"})", false, true },
        { R"({"snapStride": [8192]})", false, true },
        { R"({"snapStride": {}})", false, true },
    };
    for (const Case& c : cases) {
        NIBBLER_DATA_ROW(c.json);
        NIBBLER_VERIFY(writeText(layout.settingsFile(), c.json));
        std::string warning;
        const ServerSettings settings = ServerInstallation::readSettings(layout, &warning);
        NIBBLER_COMPARE(settings.snapStride, c.expected);
        NIBBLER_COMPARE(warning.find("snapStride") != std::string::npos, c.warned);
        // Nothing else is touched by it.
        ServerSettings others = settings;
        others.snapStride = false;
        NIBBLER_VERIFY(others == ServerSettings());
    }

    // Written back off, whatever the file had, the key goes; on, 4096 in
    // the file is written as the settings' 8192, where it was.
    NIBBLER_VERIFY(writeText(layout.settingsFile(), R"({"snapStride": "yes", "mine": 1})"));
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, ServerInstallation::readSettings(layout)));
    NIBBLER_COMPARE(keysOf(fileText(layout.settingsFile())),
                    (std::vector<std::string>{ "port", "ctx", "slots", "listen", "apiKey", "mine" }));
    NIBBLER_VERIFY(writeText(layout.settingsFile(), R"({"snapStride": 4096, "mine": 1})"));
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, ServerInstallation::readSettings(layout)));
    NIBBLER_COMPARE(keysOf(fileText(layout.settingsFile())),
                    (std::vector<std::string>{ "port", "ctx", "slots", "listen", "apiKey",
                                               "snapStride", "mine" }));
    NIBBLER_VERIFY(fileText(layout.settingsFile()).find("\"snapStride\": 8192") != std::string::npos);
    NIBBLER_VERIFY(ServerInstallation::readSettings(layout).snapStride);
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, ServerSettings()));
    NIBBLER_VERIFY(fileText(layout.settingsFile()).find("snapStride") == std::string::npos);
}

// hostCacheGib, GiB of Windows RAM as the start script's [double] reads
// them: 0 or more is taken as it is (more than the settings page offers
// too, which the server takes), 0, null, empty or left out is off,
// quietly; anything else -- true or false, other text, below 0 -- is off,
// and said. A whole number is written as one; at 0, the key goes.
NIBBLER_TEST_CASE(theRamCacheIsANumberOfGib)
{
    TempDir dir("nibbler-installation");
    NIBBLER_VERIFY(dir.isValid());
    const ServerLayout layout(rootIn(dir));

    struct Case {
        const char* json;
        double expected;
        bool warned;
    };
    const Case cases[] = {
        { R"({})", 0, false },
        { R"({"hostCacheGib": null})", 0, false },
        { R"({"hostCacheGib": 0})", 0, false },
        { R"({"hostCacheGib": ""})", 0, false },
        { R"({"hostCacheGib": "0"})", 0, false },
        { R"({"hostCacheGib": 8})", 8, false },
        { R"({"hostCacheGib": 2.5})", 2.5, false },
        { R"({"hostCacheGib": "4"})", 4, false },
        { R"({"hostCacheGib": 48})", 48, false },
        { R"({"hostCacheGib": -1})", 0, true },
        { R"({"hostCacheGib": true})", 0, true },
        { R"({"hostCacheGib": false})", 0, true },
        { R"({"hostCacheGib": "lots"})", 0, true },
        { R"({"hostCacheGib": [8]})", 0, true },
        { R"({"hostCacheGib": {}})", 0, true },
    };
    for (const Case& c : cases) {
        NIBBLER_DATA_ROW(c.json);
        NIBBLER_VERIFY(writeText(layout.settingsFile(), c.json));
        std::string warning;
        const ServerSettings settings = ServerInstallation::readSettings(layout, &warning);
        NIBBLER_COMPARE(settings.hostCacheGib, c.expected);
        NIBBLER_COMPARE(warning.find("hostCacheGib") != std::string::npos, c.warned);
        // Nothing else is touched by it.
        ServerSettings others = settings;
        others.hostCacheGib = 0;
        NIBBLER_VERIFY(others == ServerSettings());
    }

    // Written back at 0, whatever the file had, the key goes; 8 where it
    // was, a whole number; a part of a GiB as it is.
    NIBBLER_VERIFY(writeText(layout.settingsFile(), R"({"hostCacheGib": "yes", "mine": 1})"));
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, ServerInstallation::readSettings(layout)));
    NIBBLER_COMPARE(keysOf(fileText(layout.settingsFile())),
                    (std::vector<std::string>{ "port", "ctx", "slots", "listen", "apiKey", "mine" }));
    NIBBLER_VERIFY(writeText(layout.settingsFile(), R"({"hostCacheGib": 8.0, "mine": 1})"));
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, ServerInstallation::readSettings(layout)));
    NIBBLER_COMPARE(keysOf(fileText(layout.settingsFile())),
                    (std::vector<std::string>{ "port", "ctx", "slots", "listen", "apiKey",
                                               "hostCacheGib", "mine" }));
    NIBBLER_VERIFY(fileText(layout.settingsFile()).find("\"hostCacheGib\": 8,") != std::string::npos);
    ServerSettings part;
    part.hostCacheGib = 0.5;
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, part));
    NIBBLER_VERIFY(fileText(layout.settingsFile()).find("\"hostCacheGib\": 0.5") != std::string::npos);
    NIBBLER_COMPARE(ServerInstallation::readSettings(layout).hostCacheGib, 0.5);
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, ServerSettings()));
    NIBBLER_VERIFY(fileText(layout.settingsFile()).find("hostCacheGib") == std::string::npos);
}

// promptSliceMs, ms as the start scripts' [double] and float() read
// them: 0 to the server's 60000 is taken, to the whole ms, whatever the
// settings' switch offers (600) -- a value set by hand stays; 0, null,
// empty or left out is off, quietly; anything else -- true or false, other
// text, below 0, above 60000 -- is off, and said. At 0, the key goes.
NIBBLER_TEST_CASE(thePromptSlicesAreANumberOfMs)
{
    TempDir dir("nibbler-installation");
    NIBBLER_VERIFY(dir.isValid());
    const ServerLayout layout(rootIn(dir));

    struct Case {
        const char* json;
        int expected;
        bool warned;
    };
    const Case cases[] = {
        { R"({})", 0, false },
        { R"({"promptSliceMs": null})", 0, false },
        { R"({"promptSliceMs": ""})", 0, false },
        { R"({"promptSliceMs": 0})", 0, false },
        { R"({"promptSliceMs": "0"})", 0, false },
        { R"({"promptSliceMs": 600})", 600, false },
        { R"({"promptSliceMs": 600.0})", 600, false },
        { R"({"promptSliceMs": " 150 "})", 150, false },
        { R"({"promptSliceMs": 250.4})", 250, false },
        { R"({"promptSliceMs": 60000})", 60000, false },
        { R"({"promptSliceMs": 60001})", 0, true },
        { R"({"promptSliceMs": -1})", 0, true },
        { R"({"promptSliceMs": true})", 0, true },
        { R"({"promptSliceMs": "on"})", 0, true },
        { R"({"promptSliceMs": [600]})", 0, true },
    };
    for (const Case& c : cases) {
        NIBBLER_DATA_ROW(c.json);
        NIBBLER_VERIFY(writeText(layout.settingsFile(), c.json));
        std::string warning;
        const ServerSettings settings = ServerInstallation::readSettings(layout, &warning);
        NIBBLER_COMPARE(settings.promptSliceMs, c.expected);
        NIBBLER_COMPARE(warning.find("promptSliceMs") != std::string::npos, c.warned);
        // Nothing else is touched by it.
        ServerSettings others = settings;
        others.promptSliceMs = 0;
        NIBBLER_VERIFY(others == ServerSettings());
    }

    // A value set by hand is written back as it is, where it was; off,
    // the key goes; on, from nothing, it comes last.
    NIBBLER_VERIFY(writeText(layout.settingsFile(), R"({"promptSliceMs": 300, "mine": 1})"));
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, ServerInstallation::readSettings(layout)));
    NIBBLER_COMPARE(keysOf(fileText(layout.settingsFile())),
                    (std::vector<std::string>{ "port", "ctx", "slots", "listen", "apiKey", "promptSliceMs",
                                               "mine" }));
    NIBBLER_VERIFY(fileText(layout.settingsFile()).find("\"promptSliceMs\": 300,") != std::string::npos);
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, ServerSettings()));
    NIBBLER_COMPARE(keysOf(fileText(layout.settingsFile())),
                    (std::vector<std::string>{ "port", "ctx", "slots", "listen", "apiKey", "mine" }));
    ServerSettings on;
    on.promptSliceMs = ServerLimits::kPromptSliceMs;
    on.qsaKey16 = true;
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, on));
    NIBBLER_COMPARE(keysOf(fileText(layout.settingsFile())),
                    (std::vector<std::string>{ "port", "ctx", "slots", "listen", "apiKey", "mine", "qsaKey16",
                                               "promptSliceMs" }));
    NIBBLER_VERIFY(fileText(layout.settingsFile()).find("\"promptSliceMs\": 600") != std::string::npos);
    NIBBLER_VERIFY(ServerInstallation::readSettings(layout) == on);
}

// agentSliceMs, the agents' slices: read as promptSliceMs is, 0 to the
// server's 60000 to the whole ms, a value set by hand kept; 0, null, empty
// or left out off, quietly; anything else off, and said. At 0, the key
// goes; set, it comes after promptSliceMs.
NIBBLER_TEST_CASE(theAgentSlicesAreANumberOfMs)
{
    TempDir dir("nibbler-installation");
    NIBBLER_VERIFY(dir.isValid());
    const ServerLayout layout(rootIn(dir));

    struct Case {
        const char* json;
        int expected;
        bool warned;
    };
    const Case cases[] = {
        { R"({})", 0, false },
        { R"({"agentSliceMs": null})", 0, false },
        { R"({"agentSliceMs": ""})", 0, false },
        { R"({"agentSliceMs": 0})", 0, false },
        { R"({"agentSliceMs": 600})", 600, false },
        { R"({"agentSliceMs": " 900 "})", 900, false },
        { R"({"agentSliceMs": 250.4})", 250, false },
        { R"({"agentSliceMs": 60000})", 60000, false },
        { R"({"agentSliceMs": 60001})", 0, true },
        { R"({"agentSliceMs": -1})", 0, true },
        { R"({"agentSliceMs": true})", 0, true },
        { R"({"agentSliceMs": "on"})", 0, true },
    };
    for (const Case& c : cases) {
        NIBBLER_DATA_ROW(c.json);
        NIBBLER_VERIFY(writeText(layout.settingsFile(), c.json));
        std::string warning;
        const ServerSettings settings = ServerInstallation::readSettings(layout, &warning);
        NIBBLER_COMPARE(settings.agentSliceMs, c.expected);
        NIBBLER_COMPARE(warning.find("agentSliceMs") != std::string::npos, c.warned);
        NIBBLER_COMPARE(warning.find("promptSliceMs") != std::string::npos, false);
        ServerSettings others = settings;
        others.agentSliceMs = 0;
        NIBBLER_VERIFY(others == ServerSettings());
    }
    // Both in one file, each its own.
    NIBBLER_VERIFY(writeText(layout.settingsFile(), R"({"promptSliceMs": 300, "agentSliceMs": "x"})"));
    std::string warning;
    const ServerSettings both = ServerInstallation::readSettings(layout, &warning);
    NIBBLER_COMPARE(both.promptSliceMs, 300);
    NIBBLER_COMPARE(both.agentSliceMs, 0);
    NIBBLER_VERIFY(warning.find("agentSliceMs") != std::string::npos);
    NIBBLER_VERIFY(warning.find("promptSliceMs") == std::string::npos);

    std::error_code removed;
    std::filesystem::remove(Paths::toFsPath(layout.settingsFile()), removed);
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, ServerSettings()));
    NIBBLER_VERIFY(fileText(layout.settingsFile()).find("agentSliceMs") == std::string::npos);
    ServerSettings on;
    on.agentSliceMs = 600;
    on.promptSliceMs = 300;
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, on));
    NIBBLER_COMPARE(keysOf(fileText(layout.settingsFile())),
                    (std::vector<std::string>{ "port", "ctx", "slots", "listen", "apiKey", "promptSliceMs",
                                               "agentSliceMs" }));
    NIBBLER_VERIFY(fileText(layout.settingsFile()).find("\"agentSliceMs\": 600") != std::string::npos);
    NIBBLER_VERIFY(ServerInstallation::readSettings(layout) == on);
    on.agentSliceMs = 0;
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, on));
    NIBBLER_VERIFY(fileText(layout.settingsFile()).find("agentSliceMs") == std::string::npos);
}

// Pictures from the local network and unknown tool calls as text: true or
// false, left out or null off, written only as true (after imageFetch and
// answerRoom). Anything else -- words included, which the start scripts
// do not take -- is off, and said.
NIBBLER_TEST_CASE(localPicturesAndUnknownCallsAsTextAreOnOnlyAtTrue)
{
    TempDir dir("nibbler-installation");
    NIBBLER_VERIFY(dir.isValid());
    const ServerLayout layout(rootIn(dir));
    for (const char* key : { "imageFetchPrivate", "unknownCallsAsText" }) {
        const bool fetch = std::string(key) == "imageFetchPrivate";
        const auto of = [&](const ServerSettings& s) { return fetch ? s.imageFetchPrivate : s.unknownCallsAsText; };
        struct Case {
            const char* value;
            bool on;
            bool warned;
        };
        const Case cases[] = {
            { nullptr, false, false }, { "null", false, false }, { "true", true, false },
            { "false", false, false }, { "\"true\"", false, true }, { "\"yes\"", false, true },
            { "1", false, true },
        };
        for (const Case& c : cases) {
            const std::string json =
                c.value ? std::string("{\"") + key + "\": " + c.value + "}" : std::string("{}");
            NIBBLER_DATA_ROW(json);
            NIBBLER_VERIFY(writeText(layout.settingsFile(), json));
            std::string warning;
            const ServerSettings settings = ServerInstallation::readSettings(layout, &warning);
            NIBBLER_COMPARE(of(settings), c.on);
            NIBBLER_COMPARE(warning.find(key) != std::string::npos, c.warned);
            ServerSettings others = settings;
            others.imageFetchPrivate = others.unknownCallsAsText = false;
            NIBBLER_VERIFY(others == ServerSettings());
        }
    }
    std::error_code removed;
    std::filesystem::remove(Paths::toFsPath(layout.settingsFile()), removed);
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, ServerSettings()));
    for (const char* key : { "imageFetchPrivate", "unknownCallsAsText" }) {
        NIBBLER_DATA_ROW(std::string("off, left out: ") + key);
        NIBBLER_VERIFY(fileText(layout.settingsFile()).find(key) == std::string::npos);
    }
    ServerSettings on;
    on.imageFetch = false;
    on.imageFetchPrivate = true;
    on.answerRoom = 300;
    on.unknownCallsAsText = true;
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, on));
    const std::string text = fileText(layout.settingsFile());
    NIBBLER_COMPARE(keysOf(text), (std::vector<std::string>{ "port", "ctx", "slots", "listen", "apiKey", "imageFetch",
                                                             "imageFetchPrivate", "answerRoom",
                                                             "unknownCallsAsText" }));
    const nlohmann::json json = nlohmann::json::parse(text);
    NIBBLER_VERIFY(json["imageFetchPrivate"].is_boolean() && json["imageFetchPrivate"].get<bool>());
    NIBBLER_VERIFY(json["unknownCallsAsText"].is_boolean() && json["unknownCallsAsText"].get<bool>());
    NIBBLER_VERIFY(ServerInstallation::readSettings(layout) == on);
}

// kvOnDemand: true or false, left out or null off, written only as true.
// kvDiskDir: text, trimmed, empty or blank off, as the start scripts take
// it; anything else off, and said. kvDiskGib: a number of GiB as the
// scripts' [double] takes it, 0 or left out the server's own 8, more than
// the settings offer kept; anything else the server's own, said. The
// size's key is kept while the folder is off, as the start scripts pass it
// only with the folder.
NIBBLER_TEST_CASE(theConversationsKeptOnDiskAndTheCacheOnDemandAreReadAsTheStartScriptsTakeThem)
{
    TempDir dir("nibbler-installation");
    NIBBLER_VERIFY(dir.isValid());
    const ServerLayout layout(rootIn(dir));
    const ServerSettings defaults;
    NIBBLER_VERIFY(!defaults.kvOnDemand);
    NIBBLER_VERIFY(defaults.kvDiskDir.empty());
    NIBBLER_COMPARE(defaults.kvDiskGib, 0.0);

    struct Case {
        const char* json;
        bool onDemand;
        const char* folder;
        double gib;
        const char* warned;
    };
    const Case cases[] = {
        { R"({})", false, "", 0, "" },
        { R"({"kvOnDemand": null, "kvDiskDir": null, "kvDiskGib": null})", false, "", 0, "" },
        { R"({"kvOnDemand": true})", true, "", 0, "" },
        { R"({"kvOnDemand": false})", false, "", 0, "" },
        { R"({"kvOnDemand": "true"})", false, "", 0, "kvOnDemand" },
        { R"({"kvOnDemand": 1})", false, "", 0, "kvOnDemand" },
        { R"({"kvDiskDir": "D:\\Kept\\kv"})", false, "D:\\Kept\\kv", 0, "" },
        { R"({"kvDiskDir": "  /data/kv  "})", false, "/data/kv", 0, "" },
        { R"({"kvDiskDir": "   "})", false, "", 0, "" },
        { R"({"kvDiskDir": ""})", false, "", 0, "" },
        { R"({"kvDiskDir": true})", false, "", 0, "kvDiskDir" },
        { R"({"kvDiskDir": 8})", false, "", 0, "kvDiskDir" },
        { R"({"kvDiskDir": "/kv", "kvDiskGib": 16})", false, "/kv", 16, "" },
        { R"({"kvDiskDir": "/kv", "kvDiskGib": "2.5"})", false, "/kv", 2.5, "" },
        { R"({"kvDiskDir": "/kv", "kvDiskGib": 0})", false, "/kv", 0, "" },
        { R"({"kvDiskDir": "/kv", "kvDiskGib": 4096})", false, "/kv", 4096, "" },
        { R"({"kvDiskGib": 16})", false, "", 16, "" },
        { R"({"kvDiskDir": "/kv", "kvDiskGib": -1})", false, "/kv", 0, "kvDiskGib" },
        { R"({"kvDiskDir": "/kv", "kvDiskGib": "lots"})", false, "/kv", 0, "kvDiskGib" },
        { R"({"kvDiskDir": "/kv", "kvDiskGib": true})", false, "/kv", 0, "kvDiskGib" },
    };
    for (const Case& c : cases) {
        NIBBLER_DATA_ROW(c.json);
        NIBBLER_VERIFY(writeText(layout.settingsFile(), c.json));
        std::string warning;
        const ServerSettings settings = ServerInstallation::readSettings(layout, &warning);
        NIBBLER_COMPARE(settings.kvOnDemand, c.onDemand);
        NIBBLER_COMPARE(settings.kvDiskDir, std::string(c.folder));
        NIBBLER_COMPARE(settings.kvDiskGib, c.gib);
        if (*c.warned)
            NIBBLER_VERIFY(warning.find(c.warned) != std::string::npos);
        else
            NIBBLER_COMPARE(warning, std::string());
        // Nothing else is touched by them.
        ServerSettings others = settings;
        others.kvOnDemand = false;
        others.kvDiskDir.clear();
        others.kvDiskGib = 0;
        NIBBLER_VERIFY(others == ServerSettings());
    }

    // Off, the keys go; on, after the file's other keys, the size a whole
    // number where it is one; the size kept with the folder off.
    std::error_code removed;
    std::filesystem::remove(Paths::toFsPath(layout.settingsFile()), removed);
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, ServerSettings()));
    for (const char* key : { "kvOnDemand", "kvDiskDir", "kvDiskGib" }) {
        NIBBLER_DATA_ROW(std::string("off, left out: ") + key);
        NIBBLER_VERIFY(fileText(layout.settingsFile()).find(key) == std::string::npos);
    }
    ServerSettings on;
    on.kvOnDemand = true;
    on.kvDiskDir = "/data/nibbler/kv-disk";
    on.kvDiskGib = 8;
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, on));
    const std::string text = fileText(layout.settingsFile());
    NIBBLER_COMPARE(keysOf(text), (std::vector<std::string>{ "port", "ctx", "slots", "listen", "apiKey", "kvOnDemand",
                                                             "kvDiskDir", "kvDiskGib" }));
    NIBBLER_VERIFY(text.find("\"kvDiskGib\": 8\n") != std::string::npos
                   || text.find("\"kvDiskGib\": 8\r\n") != std::string::npos);
    NIBBLER_VERIFY(ServerInstallation::readSettings(layout) == on);
    ServerSettings sizeKept = on;
    sizeKept.kvOnDemand = false;
    sizeKept.kvDiskDir.clear();
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, sizeKept));
    NIBBLER_COMPARE(keysOf(fileText(layout.settingsFile())),
                    (std::vector<std::string>{ "port", "ctx", "slots", "listen", "apiKey", "kvDiskGib" }));
    NIBBLER_VERIFY(ServerInstallation::readSettings(layout) == sizeKept);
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
    settings.answerRoom = 300;
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, settings));

    const std::string text = fileText(layout.settingsFile());
    // "images": true is the default, so it goes, and so does imageFetch,
    // on again; the rest where it was.
    NIBBLER_COMPARE(keysOf(text),
                    (std::vector<std::string>{ "port", "ctx", "slots", "listen", "apiKey",
                                               "thinkingLoop", "mine", "alias", "later",
                                               "answerRoom" }));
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
                             R"({"images": "false", )"
                             R"("imageCacheMib": "128", "answerRoom": null, "alias": "  spaced  ", )"
                             R"("promptK8": "ON", "allowedHosts": "one", "imageFetch": "false"})"));
    std::string warning;
    const ServerSettings settings = ServerInstallation::readSettings(layout, &warning);
    NIBBLER_COMPARE(warning, std::string());
    NIBBLER_VERIFY(!settings.images);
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
