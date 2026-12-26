#pragma once

#include "ModelManifest.h"
#include "ServerCommand.h"
#include "ServerRelease.h"
#include "core/Machine.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace nibbler {

// Which server the application runs: the Nibbler server for Qwen4-35B-A3B,
// which it installs from its releases, the one for Mistral 5 Nano, or the
// one for Nemotron Cascade-3 (CascadeServer.h), which the user has as a
// folder of their own (built, or unpacked). One runs at a time: the first
// two take the GPU's memory nearly whole.
enum class ServerKind { Qwen, Mistral, Cascade };

namespace ServerKinds {

// The servers this build has, in the order the pages list them: those with
// a package for its machine (core/Machine.h). The pages, the setup, the
// settings kept and the updates know no others.
#ifdef _M_X64
inline constexpr std::array kAll { ServerKind::Cascade };
#else
inline constexpr std::array kAll { ServerKind::Qwen, ServerKind::Mistral, ServerKind::Cascade };
#endif
// The one where nothing is chosen.
inline constexpr ServerKind kDefault = kAll.front();
// Whether there is one to choose.
inline constexpr bool kSeveral = kAll.size() > 1;

constexpr bool has(ServerKind kind)
{
    return std::find(kAll.begin(), kAll.end(), kind) != kAll.end();
}
// The kind's place in kAll, for what is kept by it.
constexpr size_t indexOf(ServerKind kind)
{
    return static_cast<size_t>(std::find(kAll.begin(), kAll.end(), kind) - kAll.begin());
}

// As the application's settings keep it: "qwen", "mistral", "cascade". Anything
// else -- nothing kept, by an application from before the choice -- is
// kDefault: Qwen, which every installation had until then.
const char* key(ServerKind kind);
ServerKind fromKey(std::string_view key);
// The model, as the pages name it.
const char* modelName(ServerKind kind);
// Mistral for Qwen, Qwen for the others.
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
// The copy corpus in MiB (--copy-corpus, 0 off) and the routed experts read
// from pinned RAM in GiB (--experts-host-gib, 0 off), as the server checks
// them.
inline constexpr int kCopyCorpusMibMax = 4096;
inline constexpr int kExpertsHostGibMax = 1024;
// The most the kept conversations' folder holds, in GiB (--kv-disk-gib).
inline constexpr int kKvDiskGibMin = 1;
inline constexpr int kKvDiskGibMax = 1024;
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
// fastest measured set, -Best, but for the 4-bit trunk, a little less
// exact: off until the user turns it on (its calibrated side file,
// MistralModel::trunk4Manifest(), is downloaded by the settings page or the
// setup).
struct MistralSettings {
    int port = MistralLimits::kDefaultPort;
    // The keys a newer application kept here, as a JSON object, written
    // back as they are; "" for none.
    std::string others;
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
    // Copy drafts per round at most (--copy, 0 off).
    int copy = 32;
    // A copy that kept a whole window may verify kCopyWideRows rows
    // (--copy-wide, only with copy at kCopyWideMinCopy or more): faster
    // rewrites, the same tokens. On by default since 2026-12-25: long
    // copies 25-53 % faster on a DGX Spark with 5 snapshots, up to 44 %
    // here, other text unchanged.
    bool copyWide = true;
    // MiB of RAM that keep what earlier requests wrote, for later ones to
    // copy drafts from (--copy-corpus, only with copy; 0 off, the default):
    // a retried request comes faster, the same tokens, but a request's
    // speed can show that another user's text was alike.
    int copyCorpusMib = 0;
    // With moeSparse: the experts' block scales as 2-bit steps (off:
    // --no-expert-s2, E4M3 bytes; the same tokens, 4.6 GiB more memory).
    bool expertS2 = true;
    // With moeSparse: GiB of the least chosen routed experts read from
    // pinned RAM instead of the GPU share, which keeps that much more for
    // the context (--experts-host-gib; 0 off, the default). Writing a
    // little slower; the start refuses where the RAM cannot spare it.
    int expertsHostGib = 0;
    // Ultra mode (Nano mode in 0.3.16, whose key is still read): the
    // application's own switch over the parts under it
    // (kMistralUltraParts), as the Qwen server's Ultra mode has its parts; the
    // server knows the parts alone. Off by default. Each part is on by
    // default and acts only with it (ultraPart()); kept while it is off.
    bool ultra = false;
    // The expert routers as 8-bit rows too (--router8, only with trunk8):
    // a little faster, which experts are chosen changes slightly.
    bool router8 = true;
    // MTP drafts by their own probability, 0 to mtp a round (--mtp-auto,
    // only with mtp; meant for mtp 3).
    bool mtpAuto = true;
    // The drafts of requests with a temperature above 0 drawn from the
    // draft head's own distribution (--mtp-sample, only with mtp): more of
    // them are kept; the text is distributed as without, but a seed gives
    // another one.
    bool mtpSample = true;
    // The recurrence of the prompt's linear-attention layers in blocks of
    // 16 tokens on the tensor cores (--prompt-gdpc), prompts over 512
    // tokens: faster reading, the numbers change slightly.
    bool promptGdpc = true;
    // The prompt's attention on 8-bit tensor cores (--prompt-dsa8, only
    // with kv8): faster reading, the numbers change slightly.
    bool promptDsa8 = true;
    // The attention caches as one pool shared by all requests (--kv-pool):
    // a long request may take what short ones leave, up to the context,
    // and more requests fit. The same tokens.
    bool kvPool = true;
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
    // With the cache: its conversations kept across a restart in this
    // folder (--kv-disk-dir; empty off, the default): a clean stop writes
    // them there, a later start reads one back when a request goes on with
    // it. The same tokens; the files hold what users wrote. The settings
    // page takes ServerLayout::defaultMistralKvDiskDir(). The most it holds
    // in GiB (--kv-disk-gib, passed only with the folder; empty the
    // server's 8).
    std::string kvDiskDir;
    std::optional<int> kvDiskGib;
    // Prompt rows per pass (--prompt-chunk, 0 the engine's) and per round
    // while others write (--prompt-budget, 0 a whole chunk). 0 by default:
    // each piece pays a pass's fixed cost again, so 1,024 rows made a joining
    // 8K or 32K prompt's first token 41-59 % later and cost the writers
    // 1.1-1.6 times the tokens of one chunk's pause (measured 2026-12-23).
    int promptChunk = 0;
    int promptBudget = 0;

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
    // text that is not a JSON object gives the defaults. Up to 0.3.15 the
    // parts of Ultra mode were switches of their own, off by default: kept
    // by such an application with one of them on, Ultra mode is on, with
    // those parts alone.
    std::string toJson() const;
    static MistralSettings fromJson(std::string_view text, std::string* warning = nullptr);

    // Whether a part of Ultra mode is on: its switch and Ultra mode's.
    bool ultraPart(bool MistralSettings::*part) const { return ultra && this->*part; }

    bool operator==(const MistralSettings&) const = default;
};

// Ultra mode's parts, in the page's order: the key each is kept by, the
// server's option, its switch. A later part is one more line here and a row
// on the settings page.
struct MistralUltraPart {
    const char* key;
    const char* option;
    bool MistralSettings::*on;
};
inline constexpr MistralUltraPart kMistralUltraParts[] = {
    { "router8", "--router8", &MistralSettings::router8 },
    { "mtpAuto", "--mtp-auto", &MistralSettings::mtpAuto },
    { "mtpSample", "--mtp-sample", &MistralSettings::mtpSample },
    { "promptGdpc", "--prompt-gdpc", &MistralSettings::promptGdpc },
    { "promptDsa8", "--prompt-dsa8", &MistralSettings::promptDsa8 },
    { "kvPool", "--kv-pool", &MistralSettings::kvPool },
};

// A setting the server would not take, by the start script's parameter
// name ("ctx", "copy"), with why in words.
struct MistralProblem {
    std::string field;
    std::string message;
    bool operator==(const MistralProblem&) const = default;
};

// What is wrong with `settings`, as the server's checks have it; empty for
// nothing. `qwenPort` and `cascadePort`, where above 0: the other servers'
// ports, which the Mistral one must not share.
std::vector<MistralProblem> mistralProblems(const MistralSettings& settings, int qwenPort = 0, int cascadePort = 0);

namespace MistralCommand {

// The arguments after the program: --port, --slots, --host and --models
// always, then each option set; with `options` known (its --help), only
// those it lists -- an option it does not know would end it. Its start
// script's rules: --head-screen only with head8, --router8 and --prompt-a8
// only with trunk8, --trunk4-file, --trunk4-skip and --prompt-t4x2 only with
// trunk4, --prompt-dsa8 only with kv8, --mtp-hot, --mtp-auto and
// --mtp-sample only with mtp, --copy-wide only with
// --copy 16 or more, --copy-corpus only with copy,
// --no-expert-s2 and --experts-host-gib only with moe-sparse, --kv-disk-dir
// only with the cache and --kv-disk-gib only with it, the picture options only with
// pictures on (--image-fetch-private only with fetching on); Ultra mode's
// parts (kMistralUltraParts) only with it. `forLog`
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
// The shards' part of it, for any checkpoint: fills shards and bytes from
// `check.folder`, and ok, or the problem.
void checkShards(ModelCheck& check);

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
// Whose release it is: the package's name before its version, the release's
// title where it has none, and the server in words. The Cascade-3 server's
// is looked up with the same functions (CascadeRelease::kProgram).
struct Program {
    const char* assetPrefix;
    const char* title;
    const char* server;
};
inline constexpr Program kProgram { kAssetPrefix, "Nibbler for Mistral 5 Nano", "the Mistral 5 Nano server" };
// "Nibbler-Mistral-<version>-win-arm64.zip" (on Linux -linux-arm64.tar.gz,
// on x64 -win-x64.zip: Machine::kPackageSuffix).
std::string packageName(const std::string& version, const Program& program = kProgram);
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
Lookup fromJson(const std::string& json, const std::string& sums = {}, const Program& program = kProgram);
// Asks GitHub (blocking, for a worker thread): the latest release, its
// package, and its SHA-256 (the digest, else the release's SHA256SUMS).
Lookup fetchLatest(const std::string& url = kLatestUrl, const Program& program = kProgram);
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

// The 4-bit trunk's calibrated side file (--trunk4-file), in a repository
// of its own at a fixed commit: one file, downloaded as the checkpoint is,
// into models\<kTrunk4Dir> under the Mistral server's own folder -- never
// into a folder of the user's.
inline constexpr const char* kTrunk4Repo = "HelgeKeck/Mistral-5-Nano-95B-A7B-Nibbler";
inline constexpr const char* kTrunk4Commit = "3512efeb65d5dd9aaec680a41f62044f3a192280";
inline constexpr const char* kTrunk4Dir = "trunk4";
inline constexpr const char* kTrunk4Name = "trunk-nvfp4.safetensors";
inline constexpr int64_t kTrunk4Size = 1870458664LL;
inline constexpr const char* kTrunk4Sha256 = "a3a8325b7ee36ed1e6844ad022fcad57618de66b81c79e5e8b7ce1a3d0ea1a5d";
// The side file, as a manifest of format 1.
ModelManifest trunk4Manifest();
} // namespace MistralModel

} // namespace nibbler
