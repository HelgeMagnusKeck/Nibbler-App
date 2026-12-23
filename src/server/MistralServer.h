#pragma once

#include "ModelManifest.h"
#include "ServerCommand.h"
#include "ServerRelease.h"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace nibbler {

// Which server the application runs: the Nibbler server for Qwen4-35B-A3B,
// which it installs from its releases, or the one for Mistral 5 Nano,
// which the user has as a folder of their own (built, or unpacked). Both
// take the GPU's memory nearly whole, so one runs at a time.
enum class ServerKind { Qwen, Mistral };

namespace ServerKinds {

// As the application's settings keep it: "qwen", "mistral". Anything
// else -- nothing kept, by an application from before the choice -- is
// Qwen, which every installation had until then.
const char* key(ServerKind kind);
ServerKind fromKey(std::string_view key);
// The model, as the pages name it.
const char* modelName(ServerKind kind);
// The other one.
inline ServerKind other(ServerKind kind)
{
    return kind == ServerKind::Qwen ? ServerKind::Mistral : ServerKind::Qwen;
}

} // namespace ServerKinds

// What the Mistral 5 Nano server takes, as its --help says.
namespace MistralLimits {

// The server's own port, 8086: the Qwen server keeps 8085, and the two are
// told apart by their ports (a server on the other's port would be taken
// for it), so the settings refuse the Qwen server's port.
inline constexpr int kDefaultPort = 8086;
// Asked for; the engine fits it to the free GPU memory at start (a
// multiple of 4096, at least 8192) and says what it took.
inline constexpr int kCtxMin = 8192;
inline constexpr int kCtxMax = 2097152;
// The context lengths the settings page's slider offers, 8K to 2M tokens.
inline constexpr std::array<int, 9> kCtxSteps { 8192,   16384,  32768,   65536,  131072,
                                                262144, 524288, 1048576, 2097152 };
inline constexpr int kSlotsMin = 1;
inline constexpr int kSlotsMax = 32;
inline constexpr int kSnapshotsMax = 8;
inline constexpr int kMtpMax = 3;
inline constexpr int kMtpHotMax = 131072;
inline constexpr int kCopyMin = 2;
inline constexpr int kCopyMax = 32;
inline constexpr int kPromptRowsMax = 16384;
inline constexpr int kSnapStrideMax = 1048576;
inline constexpr int kThinkingLoopMax = 65536;
inline constexpr int kAnswerRoomMin = -1;
inline constexpr int kAnswerRoomMax = 1048576;
// The rows a wide copy window may verify (--copy-wide), and the copy
// drafts it needs: the engine widens only a copy that kept 16 or more.
inline constexpr int kCopyWideRows = 128;
inline constexpr int kCopyWideMinCopy = 16;
// The longer side of a picture (--image-size) and the encoder rows' cache
// (--image-cache-mib), as the server checks them.
inline constexpr int kImageSizeMin = 28;
inline constexpr int kImageSizeMax = 1540;
inline constexpr int kImageCacheMibMin = 16;
inline constexpr int kImageCacheMibMax = 65536;
// The trunk's blocks, numbered from 0 (--trunk4-skip).
inline constexpr int kBlocks = 40;
inline constexpr const char* kDefaultAlias = "mistral-5-nano";
// The 4-bit trunk's groups the server knows, and those its fastest
// measured set (start-nano.ps1 -Best) takes.
inline constexpr const char* kTrunk4Groups[] = { "gdp", "dsa", "dense", "shared", "latent", "mtp" };
inline constexpr const char* kBestTrunk4Groups = "gdp,dsa,dense,shared,mtp";
// A Mistral 5 Nano start reads about 63 GB: minutes, not seconds.
inline constexpr int kStartTimeoutSeconds = 600;

} // namespace MistralLimits

// The Mistral 5 Nano server's start options, kept in the application's own
// settings (the server has no settings.json): its start script's
// (start-nano.ps1) parameters by their names. The defaults are its
// fastest measured set, -Best, but for the 4-bit trunk, whose calibrated
// side file is not published: off until the user gives one or turns it on.
struct MistralSettings {
    int port = MistralLimits::kDefaultPort;
    // Asked for; the engine takes as much of it as fits.
    int ctx = 262144;
    int slots = 8;
    std::string listen = "127.0.0.1";
    std::string apiKey;

    // The block linears as 8-bit rows (--trunk8), the output head too
    // (--head8), and the 8-bit head screened by a 4-bit copy
    // (--head-screen, only with head8).
    bool trunk8 = true;
    bool head8 = true;
    bool headScreen = true;
    // The block linears as NVFP4 (--trunk4 GROUPS), their calibrated values
    // from a side file (--trunk4-file) where one is given -- rounded at load
    // otherwise, less exact -- and the prompt's NVFP4 rows on two-term FP4
    // (--prompt-t4x2, only with trunk4).
    bool trunk4 = false;
    std::string trunk4Groups = MistralLimits::kBestTrunk4Groups;
    std::string trunk4File;
    bool promptT4x2 = true;
    // The prompt's 8-bit rows (--prompt-a8 N, only with trunk8): 0 off,
    // 1 a scale per row, 2 a scale per 32 values.
    int promptA8 = 2;
    // Those rows' products at 2 on the TMA-fed tiles (off: --no-k8-tma,
    // only with trunk8 and promptA8 2, the older tiles: the same output,
    // reads 2-3 % slower).
    bool k8Tma = true;
    // The prompt's routed experts on two-term FP4 rows (--prompt-moe4).
    bool promptMoe4 = true;
    // The attention caches in FP8 (--kv8).
    bool kv8 = true;
    // The experts' w2 over the hidden units in use (--moe-sparse).
    bool moeSparse = true;
    // MTP drafts per round (--mtp, 0 off) over that many frequent ids
    // (--mtp-hot, 0 the whole head).
    int mtp = 1;
    int mtpHot = 32768;
    // MTP drafts by their own probability, 0 to mtp a round (--mtp-auto,
    // only with mtp; meant for mtp 3). Off by default.
    bool mtpAuto = false;
    // Copy drafts per round at most (--copy, 0 off).
    int copy = 32;
    // A copy that kept a whole window may verify kCopyWideRows rows
    // (--copy-wide, only with copy at kCopyWideMinCopy or more): faster
    // rewrites, the same tokens. Off by default.
    bool copyWide = false;
    // With moeSparse: the experts' block scales as 2-bit steps (off:
    // --no-expert-s2, E4M3 bytes; the same tokens, 4.6 GiB more memory).
    bool expertS2 = true;
    // A context that does not fit stops the start (--ctx-strict) rather
    // than shrinking to what does.
    bool ctxStrict = false;
    // With trunk4: blocks left out of it (--trunk4-skip, "0-2,12,38-39").
    std::string trunk4Skip;
    // The conversation cache (off: --no-cache), its snapshots per slot
    // (--snapshots; empty the server's 2) and a snapshot every this many
    // tokens of a long read (--snap-stride, 0 off).
    bool cache = true;
    std::optional<int> snapshots = 3;
    int snapStride = 8192;
    // Prompt rows per pass (--prompt-chunk, 0 the engine's) and per round
    // while others write (--prompt-budget, 0 a whole chunk).
    int promptChunk = 0;
    int promptBudget = 1024;

    // The model's name in the API (--alias; empty: mistral-5-nano), the
    // thinking's loop guard and answer room, the network's allowances
    // and what /props says it is -- as the Qwen server's.
    std::string alias;
    std::optional<int> thinkingLoop;
    std::optional<int> answerRoom;
    std::vector<std::string> allowedHosts;
    std::vector<std::string> trustedOrigins;
    std::string buildInfo;
    // A call to a tool the request does not offer as the text the model
    // wrote (--unknown-calls-as-text) rather than a tool call.
    bool unknownCallsAsText = false;

    // Pictures (off: --no-vision, no image encoder in memory); fetched
    // from web links (off: --no-image-fetch), from private addresses too
    // (--image-fetch-private); their longer side at most (--image-size;
    // empty the server's 1540) and the encoder rows' cache in MiB
    // (--image-cache-mib; empty the server's 256).
    bool vision = true;
    bool imageFetch = true;
    bool imageFetchPrivate = false;
    std::optional<int> imageSize;
    std::optional<int> imageCacheMib;

    // As the application keeps them: a JSON object of the values that are
    // not the defaults (an empty object for none), and back. A key missing,
    // null or of the wrong kind takes the default, and `warning` names it;
    // text that is not a JSON object gives the defaults.
    std::string toJson() const;
    static MistralSettings fromJson(std::string_view text, std::string* warning = nullptr);

    bool operator==(const MistralSettings&) const = default;
};

// A setting the server would not take, by the start script's parameter
// name ("ctx", "copy"), with why in words.
struct MistralProblem {
    std::string field;
    std::string message;
    bool operator==(const MistralProblem&) const = default;
};

// What is wrong with `settings`, as the server's checks have it; empty for
// nothing. `qwenPort`, where above 0: the Qwen server's port, which the
// Mistral one must not share.
std::vector<MistralProblem> mistralProblems(const MistralSettings& settings, int qwenPort = 0);

namespace MistralCommand {

// The arguments after the program: --port, --slots, --host and --models
// always, then each option set; with `options` known (its --help), only
// those it lists -- an option it does not know would end it. Its start
// script's rules: --head-screen only with head8, --prompt-a8 only with
// trunk8, --no-k8-tma only with trunk8 and --prompt-a8 2, --trunk4-file,
// --trunk4-skip and --prompt-t4x2 only with trunk4, --mtp-hot and
// --mtp-auto only with mtp, --copy-wide only with --copy 16 or more,
// --no-expert-s2 only with moe-sparse, the picture options only with
// pictures on (--image-fetch-private only with fetching on). `forLog`
// puts "(hidden)" in the key's place.
std::vector<std::string> arguments(const MistralSettings& settings, const std::string& modelFolder,
                                   const ServerOptions& options, bool forLog = false);
// The whole line, the program first, for the log.
std::string commandLine(const std::string& exe, const MistralSettings& settings, const std::string& modelFolder,
                        const ServerOptions& options, bool forLog = false);
// The options set that the server does not list.
std::vector<std::string> leftOut(const MistralSettings& settings, const ServerOptions& options);

} // namespace MistralCommand

// The Mistral 5 Nano server's folder and model folder, as the user picks
// them: checked where they are, never copied.
namespace MistralCheck {

// The program in a folder: <folder>/nibbler.exe, else
// <folder>/bin/nibbler.exe (an unpacked package; on Linux nibbler);
// "" for none.
std::string findExe(const std::string& folder);

// What `exe --help` says.
struct ServerProbe {
    // It ran and listed options.
    bool ran = false;
    // It is the Mistral 5 Nano server: its usage says so.
    bool mistral = false;
    // Built without its engine: it starts with --fake alone.
    bool fakeOnly = false;
    // "0.4.8", from the usage's first line; "" where it says none.
    std::string version;
    ServerOptions options;
    // Why it is not usable, in a sentence; "" where it is.
    std::string problem;
    bool ok() const { return ran && mistral && !fakeOnly; }
};
// From the usage alone (no fakeOnly: that is in the program's bytes).
ServerProbe readHelp(std::string_view helpText);
// Runs `exe --help` (no GPU, no model) and reads the program for the line
// a build without the engine carries. Blocking: for a worker thread.
ServerProbe probe(const std::string& exe, int timeoutMs = 10000);

// What a model folder holds.
struct ModelCheck {
    bool ok = false;
    // The checkpoint's folder: the one picked, or the one in it the server
    // looks for (mistral-5-nano, Mistral-5-Nano-95B-A7B-Preview).
    std::string folder;
    // Its *.safetensors, and their bytes: what a start reads.
    int shards = 0;
    int64_t bytes = 0;
    // Why the server would not start from it, in a sentence.
    std::string problem;
};
// params.json (a JSON object) and tekken.json, as the server needs them,
// and the shards: at least one *.safetensors, and every file an index
// (*.safetensors.index.json) names. Quick: names and sizes only.
ModelCheck checkModel(const std::string& folder);

// A trunk4 side file given: there, and a *.safetensors. "" where it is
// fine (or none is given), else why.
std::string trunk4FileProblem(const std::string& path);

} // namespace MistralCheck

// The Mistral 5 Nano server's releases, in its own repository: a
// program-only package (bin\nibbler.exe, LICENSE, THIRD-PARTY-NOTICES.md,
// INSTALL.txt, package.json; ServerReleaseInfo::programOnly) named
// Nibbler-Mistral-<version>-win-arm64.zip, checked against the asset's
// SHA-256 or the release's SHA256SUMS. Without a release the setup asks
// for a folder the user has.
namespace MistralRelease {
// Where its latest release is asked for; a 404 reads as "no release yet".
inline constexpr const char* kLatestUrl =
    "https://api.github.com/repos/HelgeMagnusKeck/Nibbler-Mistral-5-Nano/releases/latest";
inline constexpr const char* kAssetPrefix = "Nibbler-Mistral";
// "Nibbler-Mistral-<version>-win-arm64.zip" (on Linux -linux-arm64.tar.gz).
std::string packageName(const std::string& version);
// What fetchLatest() found.
struct Lookup {
    std::optional<ServerReleaseInfo> release;
    // No release with a package: the repository answers 404 (none
    // published, or not public), or the latest one has no package or no
    // SHA-256 for it. The setup then asks for a folder.
    bool none = false;
    // Why there is none, or what went wrong, in words.
    std::string error;
};
// The release from the API's JSON; `sums`, the release's SHA256SUMS where
// the asset gives no digest.
Lookup fromJson(const std::string& json, const std::string& sums = {});
// Asks GitHub (blocking, for a worker thread): the latest release, its
// package, and its SHA-256 (the digest, else the release's SHA256SUMS).
Lookup fetchLatest(const std::string& url = kLatestUrl);
} // namespace MistralRelease

// Mistral 5 Nano's checkpoint on Hugging Face, as its server reads it:
// params.json, tekken.json, the index and the four consolidated shards.
// Public, no token; downloaded by ModelInstaller as the Qwen server's
// model is (sizes, SHA-256s, resume, the .verified.json cache).
namespace MistralModel {
inline constexpr const char* kRepo = "mistralai/NemoChonk-Nano-95B-A7B-Preview";
inline constexpr const char* kCommit = "8b1fcd46eae2d962c3ccdab0d1dc929990ac2a07";
// The manifest folder the files stand in (models\<dir> under the
// Mistral server's own folder, where no folder of the user's is given).
inline constexpr const char* kDir = "mistral-5-nano";
// A folder the user picks gets one of this name in it.
inline constexpr const char* kFolderName = "mistralai-NemoChonk-Nano-95B-A7B-Preview";
inline constexpr const char* kLicenseName = "Mistral 5 ecosystem open-weight licence";
inline constexpr const char* kLicenseUrl =
    "https://huggingface.co/mistralai/NemoChonk-Nano-95B-A7B-Preview/blob/main/LICENSE.md";
// The files, as a manifest of format 1.
ModelManifest manifest();
} // namespace MistralModel

} // namespace nibbler
