#define NIBBLER_TEST_SUITE "TestCascadeServer"
// Before anything that brings in windows.h: winsock2 has to come first.
#include "TwoServers.h"

#include "NibblerTest.h"

#include "app/ServerController.h"
#include "core/MainThread.h"
#include "core/settings/SettingsManager.h"
#include "core/utils/Paths.h"
#include "net/HttpClient.h"
#include "server/CascadeServer.h"
#include "server/ServerMemory.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

// The Nemotron Cascade-3 server beside the other two: its options kept in
// the application's settings and made into its command line, its folders
// checked, the switch among the three with stand-ins (tests/fake_nibbler,
// told what it is by a file beside it). The last case runs the real server
// and is skipped unless asked for: it takes the GPU.

using namespace nibbler;
using nibbler::test::TempDir;
using nibbler::test::TwoServers;
using nibbler::test::runUntil;
using nibbler::test::writeCascadeCheckpoint;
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

// The options of the Performance and Memory cards, each other than its
// default.
CascadeSettings everything()
{
    CascadeSettings s;
    s.slots = 4;
    s.unknownCallsAsText = true;
    s.snapshots = 12;
    s.snapStride = 8192;
    s.hostCacheGib = 4;
    s.kv8 = false;
    s.copyWide = false;
    s.prompt4bit = true;
    s.promptChunk = 8192;
    s.warmHold = 0;
    s.drafter = true;
    s.drafterDir = "drafts";
    return s;
}

void setVariable(const char* name, const std::string& value)
{
#ifdef _WIN32
    _putenv_s(name, value.c_str());
#else
    value.empty() ? unsetenv(name) : setenv(name, value.c_str(), 1);
#endif
}

std::string startLog(const TwoServers& two)
{
    std::string log;
    Paths::readFile(Paths::appData() + "/logs/cascade-" + std::to_string(two.cascadePort) + ".log", &log);
    return log;
}

// The newer server's --help as it lays its options out: a switch's two
// forms in one line, the text below a long name, the sections' titles.
constexpr const char* kNewHelp = "nibbler 0.4.14 - the Nibbler server for Nemotron Cascade-3\n"
                                 "\nThe server:\n"
                                 "  --port N                 port (8086)\n"
                                 "  --plan                   print what a start with these options takes\n"
                                 "\nReplies:\n"
                                 "  --unknown-calls-as-text\n"
                                 "                           a call to a tool the request does not offer\n"
                                 "\nMemory (--plan shows what each takes):\n"
                                 "  --ctx N                  context in tokens (262144)\n"
                                 "  --kv8, --no-kv8          the conversation cache as 8-bit codes (default on)\n"
                                 "  --snapshots N|auto       resume points (auto: 6)\n"
                                 "  --snap-stride N          a resume point every N tokens\n"
                                 "  --host-cache-gib N       pinned system RAM (0 off); needs a resume point (--snapshots)\n"
                                 "\nPerformance:\n"
                                 "  --copy, --no-copy        speculation from the text itself\n"
                                 "  --prompt-chunk N         largest prompt chunk in tokens (16384)\n"
                                 "  --warm-hold S            keep the GPU at full clocks\n"
                                 "  --adapt-spares N, --no-adapt\n"
                                 "                           free GPU expert blocks\n";

int healthOf(int port)
{
    return Http::get("http://127.0.0.1:" + std::to_string(port) + "/health").status;
}

} // namespace

NIBBLER_INIT_TEST_CASE()
{
    MainThread::adopt();
#ifdef _WIN32
    // Every server this run starts ends with it, however it ends.
    static const HANDLE job = CreateJobObjectW(nullptr, nullptr);
    if (job) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = {};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
        AssignProcessToJobObject(job, GetCurrentProcess());
    }
#endif
}

NIBBLER_TEST_CASE(theKindIsKeptByItsKey)
{
    for (const ServerKind kind : ServerKinds::kAll)
        NIBBLER_COMPARE(ServerKinds::fromKey(ServerKinds::key(kind)), kind);
    NIBBLER_COMPARE(std::string(ServerKinds::key(ServerKind::Cascade)), std::string("cascade"));
    NIBBLER_COMPARE(ServerKinds::fromKey("something"), ServerKinds::kDefault);
}

NIBBLER_TEST_CASE(theSettingsKeepOnlyWhatDiffers)
{
    NIBBLER_COMPARE(CascadeSettings().toJson(), std::string("{}"));
    // The server's own default for the machine: the model's length, and on
    // x64 what leaves the 8 GB GPU room for the model.
    NIBBLER_COMPARE(CascadeSettings().ctx, Machine::kX64 ? 65536 : 262144);
    NIBBLER_COMPARE(CascadeSettings().slots, 1);
    NIBBLER_VERIFY(contains(everything().toJson(), R"("slots":4)"));
    CascadeSettings s;
    s.port = 9000;
    s.ctx = 32768;
    s.listen = "0.0.0.0";
    s.apiKey = "secret";
    s.alias = "me";
    s.thinkingLoop = 0;
    s.answerRoom = -1;
    s.allowedHosts = { "box.local", "*" };
    s.trustedOrigins = { "https://example.com" };
    std::string warning;
    NIBBLER_COMPARE(CascadeSettings::fromJson(everything().toJson(), &warning), everything());
    NIBBLER_COMPARE(warning, std::string());
    NIBBLER_COMPARE(CascadeSettings::fromJson(s.toJson(), &warning), s);
    NIBBLER_COMPARE(warning, std::string());
    NIBBLER_COMPARE(CascadeSettings::fromJson(R"({"port": "x", "ctx": 8192})", &warning).port,
                    CascadeLimits::kDefaultPort);
    NIBBLER_VERIFY(contains(warning, "port"));
    NIBBLER_COMPARE(CascadeSettings::fromJson("no json"), CascadeSettings());
}

// What a newer application kept stays through a save of this one.
NIBBLER_TEST_CASE(aNewerApplicationsSettingsStay)
{
    CascadeSettings s = CascadeSettings::fromJson(R"({"ctx": 8192, "newThing": {"a": [1, 2]}, "other": true})");
    NIBBLER_VERIFY(!s.others.empty());
    s.ctx = 16384;
    const std::string kept = s.toJson();
    NIBBLER_VERIFY(contains(kept, R"("newThing":{"a":[1,2]})") && contains(kept, R"("other":true)"));
    NIBBLER_VERIFY(contains(kept, R"("ctx":16384)"));
    MistralSettings m = MistralSettings::fromJson(R"({"slots": 2, "newThing": 7})");
    NIBBLER_VERIFY(contains(m.toJson(), R"("newThing":7)"));
}

NIBBLER_TEST_CASE(aPortOfItsOwnAndTheModelsContext)
{
    CascadeSettings s;
    NIBBLER_VERIFY(cascadeProblems(s, 8085, 8086).empty());
    NIBBLER_COMPARE(cascadeProblems(s, s.port).size(), std::size_t(1));
    NIBBLER_VERIFY(contains(cascadeProblems(s, 8085, s.port).front().message, "Mistral"));
    s.ctx = CascadeLimits::kCtxMax * 2;
    const std::vector<MistralProblem> tooLong = cascadeProblems(s);
    NIBBLER_COMPARE(tooLong.size(), std::size_t(1));
    NIBBLER_COMPARE(tooLong.front().field, std::string("ctx"));
    MistralSettings m;
    NIBBLER_VERIFY(contains(mistralProblems(m, 8085, m.port).front().message, "Cascade"));
}

NIBBLER_TEST_CASE(theMemoryAndSpeedOptionsAreChecked)
{
    NIBBLER_VERIFY(cascadeProblems(everything()).empty());
    const auto refused = [](void (*change)(CascadeSettings&), const char* field) {
        CascadeSettings s = everything();
        change(s);
        const std::vector<MistralProblem> problems = cascadeProblems(s);
        return problems.size() == 1 && problems.front().field == field && !problems.front().message.empty();
    };
    NIBBLER_VERIFY(refused([](CascadeSettings& s) { s.slots = 0; }, "slots"));
    NIBBLER_VERIFY(refused([](CascadeSettings& s) { s.slots = 9; }, "slots"));
    NIBBLER_VERIFY(refused([](CascadeSettings& s) { s.snapshots = 0; }, "snapshots"));
    NIBBLER_VERIFY(refused([](CascadeSettings& s) { s.snapshots = 257; }, "snapshots"));
    NIBBLER_VERIFY(refused([](CascadeSettings& s) { s.snapStride = -1; }, "snapStride"));
    NIBBLER_VERIFY(refused([](CascadeSettings& s) { s.hostCacheGib = 65; }, "hostCacheGib"));
    NIBBLER_VERIFY(refused([](CascadeSettings& s) { s.promptChunk = 16385; }, "promptChunk"));
    NIBBLER_VERIFY(refused([](CascadeSettings& s) { s.warmHold = -1; }, "warmHold"));
    NIBBLER_VERIFY(refused([](CascadeSettings& s) { s.drafterDir.clear(); }, "drafterDir"));
    CascadeSettings off = everything();
    off.drafter = false;
    off.drafterDir.clear();
    NIBBLER_VERIFY(cascadeProblems(off).empty());
}

// The newer server lists what it acts on; an older one the Qwen engine's
// options too, which it ignores: those are not its own.
NIBBLER_TEST_CASE(theHelpSaysWhatTheServerActsOn)
{
    const CascadeCheck::ServerProbe current = CascadeCheck::readHelp(kNewHelp);
    NIBBLER_VERIFY(current.ok());
    NIBBLER_COMPARE(current.version, std::string("0.4.14"));
    for (const char* flag : { CascadeFlags::kPlan, CascadeFlags::kSnapshots, CascadeFlags::kSnapStride,
                              CascadeFlags::kHostCache, CascadeFlags::kNoKv8, CascadeFlags::kNoCopy,
                              CascadeFlags::kPromptChunk, CascadeFlags::kWarmHold, CascadeFlags::kUnknownCalls }) {
        NIBBLER_DATA_ROW(flag);
        NIBBLER_VERIFY(current.options.supports(flag));
    }
    NIBBLER_VERIFY(!current.options.supports(CascadeFlags::kCopyWide));
    NIBBLER_VERIFY(!current.options.supports(CascadeFlags::kDrafterDir));
    NIBBLER_VERIFY(!current.options.supports(CascadeFlags::kSlots));
    NIBBLER_VERIFY(!MistralCheck::readHelp(kNewHelp).ok());

    TwoServers two;
    NIBBLER_VERIFY(two.ready && two.makeCascade());
    const std::string exe = MistralCheck::findExe(two.cascadeFolder);
    // Listed in full: "--tables-gpu", "--kv8", "--plan", ...
    NIBBLER_VERIFY(MistralCheck::probe(exe).options.supports("--tables-gpu"));
    const ServerOptions older = CascadeCheck::probe(exe).options;
    NIBBLER_COMPARE(older.toText(), std::string("--alias --allowed-host --answer-room --api-key --ctx --host --model-dir "
                                                "--port --prompt-chunk --thinking-loop --trusted-origin --warm-hold"));
    // A list an older application kept says it as well.
    NIBBLER_COMPARE(CascadeCheck::actedOn(MistralCheck::probe(exe).options).toText(), older.toText());
}

NIBBLER_TEST_CASE(theSpeedOptionsGoOnlyToAServerThatHasThem)
{
    const std::string base =
        "--port 8087 --host 127.0.0.1 --model-dir models --ctx " + std::to_string(CascadeLimits::kCtxDefault);
    const CascadeSettings all = everything();
    // Not known yet: nothing on a guess.
    NIBBLER_COMPARE(joined(CascadeCommand::arguments(all, "models", ServerOptions())), base);
    const ServerOptions current = CascadeCheck::readHelp(std::string(kNewHelp) + "  --host ADDR   address\n"
                                                         "  --model-dir DIR  folder\n").options;
    NIBBLER_COMPARE(joined(CascadeCommand::arguments(all, "models", current)),
                    base + " --unknown-calls-as-text --snapshots 12 --snap-stride 8192 --host-cache-gib 4 --no-kv8 "
                           "--prompt-chunk 8192 --warm-hold 0");
    // The defaults are the server's: nothing to say.
    NIBBLER_COMPARE(joined(CascadeCommand::arguments(CascadeSettings(), "models", current)), base);
    CascadeSettings none;
    none.copyDrafts = false;
    NIBBLER_COMPARE(joined(CascadeCommand::arguments(none, "models", current)), base + " --no-copy");

    // The coming one: the wide rounds said either way, the draft model
    // where it is on.
    ServerOptions coming = CascadeCheck::readHelp(std::string(kNewHelp) + "  --copy-wide N  rows\n"
                                                                          "  --drafter-dir DIR  folder\n").options;
    NIBBLER_COMPARE(joined(CascadeCommand::arguments(CascadeSettings(), "models", coming)),
                    base + (Machine::kX64 ? " --copy-wide 256" : " --copy-wide 128"));
    NIBBLER_VERIFY(contains(joined(CascadeCommand::arguments(all, "models", coming)), "--copy-wide 0 --drafter-dir drafts"));
    NIBBLER_COMPARE(joined(CascadeCommand::arguments(none, "models", coming)), base + " --no-copy");
    CascadeSettings off = all;
    off.drafter = false;
    NIBBLER_VERIFY(!contains(joined(CascadeCommand::arguments(off, "models", coming)), "--drafter-dir"));

    // Prompts in 4-bit arithmetic: said either way where the server lists it.
    const ServerOptions four = CascadeCheck::readHelp(std::string(kNewHelp)
                                                      + "  --prompt-4bit, --no-prompt-4bit\n"
                                                        "                           prompts read faster\n").options;
    NIBBLER_COMPARE(joined(CascadeCommand::arguments(CascadeSettings(), "models", four)), base + " --no-prompt-4bit");
    NIBBLER_VERIFY(contains(joined(CascadeCommand::arguments(all, "models", four)), " --prompt-4bit --prompt-chunk 8192"));

    // Requests at once: said where the server lists them, one too.
    const ServerOptions several = CascadeCheck::readHelp(std::string(kNewHelp) + "  --slots N  requests at once\n").options;
    NIBBLER_COMPARE(joined(CascadeCommand::arguments(CascadeSettings(), "models", several)), base + " --slots 1");
    NIBBLER_VERIFY(contains(joined(CascadeCommand::arguments(all, "models", several)), base + " --slots 4 "));

    // The older one: only what it acts on.
    const ServerOptions older = CascadeCheck::actedOn(ServerOptions::fromText(
        "--ctx --host --kv8 --no-kv8 --model-dir --port --prompt-chunk --snapshots --tables-gpu --warm-hold"));
    NIBBLER_COMPARE(joined(CascadeCommand::arguments(all, "models", older)), base + " --prompt-chunk 8192 --warm-hold 0");
}

NIBBLER_TEST_CASE(theDraftModelsFolderIsChecked)
{
    TempDir dir("nibbler cascade drafter");
    const std::string folder = dir.path() + "/drafter";
    NIBBLER_VERIFY(contains(CascadeCheck::drafterProblem(folder), "not there"));
    writeText(folder + "/config.json", R"({"architectures": ["NemotronHForCausalLM"]})");
    NIBBLER_VERIFY(contains(CascadeCheck::drafterProblem(folder), "not a DFlash 2 draft model"));
    writeText(folder + "/config.json", R"({"dflash_config": {}, "vocab_size": 248320})");
    NIBBLER_VERIFY(contains(CascadeCheck::drafterProblem(folder), "another model"));
    writeText(folder + "/config.json", R"({"dflash_config": {}, "vocab_size": 131072})");
    NIBBLER_VERIFY(contains(CascadeCheck::drafterProblem(folder), ".safetensors"));
    writeText(folder + "/model.safetensors", "weights");
    NIBBLER_COMPARE(CascadeCheck::drafterProblem(folder), std::string());

    // Beside the checkpoint, by its repository's name.
    const std::string model = ModelFolder::normalized(dir.path() + "/models/checkpoint");
    const std::string beside = ModelFolder::normalized(dir.path() + "/models/" + CascadeModel::kDraftFolderName);
    NIBBLER_COMPARE(CascadeCheck::drafterBeside(model), std::string());
    writeText(beside + "/config.json", R"({"dflash_config": {}, "vocab_size": 131072})");
    NIBBLER_COMPARE(CascadeCheck::drafterBeside(model), std::string());
    writeText(beside + "/model.safetensors", "weights");
    NIBBLER_COMPARE(CascadeCheck::drafterBeside(model), beside);
    NIBBLER_COMPARE(CascadeCheck::drafterBeside(model + "/"), beside);
    NIBBLER_COMPARE(CascadeCheck::drafterBeside(folder), std::string());
    NIBBLER_COMPARE(CascadeCheck::drafterBeside(""), std::string());
}

NIBBLER_TEST_CASE(theCommandLineHidesTheKeyAndLeavesOutWhatIsNotTaken)
{
    CascadeSettings s;
    s.apiKey = "secret";
    s.thinkingLoop = 64;
    NIBBLER_COMPARE(joined(CascadeCommand::arguments(s, "models", ServerOptions())),
                    "--port 8087 --host 127.0.0.1 --model-dir models --ctx "
                        + std::to_string(CascadeLimits::kCtxDefault) + " --api-key secret --thinking-loop 64");
    NIBBLER_VERIFY(!contains(CascadeCommand::commandLine("nibbler", s, "models", ServerOptions(), true), "secret"));
    const ServerOptions older = CascadeCheck::readHelp("nibbler 0.4.12\n  --port N  port\n  --api-key KEY  key\n").options;
    NIBBLER_VERIFY(older.known);
    NIBBLER_VERIFY(!contains(joined(CascadeCommand::arguments(s, "models", older)), "--thinking-loop"));
}

NIBBLER_TEST_CASE(theModelFolderIsChecked)
{
    TempDir dir("nibbler cascade model");
    const std::string root = dir.path();
    NIBBLER_VERIFY(!CascadeCheck::checkModel(root + "/gone").ok);
    NIBBLER_VERIFY(!CascadeCheck::checkModel(root).ok);
    const std::string folder = root + "/Xylolabs-Nemotron-Labs-Cascade-3-30B-A3B-NVFP4";
    writeCascadeCheckpoint(folder);
    // The folder, or the one it is in.
    MistralCheck::ModelCheck check = CascadeCheck::checkModel(folder);
    NIBBLER_VERIFY(check.ok);
    NIBBLER_COMPARE(check.shards, 2);
    NIBBLER_COMPARE(check.bytes, int64_t(8192));
    NIBBLER_COMPARE(CascadeCheck::checkModel(root).folder, check.folder);
    // A shard the index names is not there.
    std::filesystem::remove(Paths::toFsPath(folder + "/model-00002-of-00002.safetensors"));
    check = CascadeCheck::checkModel(folder);
    NIBBLER_VERIFY(!check.ok);
    NIBBLER_VERIFY(contains(check.problem, "model-00002-of-00002.safetensors"));
    // Another model's checkpoint of the same form.
    writeCascadeCheckpoint(folder);
    writeText(folder + "/config.json", R"({"architectures": ["Qwen4MoeForConditionalGeneration"]})");
    NIBBLER_VERIFY(contains(CascadeCheck::checkModel(folder).problem, "another model"));
}

// The checkpoint the setup downloads: every file with its size and hash, at
// a fixed commit, and what checkModel() looks for among them.
NIBBLER_TEST_CASE(theManifestIsThePublicCheckpoint)
{
    const ModelManifest manifest = CascadeModel::manifest();
    NIBBLER_COMPARE(manifest.files.size(), std::size_t(8));
    int64_t total = 0;
    int shards = 0;
    for (const ModelFile& file : manifest.files) {
        total += file.size;
        shards += file.name.ends_with(".safetensors");
        NIBBLER_COMPARE(file.sha256.size(), std::size_t(64));
        NIBBLER_COMPARE(file.url(), "https://huggingface.co/Xylolabs/Nemotron-Labs-Cascade-3-30B-A3B-NVFP4/resolve/"
                                    "3775a5601245018a9ee6c21625c84a9e63d8aadc/" + file.name);
    }
    NIBBLER_COMPARE(shards, 5);
    NIBBLER_COMPARE(total, int64_t(20952058483));
}

// The draft model's: its own repository and folder, with its licence.
NIBBLER_TEST_CASE(theDraftModelsManifestIsThePublicOne)
{
    const ModelManifest manifest = CascadeModel::draftManifest();
    std::string names;
    int64_t total = 0;
    for (const ModelFile& file : manifest.files) {
        names += file.name + " ";
        total += file.size;
        NIBBLER_COMPARE(file.dir, std::string("cascade-3-dflash2"));
        NIBBLER_COMPARE(file.sha256.size(), std::size_t(64));
        NIBBLER_COMPARE(file.url(), "https://huggingface.co/latencylabs/Nemotron-Labs-Cascade-3-30B-A3B-DFlash2/resolve/"
                                    "4063803b21fb5099d93a05879096a7c38d7fc873/" + file.name);
    }
    NIBBLER_COMPARE(names, std::string("config.json LICENSE NOTICE model.safetensors "));
    NIBBLER_COMPARE(total, int64_t(822985322));
}

NIBBLER_TEST_CASE(theProbeTellsTheServersApart)
{
    TwoServers two;
    NIBBLER_VERIFY(two.ready);
    NIBBLER_VERIFY(two.makeCascade());
    const std::string exe = MistralCheck::findExe(two.cascadeFolder);
    const CascadeCheck::ServerProbe probe = CascadeCheck::probe(exe);
    NIBBLER_VERIFY(probe.ok());
    NIBBLER_COMPARE(probe.version, std::string("0.4.12"));
    NIBBLER_VERIFY(probe.options.supports("--model-dir"));
    NIBBLER_VERIFY(!MistralCheck::probe(exe).ok());
    NIBBLER_VERIFY(!CascadeCheck::probe(MistralCheck::findExe(two.nanoFolder)).ok());
    NIBBLER_VERIFY(!CascadeCheck::probe(ServerLayout(two.qwenRoot).exe()).ok());
    NIBBLER_VERIFY(!CascadeCheck::probe(two.path() + "/none.exe").ok());
    // The one that lists what it acts on.
    writeText(two.cascadeFolder + "/fake-cascade", "draft");
    const CascadeCheck::ServerProbe newer = CascadeCheck::probe(exe);
    NIBBLER_VERIFY(newer.ok());
    NIBBLER_COMPARE(newer.version, std::string("0.4.14"));
    NIBBLER_VERIFY(newer.options.supports(CascadeFlags::kDrafterDir) && newer.options.supports(CascadeFlags::kNoCopy));
    NIBBLER_VERIFY(!MistralCheck::probe(exe).ok());
}

// The plan in the other servers' form, read by the same parser; the older
// server's answer has no figures.
NIBBLER_TEST_CASE(thePlanIsReadAsTheOtherServers)
{
    TwoServers two;
    NIBBLER_VERIFY(two.ready && two.makeCascade("plan"));
    const std::string exe = MistralCheck::findExe(two.cascadeFolder);
    const ServerOptions options = CascadeCheck::probe(exe).options;
    std::string error;
    CascadeSettings s;
    s.ctx = CascadeLimits::kCtxMax;
    s.hostCacheGib = 4;
    const std::optional<MemoryPlan> plan =
        ServerMemory::runPlanWith(exe, CascadeCommand::arguments(s, two.cascadeModel, options), &error);
    NIBBLER_COMPARE(error, std::string());
    NIBBLER_VERIFY(plan.has_value());
    const double gib = 1024.0 * 1024.0 * 1024.0;
    NIBBLER_VERIFY(plan->ok && plan->hasParts);
    NIBBLER_COMPARE(plan->contextTokens, int64_t(262144));
    NIBBLER_COMPARE(plan->slots, 1);
    NIBBLER_COMPARE(plan->snapshots, 6);
    NIBBLER_VERIFY(plan->deviceBytes > 19 * gib && plan->deviceBytes < 21 * gib);
    NIBBLER_VERIFY(plan->pinnedBytes > 4 * gib && plan->pinnedBytes < 6 * gib);
    NIBBLER_COMPARE(plan->minShareGb, 24);

    // Four requests at once, each with a cache of its own.
    writeText(two.cascadeFolder + "/fake-cascade", "slots");
    s.slots = 4;
    const std::optional<MemoryPlan> four = ServerMemory::runPlanWith(
        exe, CascadeCommand::arguments(s, two.cascadeModel, CascadeCheck::probe(exe).options), &error);
    NIBBLER_VERIFY(four && four->ok);
    NIBBLER_COMPARE(four->slots, 4);
    NIBBLER_COMPARE(four->snapshots, 12);
    NIBBLER_COMPARE(four->contextTokens, int64_t(262144));
    NIBBLER_COMPARE(four->engineKvPoolBytes, 4 * plan->engineKvPoolBytes);

    writeText(two.cascadeFolder + "/fake-cascade", "");
    const std::optional<MemoryPlan> older = ServerMemory::runPlanWith(
        exe, { "--port", "8087", "--model-dir", two.cascadeModel, "--ctx", "8192" }, &error);
    NIBBLER_VERIFY(!older || !older->hasParts);
}

// A start right after the application's own: the server's options are not
// known then, and are asked for before the program is given any.
NIBBLER_TEST_CASE(aStartNeverGivesAServerAnOptionItDoesNotKnow)
{
    for (const std::string stage : { "", "plan" }) {
        TwoServers two;
        NIBBLER_VERIFY(two.ready && two.setUpCascade(stage));
        two.settings.server()->setServerKind("cascade");
        CascadeSettings s = everything();
        s.port = two.cascadePort;
        s.ctx = 16384;
        two.settings.server()->setCascadeOptions(s.toJson());
        ServerController controller(two.settings.server());
        NIBBLER_COMPARE(controller.kind(), ServerKind::Cascade);
        NIBBLER_VERIFY(!controller.serverOptions().known);
        controller.start();
        NIBBLER_VERIFY(runUntil([&] {
            return controller.status().state == ServerState::Running || controller.status().state == ServerState::Failed;
        }));
        two.track(controller);
        NIBBLER_COMPARE(controller.status().state, ServerState::Running);
        const std::string log = startLog(two);
        const std::string own = "--model-dir [" + Paths::toNative(two.cascadeModel) + "] --ctx [16384]";
        NIBBLER_VERIFY(contains(log, own));
        if (stage.empty())
            NIBBLER_VERIFY(contains(log, own + " --prompt-chunk [8192] --warm-hold [0]\n")
                           || contains(log, own + " --prompt-chunk [8192] --warm-hold [0]\r\n"));
        else
            NIBBLER_VERIFY(contains(log, own + " --unknown-calls-as-text --snapshots [12] --snap-stride [8192] "
                                               "--host-cache-gib [4] --no-kv8 --prompt-chunk [8192] --warm-hold [0]"));
        // The options in the meantime known: the same start, no restart due.
        NIBBLER_VERIFY(runUntil([&] { return controller.serverOptions().known; }));
        NIBBLER_VERIFY(!controller.restartNeeded());
        s.hostCacheGib = 0;
        NIBBLER_VERIFY(controller.saveCascadeSettings(s));
        controller.stop();
        NIBBLER_VERIFY(runUntil([&] { return controller.status().state == ServerState::Stopped; }));
        // The newer one's clean stop, as the other servers'.
        NIBBLER_COMPARE(contains(startLog(two), "fake: clean stop"), !stage.empty());
    }
}

// What the server takes is known while another one is the active one, and
// after its program changed.
NIBBLER_TEST_CASE(itsOptionsAreKnownWhileAnotherServerIsActive)
{
    NIBBLER_NEEDS_ALL_SERVERS();
    TwoServers two;
    NIBBLER_VERIFY(two.ready && two.setUpCascade("plan"));
    ServerController controller(two.settings.server());
    int probed = 0;
    ScopedConnection connection = controller.cascadeServerProbed.connect(
        [&probed](const std::string&, const CascadeCheck::ServerProbe&) { ++probed; });
    NIBBLER_COMPARE(controller.kind(), ServerKind::Qwen);
    NIBBLER_VERIFY(!controller.cascadeOptions().known);
    NIBBLER_VERIFY(runUntil([&] { return probed == 1; }));
    NIBBLER_VERIFY(controller.cascadeOptions().supports(CascadeFlags::kPlan));
    NIBBLER_COMPARE(probed, 1);
    ServerController next(two.settings.server());
    NIBBLER_VERIFY(next.cascadeOptions().supports(CascadeFlags::kPlan));

    // And its plan, for the setup's last step; by a controller that does
    // not know its options yet too, which asks for them first.
    two.settings.server()->setCascadeServerOptionsOf("");
    ServerController unasked(two.settings.server());
    unasked.checkOwnMemory(ServerKind::Cascade);
    NIBBLER_VERIFY(runUntil([&] { return !unasked.ownMemoryCheckRunning(); }));
    NIBBLER_VERIFY(unasked.ownMemoryPlan(ServerKind::Cascade).has_value());
    int checked = 0;
    ScopedConnection memory = controller.memoryChecked.connect([&checked] { ++checked; });
    controller.checkOwnMemory(ServerKind::Cascade);
    NIBBLER_VERIFY(controller.ownMemoryCheckRunning());
    NIBBLER_VERIFY(runUntil([&] { return !controller.ownMemoryCheckRunning(); }));
    NIBBLER_VERIFY(controller.ownMemoryPlan(ServerKind::Cascade) && controller.ownMemoryPlan(ServerKind::Cascade)->ok);
    NIBBLER_VERIFY(!controller.ownMemoryPlan(ServerKind::Mistral));
    // One that does not fit says why.
    setVariable("FAKE_NIBBLER_PLAN", R"({"format":1,"ok":false,"error":"the GPU has 3.0 GiB free, the model needs 19","need":{"device":1,"deviceWeights":1,"deviceEngine":0,"deviceVision":0,"pinned":0,"pinnedTables":0},"plan":{"context":8192,"slots":1},"advice":{"minShareGb":24,"maxShareGb":48,"text":"set 24 GB"}})");
    controller.checkOwnMemory(ServerKind::Cascade);
    NIBBLER_VERIFY(runUntil([&] { return !controller.ownMemoryCheckRunning(); }));
    setVariable("FAKE_NIBBLER_PLAN", "");
    NIBBLER_VERIFY(controller.ownMemoryPlan(ServerKind::Cascade) && !controller.ownMemoryPlan(ServerKind::Cascade)->ok);
}

// More than one request at once: kept whatever the server, but counted --
// by the benchmark, the stop, the pages -- only where the server takes it;
// after a switch from another server too, whose own list is another.
NIBBLER_TEST_CASE(requestsAtOnceCountWhereTheServerTakesThem)
{
    for (const std::string stage : { "draft", "slots" }) {
        TwoServers two;
        NIBBLER_VERIFY(two.ready && two.setUpCascade(stage));
        CascadeSettings s = CascadeSettings::fromJson(two.settings.server()->cascadeOptions());
        s.slots = 4;
        two.settings.server()->setCascadeOptions(s.toJson());
        const int expected = stage == "slots" ? 4 : 1;
        ServerController controller(two.settings.server());
        NIBBLER_VERIFY(controller.setKind(ServerKind::Cascade));
        NIBBLER_VERIFY(runUntil([&] { return controller.serverOptions().known; }));
        NIBBLER_COMPARE(controller.installation().settings.slots, expected);
        NIBBLER_COMPARE(controller.cascadeSettings().slots, 4);
        // The options known from the start, and a save.
        ServerController next(two.settings.server());
        NIBBLER_COMPARE(next.installation().settings.slots, expected);
        s.slots = 2;
        NIBBLER_VERIFY(next.saveCascadeSettings(s));
        NIBBLER_COMPARE(next.installation().settings.slots, std::min(expected, 2));
        if constexpr (ServerKinds::kSeveral) {
            NIBBLER_VERIFY(next.setKind(ServerKind::Qwen));
            NIBBLER_VERIFY(next.setKind(ServerKind::Cascade));
            NIBBLER_COMPARE(next.installation().settings.slots, std::min(expected, 2));
        }
        next.start();
        NIBBLER_VERIFY(runUntil([&] { return next.status().state == ServerState::Running; }));
        two.track(next);
        NIBBLER_COMPARE(contains(startLog(two), "--slots [2]"), stage == "slots");
        next.stop();
        NIBBLER_VERIFY(runUntil([&] { return next.status().state == ServerState::Stopped; }));
    }
}

// Its program in the application's own folder, but the settings do not
// know it: found, and said to be there.
NIBBLER_TEST_CASE(aServerLeftInItsOwnFolderIsFound)
{
    TwoServers two;
    NIBBLER_VERIFY(two.ready && two.makeCascade());
    ServerController controller(two.settings.server());
    NIBBLER_VERIFY(!controller.cascadeLeftHere());
    const std::string own = controller.cascadeRoot();
    Paths::makePath(own + "/bin");
    std::error_code error;
    std::filesystem::copy_file(Paths::toFsPath(FAKE_NIBBLER_EXE), Paths::toFsPath(own + "/bin/" + kServerExeName), error);
    NIBBLER_VERIFY(!error);
    NIBBLER_VERIFY(controller.cascadeLeftHere());
    NIBBLER_VERIFY(!controller.cascadeInstalledHere());
    NIBBLER_VERIFY(controller.setCascadeFolders(own, two.cascadeModel));
    NIBBLER_VERIFY(!controller.cascadeLeftHere());
    NIBBLER_VERIFY(controller.cascadeInstalledHere());
    // Its updates are the application's then; not one in the user's folder.
    NIBBLER_VERIFY(controller.setKind(ServerKind::Cascade));
    NIBBLER_VERIFY(controller.updatable());
    NIBBLER_VERIFY(controller.setCascadeFolders(two.cascadeFolder, two.cascadeModel));
    NIBBLER_VERIFY(!controller.updatable());
}

NIBBLER_TEST_CASE(itsFoldersAreKeptAndForgotten)
{
    NIBBLER_NEEDS_ALL_SERVERS();
    TwoServers two;
    NIBBLER_VERIFY(two.ready);
    NIBBLER_VERIFY(two.makeCascade());
    two.setUpMistral();
    // The Mistral server on the port this one would have.
    MistralSettings m = MistralSettings::fromJson(two.settings.server()->mistralOptions());
    m.port = CascadeLimits::kDefaultPort;
    two.settings.server()->setMistralOptions(m.toJson());
    ServerController controller(two.settings.server());
    NIBBLER_VERIFY(!controller.kindInstalled(ServerKind::Cascade));
    NIBBLER_VERIFY(!controller.switchTo(ServerKind::Cascade));
    NIBBLER_COMPARE(controller.cascadePort(), 0);
    NIBBLER_VERIFY(controller.setCascadeFolders(two.cascadeFolder, two.cascadeModel));
    NIBBLER_VERIFY(controller.kindInstalled(ServerKind::Cascade));
    NIBBLER_VERIFY(controller.cascadePort() > CascadeLimits::kDefaultPort);

    NIBBLER_VERIFY(controller.setKind(ServerKind::Cascade));
    const ServerController::Installation& installed = controller.installation();
    NIBBLER_VERIFY(installed.isCascade());
    NIBBLER_VERIFY(installed.ready());
    NIBBLER_COMPARE(controller.serverFolder(), two.cascadeFolder);
    NIBBLER_COMPARE(controller.qwenPort(), two.qwenPort);
    // Nothing of the Qwen server's.
    NIBBLER_VERIFY(!controller.updateAvailable());
    NIBBLER_VERIFY(!controller.installModels(std::string()));
    NIBBLER_VERIFY(!controller.saveSettings(ServerSettings()));
    controller.checkMemory();
    NIBBLER_VERIFY(!controller.memoryCheckRunning());
    // Its --help read on a thread, and kept: the next start does not ask.
    NIBBLER_VERIFY(runUntil([&] { return controller.serverOptions().known; }));
    NIBBLER_COMPARE(installed.server.version, std::string("0.4.12"));
    ServerController next(two.settings.server());
    NIBBLER_VERIFY(next.serverOptions().known);
    NIBBLER_COMPARE(next.installation().server.version, std::string("0.4.12"));

    CascadeSettings s = controller.cascadeSettings();
    s.port = two.qwenPort;
    std::string error;
    NIBBLER_VERIFY(!controller.saveCascadeSettings(s, &error));
    NIBBLER_VERIFY(contains(error, "Qwen server's"));

    NIBBLER_VERIFY(controller.forgetCascade());
    NIBBLER_COMPARE(controller.kind(), ServerKind::Qwen);
    NIBBLER_VERIFY(!controller.kindInstalled(ServerKind::Cascade));
    NIBBLER_VERIFY(Paths::isFile(MistralCheck::findExe(two.cascadeFolder)));
}

NIBBLER_TEST_CASE(aSwitchGoesFromEachToAnyOther)
{
    NIBBLER_NEEDS_ALL_SERVERS();
    TwoServers two;
    NIBBLER_VERIFY(two.ready);
    two.setUpMistral();
    NIBBLER_VERIFY(two.setUpCascade());
    ServerController controller(two.settings.server());
    NIBBLER_VERIFY(two.installQwenModel(controller));
    NIBBLER_VERIFY(runUntil([&] { return controller.serverOptions().known; }));
    controller.start();
    NIBBLER_VERIFY(runUntil([&] { return controller.status().state == ServerState::Running; }));
    two.track(controller);

    const auto portOf = [&two](ServerKind kind) {
        return kind == ServerKind::Qwen      ? two.qwenPort
             : kind == ServerKind::Mistral ? two.nanoPort
                                           : two.cascadePort;
    };
    for (const ServerKind to : { ServerKind::Cascade, ServerKind::Mistral, ServerKind::Cascade, ServerKind::Qwen }) {
        const int before = controller.servingPort();
        NIBBLER_VERIFY(controller.switchTo(to));
        NIBBLER_VERIFY(runUntil([&] {
            return !controller.switching() && controller.status().state == ServerState::Running
                && controller.kind() == to;
        }));
        two.track(controller);
        NIBBLER_COMPARE(controller.switchError(), std::string());
        NIBBLER_COMPARE(controller.servingPort(), portOf(to));
        NIBBLER_COMPARE(healthOf(portOf(to)), 200);
        NIBBLER_COMPARE(healthOf(before), 0);
        if (to != ServerKind::Cascade)
            continue;
        std::string log;
        Paths::readFile(Paths::appData() + "/logs/cascade-" + std::to_string(two.cascadePort) + ".log", &log);
        NIBBLER_VERIFY(contains(log, "fake: arguments: --port [" + std::to_string(two.cascadePort)
                                         + "] --host [127.0.0.1] --model-dir [" + Paths::toNative(two.cascadeModel)
                                         + "] --ctx [16384]"));
        CascadeSettings s = controller.cascadeSettings();
        s.ctx = s.ctx == 16384 ? 8192 : 16384;
        NIBBLER_VERIFY(!controller.restartNeeded());
        NIBBLER_VERIFY(controller.saveCascadeSettings(s));
        NIBBLER_VERIFY(controller.restartNeeded());
        s.ctx = 16384;
        NIBBLER_VERIFY(controller.saveCascadeSettings(s));
        NIBBLER_VERIFY(!controller.restartNeeded());
        std::string error;
        NIBBLER_VERIFY(!controller.forgetCascade(&error));
        NIBBLER_VERIFY(!controller.setCascadeFolders({}, {}, &error));
    }
    controller.stop();
    NIBBLER_VERIFY(runUntil([&] { return controller.status().state == ServerState::Stopped; }));
}

#ifdef _WIN32
// The server's public release, looked up on GitHub, downloaded, checked and
// installed as the setup does it: it needs the internet, so only where asked.
NIBBLER_TEST_CASE(theRealReleaseIsInstalled)
{
    const char* asked = std::getenv("NIBBLER_E2E_CASCADE_RELEASE");
    if (!asked || !*asked)
        NIBBLER_SKIP("NIBBLER_E2E_CASCADE_RELEASE not set");
    TwoServers two;
    NIBBLER_VERIFY(two.ready);
    ServerController controller(two.settings.server());
    controller.setCascadeReleaseUrl(CascadeRelease::kLatestUrl);
    controller.fetchCascadeRelease();
    NIBBLER_VERIFY(runUntil([&] { return controller.cascadeReleaseKnown(); }, 30000));
    const auto& lookup = controller.cascadeRelease();
    std::printf("e2e: release %s, %lld bytes %s\n", lookup.release ? lookup.release->version.c_str() : "none",
                lookup.release ? static_cast<long long>(lookup.release->zipSize) : 0LL, lookup.error.c_str());
    NIBBLER_VERIFY(lookup.release.has_value());
    bool finished = false;
    ScopedConnection connection = controller.cascadeInstallFinished.connect([&](const PackageResult& result) {
        finished = true;
        std::printf("e2e: installed %s %s\n", result.ok ? "yes" : "no", result.error.c_str());
        NIBBLER_VERIFY(result.ok);
    });
    NIBBLER_VERIFY(controller.installCascadeServer());
    NIBBLER_VERIFY(runUntil([&] { return finished; }, 60000));
    const std::string exe = controller.cascadeRoot() + "/bin/" + kServerExeName;
    NIBBLER_VERIFY(Paths::isFile(exe));
    const CascadeCheck::ServerProbe probe = CascadeCheck::probe(exe);
    std::printf("e2e: version %s %s\n", probe.version.c_str(), probe.problem.c_str());
    NIBBLER_VERIFY(probe.ok());
}
#endif
// The real server, loaded and unloaded by the application: it takes the
// GPU, so only where both folders are named, and alone.
NIBBLER_TEST_CASE(theRealServerLoadsAnswersAndUnloads)
{
    const char* serverFolder = std::getenv("NIBBLER_E2E_CASCADE_SERVER");
    const char* modelFolder = std::getenv("NIBBLER_E2E_CASCADE_MODEL");
    if (!serverFolder || !modelFolder || !*serverFolder || !*modelFolder)
        NIBBLER_SKIP("NIBBLER_E2E_CASCADE_SERVER and NIBBLER_E2E_CASCADE_MODEL not set");
    TwoServers two;
    NIBBLER_VERIFY(two.ready);
    const int port = nibbler::test::unusedPort();
    ServerController controller(two.settings.server());
    if constexpr (ServerKinds::kSeveral)
        NIBBLER_VERIFY(two.installQwenModel(controller));
    const CascadeCheck::ServerProbe probe = CascadeCheck::probe(MistralCheck::findExe(serverFolder));
    std::printf("e2e: version %s %s\n", probe.version.c_str(), probe.problem.c_str());
    NIBBLER_VERIFY(probe.ok());
    NIBBLER_VERIFY(CascadeCheck::checkModel(modelFolder).ok);
    NIBBLER_VERIFY(controller.setCascadeFolders(serverFolder, modelFolder));
    CascadeSettings s = controller.cascadeSettings();
    s.port = port;
    s.apiKey = "secret";
    // Of the newer servers' own, passed where the server has them.
    s.snapshots = 8;
    s.hostCacheGib = 1;
    s.kv8 = false;
    NIBBLER_VERIFY(controller.saveCascadeSettings(s));
    controller.checkOwnMemory(ServerKind::Cascade);
    NIBBLER_VERIFY(runUntil([&] { return !controller.ownMemoryCheckRunning(); }, 30000));
    if (const std::optional<MemoryPlan>& plan = controller.ownMemoryPlan(ServerKind::Cascade))
        std::printf("e2e: plan %s, %.1f GiB of GPU memory, %.1f pinned, %d snapshots, %d of %d experts on the GPU %s\n",
                    plan->ok ? "ok" : "no", plan->deviceBytes / 1073741824.0, plan->pinnedBytes / 1073741824.0,
                    plan->snapshots, plan->expertsGpu, plan->expertsTotal, plan->error.c_str());

    // Qwen's stand-in first, then the switch to the real one; where there
    // is no other server, a plain start.
    controller.start();
    if constexpr (ServerKinds::kSeveral) {
        NIBBLER_VERIFY(runUntil([&] { return controller.status().state == ServerState::Running; }));
        two.track(controller);
        NIBBLER_VERIFY(controller.switchTo(ServerKind::Cascade));
    }
    double seen = -1;
    NIBBLER_VERIFY(runUntil(
        [&] {
            seen = std::max(seen, controller.status().loadProgress);
            return !controller.switching()
                && (controller.status().state == ServerState::Running
                    || controller.status().state == ServerState::Failed);
        },
        CascadeLimits::kStartTimeoutSeconds * 1000));
    two.track(controller);
    std::printf("e2e: %s after %.1f s, progress seen up to %.2f %s\n",
                controller.status().state == ServerState::Running ? "running" : "not running",
                controller.status().loadSeconds, seen, controller.status().error.c_str());
    NIBBLER_COMPARE(controller.status().state, ServerState::Running);
    const auto ask = [&](const std::string& question, int tokens) {
        std::string answer;
        Http::StreamOptions stream;
        stream.headers = { { "Authorization", "Bearer secret" } };
        stream.onData = [&answer](const char* data, size_t size) { answer.append(data, size); };
        const Http::Response chat =
            Http::postStream("http://127.0.0.1:" + std::to_string(port) + "/v1/chat/completions",
                             R"({"messages":[{"role":"user","content":")" + question + R"("}],"max_tokens":)"
                                 + std::to_string(tokens) + "}",
                             stream);
        std::printf("e2e: chat %d %s\n", chat.status, answer.substr(0, 500).c_str());
        return chat.status == 200 && !answer.empty();
    };
    NIBBLER_VERIFY(ask("Say hello in five words.", 200));
    // The flyout's figures, as the application polls them.
    NIBBLER_VERIFY(runUntil([&] { return controller.stats().reachable; }, 5000));
    const auto stopped = [&] {
        controller.stop();
        const bool done = runUntil([&] { return controller.status().state == ServerState::Stopped; }, 60000);
        std::printf("e2e: stopped, %s\n", controller.status().error.c_str());
        return done && healthOf(port) == 0;
    };
    NIBBLER_VERIFY(stopped());

    // Once more with the draft model, from its folder.
    const char* draftFolder = std::getenv("NIBBLER_E2E_CASCADE_DRAFT");
    if (!draftFolder || !*draftFolder)
        return;
    NIBBLER_VERIFY(probe.options.supports(CascadeFlags::kDrafterDir));
    NIBBLER_COMPARE(CascadeCheck::drafterProblem(draftFolder), std::string());
    s.drafter = true;
    s.drafterDir = ModelFolder::normalized(draftFolder);
    NIBBLER_VERIFY(controller.saveCascadeSettings(s));
    controller.checkOwnMemory(ServerKind::Cascade);
    NIBBLER_VERIFY(runUntil([&] { return !controller.ownMemoryCheckRunning(); }, 30000));
    if (const std::optional<MemoryPlan>& plan = controller.ownMemoryPlan(ServerKind::Cascade))
        std::printf("e2e: plan with the draft model %s, it takes %.2f GiB of GPU memory\n", plan->ok ? "ok" : "no",
                    plan->engineDrafterBytes / 1073741824.0);
    controller.start();
    NIBBLER_VERIFY(runUntil(
        [&] {
            return controller.status().state == ServerState::Running
                || controller.status().state == ServerState::Failed;
        },
        CascadeLimits::kStartTimeoutSeconds * 1000));
    two.track(controller);
    std::printf("e2e: with the draft model: %s after %.1f s %s\n",
                controller.status().state == ServerState::Running ? "running" : "not running",
                controller.status().loadSeconds, controller.status().error.c_str());
    NIBBLER_COMPARE(controller.status().state, ServerState::Running);
    std::string log;
    Paths::readFile(Paths::appData() + "/logs/cascade-" + std::to_string(port) + ".log", &log);
    for (size_t at = log.find("draft"); at != std::string::npos; at = log.find("draft", log.find('\n', at)))
        std::printf("e2e: log: %s\n", log.substr(at, log.find('\n', at) - at).c_str());
    // The server goes on without one it cannot use, and says so.
    NIBBLER_VERIFY(!contains(log, "no draft model"));
    NIBBLER_VERIFY(ask("Write a C++ function that reverses a string.", 300));
    NIBBLER_VERIFY(stopped());
}
