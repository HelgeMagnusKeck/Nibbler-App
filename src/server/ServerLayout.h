#pragma once

#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace nibbler {

// The server program's file name, as messages name it.
#ifdef _WIN32
inline constexpr const char* kServerExeName = "nibbler.exe";
#else
inline constexpr const char* kServerExeName = "nibbler";
#endif

// The Nibbler server as it is installed on this PC: a folder of its own,
// laid out exactly as the server's own installer lays it out, so that an
// installation made by either is one the other can repair, update, start
// and stop:
//
//     <root>\bin\nibbler.exe          the server
//     <root>\bin\*.dll                the libraries it needs (package.json's bin)
//     <root>\models\<dir>\<file>      the model files, by models.json
//     <root>\models\.verified.json    which of them have been hashed
//     <root>\models.json              the model files this version needs
//     <root>\package.json             the version installed
//     <root>\settings.json            the server's settings (ServerSettings)
//     <root>\logs\nibbler-<port>.log  the server's output
//     <root>\start-nibbler.ps1, ...   the server's own scripts
//
// The server finds its model files itself as <exe dir>\..\models, but is
// started here with --models all the same.
//
// On Linux the layout is the server's install.sh's, the same but for the
// program and the scripts: bin/nibbler (no libraries beside it),
// start-nibbler.sh, stop-nibbler.sh, uninstall.sh.
struct ServerLayout {
    // The installation's folder, absolute, forward slashes, no trailing
    // separator.
    std::string root;

    ServerLayout() = default;
    explicit ServerLayout(std::string folder);

    std::string binDir() const { return root + "/bin"; }
#ifdef _WIN32
    std::string exe() const { return root + "/bin/nibbler.exe"; }
#else
    std::string exe() const { return root + "/bin/nibbler"; }
#endif
    std::string modelsDir() const { return root + "/models"; }
    std::string verifiedCacheFile() const { return root + "/models/.verified.json"; }
    std::string manifestFile() const { return root + "/models.json"; }
    std::string packageFile() const { return root + "/package.json"; }
    std::string settingsFile() const { return root + "/settings.json"; }
    std::string logsDir() const { return root + "/logs"; }
    std::string logFile(int port) const;

    // Where an installation goes unless the user picks another folder:
    // %LOCALAPPDATA%\Nibbler, as the server's own installer has it. No
    // administrator rights are needed there. On Linux
    // ${XDG_DATA_HOME:-~/.local/share}/nibbler, as install.sh has it.
    //
    // NIBBLER_SERVER_ROOT, an absolute path where the environment sets one,
    // is used instead: the tests set it to a folder of their own.
    static std::string defaultRoot();
    // The folder the settings page keeps conversations in across a restart
    // (ServerSettings::kvDiskDir): kv-disk under defaultRoot(), in the
    // user's own profile wherever the server is installed. Forward slashes.
    static std::string defaultKvDiskDir();
    // The Mistral server's (MistralSettings::kvDiskDir): kv-disk-mistral
    // beside it, a folder of its own so that each server's most is what
    // its folder holds.
    static std::string defaultMistralKvDiskDir();
};

// The parts of Ultra mode the settings turn off one by one, each on with
// it by default, in the settings page's order. A later part is one more
// name here and one more line in kUltraParts.
enum class UltraPart {
    // The lossy acceptance of drafted tokens for greedy requests, and for
    // sampled ones (temperature above 0).
    GreedyAcceptance,
    SampledAcceptance,
    // The linear attention's state in 16 bits rather than 32.
    State16,
    Count
};
inline constexpr size_t kUltraPartCount = static_cast<size_t>(UltraPart::Count);
// Which of them are on, by UltraPart.
using UltraParts = std::array<bool, kUltraPartCount>;
inline constexpr UltraParts kAllUltraPartsOn = [] {
    UltraParts all {};
    all.fill(true);
    return all;
}();

// How a part of Ultra mode is turned off, as the start scripts map
// settings.json: its key, written only while the part is off -- as
// `offValue` where its option takes one, else as false -- and the option
// the server is then given after --ultra, with `offValue` where it has one.
struct UltraPartInfo {
    const char* key;
    const char* offOption;
    const char* offValue;
};
inline constexpr std::array<UltraPartInfo, kUltraPartCount> kUltraParts = { {
    { "ultraAccept", "--ultra-accept", "0" },
    { "ultraAcceptSampled", "--ultra-accept-sampled", "0" },
    { "gdn16", "--no-gdn16", nullptr },
} };

// The server's settings, as settings.json holds them; the defaults are
// the server installer's own.
//
// The first seven are the installer's. The rest are the server's other
// options, under the names its start script (start-nibbler.ps1) reads:
// each one at its default -- empty, unset, the server's own value -- is
// neither passed to the server nor kept in settings.json, so the server's
// own default holds.
struct ServerSettings {
    int port = 8085;
    // Context length in tokens: 192K, which fits a 32 GB GPU share with 8
    // slots.
    int ctx = 196608;
    // Requests at once.
    int slots = 8;
    // 127.0.0.1; 0.0.0.0 for the local network, then with an API key.
    std::string listen = "127.0.0.1";
    std::string apiKey;
    // The conversation cache in GiB; 0 lets the server size it.
    double kvGib = 0;
    // A W4 side file to use instead of the models folder's
    // (models\w4\dense-nvfp4.safetensors), as a full path; empty: the
    // models folder's. The server checks its sha256 against the files it
    // knows.
    std::string w4File;
    // The dense W4 side file used at all (w4; models.json's entry in
    // models\w4): on, it is downloaded and checked with the model's other
    // files and the server writes faster with it; off, it is neither
    // downloaded nor needed, and a server that takes --no-w4 is told to
    // leave it unused (and given no --w4-file). On by default, as servers
    // have always used it; settings.json then leaves the key out.
    bool w4 = true;
    // The folder the checkpoint's files are read from where it is not the
    // models folder's own (models\qwen4-nvfp4, models.json's
    // checkpoints.dir): a folder of the user's own choosing, as a full
    // path, native as the file has it (modelDir, --model-dir). Empty: the
    // models folder's. The drafter and the side file stay in the models
    // folder either way.
    std::string modelDir;

    // The model's name in the API (alias, --alias); empty: the server's,
    // qwen4-35b-a3b-nibbler.
    std::string alias;
    // Pictures and video (images); false starts the server with
    // --no-vision, which leaves the vision tower out of the GPU's memory.
    bool images = true;
    // Pictures fetched from the web links of image parts, and refetched
    // where a web-fetch tool could return one only as text (imageFetch);
    // false starts the server with --no-image-fetch.
    bool imageFetch = true;
    // Those links may lead to any address, this PC and the local network
    // included (imageFetchPrivate, --image-fetch-private; servers from
    // 2026-12-23): without it the server fetches from public addresses
    // only, so a link cannot reach what the network keeps to itself. Off
    // by default, written only as true; passed only where pictures are
    // fetched at all.
    bool imageFetchPrivate = false;
    // Larger pictures are made this small, in pixels (imageMaxPixels,
    // --image-max-pixels).
    std::optional<long long> imageMaxPixels;
    // The cache of pictures already read, in MiB (imageCacheMib,
    // --image-cache-mib).
    std::optional<int> imageCacheMib;
    // This many equal tokens in a row end the thinking; 0 never
    // (thinkingLoop, --thinking-loop).
    std::optional<int> thinkingLoop;
    // The tokens of a thinking request's cap kept for its answer; -1
    // the server's own rule, 0 none (answerRoom, --answer-room).
    std::optional<int> answerRoom;
    // A call to a tool the request does not offer goes out as the text the
    // model wrote rather than as a tool call (unknownCallsAsText,
    // --unknown-calls-as-text; servers from 2026-12-23). Off, the default
    // and written only as true, it is a call like the others, which lets
    // an agent answer that the tool does not exist.
    bool unknownCallsAsText = false;
    // Without an API key: more host names the server answers, and the web
    // pages that may send it requests; "*" for any (allowedHosts,
    // trustedOrigins: --allowed-host and --trusted-origin, once each).
    std::vector<std::string> allowedHosts;
    std::vector<std::string> trustedOrigins;
    // The 8-bit prompt path: "on", "off", or empty for the build's own
    // choice (promptK8). Not an option: NIBBLER_PROMPT_K8, 1 or 0, in the
    // server's environment.
    std::string promptK8;
    // The largest chunk a long prompt is read in, in tokens (promptChunk,
    // --prompt-chunk): ServerLimits::kPromptChunkLarge, a smaller one the
    // server takes (the settings for 64 GB may want one; settings.json
    // may have one), or 0 for the server's own (kPromptChunkDefault).
    int promptChunk = 0;
    // Which servers' defaults the four switches below (kv8, copyWide,
    // snapStride, qsaKey16) are read and written by. False: servers up to
    // 0.4.8, where each is
    // off unless settings.json turns it on, and only on is written. True:
    // later servers (ServerOptions::newDefaults()), where each is on unless
    // settings.json says false (copyWide and snapStride: 0) -- copyWide and
    // qsaKey16 off with tablesGpu unless the file turns them on -- and the
    // file says off as false or 0. Not a key of the file: what the
    // application knows of the installed server. The values below are
    // what the server runs either way.
    bool newDefaults = false;
    // The conversation cache of the attention layers kept as 8-bit codes
    // rather than 16-bit (kv8, --kv8): twice the context in the same
    // memory, answers no longer bit-for-bit those of the 16-bit cache.
    bool kv8 = false;
    // The shortest prompt, in tokens, read on the 8-bit path (promptK8Min,
    // --prompt-k8-min): 0 for every prompt, or empty for the server's own
    // (kPromptK8MinDefault). The settings offer 0 alone: short prompts read
    // faster, but the drafter guesses fewer tokens right after them.
    std::optional<int> promptK8Min;
    // After a confirmed copy from the prompt, a round of one request may
    // verify up to ServerLimits::kCopyWideRows rows rather than 32
    // (copyWide, --copy-wide): long verbatim rewrites faster, the same
    // tokens, about 0.6 GB more GPU memory.
    bool copyWide = false;
    // Long prompts also keep a snapshot every ServerLimits::kSnapStride
    // tokens and where they leave the cached prefix (snapStride,
    // --snap-stride): a new conversation about the same long document
    // resumes near its end rather than reading it all again. No extra GPU
    // memory, the same tokens.
    bool snapStride = false;
    // Conversations the GPU's cache evicts are kept in this many GiB of
    // pinned Windows RAM, taken as the server starts, and copied back for
    // a later turn (hostCacheGib, --host-cache-gib); 0 is off.
    double hostCacheGib = 0;
    // Writing picks the attended parts of a long conversation from a
    // compact 16-bit copy of the attention index (qsaKey16, --qsa-key16):
    // faster at long context, the same tokens; the copy takes about 5 % of
    // the conversation cache, so a little less context fits.
    bool qsaKey16 = false;
    // Resume points of the conversation cache: saved conversation states
    // (74.4 MiB of pinned memory each) a later turn goes on from instead
    // of reading the whole conversation again (snapshots, --snapshots N);
    // 0 none. Empty: the server's own choice, which leaves the key out of
    // settings.json: 32; with a conversation cache larger than 4 GiB, set
    // or sized, 8 per request (at least 64, half as many again with
    // snapStride, at most 128) where there is room, in servers after
    // 0.4.6 -- 64, and only for a cache it sized, before; fewer where
    // short (ServerMemory::grownSnapshots()).
    std::optional<int> snapshots;
    // The model's lookup tables (20.3 GiB) in the GPU's memory share
    // rather than pinned Windows RAM, of which the GPU can map only a part
    // (tablesGpu, --tables-gpu): experimental, for PCs with 64 GB, whose
    // share then has to be about 20 GiB larger. The same tokens.
    bool tablesGpu = false;
    // While other requests write, a prompt read goes on for up to this
    // many ms between two of their rounds (promptSliceMs,
    // --prompt-slice-ms; servers after 0.4.6); 0, the server's own, one
    // small part of a prompt chunk a round. Many agents' first tokens come
    // much sooner; a single writer beside a long read pauses meanwhile.
    // No memory. The settings offer off and ServerLimits::kPromptSliceMs,
    // and keep any other number settings.json has.
    int promptSliceMs = 0;
    // The same, but only while no request being written is watched
    // (agentSliceMs, --agent-slice-ms; servers from 2026-12-23): a stream
    // without tools (a chat) or with service_tier "priority" is; agents,
    // answers sent whole and service_tier "flex" are not. So agents get
    // their first tokens sooner and a chat never pauses beside a long
    // read. It acts only where it is longer than promptSliceMs. 0 off, the
    // default; the settings offer off and ServerLimits::kPromptSliceMs, as
    // for promptSliceMs, and keep any other number settings.json has.
    int agentSliceMs = 0;
    // The model's n-gram table (19.07 GiB of the lookup tables) left in
    // the checkpoint's files on the SSD, its rows read through a page
    // cache of plain RAM (ngramSsd, --ngram-ssd; servers after 0.4.8):
    // about 18 GB less RAM -- or, with tablesGpu, a GPU share 19 GiB
    // smaller -- for about 9 % slower writing and 15 % slower reading of
    // long prompts. The same tokens.
    bool ngramSsd = false;
    // That page cache in MiB (ngramCacheMib, --ngram-cache-mib, passed
    // only with ngramSsd); empty for the server's own
    // (ServerLimits::kNgramCacheMibDefault).
    std::optional<int> ngramCacheMib;
    // The bits the n-gram table is kept in (ngramBits, --ngram-bits;
    // servers from 2026-12-26), one of ServerLimits::kNgramBits: 8, the
    // table as it is in the checkpoint's files, passed as no option; 5 or 4
    // take 13.1 or 10.7 GiB instead of 19.1, pinned or with tablesGpu in
    // the GPU's share, at the same speed, and change the text slightly.
    // The server refuses 5 and 4 together with ngramSsd: with it they are
    // neither passed nor written.
    int ngramBits = 8;
    // Ultra mode (ultra, --ultra; the server's master of 2026-12-22, after
    // 0.4.11): speed levers that change the written text a little -- a
    // drafted token among the model's most likely ones is kept where the
    // exact test refused it -- and the linear attention's state in 16
    // bits. Off by default, written only as true (a file's false is kept as
    // it is); passed only where the server takes it.
    bool ultra = false;
    // Its parts (kUltraParts), by UltraPart: each on by default, the
    // server's own with Ultra mode; off passes the part's option after
    // --ultra, where the server takes it, and is the only value written.
    // Kept while Ultra mode is off, when nothing of them is passed.
    UltraParts ultraParts = kAllUltraPartsOn;
    bool ultraPart(UltraPart part) const { return ultraParts[static_cast<size_t>(part)]; }
    void setUltraPart(UltraPart part, bool on) { ultraParts[static_cast<size_t>(part)] = on; }
    // The copy corpus (copyCorpusMib, --copy-corpus N; servers whose --help
    // names it, after Ultra mode), as the start scripts take it: N MiB of
    // RAM, 1 to ServerLimits::kCopyCorpusMibMax, that keep what earlier
    // requests read new and wrote, as drafts for later ones -- a retried
    // request or a file written again comes faster, the same tokens. A
    // request's speed then shows whether another user's text was alike, so
    // it is off by default: 0, which is neither written nor passed.
    int copyCorpusMib = 0;
    // The conversation cache takes GPU memory as conversations need it
    // rather than its whole size at start (kvOnDemand, --kv-on-demand;
    // servers whose --help names it): 16 GiB less at start with the cache
    // the server sizes, the same tokens, but a program that fills the GPU
    // later can leave conversations short of room. Off by default, written
    // only as true.
    bool kvOnDemand = false;
    // The cached conversations kept across a restart (kvDiskDir,
    // --kv-disk-dir; servers whose --help names it): a clean stop writes
    // them to this folder, a later start reads one back when a request goes
    // on with it. The files hold what users wrote, so it is off by default:
    // empty, neither written nor passed. The settings page sets
    // ServerLayout::defaultKvDiskDir(), in the user's own profile, and keeps
    // another folder settings.json names. Native, as the file has it.
    std::string kvDiskDir;
    // The most that folder holds, in GiB (kvDiskGib, --kv-disk-gib, passed
    // only with kvDiskDir); 0 for the server's own
    // (ServerLimits::kKvDiskGibDefault). Kept while kvDiskDir is empty.
    double kvDiskGib = 0;

    // Settings.json with none of the keys, for a server of that generation
    // (newDefaults) and with or without the tables in the GPU share.
    static ServerSettings defaultsFor(bool newDefaults, bool tablesGpu = false);
    // Puts the tables in the GPU share or out of it; copyWide and qsaKey16,
    // where they are at their default, follow the default (off with the
    // tables in the share, for the newer servers).
    void setTablesGpu(bool on);

    bool operator==(const ServerSettings&) const = default;
};

// What the server takes for each setting, as its own checks and its
// --help have it: what settings.json is read against and what the
// settings page holds the user to.
namespace ServerLimits {

inline constexpr int kPortMin = 1;
inline constexpr int kPortMax = 65535;
// Rounded down to a multiple of 256 by the engine, which takes no less.
inline constexpr int kCtxMin = 256;
inline constexpr int kCtxMax = 1048576;
inline constexpr int kCtxStep = 256;
// The context lengths the settings page's slider offers, 4K to 1M tokens,
// and the benchmark's reads, one to fit each: 192K is the server's default
// (ServerSettings::ctx), 1M the model's longest.
inline constexpr std::array<int, 10> kCtxSteps { 4096,   8192,   16384,  32768,  65536,
                                                 131072, 196608, 262144, 524288, 1048576 };
// The index of the step nearest a number of tokens (the first of two as
// near): where a context slider's thumb stands for a context off its steps.
template <size_t N>
constexpr int nearestStep(const std::array<int, N>& steps, long long tokens)
{
    int best = 0;
    for (int i = 1; i < static_cast<int>(N); ++i) {
        const long long d = steps[static_cast<size_t>(i)] - tokens;
        const long long b = steps[static_cast<size_t>(best)] - tokens;
        if ((d < 0 ? -d : d) < (b < 0 ? -b : b))
            best = i;
    }
    return best;
}
inline constexpr int kSlotsMin = 1;
inline constexpr int kSlotsMax = 32;
// Less than about 433 MiB the engine refuses: its expert re-layout
// borrows that much of the cache. 0 is automatic.
inline constexpr double kKvGibMin = 0.5;
inline constexpr double kKvGibMax = 64.0;
// The checkpoint's least picture, and the most the vision tower's
// workspace is sized for (2048 x 2048), which is the server's default.
inline constexpr long long kImagePixelsMin = 65536;
inline constexpr long long kImagePixelsMax = 4194304;
inline constexpr int kImageCacheMibMin = 16;
inline constexpr int kImageCacheMibMax = 65536;
inline constexpr int kImageCacheMibDefault = 512;
inline constexpr int kThinkingLoopMax = 65536;
inline constexpr int kThinkingLoopDefault = 256;
inline constexpr int kAnswerRoomMin = -1;
inline constexpr int kAnswerRoomMax = 1048576;
inline constexpr const char* kDefaultAlias = "qwen4-35b-a3b-nibbler";
// The server reads long prompts in chunks of 8192 tokens; 16384 is the
// larger chunk the settings' switch offers. The server takes 64, 256,
// 1024 and 4096 as well, and refuses any other value: the settings offer
// none of them, but keep one settings.json has (or the settings for 64 GB
// set).
inline constexpr int kPromptChunkDefault = 8192;
inline constexpr int kPromptChunkLarge = 16384;
inline constexpr std::array<int, 6> kPromptChunks { 64, 256, 1024, 4096, 8192, 16384 };
// The server reads prompts of 4096 tokens and more on the 8-bit path; 0,
// every prompt, is the one other value the settings offer.
inline constexpr int kPromptK8MinDefault = 4096;
// The rows a wide copy round may verify. The server takes 0 (off), 64 and
// 128; the settings offer off and 128, and read any other positive number
// in settings.json as on.
inline constexpr int kCopyWideRows = 128;
// The tokens between two snapshots of a long read. The server rounds any
// positive number up to whole prompt chunks; the settings offer off and
// one chunk of the default size, and read any other positive number in
// settings.json as on.
inline constexpr int kSnapStride = 8192;
// Pinned Windows RAM for evicted conversations. The server takes any
// amount; pinned memory is taken from Windows for as long as the server
// runs, so the settings hold it to 32 GiB (1 GiB holds about 92K tokens
// with the 8-bit cache).
inline constexpr double kHostCacheGibMax = 32.0;
// Resume points the settings take: the server takes any number, but each
// holds 74.4 MiB of pinned memory for as long as it runs, so the settings
// hold it to 256 (18.6 GiB); its own choice is 128 at most.
inline constexpr int kSnapshotsMax = 256;
// The milliseconds a prompt read may go on between two rounds of the
// writers: the server takes 0 to 60000; the settings' switch sets 600, the
// value its tests with 8 agents measured (first tokens about 4 times
// sooner, the whole run about 10 % faster).
inline constexpr int kPromptSliceMs = 600;
inline constexpr int kPromptSliceMsMax = 60000;
// The n-gram table's page cache with --ngram-ssd, in MiB: what the server
// takes, and its own size.
inline constexpr int kNgramCacheMibMin = 64;
inline constexpr int kNgramCacheMibMax = 65536;
inline constexpr int kNgramCacheMibDefault = 1024;
// The bits the server keeps the n-gram table in (--ngram-bits): as it is
// in the files, its default, first.
inline constexpr std::array<int, 3> kNgramBits { 8, 5, 4 };
inline constexpr int kNgramBitsDefault = kNgramBits[0];
// The copy corpus in MiB: the server takes 0 (off) to 4096.
inline constexpr int kCopyCorpusMibMax = 4096;
// The folder of conversations kept across a restart, in GiB: the server's
// own size, and the most the settings take (the server takes up to 65536,
// but the folder is the user's disk).
inline constexpr double kKvDiskGibDefault = 8.0;
inline constexpr double kKvDiskGibMax = 1024.0;
// Text the server is given on its command line: a model name, a key, a
// host name. Longer is a mistake, not a setting.
inline constexpr int kTextMaxLength = 256;

} // namespace ServerLimits

} // namespace nibbler
