#define NIBBLER_TEST_SUITE "TestServerCommand"
#include "NibblerTest.h"
#include "TempDir.h"

#include "core/utils/Paths.h"
#include "core/utils/WideString.h"
#include "server/ServerCommand.h"

#include <windows.h>

#include <algorithm>
#include <filesystem>
#include <string>
#include <vector>

// What the installed server takes, read from its --help, and the command
// line the application makes of its settings for it: every option where
// it is set and the server takes it, none where it is at the server's
// default, none the server does not know -- a server ends at an option it
// does not know.

using namespace nibbler;
using nibbler::test::TempDir;

namespace {

// The 0.2.1 server's usage, as it prints it.
const char* const kHelp021 =
    "nibbler 0.2.1: the Nibbler server\n"
    "  --fake                 serve with the fake engine (no GPU)\n"
    "  --host ADDR            listen address (127.0.0.1; 0.0.0.0 for the LAN)\n"
    "  --port N               port (8086)\n"
    "  --alias NAME           model id (qwen4-35b-a3b-nibbler)\n"
    "  --models DIR           models folder: DIR\\qwen4-nvfp4, DIR\\dflash2, DIR\\w4\\dense-nvfp4.safetensors\n"
    "                         (default: the program's ..\\models if it exists)\n"
    "  --model-dir DIR        checkpoint folder (overrides the one in --models)\n"
    "  --drafter-dir DIR      DFlash 2 drafter folder (overrides the one in --models)\n"
    "  --w4-file FILE         dense_w4 side file (overrides the one in --models)\n"
    "  --api-key KEY          require this key on every route but /health\n"
    "  --ctx N                context (524288)\n"
    "  --slots N              requests at once (8)\n"
    "  --kv-gib G             memory for the conversation cache in GiB (0: auto)\n"
    "  --build-info TEXT      /props build_info\n"
    "  --late-system-as-user  system messages after the first become user turns\n"
    "  --answer-room N        tokens of a thinking request's cap kept for the answer (-1, 0 off)\n"
    "  --thinking-loop N      this many equal tokens in a row end the thinking (256; 0 off)\n"
    "  --allowed-host NAME    without a key: a Host name to answer besides IPs and localhost\n"
    "  --trusted-origin URL   without a key: a web page origin allowed to POST (\"*\" any)\n"
    "  --no-vision            no images and video: no tower in memory\n"
    "  --image-max-pixels N   larger pictures are resized down to this many pixels (4194304 = 2048 x 2048,\n"
    "                         also the most: the tower's workspace is sized for it)\n"
    "  --image-cache-mib N    the embedding cache of tower rows (512; 4 KiB per row)\n"
    "  --fake-speed T         fake: tokens written per second per request (150)\n";

// The server after 0.2.1: the same, and pictures from links can be turned
// off.
const std::string kHelpNext = std::string(kHelp021)
    + "  --no-image-fetch       do not fetch pictures from http(s) links in image parts\n";

// A server from before pictures: none of their options.
const char* const kHelpOld =
    "nibbler 0.1.4: the Nibbler server\r\n"
    "  --host ADDR            listen address\r\n"
    "  --port N               port (8086)\r\n"
    "  --alias NAME           model id\r\n"
    "  --models DIR           models folder\r\n"
    "  --w4-file FILE         dense_w4 side file\r\n"
    "  --api-key KEY          require this key\r\n"
    "  --ctx N                context\r\n"
    "  --slots N              requests at once\r\n"
    "  --kv-gib G             conversation cache\r\n"
    "  --thinking-loop N      equal tokens that end the thinking\r\n";

// A server that takes every option there is.
ServerOptions everything()
{
    return ServerOptions::parseHelp(kHelpNext);
}

// The server installed now.
ServerOptions installed021()
{
    return ServerOptions::parseHelp(kHelp021);
}

ServerOptions old()
{
    return ServerOptions::parseHelp(kHelpOld);
}

bool has(const std::vector<std::string>& list, const std::string& item)
{
    return std::find(list.begin(), list.end(), item) != list.end();
}

// The value after `option` in `args`, or "(none)".
std::string valueOf(const std::vector<std::string>& args, const std::string& option)
{
    const auto it = std::find(args.begin(), args.end(), option);
    if (it == args.end() || it + 1 == args.end())
        return "(none)";
    return *(it + 1);
}

int countOf(const std::vector<std::string>& args, const std::string& option)
{
    return static_cast<int>(std::count(args.begin(), args.end(), option));
}

void setVariable(const char* name, const char* value)
{
    SetEnvironmentVariableW(toWide(name).c_str(), value ? toWide(value).c_str() : nullptr);
}

} // namespace

NIBBLER_TEST_CASE(theHelpOfA021ServerListsEveryOption)
{
    const ServerOptions options = installed021();
    NIBBLER_VERIFY(options.known);
    for (const char* flag :
         { "--alias", "--allowed-host", "--answer-room", "--api-key", "--build-info", "--ctx",
           "--host", "--image-cache-mib", "--image-max-pixels", "--kv-gib", "--late-system-as-user",
           "--models", "--no-vision", "--port", "--slots", "--thinking-loop", "--trusted-origin",
           "--w4-file", "--fake", "--fake-speed", "--model-dir", "--drafter-dir" }) {
        NIBBLER_DATA_ROW(flag);
        NIBBLER_VERIFY(options.supports(flag));
    }
    // Sorted, each once; the lines that go on from the one before are no
    // options, nor is the first.
    NIBBLER_VERIFY(std::is_sorted(options.flags.begin(), options.flags.end()));
    NIBBLER_COMPARE(options.flags.size(), size_t(22));
    NIBBLER_VERIFY(!options.supports("--help"));
    NIBBLER_VERIFY(!options.supports("--resume"));
    // Pictures from links came after it.
    NIBBLER_VERIFY(!options.supports("--no-image-fetch"));
}

NIBBLER_TEST_CASE(aNewerServerTakesPicturesFromLinksOff)
{
    const ServerOptions options = everything();
    NIBBLER_VERIFY(options.supports("--no-image-fetch"));
    NIBBLER_COMPARE(options.flags.size(), size_t(23));
    NIBBLER_VERIFY(!old().supports("--no-image-fetch"));
}

NIBBLER_TEST_CASE(anOldServerTakesNoPictureOptions)
{
    const ServerOptions options = old();
    NIBBLER_VERIFY(options.known);
    NIBBLER_VERIFY(options.supports("--port"));
    NIBBLER_VERIFY(options.supports("--thinking-loop"));
    for (const char* flag : { "--no-vision", "--image-max-pixels", "--image-cache-mib",
                              "--no-image-fetch", "--answer-room", "--trusted-origin",
                              "--build-info" }) {
        NIBBLER_DATA_ROW(flag);
        NIBBLER_VERIFY(!options.supports(flag));
    }
}

NIBBLER_TEST_CASE(textThatListsNothingIsNoList)
{
    NIBBLER_VERIFY(!ServerOptions::parseHelp("").known);
    NIBBLER_VERIFY(!ServerOptions::parseHelp("error: something went wrong\n-- not an option\n--9\n").known);
    // Unknown, only what every server has taken is passed.
    const ServerOptions unknown;
    for (const std::string& flag : ServerOptions::baseFlags())
        NIBBLER_VERIFY(unknown.supports(flag));
    NIBBLER_VERIFY(!unknown.supports("--alias"));
    NIBBLER_VERIFY(!unknown.supports("--no-vision"));
}

NIBBLER_TEST_CASE(theListIsKeptAsOneLine)
{
    const ServerOptions options = everything();
    const std::string text = options.toText();
    NIBBLER_VERIFY(text.find("--no-vision") != std::string::npos);
    NIBBLER_VERIFY(text.find('\n') == std::string::npos);
    NIBBLER_COMPARE(ServerOptions::fromText(text), options);
    // An unknown list is no line at all, and no line is an unknown list.
    NIBBLER_COMPARE(ServerOptions().toText(), std::string());
    NIBBLER_VERIFY(!ServerOptions::fromText("").known);
}

NIBBLER_TEST_CASE(theDefaultsPassOnlyTheInstallersOptions)
{
    const ServerLayout layout("C:/Nibbler Server");
    const ServerSettings defaults;
    const std::vector<std::string> args = ServerCommand::arguments(layout, defaults, everything());
    const std::vector<std::string> expected = { "--port", "8085",      "--ctx",  "196608",
                                                "--slots", "8",        "--host", "127.0.0.1",
                                                "--models", "C:\\Nibbler Server\\models" };
    NIBBLER_COMPARE(args.size(), expected.size());
    NIBBLER_VERIFY(args == expected);
    NIBBLER_VERIFY(ServerCommand::leftOut(defaults, old()).empty());
    NIBBLER_COMPARE(ServerCommand::promptK8Value(defaults), std::string());
}

NIBBLER_TEST_CASE(everyOptionIsPassedWhereItIsSet)
{
    TempDir dir("nibbler-command");
    const ServerLayout layout(dir.path());
    const std::string w4 = dir.path() + "/w4 own/dense-nvfp4.safetensors";
    std::filesystem::create_directories(Paths::toFsPath(dir.path() + "/w4 own"));
    {
        std::FILE* file = Paths::openFile(w4, "wb");
        NIBBLER_VERIFY(file != nullptr);
        std::fclose(file);
    }

    ServerSettings s;
    s.port = 9000;
    s.ctx = 65536;
    s.slots = 4;
    s.listen = "0.0.0.0";
    s.apiKey = "secret key";
    s.kvGib = 2.5;
    s.w4File = w4;
    s.alias = "my-model";
    s.imageMaxPixels = 1048576;
    s.imageCacheMib = 256;
    s.imageFetch = false;
    s.thinkingLoop = 0;
    s.answerRoom = 0;
    s.lateSystemAsUser = true;
    s.allowedHosts = { "nibbler.local", "*" };
    s.trustedOrigins = { "https://example.com" };
    s.buildInfo = "my build";
    s.promptK8 = "off";

    const std::vector<std::string> args = ServerCommand::arguments(layout, s, everything());
    NIBBLER_COMPARE(valueOf(args, "--port"), std::string("9000"));
    NIBBLER_COMPARE(valueOf(args, "--ctx"), std::string("65536"));
    NIBBLER_COMPARE(valueOf(args, "--slots"), std::string("4"));
    NIBBLER_COMPARE(valueOf(args, "--host"), std::string("0.0.0.0"));
    NIBBLER_COMPARE(valueOf(args, "--api-key"), std::string("secret key"));
    NIBBLER_COMPARE(valueOf(args, "--kv-gib"), std::string("2.5"));
    NIBBLER_COMPARE(valueOf(args, "--w4-file"), Paths::toNative(w4));
    NIBBLER_COMPARE(valueOf(args, "--alias"), std::string("my-model"));
    NIBBLER_COMPARE(valueOf(args, "--image-max-pixels"), std::string("1048576"));
    NIBBLER_COMPARE(valueOf(args, "--image-cache-mib"), std::string("256"));
    // Nought is a value: it turns these off.
    NIBBLER_COMPARE(valueOf(args, "--thinking-loop"), std::string("0"));
    NIBBLER_COMPARE(valueOf(args, "--answer-room"), std::string("0"));
    NIBBLER_VERIFY(has(args, "--late-system-as-user"));
    NIBBLER_VERIFY(!has(args, "--no-vision"));
    NIBBLER_VERIFY(has(args, "--no-image-fetch"));
    // Once for each host and origin.
    NIBBLER_COMPARE(countOf(args, "--allowed-host"), 2);
    NIBBLER_VERIFY(has(args, "nibbler.local"));
    NIBBLER_VERIFY(has(args, "*"));
    NIBBLER_COMPARE(valueOf(args, "--trusted-origin"), std::string("https://example.com"));
    NIBBLER_COMPARE(valueOf(args, "--build-info"), std::string("my build"));
    // The prompt path is the environment's, not an option.
    NIBBLER_COMPARE(ServerCommand::promptK8Value(s), std::string("0"));
    s.promptK8 = "on";
    NIBBLER_COMPARE(ServerCommand::promptK8Value(s), std::string("1"));

    // The key hidden for the log.
    const std::vector<std::string> logged = ServerCommand::arguments(layout, s, everything(), true);
    NIBBLER_COMPARE(valueOf(logged, "--api-key"), std::string("(hidden)"));

    // The line: the program and the paths quoted, an argument with a space
    // quoted, the rest bare.
    const std::string line = ServerCommand::commandLine(layout, s, everything());
    NIBBLER_VERIFY(line.rfind("\"" + Paths::toNative(layout.exe()) + "\" --port 9000 ", 0) == 0);
    NIBBLER_VERIFY(line.find("--api-key \"secret key\"") != std::string::npos);
    NIBBLER_VERIFY(line.find("--w4-file \"" + Paths::toNative(w4) + "\"") != std::string::npos);
    NIBBLER_VERIFY(line.find("--build-info \"my build\"") != std::string::npos);
    NIBBLER_VERIFY(line.find("--alias my-model") != std::string::npos);
    NIBBLER_VERIFY(line.find("--allowed-host \"*\"") == std::string::npos);
    NIBBLER_VERIFY(line.find("--allowed-host *") != std::string::npos);
}

NIBBLER_TEST_CASE(picturesOffPassNoVisionAndNoPictureOptions)
{
    ServerSettings s;
    s.images = false;
    s.imageFetch = false;
    s.imageMaxPixels = 1048576;
    s.imageCacheMib = 256;
    const std::vector<std::string> args = ServerCommand::arguments(ServerLayout("C:/N"), s, everything());
    NIBBLER_VERIFY(has(args, "--no-vision"));
    NIBBLER_VERIFY(!has(args, "--image-max-pixels"));
    NIBBLER_VERIFY(!has(args, "--image-cache-mib"));
    NIBBLER_VERIFY(!has(args, "--no-image-fetch"));
}

NIBBLER_TEST_CASE(picturesFromLinksOffPassNoImageFetchWhereTheServerTakesIt)
{
    ServerSettings s;
    // On, the default: nothing passed.
    NIBBLER_VERIFY(!has(ServerCommand::arguments(ServerLayout("C:/N"), s, everything()),
                        "--no-image-fetch"));
    s.imageFetch = false;
    NIBBLER_VERIFY(has(ServerCommand::arguments(ServerLayout("C:/N"), s, everything()),
                       "--no-image-fetch"));
    // The 0.2.1 server installed now does not take it, and would end at it.
    const std::vector<std::string> args =
        ServerCommand::arguments(ServerLayout("C:/N"), s, installed021());
    NIBBLER_VERIFY(!has(args, "--no-image-fetch"));
    NIBBLER_VERIFY(has(args, "--port"));
    const std::vector<std::string> left = ServerCommand::leftOut(s, installed021());
    NIBBLER_COMPARE(left, (std::vector<std::string> { "--no-image-fetch" }));
    NIBBLER_VERIFY(!has(ServerCommand::arguments(ServerLayout("C:/N"), s, ServerOptions()),
                        "--no-image-fetch"));
}

NIBBLER_TEST_CASE(whatTheServerDoesNotTakeIsLeftOut)
{
    ServerSettings s;
    s.images = false;
    s.answerRoom = 100;
    s.buildInfo = "x";
    s.alias = "kept";
    s.thinkingLoop = 12;
    const std::vector<std::string> args = ServerCommand::arguments(ServerLayout("C:/N"), s, old());
    NIBBLER_VERIFY(!has(args, "--no-vision"));
    NIBBLER_VERIFY(!has(args, "--answer-room"));
    NIBBLER_VERIFY(!has(args, "--build-info"));
    // What it does take is there.
    NIBBLER_COMPARE(valueOf(args, "--alias"), std::string("kept"));
    NIBBLER_COMPARE(valueOf(args, "--thinking-loop"), std::string("12"));

    // And said: the settings it could not be given.
    const std::vector<std::string> left = ServerCommand::leftOut(s, old());
    NIBBLER_VERIFY(has(left, "--no-vision"));
    NIBBLER_VERIFY(has(left, "--answer-room"));
    NIBBLER_VERIFY(has(left, "--build-info"));
    NIBBLER_VERIFY(!has(left, "--alias"));
    NIBBLER_COMPARE(left.size(), size_t(3));

    // A list not read yet passes none of them: only what every server has
    // taken.
    const std::vector<std::string> unknown = ServerCommand::arguments(ServerLayout("C:/N"), s, ServerOptions());
    NIBBLER_VERIFY(!has(unknown, "--alias"));
    NIBBLER_VERIFY(!has(unknown, "--thinking-loop"));
    NIBBLER_VERIFY(has(unknown, "--port"));
    NIBBLER_VERIFY(has(unknown, "--models"));
}

NIBBLER_TEST_CASE(aMissingW4FileIsNotPassed)
{
    ServerSettings s;
    s.w4File = "C:/does/not/exist/dense-nvfp4.safetensors";
    const std::vector<std::string> args = ServerCommand::arguments(ServerLayout("C:/N"), s, everything());
    NIBBLER_VERIFY(!has(args, "--w4-file"));
}

NIBBLER_TEST_CASE(numbersAreWrittenAsTheServerReadsThem)
{
    NIBBLER_COMPARE(ServerCommand::numberText(2.5), std::string("2.5"));
    NIBBLER_COMPARE(ServerCommand::numberText(16), std::string("16"));
    NIBBLER_COMPARE(ServerCommand::numberText(0.75), std::string("0.75"));
}

NIBBLER_TEST_CASE(theServerIsAskedWhatItTakes)
{
    // The fake answers --help as the real server does; it is never the
    // real one here.
    TempDir dir("nibbler-command");
    const std::string exe = dir.path() + "/bin/nibbler.exe";
    std::filesystem::create_directories(Paths::toFsPath(dir.path() + "/bin"));
    std::error_code error;
    std::filesystem::copy_file(Paths::toFsPath(FAKE_NIBBLER_EXE), Paths::toFsPath(exe), error);
    NIBBLER_VERIFY(!error);

    std::string why;
    const ServerOptions now = ServerOptions::probe(exe, &why);
    NIBBLER_COMPARE(why, std::string());
    NIBBLER_VERIFY(now.known);
    NIBBLER_VERIFY(now.supports("--no-vision"));
    NIBBLER_VERIFY(now.supports("--image-cache-mib"));
    NIBBLER_VERIFY(now.supports("--no-image-fetch"));
    NIBBLER_VERIFY(now.supports("--alias"));

    setVariable("FAKE_NIBBLER_HELP", "old");
    const ServerOptions before = ServerOptions::probe(exe, &why);
    setVariable("FAKE_NIBBLER_HELP", nullptr);
    NIBBLER_VERIFY(before.known);
    NIBBLER_VERIFY(!before.supports("--no-vision"));
    NIBBLER_VERIFY(!before.supports("--image-max-pixels"));
    NIBBLER_VERIFY(!before.supports("--no-image-fetch"));
    NIBBLER_VERIFY(before.supports("--alias"));

    // A program that is not there: not known, and why.
    const ServerOptions none = ServerOptions::probe(dir.path() + "/bin/missing.exe", &why);
    NIBBLER_VERIFY(!none.known);
    NIBBLER_VERIFY(!why.empty());
}
