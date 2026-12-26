#define NIBBLER_TEST_SUITE "TestMistralServer"
// Before anything that brings in windows.h: winsock2 has to come first.
#include "TwoServers.h"

#include "NibblerTest.h"
#include "TempDir.h"

#include "app/ServerController.h"
#include "core/MainThread.h"
#include "core/settings/SettingsManager.h"
#include "core/utils/Paths.h"
#include "net/HttpClient.h"
#include "server/MistralServer.h"

#include <algorithm>
#include <string>
#include <vector>

// The Mistral 5 Nano server beside the Qwen one: the choice between them
// kept in the application's settings, the Nano server's options kept there
// too and made into its command line, its folder and checkpoint checked
// where they are, and the switch from one server to the other with two
// stand-ins (tests/fake_nibbler, the Nano one told so by a file beside
// it). The real servers are never started: they take the GPU.

using namespace nibbler;
using nibbler::test::TempDir;
using nibbler::test::TwoServers;
using nibbler::test::runUntil;
using nibbler::test::writeNanoCheckpoint;
using nibbler::test::writeText;

namespace {

bool contains(const std::string& text, const std::string& part)
{
    return text.find(part) != std::string::npos;
}

std::string joined(const std::vector<std::string>& words)
{
    std::string out;
    for (const std::string& word : words)
        out += (out.empty() ? "" : " ") + word;
    return out;
}

#ifdef _WIN32
const char* const kModels = "C:/Models/Nano";
const char* const kModelsNative = "C:\\Models\\Nano";
#else
const char* const kModels = "/models/Nano";
const char* const kModelsNative = "/models/Nano";
#endif

} // namespace

NIBBLER_INIT_TEST_CASE()
{
    MainThread::adopt();
#ifdef _WIN32
    // Every stand-in this run starts ends with it, however it ends.
    static const HANDLE job = CreateJobObjectW(nullptr, nullptr);
    if (job) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = {};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
        AssignProcessToJobObject(job, GetCurrentProcess());
    }
#endif
}

// ---------------------------------------------------------------------
// The choice and the settings
// ---------------------------------------------------------------------

NIBBLER_TEST_CASE(theKindIsKeptByItsKey)
{
    NIBBLER_NEEDS_ALL_SERVERS();
    NIBBLER_COMPARE(std::string(ServerKinds::key(ServerKind::Qwen)), std::string("qwen"));
    NIBBLER_COMPARE(std::string(ServerKinds::key(ServerKind::Mistral)), std::string("mistral"));
    NIBBLER_COMPARE(ServerKinds::fromKey("mistral"), ServerKind::Mistral);
    NIBBLER_COMPARE(ServerKinds::fromKey("Mistral"), ServerKind::Mistral);
    // Nothing kept, as before the choice, or anything else: Qwen.
    NIBBLER_COMPARE(ServerKinds::fromKey(""), ServerKind::Qwen);
    NIBBLER_COMPARE(ServerKinds::fromKey("llama"), ServerKind::Qwen);
    NIBBLER_COMPARE(ServerKinds::other(ServerKind::Qwen), ServerKind::Mistral);
}

// The servers a build has: all three on Arm; on x64 the Nemotron Cascade-3
// server alone, which then stands for whatever the settings keep.
NIBBLER_TEST_CASE(aBuildKnowsTheServersOfItsMachine)
{
    NIBBLER_VERIFY(ServerKinds::has(ServerKind::Cascade));
    NIBBLER_COMPARE(ServerKinds::has(ServerKind::Qwen), !Machine::kX64);
    NIBBLER_COMPARE(ServerKinds::has(ServerKind::Mistral), !Machine::kX64);
    NIBBLER_COMPARE(ServerKinds::kSeveral, !Machine::kX64);
    NIBBLER_COMPARE(ServerKinds::kDefault, Machine::kX64 ? ServerKind::Cascade : ServerKind::Qwen);
    NIBBLER_COMPARE(ServerKinds::fromKey("qwen"), ServerKinds::kDefault);
    NIBBLER_COMPARE(ServerKinds::fromKey("cascade"), ServerKind::Cascade);
    // One the build does not have is never made the active one.
    TempDir dir("nibbler-kinds");
    SettingsManager settings(dir.path() + "/settings.db");
    ServerController controller(settings.server());
    NIBBLER_COMPARE(controller.setKind(ServerKind::Mistral), ServerKinds::kSeveral);
    NIBBLER_COMPARE(controller.kind(), ServerKinds::kSeveral ? ServerKind::Mistral : ServerKind::Cascade);
    for (size_t i = 0; i < ServerKinds::kAll.size(); ++i)
        NIBBLER_COMPARE(ServerKinds::indexOf(ServerKinds::kAll[i]), i);
    // The packages by the machine, for every server.
    NIBBLER_COMPARE(MistralRelease::packageName("0.4.12", CascadeRelease::kProgram),
                    std::string("Nibbler-Cascade-0.4.12") + Machine::kPackageSuffix);
#ifdef _WIN32
    NIBBLER_COMPARE(std::string(Machine::kPackageSuffix),
                    std::string(Machine::kX64 ? "-win-x64.zip" : "-win-arm64.zip"));
#else
    NIBBLER_COMPARE(std::string(Machine::kPackageSuffix), std::string("-linux-arm64.tar.gz"));
#endif
}

NIBBLER_TEST_CASE(anExistingProfileStaysWithQwen)
{
    NIBBLER_NEEDS_ALL_SERVERS();
    // A profile from before the choice: nothing about it in the database.
    TempDir dir("nibbler-mistral");
    {
        SettingsManager settings(dir.path() + "/settings.db");
        settings.server()->setSetupDone(true);
    }
    SettingsManager settings(dir.path() + "/settings.db");
    NIBBLER_COMPARE(settings.server()->serverKind(), std::string("qwen"));
    NIBBLER_VERIFY(settings.server()->mistralServerFolder().empty());
    ServerController controller(settings.server());
    NIBBLER_COMPARE(controller.kind(), ServerKind::Qwen);
    NIBBLER_VERIFY(!controller.installation().isMistral());
    NIBBLER_VERIFY(!controller.kindInstalled(ServerKind::Mistral));
}

NIBBLER_TEST_CASE(theAppSettingsKeepTheMistralServer)
{
    TempDir dir("nibbler-mistral");
    MistralSettings options;
    options.port = 8090;
    options.trunk4 = true;
    options.trunk4File = "D:/side/trunk-nvfp4.safetensors";
    {
        SettingsManager settings(dir.path() + "/settings.db");
        settings.server()->setServerKind("mistral");
        settings.server()->setMistralServerFolder("D:/Nano");
        settings.server()->setMistralModelFolder("D:/Models/Nano");
        settings.server()->setMistralOptions(options.toJson());
        settings.server()->setMistralLoadMilliseconds(123456);
        settings.server()->setLoadMilliseconds(17000);
    }
    SettingsManager settings(dir.path() + "/settings.db");
    NIBBLER_COMPARE(settings.server()->serverKind(), std::string("mistral"));
    NIBBLER_COMPARE(settings.server()->mistralServerFolder(), std::string("D:/Nano"));
    NIBBLER_COMPARE(settings.server()->mistralModelFolder(), std::string("D:/Models/Nano"));
    NIBBLER_COMPARE(MistralSettings::fromJson(settings.server()->mistralOptions()), options);
    // Each server's load time its own.
    NIBBLER_COMPARE(settings.server()->mistralLoadMilliseconds(), 123456);
    NIBBLER_COMPARE(settings.server()->loadMilliseconds(), 17000);
}

NIBBLER_TEST_CASE(theDefaultsAreTheFastestMeasuredSet)
{
    // start-nano.ps1 -Best, but for the 4-bit trunk, whose calibrated
    // side file is not published.
    const MistralSettings s;
    NIBBLER_COMPARE(s.port, 8086);
    NIBBLER_COMPARE(s.slots, 8);
    NIBBLER_COMPARE(s.ctx, 262144);
    NIBBLER_VERIFY(s.trunk8 && s.head8 && s.headScreen);
    NIBBLER_VERIFY(!s.trunk4);
    NIBBLER_COMPARE(s.promptA8, 2);
    NIBBLER_VERIFY(s.promptMoe4 && s.kv8 && s.moeSparse);
    NIBBLER_COMPARE(s.mtp, 1);
    NIBBLER_COMPARE(s.mtpHot, 32768);
    NIBBLER_COMPARE(s.copy, 32);
    NIBBLER_COMPARE(s.snapStride, 8192);
    NIBBLER_COMPARE(s.snapshots, std::optional<int>(3));
    NIBBLER_COMPARE(s.promptBudget, 0);
    // Kept as nothing at all.
    NIBBLER_COMPARE(s.toJson(), std::string("{}"));
    NIBBLER_VERIFY(mistralProblems(s, 8085).empty());
}

NIBBLER_TEST_CASE(theSettingsGoThereAndBack)
{
    MistralSettings s;
    s.port = 9000;
    s.ctx = 65536;
    s.slots = 2;
    s.listen = "0.0.0.0";
    s.apiKey = "secret";
    s.trunk8 = false;
    s.headScreen = false;
    s.trunk4 = true;
    s.trunk4Groups = "gdp,dsa";
    s.promptA8 = 1;
    s.kv8 = false;
    s.mtp = 0;
    s.copy = 0;
    s.cache = false;
    s.snapshots.reset();
    s.alias = "nano";
    s.thinkingLoop = 0;
    s.answerRoom = -1;
    s.allowedHosts = { "box.local" };
    s.trustedOrigins = { "*" };
    s.buildInfo = "mine";
    s.ultra = true;
    s.mtpAuto = false;
    s.router8 = false;
    s.promptGdpc = false;
    s.promptDsa8 = false;
    s.mtpSample = false;
    s.copyWide = false;
    s.expertS2 = false;
    s.ctxStrict = true;
    s.trunk4Skip = "0-2,38-39";
    s.unknownCallsAsText = true;
    s.vision = false;
    s.imageFetch = false;
    s.imageFetchPrivate = true;
    s.imageSize = 1024;
    s.imageCacheMib = 64;
    s.copyCorpusMib = 64;
    s.expertsHostGib = 12;
    s.kvPool = false;
    s.kvDiskDir = "D:/Kept/kv";
    s.kvDiskGib = 16;
    std::string warning;
    const MistralSettings back = MistralSettings::fromJson(s.toJson(), &warning);
    NIBBLER_COMPARE(back, s);
    NIBBLER_COMPARE(warning, std::string());
    // The server's own snapshots, said so.
    NIBBLER_VERIFY(contains(s.toJson(), "\"snapshots\":\"auto\""));
}

// The TMA tiles' switch of 2026-12-21 is retired: an older App's key is
// read without a word, whatever it holds, and not written again.
NIBBLER_TEST_CASE(theRetiredTmaKeyIsIgnoredAndDropped)
{
    for (const char* text : { R"({"k8Tma": false, "slots": 2})", R"({"k8Tma": "off", "slots": 2})",
                              R"({"k8Tma": true, "slots": 2})" }) {
        NIBBLER_DATA_ROW(text);
        std::string warning = "unset";
        const MistralSettings read = MistralSettings::fromJson(text, &warning);
        NIBBLER_COMPARE(warning, std::string());
        MistralSettings expected;
        expected.slots = 2;
        NIBBLER_COMPARE(read, expected);
        NIBBLER_COMPARE(read.toJson(), std::string("{\"slots\":2}"));
    }
}

NIBBLER_TEST_CASE(whatCannotBeReadTakesTheDefault)
{
    std::string warning;
    MistralSettings s = MistralSettings::fromJson(R"({"port": "x", "kv8": 1, "slots": 4, "mtp": null})", &warning);
    NIBBLER_COMPARE(s.port, 8086);
    NIBBLER_VERIFY(s.kv8);
    NIBBLER_COMPARE(s.slots, 4);
    NIBBLER_COMPARE(s.mtp, 1);
    NIBBLER_VERIFY(contains(warning, "port"));
    NIBBLER_VERIFY(contains(warning, "kv8"));
    NIBBLER_VERIFY(!contains(warning, "mtp"));

    s = MistralSettings::fromJson("not json", &warning);
    NIBBLER_COMPARE(s, MistralSettings());
    NIBBLER_VERIFY(!warning.empty());
    s = MistralSettings::fromJson("", &warning);
    NIBBLER_COMPARE(s, MistralSettings());
    NIBBLER_COMPARE(warning, std::string());
}

NIBBLER_TEST_CASE(theServersChecksAreTheSettingsChecks)
{
    MistralSettings s;
    s.port = 8085;
    std::vector<MistralProblem> problems = mistralProblems(s, 8085);
    NIBBLER_COMPARE(problems.size(), size_t(1));
    NIBBLER_COMPARE(problems.front().field, std::string("port"));
    NIBBLER_VERIFY(contains(problems.front().message, "Qwen server's"));

    s = MistralSettings();
    s.ctx = 4096;
    s.slots = 33;
    s.mtp = 4;
    s.copy = 1;
    s.snapshots = 9;
    s.promptA8 = 3;
    s.trunk4 = true;
    s.trunk4Groups = "gdp,nope";
    s.trunk4File = "C:/nowhere/trunk.safetensors";
    s.trunk4Skip = "0-2,40";
    s.imageSize = 2000;
    s.imageCacheMib = 8;
    problems = mistralProblems(s);
    std::vector<std::string> fields;
    for (const MistralProblem& p : problems)
        fields.push_back(p.field);
    for (const char* field : { "ctx", "slots", "mtp", "copy", "snapshots", "promptA8", "trunk4Groups", "trunk4File",
                               "trunk4Skip", "imageSize", "imageCacheMib" })
        NIBBLER_VERIFY(std::find(fields.begin(), fields.end(), field) != fields.end());
    NIBBLER_COMPARE(fields.size(), size_t(11));
    // Copy drafts off is 0; the groups' "all" is all of them; blocks as
    // the server's parse_blocks takes them.
    s = MistralSettings();
    s.copy = 0;
    s.trunk4 = true;
    s.trunk4Groups = "all";
    s.trunk4Skip = "0-2,12,13,38-39";
    s.imageSize = 28;
    s.imageCacheMib = 65536;
    NIBBLER_VERIFY(mistralProblems(s).empty());
    for (const char* wrong : { "2-1", "a", "1,,2", "0-", "-3", "1 2", "100" }) {
        s.trunk4Skip = wrong;
        NIBBLER_COMPARE(mistralProblems(s).size(), size_t(1));
    }
    // Without the 4-bit trunk its blocks are not passed, nor checked.
    s.trunk4 = false;
    NIBBLER_VERIFY(mistralProblems(s).empty());
}

// The options of 2026-12-24: off by default and then not kept; the copy
// corpus and the experts in RAM checked as the server checks them.
NIBBLER_TEST_CASE(theCorpusAndTheExpertsInRamAreKeptAndChecked)
{
    const MistralSettings d;
    NIBBLER_COMPARE(d.copyCorpusMib, 0);
    NIBBLER_COMPARE(d.expertsHostGib, 0);
    for (const char* key : { "copyCorpusMib", "expertsHostGib" }) {
        NIBBLER_DATA_ROW(key);
        NIBBLER_VERIFY(!contains(d.toJson(), key));
    }
    MistralSettings s;
    s.copyCorpusMib = 4096;
    s.expertsHostGib = 1024;
    for (const char* key : { "\"copyCorpusMib\":4096", "\"expertsHostGib\":1024" }) {
        NIBBLER_DATA_ROW(key);
        NIBBLER_VERIFY(contains(s.toJson(), key));
    }
    NIBBLER_VERIFY(mistralProblems(s).empty());
    s.copyCorpusMib = 4097;
    s.expertsHostGib = -1;
    std::vector<std::string> fields;
    for (const MistralProblem& p : mistralProblems(s))
        fields.push_back(p.field);
    NIBBLER_COMPARE(fields, (std::vector<std::string>{ "copyCorpusMib", "expertsHostGib" }));
    s.copyCorpusMib = -1;
    s.expertsHostGib = 1025;
    NIBBLER_COMPARE(mistralProblems(s).size(), size_t(2));
    // Of the wrong kind: the default, said.
    std::string warning;
    const MistralSettings wrong =
        MistralSettings::fromJson(R"({"copyCorpusMib": "lots", "expertsHostGib": true})", &warning);
    NIBBLER_COMPARE(wrong.copyCorpusMib, 0);
    NIBBLER_COMPARE(wrong.expertsHostGib, 0);
    for (const char* key : { "copyCorpusMib", "expertsHostGib" }) {
        NIBBLER_DATA_ROW(std::string("said ") + key);
        NIBBLER_VERIFY(contains(warning, key));
    }
}

// The conversations kept across a restart: off by default and then not
// kept; the folder trimmed, the size checked.
NIBBLER_TEST_CASE(theKeptConversationsAreKeptAndChecked)
{
    const MistralSettings d;
    NIBBLER_VERIFY(d.kvDiskDir.empty());
    NIBBLER_VERIFY(!d.kvDiskGib);
    NIBBLER_VERIFY(!contains(d.toJson(), "kvDisk"));
    MistralSettings s = MistralSettings::fromJson(R"({"kvDiskDir": "  /data/kv  ", "kvDiskGib": 16})");
    NIBBLER_COMPARE(s.kvDiskDir, std::string("/data/kv"));
    NIBBLER_VERIFY(s.kvDiskGib == 16);
    NIBBLER_VERIFY(contains(s.toJson(), R"("kvDiskDir":"/data/kv","kvDiskGib":16)"));
    for (const int good : { 1, 1024 }) {
        s.kvDiskGib = good;
        NIBBLER_VERIFY(mistralProblems(s).empty());
    }
    for (const int bad : { -1, 0, 1025 }) {
        NIBBLER_DATA_ROW(std::to_string(bad));
        s.kvDiskGib = bad;
        const std::vector<MistralProblem> problems = mistralProblems(s);
        NIBBLER_COMPARE(problems.size(), size_t(1));
        NIBBLER_COMPARE(problems.front().field, std::string("kvDiskGib"));
    }
    std::string warning;
    const MistralSettings wrong = MistralSettings::fromJson(R"({"kvDiskDir": true, "kvDiskGib": "lots"})", &warning);
    NIBBLER_VERIFY(wrong == d);
    NIBBLER_VERIFY(contains(warning, "kvDiskDir") && contains(warning, "kvDiskGib"));
    // Each server's folder is its own.
    NIBBLER_VERIFY(ServerLayout::defaultMistralKvDiskDir() != ServerLayout::defaultKvDiskDir());
}

// Ultra mode: off by default, its parts on under it, and then not kept; on,
// and a part off, kept by their keys, a part also while Ultra mode is off;
// of the wrong kind, the default, said.
NIBBLER_TEST_CASE(ultraModeAndItsPartsAreKept)
{
    const MistralSettings d;
    NIBBLER_VERIFY(!d.ultra);
    for (const MistralUltraPart& part : kMistralUltraParts) {
        NIBBLER_DATA_ROW(part.key);
        NIBBLER_VERIFY(d.*part.on);
        NIBBLER_VERIFY(!d.ultraPart(part.on));
    }
    NIBBLER_COMPARE(d.toJson(), std::string("{}"));
    MistralSettings s;
    s.ultra = true;
    NIBBLER_COMPARE(s.toJson(), std::string(R"({"ultra":true})"));
    NIBBLER_COMPARE(MistralSettings::fromJson(s.toJson()), s);
    NIBBLER_VERIFY(mistralProblems(s, 8085).empty());
    for (const MistralUltraPart& part : kMistralUltraParts) {
        NIBBLER_DATA_ROW(part.key);
        NIBBLER_VERIFY(s.ultraPart(part.on));
        for (const bool ultra : { true, false }) {
            MistralSettings one;
            one.ultra = ultra;
            one.*part.on = false;
            NIBBLER_COMPARE(one.toJson(), std::string(ultra ? R"({"ultra":true,")" : R"({")") + part.key + "\":false}");
            NIBBLER_COMPARE(MistralSettings::fromJson(one.toJson()), one);
            NIBBLER_VERIFY(!one.ultraPart(part.on));
        }
    }
    // Kept too while what they act with is off: on again, they are back.
    s.trunk8 = false;
    s.kv8 = false;
    s.mtp = 0;
    NIBBLER_COMPARE(MistralSettings::fromJson(s.toJson()), s);
    NIBBLER_VERIFY(mistralProblems(s, 8085).empty());
    std::string warning;
    const MistralSettings wrong = MistralSettings::fromJson(
        R"({"ultra": "on", "router8": 1, "promptGdpc": "on", "promptDsa8": 8, "mtpSample": [], "mtpAuto": 0, "kvPool": 1})",
        &warning);
    NIBBLER_COMPARE(wrong, d);
    for (const char* key : { "ultra", "router8", "promptGdpc", "promptDsa8", "mtpSample", "mtpAuto", "kvPool" }) {
        NIBBLER_DATA_ROW(std::string("said ") + key);
        NIBBLER_VERIFY(contains(warning, key));
    }
}

// Settings kept by an application before Ultra mode, where each part was a
// switch of its own, off by default and kept only as true: with one on,
// Ultra mode is on with those parts alone, so the server gets the options it
// got; with none, all is as by default. Kept again, they read the same.
NIBBLER_TEST_CASE(thePartsAnOlderApplicationKeptTurnUltraModeOn)
{
    const auto options = [](const MistralSettings& s) {
        std::string out;
        const std::string line = joined(MistralCommand::arguments(s, kModels, ServerOptions())) + " ";
        for (const MistralUltraPart& part : kMistralUltraParts)
            if (contains(line, std::string(part.option) + " "))
                out += (out.empty() ? "" : " ") + std::string(part.option);
        return out;
    };
    const std::vector<std::pair<std::string, std::string>> cases = {
        { R"({"slots": 4})", "" },
        { R"({"slots": 4, "router8": true})", "--router8" },
        { R"({"mtp": 3, "mtpAuto": true, "kvPool": true})", "--mtp-auto --kv-pool" },
        { R"({"mtp": 3, "mtpAuto": true, "mtpSample": true, "router8": true, "promptGdpc": true, "promptDsa8": true,
              "kvPool": true})",
          "--router8 --mtp-auto --mtp-sample --prompt-gdpc --prompt-dsa8 --kv-pool" },
        // Written by hand: off as before.
        { R"({"router8": false})", "" },
        // This application's own: a part's word is not Ultra mode's.
        { R"({"ultra": false, "router8": true})", "" },
        { R"({"ultra": true, "router8": false, "kvPool": false})",
          "--mtp-auto --mtp-sample --prompt-gdpc --prompt-dsa8" },
        // 0.3.16's name for it; where both are there, this one's.
        { R"({"nano": true})", "--router8 --mtp-auto --mtp-sample --prompt-gdpc --prompt-dsa8 --kv-pool" },
        { R"({"nano": true, "router8": false})",
          "--mtp-auto --mtp-sample --prompt-gdpc --prompt-dsa8 --kv-pool" },
        { R"({"nano": false, "router8": true})", "" },
        { R"({"ultra": false, "nano": true})", "" },
    };
    for (const auto& [text, expected] : cases) {
        NIBBLER_DATA_ROW(text);
        std::string warning;
        const MistralSettings s = MistralSettings::fromJson(text, &warning);
        NIBBLER_COMPARE(warning, std::string());
        NIBBLER_COMPARE(options(s), expected);
        NIBBLER_COMPARE(s.ultra, !expected.empty());
        const MistralSettings again = MistralSettings::fromJson(s.toJson());
        NIBBLER_COMPARE(again, s);
        NIBBLER_VERIFY(!contains(s.toJson(), "nano"));
    }
}

// ---------------------------------------------------------------------
// The command line
// ---------------------------------------------------------------------

NIBBLER_TEST_CASE(theDefaultsMakeTheBestCommandLine)
{
    const std::string models = kModelsNative;
    NIBBLER_COMPARE(joined(MistralCommand::arguments(MistralSettings(), kModels, ServerOptions())),
                    "--port 8086 --slots 8 --host 127.0.0.1 --models " + models
                        + " --ctx 262144 --trunk8 --head8 --head-screen --mtp 1 --mtp-hot 32768 --copy 32"
                          " --copy-wide 128 --snap-stride 8192 --snapshots 3 --prompt-a8 2 --prompt-moe4"
                          " --kv8 --moe-sparse");
}

NIBBLER_TEST_CASE(theCommandLineFollowsTheStartScriptsRules)
{
    MistralSettings s;
    s.head8 = false;      // no screen without the 8-bit head
    s.trunk8 = false;     // no 8-bit prompt rows without the 8-bit trunk
    s.mtp = 0;            // no frequent ids without MTP
    s.trunk4 = true;
    s.trunk4File = "D:/side files/trunk-nvfp4.safetensors";
    s.cache = false;      // no snapshots without the cache
    s.apiKey = "a key";
    s.allowedHosts = { "a", "b" };
    const std::string line = joined(MistralCommand::arguments(s, kModels, ServerOptions()));
    for (const char* never : { "--head8", "--head-screen", "--trunk8", "--prompt-a8", "--mtp", "--snapshots",
                               "--snap-stride" })
        NIBBLER_VERIFY(!contains(line + " ", std::string(never) + " "));
    NIBBLER_VERIFY(contains(line, "--trunk4 gdp,dsa,dense,shared,mtp --trunk4-file "
                                      + Paths::toNative("D:/side files/trunk-nvfp4.safetensors")));
    NIBBLER_VERIFY(contains(line, "--prompt-t4x2"));
    NIBBLER_VERIFY(contains(line, "--no-cache"));
    NIBBLER_VERIFY(contains(line, "--api-key a key"));
    NIBBLER_VERIFY(contains(line, "--allowed-host a --allowed-host b"));
    // The key hidden in the log's line, the path quoted.
    const std::string forLog = MistralCommand::commandLine("D:/Nano/bin/nibbler.exe", s, kModels, ServerOptions(), true);
    NIBBLER_VERIFY(contains(forLog, "--api-key (hidden)"));
    NIBBLER_VERIFY(!contains(forLog, "a key"));
    NIBBLER_VERIFY(contains(forLog, "\"" + Paths::toNative("D:/side files/trunk-nvfp4.safetensors") + "\""));
}

// The options of 2026-12-23 (0.4.13), each only where it acts.
NIBBLER_TEST_CASE(theNewerOptionsGoOnlyWhereTheyAct)
{
    const auto line = [](const MistralSettings& s) {
        return joined(MistralCommand::arguments(s, kModels, ServerOptions())) + " ";
    };
    MistralSettings s;
    const std::string defaults = line(s);
    for (const char* never : { "--mtp-auto", "--no-expert-s2", "--ctx-strict", "--trunk4-skip",
                               "--unknown-calls-as-text", "--no-vision", "--no-image-fetch", "--image-fetch-private",
                               "--image-size", "--image-cache-mib" })
        NIBBLER_VERIFY(!contains(defaults, never));

    // Wide copy rounds, on by default, with 16 copy drafts or more; off
    // is said by leaving the option out, the server's own default.
    NIBBLER_VERIFY(contains(defaults, "--copy 32 --copy-wide 128 "));
    s.copyWide = false;
    NIBBLER_VERIFY(!contains(line(s), "--copy-wide"));
    s.copyWide = true;
    s.copy = 16;
    NIBBLER_VERIFY(contains(line(s), "--copy 16 --copy-wide 128 "));
    s.copy = 15;
    NIBBLER_VERIFY(!contains(line(s), "--copy-wide"));
    s.copy = 0;
    NIBBLER_VERIFY(!contains(line(s), "--copy-wide"));

    // MTP drafts as they pay, with MTP; the 2-bit scales off, with the
    // sparse experts.
    s = MistralSettings();
    s.ultra = true;
    s.expertS2 = false;
    NIBBLER_VERIFY(contains(line(s), "--mtp 1 --mtp-hot 32768 --mtp-auto "));
    NIBBLER_VERIFY(contains(line(s), "--moe-sparse --no-expert-s2 "));
    s.mtp = 0;
    s.moeSparse = false;
    NIBBLER_VERIFY(!contains(line(s), "--mtp-auto"));
    NIBBLER_VERIFY(!contains(line(s), "--no-expert-s2"));

    // The blocks left out, with the 4-bit trunk.
    s = MistralSettings();
    s.trunk4Skip = " 0-2,12 ";
    NIBBLER_VERIFY(!contains(line(s), "--trunk4-skip"));
    s.trunk4 = true;
    NIBBLER_VERIFY(contains(line(s), "--trunk4-skip 0-2,12 "));

    // The exact context and the unknown tool calls: on or not.
    s = MistralSettings();
    s.ctxStrict = true;
    s.unknownCallsAsText = true;
    NIBBLER_VERIFY(contains(line(s), "--ctx-strict "));
    NIBBLER_VERIFY(contains(line(s), "--unknown-calls-as-text "));

    // Pictures: their options only with pictures on, private addresses
    // only with fetching on.
    s = MistralSettings();
    s.imageFetchPrivate = true;
    s.imageSize = 1024;
    s.imageCacheMib = 64;
    NIBBLER_VERIFY(contains(line(s), "--image-fetch-private --image-size 1024 --image-cache-mib 64 "));
    s.imageFetch = false;
    NIBBLER_VERIFY(contains(line(s), "--no-image-fetch --image-size 1024"));
    NIBBLER_VERIFY(!contains(line(s), "--image-fetch-private"));
    s.vision = false;
    NIBBLER_VERIFY(contains(line(s), "--no-vision "));
    for (const char* never : { "--no-image-fetch", "--image-size", "--image-cache-mib" })
        NIBBLER_VERIFY(!contains(line(s), never));
}

// The options of 2026-12-24, each only where it acts: the copy corpus with
// copy drafts, the experts in RAM with the sparse experts, the shared pool
// on its own; and only to a server that lists them.
NIBBLER_TEST_CASE(theCorpusThePoolAndTheExpertsInRamGoOnlyWhereTheyAct)
{
    const auto line = [](const MistralSettings& s, const ServerOptions& options = ServerOptions()) {
        return joined(MistralCommand::arguments(s, kModels, options)) + " ";
    };
    MistralSettings s;
    for (const char* never : { "--copy-corpus", "--experts-host-gib", "--kv-pool" })
        NIBBLER_VERIFY(!contains(line(s), never));

    s.copyCorpusMib = 64;
    s.expertsHostGib = 8;
    s.ultra = true;
    NIBBLER_VERIFY(contains(line(s), "--copy 32 --copy-wide 128 --copy-corpus 64 "));
    NIBBLER_VERIFY(contains(line(s), "--kv8 --prompt-dsa8 --kv-pool --moe-sparse --experts-host-gib 8 "));
    // Copy drafts off: no corpus; the sparse experts off: none in RAM.
    s.copy = 0;
    s.moeSparse = false;
    NIBBLER_VERIFY(!contains(line(s), "--copy-corpus"));
    NIBBLER_VERIFY(!contains(line(s), "--experts-host-gib"));
    NIBBLER_VERIFY(contains(line(s), "--kv-pool "));

    // A server before them (0.4.13's options) is given none of them, and
    // the start says so; one with them, all.
    const std::string base = "nibbler 0.4.13 - the Nibbler server for Mistral 5 Nano\n"
                             "  --host ADDR   x\n  --port N   x\n  --models DIR  x\n  --slots N  x\n"
                             "  --ctx N  x\n  --kv8  x\n  --moe-sparse  x\n  --copy N  x\n";
    const ServerOptions older = ServerOptions::parseHelp(base);
    const ServerOptions newer = ServerOptions::parseHelp(base
                                                         + "  --kv-pool  x (option, default off)\n"
                                                           "  --experts-host-gib G  x\n"
                                                           "  --copy-corpus N  x (0 off; --no-copy-corpus)\n");
    s = MistralSettings();
    s.copyCorpusMib = 64;
    s.expertsHostGib = 8;
    s.ultra = true;
    const std::vector<std::string> left = MistralCommand::leftOut(s, older);
    const std::vector<std::string> taken = MistralCommand::leftOut(s, newer);
    for (const char* flag : { "--copy-corpus", "--experts-host-gib", "--kv-pool" }) {
        NIBBLER_DATA_ROW(flag);
        NIBBLER_VERIFY(!contains(line(s, older), flag));
        NIBBLER_VERIFY(contains(line(s, newer), flag));
        NIBBLER_VERIFY(std::find(left.begin(), left.end(), flag) != left.end());
        NIBBLER_VERIFY(std::find(taken.begin(), taken.end(), flag) == taken.end());
    }
}

// The kept conversations' folder goes only with the cache, its size only
// with the folder; and only to a server that lists them.
NIBBLER_TEST_CASE(theKeptConversationsGoOnlyWhereTheyAct)
{
    const auto line = [](const MistralSettings& s, const ServerOptions& options = ServerOptions()) {
        return joined(MistralCommand::arguments(s, kModels, options)) + " ";
    };
    MistralSettings s;
    s.kvDiskGib = 16;
    NIBBLER_VERIFY(!contains(line(s), "--kv-disk"));
    s.kvDiskDir = "D:/Kept/kv";
    const std::string folder = "--kv-disk-dir " + Paths::toNative(s.kvDiskDir) + " ";
    NIBBLER_VERIFY(contains(line(s), folder + "--kv-disk-gib 16 "));
    s.kvDiskGib.reset();
    NIBBLER_VERIFY(contains(line(s), folder));
    NIBBLER_VERIFY(!contains(line(s), "--kv-disk-gib"));
    s.kvDiskGib = 16;
    s.cache = false;
    NIBBLER_VERIFY(!contains(line(s), "--kv-disk"));
    s.cache = true;
    const ServerOptions older = ServerOptions::parseHelp("nibbler 0.4.14 - the Nibbler server for Mistral 5 Nano\n"
                                                         "  --host ADDR   x\n  --port N   x\n  --models DIR  x\n"
                                                         "  --slots N  x\n  --kv-pool  x\n");
    NIBBLER_VERIFY(!contains(line(s, older), "--kv-disk"));
    const std::vector<std::string> left = MistralCommand::leftOut(s, older);
    NIBBLER_VERIFY(std::find(left.begin(), left.end(), "--kv-disk-dir") != left.end());
}

// The switches of 2026-12-26, each only where it acts: the routers with the
// 8-bit trunk, the 8-bit prompt attention with the FP8 caches, the sampled
// drafts with MTP drafts, the prompt in blocks on its own; and only to a
// server that lists them.
NIBBLER_TEST_CASE(theRoutersThePromptFormsAndTheSampledDraftsGoOnlyWhereTheyAct)
{
    const auto line = [](const MistralSettings& s, const ServerOptions& options = ServerOptions()) {
        return joined(MistralCommand::arguments(s, kModels, options)) + " ";
    };
    const char* const kFlags[] = { "--router8", "--prompt-gdpc", "--prompt-dsa8", "--mtp-sample" };
    MistralSettings s;
    for (const char* never : kFlags)
        NIBBLER_VERIFY(!contains(line(s), never));

    s.ultra = true;
    s.mtpAuto = false;
    NIBBLER_VERIFY(contains(line(s), "--trunk8 --router8 --head8 "));
    NIBBLER_VERIFY(contains(line(s), "--mtp 1 --mtp-hot 32768 --mtp-sample "));
    NIBBLER_VERIFY(contains(line(s), "--prompt-moe4 --prompt-gdpc --kv8 --prompt-dsa8 "));
    s.mtp = 3;
    s.mtpAuto = true;
    NIBBLER_VERIFY(contains(line(s), "--mtp 3 --mtp-hot 32768 --mtp-auto --mtp-sample "));
    // Each without what it acts with, the others as they are.
    s.trunk8 = false;
    NIBBLER_VERIFY(!contains(line(s), "--router8"));
    NIBBLER_VERIFY(contains(line(s), "--prompt-dsa8 ") && contains(line(s), "--mtp-sample "));
    s.kv8 = false;
    NIBBLER_VERIFY(!contains(line(s), "--prompt-dsa8"));
    NIBBLER_VERIFY(contains(line(s), "--mtp-sample "));
    s.mtp = 0;
    NIBBLER_VERIFY(!contains(line(s), "--mtp-sample"));
    NIBBLER_VERIFY(contains(line(s), "--prompt-gdpc "));

    // 0.4.16's options: it is given none of them, and the start says so;
    // a server with them, all.
    const std::string base = "nibbler 0.4.16 - the Nibbler server for Mistral 5 Nano\n"
                             "  --host ADDR   x\n  --port N   x\n  --models DIR  x\n  --slots N  x\n"
                             "  --ctx N  x\n  --trunk8  x\n  --kv8  x\n  --mtp N  x\n";
    const ServerOptions older = ServerOptions::parseHelp(base);
    const ServerOptions newer = ServerOptions::parseHelp(
        base
        + "  --router8              with --trunk8: the expert routers as 8-bit rows too (44 MB less read per\n"
          "                         step); with --prompt-a8 2 prompt chunks run the router on 8-bit rows\n"
          "  --prompt-gdpc          prompt chunks in chunks of 16 tokens\n"
          "  --prompt-dsa8          with --kv8 (nothing without it): the attention on 8-bit tensor cores\n"
          "  --mtp-sample           with --mtp N: drafts of sampled requests\n");
    s = MistralSettings();
    s.ultra = true;
    const std::vector<std::string> left = MistralCommand::leftOut(s, older);
    const std::vector<std::string> taken = MistralCommand::leftOut(s, newer);
    for (const char* flag : kFlags) {
        NIBBLER_DATA_ROW(flag);
        NIBBLER_VERIFY(!contains(line(s, older), flag));
        NIBBLER_VERIFY(contains(line(s, newer), flag));
        NIBBLER_VERIFY(std::find(left.begin(), left.end(), flag) != left.end());
        NIBBLER_VERIFY(std::find(taken.begin(), taken.end(), flag) == taken.end());
    }
    // Named inside another's text is not listed.
    NIBBLER_VERIFY(!newer.supports("--prompt-a8"));
}

// The prompt budget is off by default (a whole chunk per round); one the
// user sets is kept and given to the server.
NIBBLER_TEST_CASE(aPromptBudgetIsGivenOnlyWhenSet)
{
    const auto line = [](const MistralSettings& s) {
        return joined(MistralCommand::arguments(s, kModels, ServerOptions())) + " ";
    };
    MistralSettings s;
    NIBBLER_VERIFY(!contains(line(s), "--prompt-budget"));
    NIBBLER_VERIFY(!contains(s.toJson(), "promptBudget"));
    s.promptBudget = 1024;
    NIBBLER_VERIFY(contains(line(s), "--prompt-budget 1024 "));
    NIBBLER_VERIFY(contains(s.toJson(), "\"promptBudget\":1024"));
    NIBBLER_COMPARE(MistralSettings::fromJson(s.toJson()).promptBudget, 1024);
    NIBBLER_VERIFY(mistralProblems(s, 8085).empty());
}

// The TMA tiles' way back is retired: --no-k8-tma is never passed, not
// even from an older App's file to a server that lists it, and never named
// as left out.
NIBBLER_TEST_CASE(theTmaTilesAreNeverTurnedOff)
{
    const std::string usage = "nibbler 0.4.13 - the Nibbler server for Mistral 5 Nano\n"
                              "  --host ADDR   x\n  --port N   x\n  --models DIR  x\n  --slots N  x\n"
                              "  --trunk8  x\n  --prompt-a8 [N]  x\n  --no-k8-tma  x\n";
    const ServerOptions takesIt = ServerOptions::parseHelp(usage);
    NIBBLER_VERIFY(takesIt.supports("--no-k8-tma"));
    const MistralSettings fromOld = MistralSettings::fromJson(R"({"k8Tma": false})");
    for (const ServerOptions& options : { ServerOptions(), takesIt }) {
        NIBBLER_DATA_ROW(options.known ? "lists it" : "options unknown");
        NIBBLER_VERIFY(!contains(joined(MistralCommand::arguments(fromOld, kModels, options)), "k8-tma"));
        const std::vector<std::string> left = MistralCommand::leftOut(fromOld, options);
        NIBBLER_VERIFY(std::find(left.begin(), left.end(), "--no-k8-tma") == left.end());
    }
    NIBBLER_VERIFY(contains(joined(MistralCommand::arguments(fromOld, kModels, takesIt)), "--prompt-a8 2"));
}

// An older build names the Qwen options it accepts without effect, a line
// of them starting with --copy-wide: not options it takes. What follows the
// sentence is still read.
NIBBLER_TEST_CASE(theIgnoredQwenOptionsAreNotTheServers)
{
    const std::string usage = "nibbler 0.4.11 - the Nibbler server for Mistral 5 Nano\n"
                              "  --host ADDR   x\n  --copy N   x\n";
    const std::string ignored = "Images and video are not served (text only). The Qwen engine's options (--prompt-*,\n"
                                "--copy-wide, --host-cache-gib, --image-*,\n"
                                "--no-vision, --no-image-fetch) are accepted and change nothing (one note);\n"
                                "--snapshots auto keeps Nano's default; --no-kv8 keeps Nano's caches 16-bit.\n";
    const ServerOptions older = ServerOptions::parseHelp(usage + ignored);
    for (const char* flag : { "--copy-wide", "--no-vision", "--no-image-fetch" })
        NIBBLER_VERIFY(!older.supports(flag));
    for (const char* flag : { "--host", "--copy", "--snapshots", "--no-kv8" })
        NIBBLER_VERIFY(older.supports(flag));
    NIBBLER_VERIFY(!contains(joined(MistralCommand::arguments(MistralSettings(), kModels, older)), "--copy-wide"));
    // A build that has it lists it above the sentence.
    const ServerOptions newer = ServerOptions::parseHelp(usage + "  --copy-wide R  x\n" + ignored);
    NIBBLER_VERIFY(newer.supports("--copy-wide"));
}

NIBBLER_TEST_CASE(aServerIsGivenOnlyWhatItTakes)
{
    // A build whose --help lists no MTP and no copy drafts.
    const ServerOptions options = ServerOptions::parseHelp("nibbler 0.4.7 - the Nibbler server for Mistral 5 Nano\n"
                                                           "  --host ADDR   x\n  --port N   x\n  --models DIR  x\n"
                                                           "  --slots N  x\n  --ctx N  x\n  --trunk8  x\n  --kv8  x\n");
    const std::string line = joined(MistralCommand::arguments(MistralSettings(), kModels, options));
    NIBBLER_VERIFY(contains(line, "--trunk8"));
    NIBBLER_VERIFY(contains(line, "--kv8"));
    NIBBLER_VERIFY(!contains(line, "--mtp"));
    NIBBLER_VERIFY(!contains(line, "--copy"));
    const std::vector<std::string> left = MistralCommand::leftOut(MistralSettings(), options);
    NIBBLER_VERIFY(std::find(left.begin(), left.end(), "--mtp") != left.end());
    NIBBLER_VERIFY(std::find(left.begin(), left.end(), "--trunk8") == left.end());
}

// ---------------------------------------------------------------------
// The folders
// ---------------------------------------------------------------------

NIBBLER_TEST_CASE(theProgramIsFoundInTheFolderOrItsBin)
{
    TempDir dir("nibbler-mistral");
    const std::string root = ModelFolder::normalized(dir.path());
    NIBBLER_COMPARE(MistralCheck::findExe(root), std::string());
    writeText(root + "/bin/" + kServerExeName, "x");
    NIBBLER_COMPARE(MistralCheck::findExe(root), root + "/bin/" + kServerExeName);
    // A build's bin picked itself.
    NIBBLER_COMPARE(MistralCheck::findExe(root + "/bin"), root + "/bin/" + kServerExeName);
    writeText(root + "/" + kServerExeName, "x");
    NIBBLER_COMPARE(MistralCheck::findExe(root), root + "/" + kServerExeName);
}

NIBBLER_TEST_CASE(theCheckpointIsCheckedWhereItIs)
{
    TempDir dir("nibbler-mistral");
    const std::string root = ModelFolder::normalized(dir.path());

    MistralCheck::ModelCheck check = MistralCheck::checkModel(root + "/nothing");
    NIBBLER_VERIFY(!check.ok);
    check = MistralCheck::checkModel(root);
    NIBBLER_VERIFY(!check.ok);
    NIBBLER_VERIFY(contains(check.problem, "params.json and tekken.json"));

    // tekken.json alone is not the checkpoint.
    writeText(root + "/tekken.json", "{}");
    check = MistralCheck::checkModel(root);
    NIBBLER_VERIFY(!check.ok);
    NIBBLER_VERIFY(contains(check.problem, "no params.json"));

    // params.json but no weights.
    writeText(root + "/params.json", "{}");
    check = MistralCheck::checkModel(root);
    NIBBLER_VERIFY(!check.ok);
    NIBBLER_VERIFY(contains(check.problem, "no .safetensors"));

    // An index naming a shard that is not there.
    writeText(root + "/consolidated-00001-of-00002.safetensors", std::string(100, 'a'));
    writeText(root + "/consolidated.safetensors.index.json",
              R"({"weight_map": {"a": "consolidated-00001-of-00002.safetensors",
                                 "b": "consolidated-00002-of-00002.safetensors"}})");
    check = MistralCheck::checkModel(root);
    NIBBLER_VERIFY(!check.ok);
    NIBBLER_VERIFY(contains(check.problem, "consolidated-00002-of-00002.safetensors"));

    writeText(root + "/consolidated-00002-of-00002.safetensors", std::string(50, 'b'));
    check = MistralCheck::checkModel(root);
    NIBBLER_VERIFY(check.ok);
    NIBBLER_COMPARE(check.folder, root);
    NIBBLER_COMPARE(check.shards, 2);
    NIBBLER_COMPARE(check.bytes, int64_t(150));

    // A folder holding the checkpoint as the server looks for it.
    const std::string parent = root + "/models";
    writeNanoCheckpoint(parent + "/mistral-5-nano");
    check = MistralCheck::checkModel(parent);
    NIBBLER_VERIFY(check.ok);
    NIBBLER_COMPARE(check.folder, parent + "/mistral-5-nano");

    // A params.json that is no JSON object.
    writeText(root + "/params.json", "[1, 2]");
    NIBBLER_VERIFY(!MistralCheck::checkModel(root).ok);
}

// The 4-bit trunk's calibrated side file: one file of its own repository,
// pinned to a commit with its size and SHA-256, in a folder of its own
// beside the checkpoint's and not in the checkpoint's manifest.
NIBBLER_TEST_CASE(theSideFileIsPinnedToItsCommit)
{
    const ModelManifest side = MistralModel::trunk4Manifest();
    NIBBLER_COMPARE(side.files.size(), size_t(1));
    const ModelFile& file = side.files.front();
    NIBBLER_COMPARE(file.dir, std::string("trunk4"));
    NIBBLER_COMPARE(file.name, std::string("trunk-nvfp4.safetensors"));
    NIBBLER_COMPARE(file.size, int64_t(1870458664));
    const std::string sha = "a3a8325b7ee36ed1e6844ad022fcad57618de66b81c79e5e8b7ce1a3d0ea1a5d";
    NIBBLER_COMPARE(file.sha256, sha);
    NIBBLER_VERIFY(file.accepts(sha));
    NIBBLER_VERIFY(!file.accepts(std::string(64, 'a')));
    NIBBLER_COMPARE(file.url(), std::string("https://huggingface.co/HelgeKeck/Mistral-5-Nano-95B-A7B-Nibbler/resolve/"
                                            "3512efeb65d5dd9aaec680a41f62044f3a192280/trunk-nvfp4.safetensors"));
    for (const ModelFile& model : MistralModel::manifest().files) {
        NIBBLER_VERIFY(model.key() != file.key());
        NIBBLER_VERIFY(model.dir != file.dir);
    }
}

NIBBLER_TEST_CASE(theServerSaysWhatItIs)
{
    // Its usage names Mistral 5 Nano; the Qwen server's does not.
    MistralCheck::ServerProbe probe =
        MistralCheck::readHelp("nibbler 0.4.8 - the Nibbler server for Mistral 5 Nano\n  --trunk8   x\n  --port N  x\n");
    NIBBLER_VERIFY(probe.ok());
    NIBBLER_COMPARE(probe.version, std::string("0.4.8"));
    NIBBLER_VERIFY(probe.options.supports("--trunk8"));
    probe = MistralCheck::readHelp("nibbler - the Nibbler server\n  --port N  x\n");
    NIBBLER_VERIFY(probe.ran);
    NIBBLER_VERIFY(!probe.mistral);
    NIBBLER_VERIFY(contains(probe.problem, "not the Mistral 5 Nano server"));
    probe = MistralCheck::readHelp("");
    NIBBLER_VERIFY(!probe.ran);
}

NIBBLER_TEST_CASE(theStandInsSayWhatTheyAre)
{
    TwoServers two;
    NIBBLER_VERIFY(two.ready);
    MistralCheck::ServerProbe probe = MistralCheck::probe(MistralCheck::findExe(two.nanoFolder));
    NIBBLER_VERIFY(probe.ok());
    NIBBLER_COMPARE(probe.version, std::string("0.4.8"));
    NIBBLER_VERIFY(probe.options.supports("--head-screen"));
    NIBBLER_VERIFY(probe.options.supports("--moe-sparse"));
    // The Qwen stand-in is not the Mistral server.
    probe = MistralCheck::probe(ServerLayout(two.qwenRoot).exe());
    NIBBLER_VERIFY(probe.ran);
    NIBBLER_VERIFY(!probe.ok());
    // Nothing there.
    probe = MistralCheck::probe(two.path() + "/none.exe");
    NIBBLER_VERIFY(!probe.ran);
    NIBBLER_VERIFY(!probe.problem.empty());
}

// ---------------------------------------------------------------------
// The controller with both servers
// ---------------------------------------------------------------------

NIBBLER_TEST_CASE(theMistralServerIsReadFromItsFolders)
{
    NIBBLER_NEEDS_ALL_SERVERS();
    TwoServers two;
    NIBBLER_VERIFY(two.ready);
    two.setUpMistral();
    ServerController controller(two.settings.server());
    NIBBLER_VERIFY(controller.kindInstalled(ServerKind::Qwen));
    NIBBLER_VERIFY(controller.kindInstalled(ServerKind::Mistral));
    NIBBLER_VERIFY(controller.bothInstalled());
    NIBBLER_COMPARE(controller.qwenPort(), two.qwenPort);

    NIBBLER_VERIFY(controller.setKind(ServerKind::Mistral));
    NIBBLER_COMPARE(two.settings.server()->serverKind(), std::string("mistral"));
    const ServerController::Installation& installed = controller.installation();
    NIBBLER_VERIFY(installed.isMistral());
    NIBBLER_VERIFY(installed.serverPresent());
    NIBBLER_VERIFY(installed.modelsComplete());
    NIBBLER_VERIFY(controller.canStart());
    NIBBLER_COMPARE(installed.settings.port, two.nanoPort);
    NIBBLER_COMPARE(controller.servingPort(), two.nanoPort);
    NIBBLER_COMPARE(controller.serverFolder(), two.nanoFolder);
    // Nothing of the Qwen server's: no update from its releases, no plan,
    // no model job, no settings.json.
    NIBBLER_VERIFY(!controller.updateAvailable());
    NIBBLER_VERIFY(!controller.installModels(std::string()));
    NIBBLER_VERIFY(!controller.saveSettings(ServerSettings()));
    controller.checkMemory();
    NIBBLER_VERIFY(!controller.memoryCheckRunning());
    NIBBLER_VERIFY(!controller.memoryPlan());
    // Its --help read (version and options) on a thread.
    NIBBLER_VERIFY(runUntil([&] { return controller.serverOptions().known; }));
    NIBBLER_COMPARE(controller.installation().server.version, std::string("0.4.8"));

    // Its settings saved in the application's, refused on the Qwen port.
    MistralSettings s = controller.mistralSettings();
    s.slots = 4;
    NIBBLER_VERIFY(controller.saveMistralSettings(s));
    NIBBLER_COMPARE(controller.mistralSettings().slots, 4);
    NIBBLER_COMPARE(MistralSettings::fromJson(two.settings.server()->mistralOptions()).slots, 4);
    s.port = two.qwenPort;
    std::string error;
    NIBBLER_VERIFY(!controller.saveMistralSettings(s, &error));
    NIBBLER_VERIFY(contains(error, "Qwen server's"));

    // A model folder that is gone: not ready.
    std::string why;
    NIBBLER_VERIFY(controller.setMistralFolders(two.nanoFolder, two.path() + "/gone", &why));
    NIBBLER_VERIFY(!controller.installation().modelsComplete());
    NIBBLER_VERIFY(!controller.canStart());

    // Forgotten: back to Qwen, the folders untouched.
    NIBBLER_VERIFY(controller.forgetMistral());
    NIBBLER_COMPARE(controller.kind(), ServerKind::Qwen);
    NIBBLER_VERIFY(!controller.kindInstalled(ServerKind::Mistral));
    NIBBLER_VERIFY(Paths::isFile(MistralCheck::findExe(two.nanoFolder)));
}

NIBBLER_TEST_CASE(aSwitchStopsOneServerAndStartsTheOther)
{
    NIBBLER_NEEDS_ALL_SERVERS();
    TwoServers two;
    NIBBLER_VERIFY(two.ready);
    two.setUpMistral();
    ServerController controller(two.settings.server());
    NIBBLER_VERIFY(two.installQwenModel(controller));
    // The options known before the start, as after a while in the app.
    NIBBLER_VERIFY(runUntil([&] { return controller.serverOptions().known; }));

    // Qwen first.
    controller.start();
    NIBBLER_VERIFY(runUntil([&] { return controller.status().state == ServerState::Running; }));
    two.track(controller);
    const int qwenPid = controller.status().pid;

    // To Mistral: Qwen stopped, then the Nano server started with its own
    // command line.
    int kindChanges = 0;
    ScopedConnection connection = controller.kindChanged.connect([&kindChanges] { ++kindChanges; });
    NIBBLER_VERIFY(controller.switchTo(ServerKind::Mistral));
    NIBBLER_VERIFY(controller.switching());
    NIBBLER_VERIFY(!controller.canStart());
    NIBBLER_VERIFY(runUntil([&] {
        return !controller.switching() && controller.status().state == ServerState::Running
            && controller.kind() == ServerKind::Mistral;
    }));
    two.track(controller);
    NIBBLER_VERIFY(kindChanges >= 2);
    NIBBLER_COMPARE(controller.switchError(), std::string());
    NIBBLER_VERIFY(controller.status().pid != qwenPid);
    NIBBLER_COMPARE(controller.servingPort(), two.nanoPort);
    NIBBLER_COMPARE(Http::get("http://127.0.0.1:" + std::to_string(two.qwenPort) + "/health").status, 0);
    NIBBLER_COMPARE(Http::get("http://127.0.0.1:" + std::to_string(two.nanoPort) + "/health").status, 200);
    const std::string log = two.logOfMistral();
    NIBBLER_VERIFY(contains(log, "nibbler: checkpoint " + Paths::toNative(two.nanoModel)));
    NIBBLER_VERIFY(contains(log, "fake: arguments: --port [" + std::to_string(two.nanoPort) + "] --slots [2]"));
    NIBBLER_VERIFY(contains(log, "--trunk8 --head8 --head-screen --mtp [1] --mtp-hot [32768] --copy [32]"));
    NIBBLER_VERIFY(contains(log, "--prompt-a8 [2] --prompt-moe4 --kv8 --moe-sparse"));
    NIBBLER_VERIFY(!contains(log, "--w4-file"));
    NIBBLER_VERIFY(!controller.restartNeeded());

    // A setting changed: a restart is needed, as for the Qwen server.
    MistralSettings s = controller.mistralSettings();
    s.mtp = 2;
    NIBBLER_VERIFY(controller.saveMistralSettings(s));
    NIBBLER_VERIFY(controller.restartNeeded());

    // And back to Qwen.
    NIBBLER_VERIFY(controller.switchTo(ServerKind::Qwen));
    NIBBLER_VERIFY(runUntil([&] {
        return !controller.switching() && controller.status().state == ServerState::Running
            && controller.kind() == ServerKind::Qwen;
    }));
    two.track(controller);
    NIBBLER_COMPARE(controller.servingPort(), two.qwenPort);
    NIBBLER_COMPARE(Http::get("http://127.0.0.1:" + std::to_string(two.nanoPort) + "/health").status, 0);

    controller.stop();
    NIBBLER_VERIFY(runUntil([&] { return controller.status().state == ServerState::Stopped; }));
}

// An older App's "k8Tma": false in the Mistral options: the stand-in as
// the build that lists --no-k8-tma (fake-nano says k8tma) runs without it,
// and the next save drops the key.
NIBBLER_TEST_CASE(anOldTmaKeyGoesToNoServer)
{
    NIBBLER_NEEDS_ALL_SERVERS();
    TwoServers two;
    NIBBLER_VERIFY(two.ready);
    two.setUpMistral();
    writeText(two.nanoFolder + "/bin/fake-nano", "k8tma");
    two.settings.server()->setServerKind("mistral");
    const std::string kept = two.settings.server()->mistralOptions();
    two.settings.server()->setMistralOptions("{\"k8Tma\":false," + kept.substr(1));
    ServerController controller(two.settings.server());
    NIBBLER_VERIFY(runUntil([&] { return controller.serverOptions().known; }));
    NIBBLER_VERIFY(controller.serverOptions().supports("--no-k8-tma"));
    controller.start();
    NIBBLER_VERIFY(runUntil([&] { return controller.status().state == ServerState::Running; }));
    two.track(controller);
    const std::string log = two.logOfMistral();
    NIBBLER_VERIFY(contains(log, "--prompt-a8 [2] --prompt-moe4"));
    NIBBLER_VERIFY(!contains(log, "k8-tma"));
    controller.stop();
    NIBBLER_VERIFY(runUntil([&] { return controller.status().state == ServerState::Stopped; }));

    MistralSettings s = controller.mistralSettings();
    s.mtp = 2;
    NIBBLER_VERIFY(controller.saveMistralSettings(s));
    NIBBLER_VERIFY(!contains(two.settings.server()->mistralOptions(), "k8Tma"));
    NIBBLER_VERIFY(contains(two.settings.server()->mistralOptions(), "\"mtp\":2"));
}

// The options of 2026-12-23 go to a server that lists them (the stand-in
// as that build: fake-nano says current) and to no other: it ends with 2
// at an option it does not know, so running is the proof.
NIBBLER_TEST_CASE(theNewerOptionsGoOnlyToAServerThatTakesThem)
{
    NIBBLER_NEEDS_ALL_SERVERS();
    for (const bool newer : { false, true }) {
        TwoServers two;
        NIBBLER_VERIFY(two.ready);
        two.setUpMistral();
        if (newer)
            writeText(two.nanoFolder + "/bin/fake-nano", "current");
        two.settings.server()->setServerKind("mistral");
        ServerController controller(two.settings.server());
        MistralSettings s = controller.mistralSettings();
        s.ultra = true;
        s.expertS2 = false;
        s.ctxStrict = true;
        s.unknownCallsAsText = true;
        s.imageFetchPrivate = true;
        s.imageSize = 1024;
        s.imageCacheMib = 64;
        NIBBLER_VERIFY(s.copyWide);
        NIBBLER_VERIFY(controller.saveMistralSettings(s));
        NIBBLER_VERIFY(runUntil([&] { return controller.serverOptions().known; }));
        NIBBLER_COMPARE(controller.serverOptions().supports("--mtp-auto"), newer);
        controller.start();
        NIBBLER_VERIFY(runUntil([&] { return controller.status().state == ServerState::Running; }));
        two.track(controller);
        const std::string log = two.logOfMistral();
        for (const char* option : { "--mtp-auto", "--no-expert-s2", "--ctx-strict", "--unknown-calls-as-text",
                                    "--image-fetch-private", "--image-size [1024]", "--image-cache-mib [64]" })
            NIBBLER_COMPARE(contains(log, option), newer);
        NIBBLER_COMPARE(contains(log, "--copy-wide [128]"), newer);
        controller.stop();
        NIBBLER_VERIFY(runUntil([&] { return controller.status().state == ServerState::Stopped; }));
    }
}

// The switches of 2026-12-26 go to a server that lists them (fake-nano says
// router8) and not to the one before it (kvdisk), which would end at them.
NIBBLER_TEST_CASE(theRoutersThePromptFormsAndTheSampledDraftsGoOnlyToAServerThatTakesThem)
{
    NIBBLER_NEEDS_ALL_SERVERS();
    for (const bool newer : { false, true }) {
        NIBBLER_DATA_ROW(newer ? "router8" : "kvdisk");
        TwoServers two;
        NIBBLER_VERIFY(two.ready);
        two.setUpMistral();
        writeText(two.nanoFolder + "/bin/fake-nano", newer ? "router8" : "kvdisk");
        two.settings.server()->setServerKind("mistral");
        ServerController controller(two.settings.server());
        MistralSettings s = controller.mistralSettings();
        s.ultra = true;
        NIBBLER_VERIFY(s.trunk8 && s.kv8 && s.mtp > 0);
        NIBBLER_VERIFY(controller.saveMistralSettings(s));
        NIBBLER_VERIFY(runUntil([&] { return controller.serverOptions().known; }));
        controller.start();
        NIBBLER_VERIFY(runUntil([&] { return controller.status().state == ServerState::Running; }));
        two.track(controller);
        const std::string log = two.logOfMistral();
        for (const char* option : { "--router8", "--prompt-gdpc", "--prompt-dsa8", "--mtp-sample" }) {
            NIBBLER_COMPARE(controller.serverOptions().supports(option), newer);
            NIBBLER_COMPARE(contains(log, option), newer);
        }
        controller.stop();
        NIBBLER_VERIFY(runUntil([&] { return controller.status().state == ServerState::Stopped; }));
    }
}

// The conversations kept across a restart: the server that takes the
// folder (fake-nano says kvdisk) is given it, and a stop asks it for its
// clean stop, in which it would write them.
NIBBLER_TEST_CASE(aStopLetsTheMistralServerKeepItsConversations)
{
    NIBBLER_NEEDS_ALL_SERVERS();
    TwoServers two;
    NIBBLER_VERIFY(two.ready);
    two.setUpMistral();
    writeText(two.nanoFolder + "/bin/fake-nano", "kvdisk");
    two.settings.server()->setServerKind("mistral");
    ServerController controller(two.settings.server());
    MistralSettings s = controller.mistralSettings();
    s.kvDiskDir = two.path() + "/kept";
    s.kvDiskGib = 4;
    NIBBLER_VERIFY(controller.saveMistralSettings(s));
    NIBBLER_VERIFY(runUntil([&] { return controller.serverOptions().known; }));
    NIBBLER_VERIFY(controller.serverOptions().supports("--kv-disk-dir"));
    controller.start();
    NIBBLER_VERIFY(runUntil([&] { return controller.status().state == ServerState::Running; }));
    two.track(controller);
    NIBBLER_VERIFY(contains(two.logOfMistral(),
                            "--kv-disk-dir [" + Paths::toNative(s.kvDiskDir) + "] --kv-disk-gib [4]"));
    NIBBLER_VERIFY(!contains(two.logOfMistral(), "fake: clean stop"));
    controller.stop();
    NIBBLER_VERIFY(runUntil([&] { return controller.status().state == ServerState::Stopped; }));
    NIBBLER_VERIFY(contains(two.logOfMistral(), "fake: clean stop"));
}

// Ultra mode, its 16-bit state and block verification are the Qwen
// server's: a Qwen settings.json with them gives the Nano server none of
// them (the stand-in, which ends at an option it does not know, runs).
NIBBLER_TEST_CASE(theQwenServersUltraModeIsNotGivenToTheNanoServer)
{
    NIBBLER_NEEDS_ALL_SERVERS();
    TwoServers two;
    NIBBLER_VERIFY(two.ready);
    two.setUpMistral();
    writeText(ServerLayout(two.qwenRoot).settingsFile(),
              "{\"port\": " + std::to_string(two.qwenPort)
                  + ", \"ctx\": 4096, \"slots\": 2, \"ultra\": true, \"gdn16\": false, \"blockVerify\": true}");
    two.settings.server()->setServerKind("mistral");
    ServerController controller(two.settings.server());
    NIBBLER_VERIFY(runUntil([&] { return controller.serverOptions().known; }));
    NIBBLER_VERIFY(!controller.serverOptions().supports("--ultra"));
    controller.start();
    NIBBLER_VERIFY(runUntil([&] { return controller.status().state == ServerState::Running; }));
    two.track(controller);
    const std::string log = two.logOfMistral();
    NIBBLER_VERIFY(contains(log, "fake: arguments: --port [" + std::to_string(two.nanoPort) + "]"));
    for (const char* flag : { "--ultra", "--gdn16", "--no-gdn16", "--block-verify", "--no-block-verify" }) {
        NIBBLER_DATA_ROW(flag);
        NIBBLER_VERIFY(!contains(log, flag));
    }
    controller.stop();
    NIBBLER_VERIFY(runUntil([&] { return controller.status().state == ServerState::Stopped; }));
}

NIBBLER_TEST_CASE(aSwitchToAServerWithoutItsModelSaysWhy)
{
    NIBBLER_NEEDS_ALL_SERVERS();
    TwoServers two;
    NIBBLER_VERIFY(two.ready);
    two.setUpMistral();
    two.settings.server()->setMistralModelFolder(two.path() + "/gone");
    ServerController controller(two.settings.server());
    NIBBLER_VERIFY(controller.switchTo(ServerKind::Mistral));
    NIBBLER_VERIFY(!controller.switching());
    NIBBLER_COMPARE(controller.kind(), ServerKind::Mistral);
    NIBBLER_COMPARE(controller.status().state, ServerState::Stopped);
    NIBBLER_VERIFY(contains(controller.switchError(), "Mistral 5 Nano's model files are not all there"));
    // A kind that is not installed is no switch at all.
    NIBBLER_VERIFY(controller.forgetMistral());
    NIBBLER_VERIFY(!controller.switchTo(ServerKind::Mistral));
}

NIBBLER_TEST_CASE(aMistralStartThatFailsSaysWhy)
{
    NIBBLER_NEEDS_ALL_SERVERS();
    TwoServers two;
    NIBBLER_VERIFY(two.ready);
    two.setUpMistral();
    two.settings.server()->setServerKind("mistral");
    ServerController controller(two.settings.server());
    // The checkpoint gone after the check: the server ends at once, with
    // its own reason.
    std::filesystem::remove(Paths::toFsPath(two.nanoModel + "/params.json"));
    writeText(two.nanoModel + "/params.json", "{}");
    std::filesystem::remove(Paths::toFsPath(two.nanoModel + "/tekken.json"));
    controller.start();
    NIBBLER_VERIFY(runUntil([&] { return controller.status().state == ServerState::Failed; }));
    NIBBLER_VERIFY(contains(controller.status().error, "No Mistral 5 Nano checkpoint"));
}
