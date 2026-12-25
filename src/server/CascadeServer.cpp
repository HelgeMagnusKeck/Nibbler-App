#include "CascadeServer.h"

#include "ConsoleProgram.h"
#include "KeptSettings.h"
#include "ModelInstaller.h"
#include "ServerLayout.h"
#include "core/utils/Paths.h"
#include "core/utils/StringUtils.h"

#include <algorithm>
#include <filesystem>
#include <system_error>
#include <utility>

namespace nibbler {

using Json = nlohmann::json;
using OrderedJson = nlohmann::ordered_json;
using KeptSettings::put;

// ---------------------------------------------------------------------
// CascadeSettings
// ---------------------------------------------------------------------

std::string CascadeSettings::toJson() const
{
    const CascadeSettings d;
    OrderedJson out = OrderedJson::object();
    put(out, "port", port, d.port);
    put(out, "ctx", ctx, d.ctx);
    put(out, "slots", slots, d.slots);
    put(out, "listen", listen, d.listen);
    put(out, "apiKey", apiKey, d.apiKey);
    put(out, "alias", alias, d.alias);
    put(out, "thinkingLoop", thinkingLoop, d.thinkingLoop);
    put(out, "answerRoom", answerRoom, d.answerRoom);
    put(out, "allowedHosts", allowedHosts, d.allowedHosts);
    put(out, "trustedOrigins", trustedOrigins, d.trustedOrigins);
    put(out, "unknownCallsAsText", unknownCallsAsText, d.unknownCallsAsText);
    put(out, "snapshots", snapshots, d.snapshots);
    put(out, "snapStride", snapStride, d.snapStride);
    put(out, "hostCacheGib", hostCacheGib, d.hostCacheGib);
    put(out, "kv8", kv8, d.kv8);
    put(out, "copyDrafts", copyDrafts, d.copyDrafts);
    put(out, "copyWide", copyWide, d.copyWide);
    put(out, "prompt4bit", prompt4bit, d.prompt4bit);
    put(out, "promptChunk", promptChunk, d.promptChunk);
    put(out, "warmHold", warmHold, d.warmHold);
    put(out, "drafter", drafter, d.drafter);
    put(out, "drafterDir", drafterDir, d.drafterDir);
    KeptSettings::putOthers(out, others);
    return out.dump();
}

CascadeSettings CascadeSettings::fromJson(std::string_view text, std::string* warning)
{
    CascadeSettings s;
    if (warning)
        warning->clear();
    if (trimmed(text).empty())
        return s;
    const Json object = Json::parse(text, nullptr, false);
    if (!object.is_object()) {
        if (warning)
            *warning = "not a JSON object";
        return s;
    }
    std::string wrong;
    KeptSettings::Reader r { object, &wrong };
    r.read("port", s.port);
    r.read("ctx", s.ctx);
    r.read("slots", s.slots);
    r.read("listen", s.listen);
    r.read("apiKey", s.apiKey);
    r.read("alias", s.alias);
    r.read("thinkingLoop", s.thinkingLoop);
    r.read("answerRoom", s.answerRoom);
    r.read("allowedHosts", s.allowedHosts);
    r.read("trustedOrigins", s.trustedOrigins);
    r.read("unknownCallsAsText", s.unknownCallsAsText);
    r.read("snapshots", s.snapshots);
    r.read("snapStride", s.snapStride);
    r.read("hostCacheGib", s.hostCacheGib);
    r.read("kv8", s.kv8);
    r.read("copyDrafts", s.copyDrafts);
    r.read("copyWide", s.copyWide);
    r.read("prompt4bit", s.prompt4bit);
    r.read("promptChunk", s.promptChunk);
    r.read("warmHold", s.warmHold);
    r.read("drafter", s.drafter);
    r.read("drafterDir", s.drafterDir);
    s.drafterDir = trimmed(s.drafterDir);
    s.others = r.others();
    if (warning && !wrong.empty())
        *warning = "not as the setting takes it, the default used: " + wrong;
    return s;
}

std::vector<MistralProblem> cascadeProblems(const CascadeSettings& s, int qwenPort, int mistralPort)
{
    using namespace CascadeLimits;
    std::vector<MistralProblem> out;
    const auto add = [&out](const char* field, std::string message) { out.push_back({ field, std::move(message) }); };
    if (s.port < 1 || s.port > 65535)
        add("port", "A port is a number from 1 to 65535.");
    else if (qwenPort > 0 && s.port == qwenPort)
        add("port", format("Port %d is the Qwen server's. Each server needs a port of its own.", s.port));
    else if (mistralPort > 0 && s.port == mistralPort)
        add("port", format("Port %d is the Mistral server's. Each server needs a port of its own.", s.port));
    if (s.ctx < kCtxMin || s.ctx > kCtxMax)
        add("ctx", format("The context takes %d to %d tokens.", kCtxMin, kCtxMax));
    if (s.slots < kSlotsMin || s.slots > kSlotsMax)
        add("slots", format("Requests at once: %d to %d.", kSlotsMin, kSlotsMax));
    if (trimmed(s.listen).empty())
        add("listen", "The server needs an address to listen on.");
    if (s.thinkingLoop && (*s.thinkingLoop < 0 || *s.thinkingLoop > kThinkingLoopMax))
        add("thinkingLoop", format("The thinking loop takes 0 to %d tokens (0: never).", kThinkingLoopMax));
    if (s.answerRoom && (*s.answerRoom < kAnswerRoomMin || *s.answerRoom > kAnswerRoomMax))
        add("answerRoom", format("The answer room takes %d to %d tokens.", kAnswerRoomMin, kAnswerRoomMax));
    if (s.snapshots && (*s.snapshots < kSnapshotsMin || *s.snapshots > kSnapshotsMax))
        add("snapshots", format("The snapshots take %d to %d.", kSnapshotsMin, kSnapshotsMax));
    if (s.snapStride < 0 || s.snapStride > kSnapStrideMax)
        add("snapStride", format("The snapshot stride takes 0 to %d tokens (0: off).", kSnapStrideMax));
    if (s.hostCacheGib < 0 || s.hostCacheGib > kHostCacheGibMax)
        add("hostCacheGib", format("Conversations in RAM take 0 to %d GiB.", kHostCacheGibMax));
    if (s.promptChunk && (*s.promptChunk < kPromptChunkMin || *s.promptChunk > kPromptChunkMax))
        add("promptChunk", format("The prompt rows per pass take %d to %d.", kPromptChunkMin, kPromptChunkMax));
    if (s.warmHold && (*s.warmHold < 0 || *s.warmHold > kWarmHoldMax))
        add("warmHold", format("The GPU stays awake for 0 to %d seconds.", kWarmHoldMax));
    if (s.drafter && s.drafterDir.empty())
        add("drafterDir", "Download the draft model or choose its folder, or turn the draft model off.");
    return out;
}

// ---------------------------------------------------------------------
// CascadeCommand
// ---------------------------------------------------------------------

std::vector<std::string> CascadeCommand::arguments(const CascadeSettings& s, const std::string& modelFolder,
                                                   const ServerOptions& options, bool forLog)
{
    std::vector<std::string> out { "--port",      std::to_string(s.port),
                                   "--host",      s.listen,
                                   "--model-dir", Paths::toNative(modelFolder),
                                   "--ctx",       std::to_string(s.ctx) };
    const auto add = [&out, &options](const char* flag, const std::string& value) {
        // An option it does not know would end it.
        if (options.known && !options.supports(flag))
            return;
        out.push_back(flag);
        out.push_back(value);
    };
    if (!s.apiKey.empty())
        add("--api-key", forLog ? std::string("(hidden)") : s.apiKey);
    if (!s.alias.empty())
        add("--alias", s.alias);
    if (s.thinkingLoop)
        add("--thinking-loop", std::to_string(*s.thinkingLoop));
    if (s.answerRoom)
        add("--answer-room", std::to_string(*s.answerRoom));
    for (const std::string& host : s.allowedHosts)
        add("--allowed-host", host);
    for (const std::string& origin : s.trustedOrigins)
        add("--trusted-origin", origin);
    // The newer servers' own: never passed on a guess.
    if (!options.known)
        return out;
    const auto turn = [&out, &options](const char* flag) {
        if (options.supports(flag))
            out.push_back(flag);
    };
    add(CascadeFlags::kSlots, std::to_string(s.slots));
    if (s.unknownCallsAsText)
        turn(CascadeFlags::kUnknownCalls);
    if (s.snapshots)
        add(CascadeFlags::kSnapshots, std::to_string(*s.snapshots));
    if (s.snapStride > 0)
        add(CascadeFlags::kSnapStride, std::to_string(s.snapStride));
    if (s.hostCacheGib > 0)
        add(CascadeFlags::kHostCache, std::to_string(s.hostCacheGib));
    if (!s.kv8)
        turn(CascadeFlags::kNoKv8);
    if (!s.copyDrafts)
        turn(CascadeFlags::kNoCopy);
    // Said either way: which the server does unasked is its own affair.
    if (s.copyDrafts)
        add(CascadeFlags::kCopyWide, std::to_string(s.copyWide ? CascadeLimits::kCopyWideRows : 0));
    if (s.usesDrafter())
        add(CascadeFlags::kDrafterDir, Paths::toNative(s.drafterDir));
    // Said either way, as the wide rounds.
    turn(s.prompt4bit ? CascadeFlags::kPrompt4bit : CascadeFlags::kNoPrompt4bit);
    if (s.promptChunk)
        add(CascadeFlags::kPromptChunk, std::to_string(*s.promptChunk));
    if (s.warmHold)
        add(CascadeFlags::kWarmHold, std::to_string(*s.warmHold));
    return out;
}

std::string CascadeCommand::commandLine(const std::string& exe, const CascadeSettings& settings,
                                        const std::string& modelFolder, const ServerOptions& options, bool forLog)
{
    std::string line = ConsoleProgram::quoteArgument(Paths::toNative(exe));
    for (const std::string& argument : arguments(settings, modelFolder, options, forLog))
        line += " " + ConsoleProgram::quoteArgument(argument);
    return line;
}

// ---------------------------------------------------------------------
// CascadeCheck
// ---------------------------------------------------------------------

CascadeCheck::ServerProbe CascadeCheck::readHelp(std::string_view helpText)
{
    // The options and the version as every Nibbler server lists them.
    const MistralCheck::ServerProbe read = MistralCheck::readHelp(helpText);
    ServerProbe probe;
    probe.ran = read.ran;
    probe.version = read.version;
    probe.options = actedOn(read.options);
    // In the first line; up to 0.4.12 that reads as the Qwen server's, and
    // only the options that are this engine's alone name the model.
    probe.cascade = helpText.find("Cascade-3") != std::string_view::npos;
    if (!probe.ran)
        probe.problem = "The program's --help listed no options: it is not a Nibbler server.";
    else if (!probe.cascade)
        probe.problem = "This is not the Nemotron Cascade-3 server: its --help does not name Cascade-3.";
    return probe;
}

ServerOptions CascadeCheck::actedOn(const ServerOptions& listed)
{
    // An option of the Qwen engine alone gives the older ones away: the
    // newer ones list what they act on. Told by the list rather than the
    // version, so that a list kept by an older application is read right.
    if (!listed.supports("--tables-gpu"))
        return listed;
    static constexpr const char* kOlder[] = {
        "--alias",     "--allowed-host", "--answer-room",   "--api-key",        "--ctx",      "--host",
        "--model-dir", "--port",         "--prompt-chunk",  "--thinking-loop",  "--trusted-origin",
        "--warm-hold",
    };
    ServerOptions out;
    out.known = listed.known;
    for (const std::string& flag : listed.flags)
        if (std::find(std::begin(kOlder), std::end(kOlder), flag) != std::end(kOlder))
            out.flags.push_back(flag);
    return out;
}

CascadeCheck::ServerProbe CascadeCheck::probe(const std::string& exe, int timeoutMs)
{
    ServerProbe probe;
    if (exe.empty() || !Paths::isFile(exe)) {
        probe.problem = std::string("There is no ") + kServerExeName + " in this folder or its bin folder.";
        return probe;
    }
    ConsoleProgram::Options run;
    run.timeoutMs = timeoutMs;
    run.captureErrors = true;
    run.maxOutputBytes = 256 * 1024;
    const ConsoleProgram::Result result = ConsoleProgram::run(exe, { "--help" }, run);
    if (!result.started || result.timedOut) {
        probe.problem = std::string(kServerExeName) + " --help did not run"
                      + (result.error.empty() ? std::string(".") : ": " + result.error);
        return probe;
    }
    return readHelp(result.output);
}

namespace {

// The names the checkpoint's folder has where a folder above it is picked:
// the repository's, with and without its owner, and the server's own.
constexpr const char* kCheckpointNames[] = { "Xylolabs-Nemotron-Labs-Cascade-3-30B-A3B-NVFP4",
                                             "Nemotron-Labs-Cascade-3-30B-A3B-NVFP4", "cascade3-nvfp4" };

// The same for the draft model's folder, looked for beside the checkpoint's.
constexpr const char* kDrafterNames[] = { CascadeModel::kDraftFolderName, "Nemotron-Labs-Cascade-3-30B-A3B-DFlash2",
                                          CascadeModel::kDraftDir };

bool hasCheckpoint(const std::string& folder)
{
    return Paths::isFile(folder + "/config.json") && Paths::isFile(folder + "/tokenizer.json");
}

// Whether config.json is this model's: its architecture's name.
bool isNemotronH(const std::string& folder)
{
    std::string text;
    if (!Paths::readFile(folder + "/config.json", &text))
        return false;
    const Json config = Json::parse(text, nullptr, false);
    const auto names = config.is_object() ? config.find("architectures") : config.end();
    return config.is_object() && names != config.end() && names->is_array()
        && std::any_of(names->begin(), names->end(), [](const Json& name) {
               return name.is_string() && name.get<std::string>().starts_with("NemotronH");
           });
}

} // namespace

MistralCheck::ModelCheck CascadeCheck::checkModel(const std::string& picked)
{
    MistralCheck::ModelCheck check;
    std::error_code error;
    if (picked.empty() || !std::filesystem::is_directory(Paths::toFsPath(picked), error)) {
        check.problem = "The model folder is not there.";
        return check;
    }
    const std::string root = ModelFolder::normalized(picked);
    std::string folder = hasCheckpoint(root) ? root : std::string();
    for (const char* name : kCheckpointNames)
        if (folder.empty() && hasCheckpoint(root + "/" + name))
            folder = root + "/" + name;
    if (folder.empty()) {
        check.problem = "This is not the Nemotron Cascade-3 checkpoint: it needs config.json and tokenizer.json.";
        return check;
    }
    if (!isNemotronH(folder)) {
        check.problem = "This folder holds another model: its config.json is not Nemotron Cascade-3's.";
        return check;
    }
    check.folder = folder;
    MistralCheck::checkShards(check);
    return check;
}

std::string CascadeCheck::drafterProblem(const std::string& picked)
{
    const std::string folder = ModelFolder::normalized(picked);
    std::error_code error;
    if (folder.empty() || !std::filesystem::is_directory(Paths::toFsPath(folder), error))
        return "The draft model's folder is not there.";
    std::string text;
    const Json config = Paths::readFile(folder + "/config.json", &text) ? Json::parse(text, nullptr, false) : Json();
    if (!config.is_object() || !config.contains("dflash_config"))
        return "This is not a DFlash 2 draft model: its config.json does not say so.";
    // The model's own words: drafts of another vocabulary mean nothing to it.
    const auto words = config.find("vocab_size");
    if (words != config.end() && words->is_number_integer() && words->get<int64_t>() != CascadeLimits::kVocabulary)
        return "This draft model was made for another model, not Nemotron Cascade-3.";
    for (const auto& entry : std::filesystem::directory_iterator(Paths::toFsPath(folder), error))
        if (toLower(Paths::fromFsPath(entry.path().filename())).ends_with(".safetensors"))
            return {};
    return "The draft model's .safetensors file is not in this folder.";
}

std::string CascadeCheck::drafterBeside(const std::string& modelFolder)
{
    if (modelFolder.empty())
        return {};
    const std::string above = Paths::parentDir(ModelFolder::normalized(modelFolder));
    for (const char* name : kDrafterNames)
        if (const std::string folder = above + "/" + name; !above.empty() && drafterProblem(folder).empty())
            return folder;
    return {};
}

ModelManifest CascadeModel::manifest()
{
    // As the repository has them at kCommit: the LFS SHA-256s the Hub gives,
    // and for the two files that are not in LFS their own, hashed once.
    return ModelManifest::ofRepo(kDir, kRepo, kCommit, {
        { "config.json", 9849, "97027588a5b820804ac6868dc0997f38233df89db97d995b9ee88c9af0460085" },
        { "tokenizer.json", 17078326, "3e2ca77237bf38244493a2cc8259ee308923fe008459f886178a523b981f66f8" },
        { "model.safetensors.index.json", 2377636,
          "93ad11282954aca87a246a28276a9a552452b23d247c1b8eb88762f13ce0d609" },
        { "model-00001-of-00005.safetensors", 4799803840LL,
          "8b4675d4d441d9208e6d83cbc78d3201b61580b3a350cfa4a6f8c2b6377fa351" },
        { "model-00002-of-00005.safetensors", 4799025240LL,
          "9bb27a746226b96194f984aef66ce96994b7238f37f7a321ab7e4d374e35d4bf" },
        { "model-00003-of-00005.safetensors", 4799025408LL,
          "60bbd08d28b0a579ac7a167ece4ba63eb911aad83f6254d6e63346f962510fea" },
        { "model-00004-of-00005.safetensors", 4799728768LL,
          "f1fd5e4c25a13f4ffcd8f86db5cbcb873b623b9f2e9710d7a4f4e0a95f39b190" },
        { "model-00005-of-00005.safetensors", 1735009416LL,
          "9b3595d5ffa274cab7812f92ea63d51e7be288de2df2a21bbb977147fd7d99f7" },
    });
}

ModelManifest CascadeModel::draftManifest()
{
    // As manifest()'s: the weights' SHA-256 is the Hub's, the others' their
    // own. The licence and its notice come with the weights they are for.
    return ModelManifest::ofRepo(kDraftDir, kDraftRepo, kDraftCommit, {
        { "config.json", 1231, "8026a26f71e02c5d557633bb08c6000d0ddc7d896db11f409dd57654e50e9d60" },
        { "LICENSE", 2619, "dd6b7d50e7d7f8ce3fb28487011c6a324d812e0315ed7c6f34f2a9048932b3bf" },
        { "NOTICE", 816, "b03e21c200da715c7a421296d5689485cac097b9bab3ea1ec2dc8758fc284ca8" },
        { "model.safetensors", 822980656, "9621d94af3db2a09465c1437717e2d0e385c6e6f5da755207b2529cb50baa419" },
    });
}

} // namespace nibbler
