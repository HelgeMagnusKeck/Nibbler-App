#pragma once

#include "MistralServer.h"
#include "ServerCommand.h"

#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace nibbler {

// The Nibbler server for Nemotron Cascade-3 (ServerKind::Cascade): its
// release installed by the setup or a folder of the user's own, as the
// Mistral 5 Nano server's is, and its model, downloaded by the setup or a
// folder too.

// What it takes, as its --help says.
namespace CascadeLimits {

// 8087 rather than the server's own default, 8086: that is the Mistral
// server's here, and the servers are told apart by their ports.
inline constexpr int kDefaultPort = 8087;
inline constexpr int kCtxMin = 8192;
// The model's own length.
inline constexpr int kCtxMax = 262144;
// Where nothing is chosen, the server's own default: all of it, but on the
// x64 laptop, where a longer one takes the 8 GB GPU's memory from the model.
inline constexpr int kCtxDefault = Machine::kX64 ? 65536 : kCtxMax;
// The context lengths the settings page's slider offers.
inline constexpr std::array<int, 6> kCtxSteps { 8192, 16384, 32768, 65536, 131072, 262144 };
// Requests worked on together, and the steps the settings page's slider
// offers.
inline constexpr int kSlotsMin = 1;
inline constexpr int kSlotsMax = 8;
inline constexpr std::array<int, 4> kSlotSteps { 1, 2, 4, 8 };
inline constexpr int kThinkingLoopMax = 65536;
inline constexpr int kAnswerRoomMin = -1;
inline constexpr int kAnswerRoomMax = 1048576;
inline constexpr int kSnapshotsMin = 1;
inline constexpr int kSnapshotsMax = 256;
inline constexpr int kSnapStrideMax = 262144;
inline constexpr int kHostCacheGibMax = 64;
inline constexpr int kPromptChunkMin = 64;
inline constexpr int kPromptChunkMax = 16384;
inline constexpr int kWarmHoldMax = 3600;
// The rows a wide copy round checks at the most: what each machine's server
// takes. An older one for the N1X takes 64 and says so in its log.
inline constexpr int kCopyWideRows = Machine::kX64 ? 256 : 128;
// Its vocabulary, which a draft model must share.
inline constexpr int kVocabulary = 131072;
// A start takes seconds from a fast disk, minutes from a slow one.
inline constexpr int kStartTimeoutSeconds = 300;
// The checkpoint on Hugging Face, for the page's link.
inline constexpr const char* kModelUrl =
    "https://huggingface.co/Xylolabs/Nemotron-Labs-Cascade-3-30B-A3B-NVFP4";

} // namespace CascadeLimits

// The options of the memory and speed settings below, as its --help names
// them. Servers of 0.4.12 and before list some of them and act on none:
// CascadeCheck::actedOn() leaves those out.
namespace CascadeFlags {
inline constexpr const char* kPlan = "--plan";
inline constexpr const char* kSlots = "--slots";
inline constexpr const char* kSnapshots = "--snapshots";
inline constexpr const char* kSnapStride = "--snap-stride";
inline constexpr const char* kHostCache = "--host-cache-gib";
inline constexpr const char* kNoKv8 = "--no-kv8";
inline constexpr const char* kNoCopy = "--no-copy";
inline constexpr const char* kCopyWide = "--copy-wide";
inline constexpr const char* kDrafterDir = "--drafter-dir";
inline constexpr const char* kPrompt4bit = "--prompt-4bit";
inline constexpr const char* kNoPrompt4bit = "--no-prompt-4bit";
inline constexpr const char* kPromptChunk = "--prompt-chunk";
inline constexpr const char* kWarmHold = "--warm-hold";
inline constexpr const char* kUnknownCalls = "--unknown-calls-as-text";
} // namespace CascadeFlags

// Its start options, kept in the application's own settings: only those
// this engine acts on.
struct CascadeSettings {
    int port = CascadeLimits::kDefaultPort;
    // The context of each request, and how many are worked on together:
    // more than one only on the RTX Spark, where its --help lists --slots.
    int ctx = CascadeLimits::kCtxDefault;
    int slots = 1;
    std::string listen = "127.0.0.1";
    std::string apiKey;
    // The model's name in the API (--alias; empty: the server's own).
    std::string alias;
    // As the other servers': this many equal tokens in a row end the
    // thinking, and the tokens of a thinking request kept for the answer;
    // empty for the server's own.
    std::optional<int> thinkingLoop;
    std::optional<int> answerRoom;
    std::vector<std::string> allowedHosts;
    std::vector<std::string> trustedOrigins;
    // A call to a tool the request does not offer goes out as text.
    bool unknownCallsAsText = false;
    // How many states of conversations it keeps to go on from; empty for
    // the server's own number. One more every so many tokens of a long
    // read; 0 for none. And GiB of RAM for the conversations the GPU's
    // cache gives up; 0 for none.
    std::optional<int> snapshots;
    int snapStride = 0;
    int hostCacheGib = 0;
    // The attention cache as 8-bit codes, half the memory of 16-bit ones.
    bool kv8 = true;
    // Drafts copied from the text itself, checked several a round; the
    // rounds wider while a long copy goes on.
    bool copyDrafts = true;
    bool copyWide = true;
    // Prompts read in 4-bit and 8-bit arithmetic: faster, with slightly
    // different numbers.
    bool prompt4bit = false;
    // Prompt rows a pass, and the seconds the GPU stays awake after a
    // request; empty for the server's own.
    std::optional<int> promptChunk;
    std::optional<int> warmHold;
    // A DFlash 2 draft model's folder, used where it is, and whether it is
    // used: off keeps the folder.
    bool drafter = false;
    std::string drafterDir;
    // As MistralSettings::others.
    std::string others;

    // Whether the draft model is one to start with.
    bool usesDrafter() const { return drafter && !drafterDir.empty(); }

    // As MistralSettings::toJson() and fromJson().
    std::string toJson() const;
    static CascadeSettings fromJson(std::string_view text, std::string* warning = nullptr);

    bool operator==(const CascadeSettings&) const = default;
};

// What is wrong with `settings`, by field; empty for nothing. The ports,
// where above 0: the other servers', which this one must not share.
std::vector<MistralProblem> cascadeProblems(const CascadeSettings& settings, int qwenPort = 0, int mistralPort = 0);

namespace CascadeCommand {

// The arguments after the program: --port, --host, --model-dir and --ctx
// always, then each option set that `options` (its --help) lists. Those of
// CascadeFlags only where the list is known and has them: a server that
// does not know one would not start. `forLog` puts "(hidden)" in the key's
// place.
std::vector<std::string> arguments(const CascadeSettings& settings, const std::string& modelFolder,
                                   const ServerOptions& options, bool forLog = false);
std::string commandLine(const std::string& exe, const CascadeSettings& settings, const std::string& modelFolder,
                        const ServerOptions& options, bool forLog = false);

} // namespace CascadeCommand

// The folders, as the user picks them: checked where they are, never
// copied. The program in a folder is MistralCheck::findExe()'s.
namespace CascadeCheck {

struct ServerProbe {
    // It ran and listed options.
    bool ran = false;
    // It is the Cascade-3 server: its usage names the model.
    bool cascade = false;
    std::string version;
    ServerOptions options;
    // Why it is not usable, in a sentence; "" where it is.
    std::string problem;
    bool ok() const { return ran && cascade; }
};
ServerProbe readHelp(std::string_view helpText);
// Of the options a server lists, those it acts on: all of them, but for
// the servers of 0.4.12 and before, which list the Qwen engine's too and
// ignore them.
ServerOptions actedOn(const ServerOptions& listed);
// Runs `exe --help` (no GPU, no model). Blocking: for a worker thread.
ServerProbe probe(const std::string& exe, int timeoutMs = 10000);

// The checkpoint in `folder`, or in a folder of a known name in it:
// config.json naming the architecture, tokenizer.json, and every shard the
// index names. Quick: names and sizes only.
MistralCheck::ModelCheck checkModel(const std::string& folder);

// What is wrong with `folder` as a DFlash 2 draft model for Cascade-3, in a
// sentence; "" for nothing. Quick: its config.json and the files' names.
std::string drafterProblem(const std::string& folder);

// The draft model in a folder of a known name beside the checkpoint's; ""
// for none.
std::string drafterBeside(const std::string& modelFolder);

} // namespace CascadeCheck

// The server's releases, in its own repository: program-only packages as the
// Mistral server's, Nibbler-Cascade-<version>-win-arm64.zip and -win-x64.zip,
// looked up with MistralRelease's functions.
namespace CascadeRelease {
inline constexpr const char* kLatestUrl =
    "https://api.github.com/repos/HelgeMagnusKeck/Nibbler-Nemotron-Labs-Cascade-3-30B-A3B/releases/latest";
inline constexpr MistralRelease::Program kProgram { "Nibbler-Cascade", "Nibbler for Nemotron Cascade-3",
                                                    "the Nemotron Cascade-3 server" };
} // namespace CascadeRelease

// The checkpoint on Hugging Face, at a fixed commit: public, no token;
// downloaded by ModelInstaller as the other servers' models are. The files
// the server and CascadeCheck read: config.json, tokenizer.json, the index
// and the five shards.
namespace CascadeModel {
inline constexpr const char* kRepo = "Xylolabs/Nemotron-Labs-Cascade-3-30B-A3B-NVFP4";
inline constexpr const char* kCommit = "3775a5601245018a9ee6c21625c84a9e63d8aadc";
// As MistralModel's: the manifest folder, and the folder made in one the
// user picks.
inline constexpr const char* kDir = "cascade-3";
inline constexpr const char* kFolderName = "Xylolabs-Nemotron-Labs-Cascade-3-30B-A3B-NVFP4";
inline constexpr const char* kLicenseUrl =
    "https://huggingface.co/Xylolabs/Nemotron-Labs-Cascade-3-30B-A3B-NVFP4/blob/main/LICENSE";
ModelManifest manifest();

// The DFlash 2 draft model (--drafter-dir), in a repository of its own:
// downloaded as the Mistral server's side file is, into models\<kDraftDir>
// under this server's own folder, never into a folder of the user's.
inline constexpr const char* kDraftRepo = "latencylabs/Nemotron-Labs-Cascade-3-30B-A3B-DFlash2";
inline constexpr const char* kDraftCommit = "4063803b21fb5099d93a05879096a7c38d7fc873";
inline constexpr const char* kDraftDir = "cascade-3-dflash2";
// The folder's name where the user keeps it with other models.
inline constexpr const char* kDraftFolderName = "latencylabs-Nemotron-Labs-Cascade-3-30B-A3B-DFlash2";
inline constexpr const char* kDraftLicenseUrl = "https://openmdw.ai/license/1-1/";
ModelManifest draftManifest();
} // namespace CascadeModel

} // namespace nibbler
