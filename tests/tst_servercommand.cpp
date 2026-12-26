#define NIBBLER_TEST_SUITE "TestServerCommand"
#include "NibblerTest.h"
#include "TempDir.h"

#include "core/utils/Paths.h"
#include "core/utils/WideString.h"
#include "server/ConsoleProgram.h"
#include "server/ServerCommand.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <cstdlib>
#endif

#include <algorithm>
#include <filesystem>
#include <functional>
#include <optional>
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

// An installation's folder, and its models folder as the server is given
// it: native, with a space in it.
#ifdef _WIN32
const char* const kRoot = "C:/Nibbler Server";
const char* const kRootModels = "C:\\Nibbler Server\\models";
#else
const char* const kRoot = "/opt/Nibbler Server";
const char* const kRootModels = "/opt/Nibbler Server/models";
#endif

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

// The server after 0.2.1 (0.3.0): the same, and pictures from links can be
// turned off.
const std::string kHelpNext = std::string(kHelp021)
    + "  --no-image-fetch       do not fetch pictures from http(s) links in image parts\n";

// The 0.4.1 server before 2026-12-17: the same, the largest prompt chunk,
// the 8-bit conversation cache, the 16-bit streams, the chunked GDN scan,
// the two-term 4-bit experts, the 16-bit attention and the shortest prompt
// read on the 8-bit path.
const std::string kHelp041 = kHelpNext
    + "  --prompt-chunk N       largest prompt chunk in tokens: 64, 256, 1024, 4096, 8192 or\n"
      "                         16384 (8192)\n"
      "  --kv8                  the attention KV cache as 8-bit codes (16-bit without)\n"
      "  --prompt-r16           long prompts (4,096 tokens and more) keep the model's inner streams in 16-bit while\n"
      "                         they are read: reads them faster, changes the numbers slightly (default: 32-bit)\n"
      "  --prompt-gdnc          prompts read with the GDN scan in chunked form on tensor cores (16 tokens at a time,\n"
      "                         16-bit operands; maybe faster reading, changes the numbers slightly; under test,\n"
      "                         default: the exact token-by-token scan)\n"
      "  --prompt-k4x2          prompts read on the 8-bit path (4,096 tokens and more, see --prompt-k8-min) run\n"
      "                         the routed experts' inputs as two 4-bit terms each (both products on the 4-bit\n"
      "                         tensor rate, the weights as stored): reads them faster, changes the numbers\n"
      "                         slightly, closer to 16-bit than the default (default: 8-bit inputs)\n"
      "  --prompt-a16           with --kv8: prompts read on the 8-bit path (4,096 tokens and more, see\n"
      "                         --prompt-k8-min) run their attention with 16-bit q and weights (one tensor-core\n"
      "                         product instead of two): changes the numbers slightly (default: off)\n"
      "  --prompt-k8-min N      prompts of N tokens and more are read on the 8-bit path (default 4096; 0: every\n"
      "                         prompt). 0 read the writing tests' ~1K-token prompts 13-21 % faster with writing\n"
      "                         speed about the same (2026-12-16); --prompt-r16 and --prompt-gdnc follow it\n";

// The 0.4.1 server with the wide copy rounds, from the morning of
// 2026-12-17.
const std::string kHelpCopyWide = kHelp041
    + "  --copy-wide N          after a confirmed copy from the prompt, a round of one request may verify up to\n"
      "                         N rows (0 off, 64, 128; default off): long verbatim rewrites 36-47 % faster, the\n"
      "                         same tokens; edits that change every few lines about the same; +0.6 GB GPU memory\n";

// The 0.4.1 server with the 16-bit index copy, the snapshots along long
// reads and the conversations kept in Windows RAM; the two-term experts
// still off by default.
const std::string kHelpBeforeK4x2On = kHelpCopyWide
    + "  --qsa-key16            writing picks the attended groups from a 16-bit copy of the index keys (the same\n"
      "                         groups, the same tokens): +4 % at 128K tokens, +16 % at 512K, +30 % at 1M; the copy\n"
      "                         takes 660 bytes per token inside --kv-gib (5 % fewer tokens fit; default off)\n"
      "  --snap-stride N        long prompts also keep a snapshot every N tokens (whole prompt chunks) and where\n"
      "                         they leave the cached prefix: a new conversation about the same long document\n"
      "                         resumes near its end (104K-token document, new question: 15.5 s -> 0.9 s, a third\n"
      "                         question 0.03 s); 0 off (default); no extra GPU memory\n"
      "  --host-cache-gib N     keep conversations the GPU cache evicts in N GiB of Windows RAM (pinned, taken at\n"
      "                         start; 0 off, the default): a later turn copies them back instead of reading the\n"
      "                         whole prompt again; the same tokens. 1 GiB holds ~92K tokens with --kv8\n";

// The 0.4.2 server: the same, the two-term experts on by default and an
// option to turn them off.
const std::string kHelp042 = kHelpBeforeK4x2On
    + "  --no-prompt-k4x2       prompts read on the 8-bit path run the routed experts' inputs in 8-bit, as servers\n"
      "                         up to 0.4.1 did by default\n";

// The servers after 0.4.2 up to 0.4.6: the same, and the faster
// hyper-connection kernels for the 16-bit streams, the lookup tables in the
// GPU share and the resume points' number.
const std::string kHelp046 = kHelp042
    + "  --prompt-hc2           with --prompt-r16: those prompts' hyper-connection reads run the faster kernels\n"
      "                         (the fold once, cheaper gates): reads them a few % faster, changes the numbers in\n"
      "                         the last bits (default: off)\n"
      "  --tables-gpu           experimental, for machines with 64 GB: the model's lookup tables (embedding, n-gram\n"
      "                         table, drafter codebooks, 20.3 GiB) go into the GPU's memory share instead of pinned\n"
      "  --snapshots N|auto     resume points of the conversation cache: a saved conversation state (74.4 MiB of\n"
      "                         pinned RAM each, up to 4 per conversation) from which a later turn goes on\n";

// The servers 0.4.7 and 0.4.8: the same, and the prompt slices.
const std::string kHelp048 = kHelp046
    + "  --prompt-slice-ms N    while other requests write, a prompt read goes on for up to N ms between two of\n"
      "                         their rounds (0..60000; default 0)\n";

// The newest server, after 0.4.8 (not yet released): the same, the side
// file left unused on purpose, and the n-gram table on the SSD.
const std::string kHelpNewest = kHelp048
    + "  --no-w4                dense_w4 off: the side file is not loaded, even where it is there\n"
      "  --ngram-ssd            keep the 19 GiB n-gram table on the SSD instead of pinned Windows RAM or, with\n"
      "                         --tables-gpu, the GPU share: a page cache holds the rows in use (the same tokens;\n"
      "                         default off)\n"
      "  --ngram-cache-mib N    with --ngram-ssd: the page cache in MiB (default 1024)\n";

// A server with the n-gram table in fewer bits (from 2026-12-26).
const std::string kHelpNgramBits = kHelpNewest
    + "  --ngram-bits N         keep the n-gram table in 5 or 4 bits, 13.1 or 10.7 instead of 19.1 GiB of pinned\n"
      "                         Windows RAM or, with --tables-gpu, of the GPU share, at the same speed; the text changes\n"
      "                         slightly. Default 8, the table as it is in the files; 5 and 4 not together with\n"
      "                         --ngram-ssd\n";

// A server with the newer defaults (after 0.4.8, the server's master of
// 2026-12-20): the same options, the 8-bit cache, the prompt options, the
// wide rounds, the snapshot stride and the index copy on by default, their
// off switches named in passing, as its --help has them.
const std::string kHelpNewDefaults = kHelpNewest
    + "  --kv8                  the conversation cache as 8-bit codes: long prompts read faster and 1.86x the\n"
      "                         context fits; writing speed about the same (default: on; --no-kv8 keeps it 16-bit)\n"
      "  --prompt-r16           prompts read on the 8-bit path keep the inner streams in 16-bit: reads them\n"
      "                         ~5 % faster (default: on; --no-prompt-r16 keeps them in 32-bit)\n"
      "  --prompt-hc2           with --prompt-r16: the faster kernels (default: on; --no-prompt-hc2 off)\n"
      "  --prompt-gdnc          the GDN scan in chunked form: reads them ~4-5 % faster (default: on;\n"
      "                         --no-prompt-gdnc runs the exact token-by-token scan)\n"
      "  --prompt-a16           with --kv8: 16-bit q and weights (default: on, acting only with --kv8, itself on\n"
      "                         by default; --no-prompt-a16 off)\n"
      "  --no-w4                dense_w4 off on purpose: the 8-bit prompt path's options (--prompt-r16 .. --prompt-a16)\n"
      "                         have nothing to act on\n"
      "  --qsa-key16            writing picks the attended groups from a 16-bit copy of the index keys (default on;\n"
      "                         --no-qsa-key16 off)\n";

// The server's master of 2026-12-21: the newer defaults, and the kernel
// forms' ways back, the off switches at the lines' starts and the on forms
// in passing, as its --help has them.
const std::string kHelpKernelForms = kHelpNewDefaults
    + "  --no-k8-tma            long prompts' 8-bit dense products on the tiles before the TMA-fed ones (reads\n"
      "                         ~1 % slower; NIBBLER_K8_TMA=0; --k8-tma on)\n"
      "  --no-qfuse             long prompts' GDN scan and attention write 16-bit rows that a quantization pass\n"
      "                         reads back, instead of the 8-bit rows themselves (reads ~2 % slower;\n"
      "                         NIBBLER_QFUSE=0; --qfuse on)\n"
      "  --hc2-level N          with --prompt-hc2: its kernels' level, 3 (default) or 2, the kernels before the\n"
      "                         tensor copies (reads ~2-3 % slower; NIBBLER_PROMPT_HC2=2)\n"
      "  --sel8 v3|v1           long prompts' 8-bit attention: v3 (default) or v1, the kernel before it (reads\n"
      "                         ~2-3 % slower at 32K; NIBBLER_SEL8=v1)\n"
      "  --no-pick-parts        writing beyond 256K tokens of context picks the attended groups in one block per\n"
      "                         row instead of several (~3-7 % slower attention there; NIBBLER_PICK_PARTS=0;\n"
      "                         --pick-parts on)\n";

// The server's master of 2026-12-22: the kernel forms, and Ultra mode, the
// 16-bit state and block verification, the on switches at the lines'
// starts and the off ones in passing, as its --help has them.
const std::string kHelpUltra = kHelpKernelForms
    + "  --gdn16                keep the linear attention layers' state in 16 bits (bf16): 31.5 MB less per slot\n"
      "                         and per snapshot, the text changes slightly (default off; on with --ultra,\n"
      "                         --no-gdn16 keeps it off there)\n"
      "  --block-verify         sampled requests (temperature > 0) check the drafted block as a whole instead of\n"
      "                         token by token (block verification, Sun et al. 2024): the same distribution of\n"
      "                         text, at least as many drafts kept on average (default off; --no-block-verify)\n"
      "  --ultra                Ultra mode: speed levers that change the written text a little (lossy; default\n"
      "                         off, --no-ultra): greedy requests keep a drafted token that is among the model's\n"
      "                         3 most likely with at least a tenth of the best one's probability. Also turns on\n"
      "                         --gdn16. The start log's \"ultra mode\" line says what runs\n"
      "  --ultra-accept K,A     with --ultra: the lossy acceptance's top K (1..16) and probability ratio A (0..1];\n"
      "                         0 turns it off (default 3,0.1)\n"
      "  --ultra-accept-sampled K,A\n"
      "                         with --ultra: the same for sampled requests (default 3,0.1; 0 off)\n";

// The server's master later that day: Ultra mode's, and the scale codes'
// off switch at its line's start (the on form in passing, which the
// application never passes) and the copy corpus with its off form in
// passing, as its --help has them.
const std::string kHelpCorpus = kHelpUltra
    + "  --no-sc5               the routed experts' block scales as loaded (8-bit) instead of 5-bit codes: the same\n"
      "                         tokens, ~4 % more expert bytes per round (NIBBLER_SC5=0; --sc5 on, the default)\n"
      "  --copy-corpus N        keep N MiB (1..4096; 0 off, the default; --no-copy-corpus) of what earlier requests\n"
      "                         read new and wrote, and let later requests draft from it: a retried request or a\n"
      "                         file written again in another conversation copies the earlier reply (the same\n"
      "                         tokens; 64 MiB hold ~4M tokens). Requests then run faster when their text matches\n"
      "                         another client's, a timing side channel between users: requests with a\n"
      "                         cache_salt neither add to it nor read from it\n";

// The server's master of 2026-12-23: the agents' slices, unknown tool
// calls as text and pictures from the local network, as its --help has
// them.
const std::string kHelpAgents = kHelpCorpus
    + "  --agent-slice-ms N     the same, but only while no writing request is watched: a stream without tools\n"
      "                         (a chat) or service_tier \"priority\" is; agents (tools offered), answers sent\n"
      "                         whole and service_tier \"flex\" are not. 0 off, the default; 600 for machines\n"
      "                         that serve coding agents: they get their first token sooner, a chat beside a\n"
      "                         long read never stutters (an agent's stream pauses up to N ms); the same tokens\n"
      "  --unknown-calls-as-text  a call to a tool the request does not offer goes out as the text the model wrote\n"
      "                         (<tool_call>...</tool_call>); without it, as a tool call like the others, so an agent\n"
      "                         can answer that the tool does not exist\n"
      "  --image-fetch-private  URLs may lead to any address. Without it the server fetches from public addresses\n"
      "                         only: a URL, or a redirect, to this machine, the local network (10/8, 172.16/12,\n"
      "                         192.168/16, fc00::/7), 100.64/10, link-local and cloud metadata (169.254/16,\n"
      "                         fe80::/10) or other special addresses is refused, also by way of a name\n";

// The server's master of 2026-12-24: the conversations kept across a
// restart and the cache on demand, with its off form in passing, as its
// --help has them.
const std::string kHelpKvDisk = kHelpAgents
    + "  --kv-disk-dir DIR      keep the cached conversations across a restart: a clean stop (Ctrl+C, SIGTERM, the\n"
      "                         stop event) writes them to DIR, a later start reads one back when a request\n"
      "                         continues it, instead of reading the whole prompt again; the same tokens. It\n"
      "                         stores what users wrote: off by default; DIR is made readable by you alone (a\n"
      "                         folder in your own profile). Reads through the host tier (2 GiB without\n"
      "                         --host-cache-gib); a file of another model, side file or setting is deleted\n"
      "  --kv-disk-gib G        the most DIR holds, newest conversations first (default 8)\n"
      "  --kv-on-demand         the conversation cache takes GPU memory as conversations need it (8 MiB at a time,\n"
      "                         given back while idle) instead of its whole size at start: 16 GiB less at start\n"
      "                         with the automatic 16 GiB cache, the same tokens. A program that fills the GPU\n"
      "                         later can leave the cache short (idle conversations make room, as when it is\n"
      "                         full). Default off, --no-kv-on-demand\n";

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
    return ServerOptions::parseHelp(kHelpNewest);
}

// The 0.3.0 server, without --prompt-chunk, --kv8, --prompt-r16,
// --prompt-gdnc, --prompt-k4x2, --prompt-a16 and --prompt-k8-min.
ServerOptions installed030()
{
    return ServerOptions::parseHelp(kHelpNext);
}

// The 0.4.1 server from before 2026-12-17, without --copy-wide.
ServerOptions installed041()
{
    return ServerOptions::parseHelp(kHelp041);
}

// The 0.4.1 server with --copy-wide, without --qsa-key16, --snap-stride
// and --host-cache-gib.
ServerOptions installedCopyWide()
{
    return ServerOptions::parseHelp(kHelpCopyWide);
}

// The last 0.4.1 server: all but --no-prompt-k4x2 and --prompt-hc2.
ServerOptions installedBeforeK4x2On()
{
    return ServerOptions::parseHelp(kHelpBeforeK4x2On);
}

// The 0.4.2 server: all but --prompt-hc2.
ServerOptions installed042()
{
    return ServerOptions::parseHelp(kHelp042);
}

// A server from 0.4.3 to 0.4.6: all but --prompt-slice-ms.
ServerOptions installed046()
{
    return ServerOptions::parseHelp(kHelp046);
}

// A server 0.4.7 or 0.4.8: all but --no-w4.
ServerOptions installed048()
{
    return ServerOptions::parseHelp(kHelp048);
}

// A server after 0.4.8: the newer defaults.
ServerOptions newDefaults()
{
    return ServerOptions::parseHelp(kHelpNewDefaults);
}

// A server with the kernel forms' ways back (2026-12-21).
ServerOptions kernelForms()
{
    return ServerOptions::parseHelp(kHelpKernelForms);
}

// A server with Ultra mode (2026-12-22).
ServerOptions ultra()
{
    return ServerOptions::parseHelp(kHelpUltra);
}

// A server with the copy corpus and the scale codes' switch (2026-12-22,
// after Ultra mode).
ServerOptions corpus()
{
    return ServerOptions::parseHelp(kHelpCorpus);
}

// A server with the agents' slices, unknown tool calls as text and
// pictures from the local network (2026-12-23).
ServerOptions agents()
{
    return ServerOptions::parseHelp(kHelpAgents);
}

// A server that keeps conversations across a restart and takes the cache
// on demand (2026-12-24).
ServerOptions kvDisk()
{
    return ServerOptions::parseHelp(kHelpKvDisk);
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

#ifdef _WIN32
void setVariable(const char* name, const char* value)
{
    SetEnvironmentVariableW(toWide(name).c_str(), value ? toWide(value).c_str() : nullptr);
}
#else
void setVariable(const char* name, const char* value)
{
    if (value)
        setenv(name, value, 1);
    else
        unsetenv(name);
}
#endif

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
    const ServerOptions options = installed030();
    NIBBLER_VERIFY(options.supports("--no-image-fetch"));
    NIBBLER_COMPARE(options.flags.size(), size_t(23));
    NIBBLER_VERIFY(!options.supports("--prompt-chunk"));
    NIBBLER_VERIFY(!options.supports("--kv8"));
    NIBBLER_VERIFY(!options.supports("--prompt-r16"));
    NIBBLER_VERIFY(!options.supports("--prompt-gdnc"));
    NIBBLER_VERIFY(!options.supports("--prompt-k4x2"));
    NIBBLER_VERIFY(!options.supports("--prompt-a16"));
    NIBBLER_VERIFY(!options.supports("--prompt-k8-min"));
    NIBBLER_VERIFY(!options.supports("--copy-wide"));
    NIBBLER_VERIFY(!options.supports("--snap-stride"));
    NIBBLER_VERIFY(!options.supports("--host-cache-gib"));
    NIBBLER_VERIFY(!options.supports("--qsa-key16"));
    NIBBLER_VERIFY(!old().supports("--no-image-fetch"));
}

NIBBLER_TEST_CASE(theNewestServerTakesThePromptChunkAndKv8)
{
    const ServerOptions options = everything();
    NIBBLER_VERIFY(options.supports("--prompt-chunk"));
    NIBBLER_VERIFY(options.supports("--kv8"));
    NIBBLER_VERIFY(options.supports("--no-image-fetch"));
    NIBBLER_VERIFY(options.supports("--prompt-r16"));
    NIBBLER_VERIFY(options.supports("--prompt-gdnc"));
    NIBBLER_VERIFY(options.supports("--prompt-k4x2"));
    NIBBLER_VERIFY(options.supports("--prompt-a16"));
    NIBBLER_VERIFY(options.supports("--prompt-k8-min"));
    NIBBLER_VERIFY(options.supports("--copy-wide"));
    NIBBLER_VERIFY(options.supports("--snap-stride"));
    NIBBLER_VERIFY(options.supports("--host-cache-gib"));
    NIBBLER_VERIFY(options.supports("--qsa-key16"));
    NIBBLER_VERIFY(options.supports("--no-prompt-k4x2"));
    NIBBLER_VERIFY(options.supports("--prompt-hc2"));
    NIBBLER_VERIFY(options.supports("--tables-gpu"));
    NIBBLER_VERIFY(options.supports("--snapshots"));
    NIBBLER_VERIFY(options.supports("--prompt-slice-ms"));
    NIBBLER_VERIFY(options.supports("--no-w4"));
    NIBBLER_VERIFY(options.supports("--ngram-ssd"));
    NIBBLER_VERIFY(options.supports("--ngram-cache-mib"));
    NIBBLER_COMPARE(options.flags.size(), size_t(42));
    // 0.4.2: all of them but the faster hyper-connection kernels; their
    // second line starts with "(the fold": no option.
    NIBBLER_VERIFY(!installed042().supports("--prompt-hc2"));
    NIBBLER_VERIFY(installed042().supports("--no-prompt-k4x2"));
    NIBBLER_VERIFY(installed042().supports("--prompt-r16"));
    NIBBLER_COMPARE(installed042().flags.size(), size_t(35));
    NIBBLER_VERIFY(!installedBeforeK4x2On().supports("--prompt-hc2"));
    NIBBLER_VERIFY(!installedBeforeK4x2On().supports("--no-prompt-k4x2"));
    NIBBLER_VERIFY(installedBeforeK4x2On().supports("--prompt-k4x2"));
    NIBBLER_COMPARE(installedBeforeK4x2On().flags.size(), size_t(34));
    // --prompt-a16's second line starts with "--prompt-k8-min)": no option.
    NIBBLER_VERIFY(!options.supports("--prompt-k8-min)"));
    // 0.4.1 before 2026-12-17: all of them but --copy-wide.
    NIBBLER_COMPARE(installed041().flags.size(), size_t(30));
    NIBBLER_VERIFY(installed041().supports("--prompt-a16"));
    NIBBLER_VERIFY(!installed041().supports("--copy-wide"));
    // With --copy-wide, before the three after it.
    NIBBLER_COMPARE(installedCopyWide().flags.size(), size_t(31));
    NIBBLER_VERIFY(installedCopyWide().supports("--copy-wide"));
    for (const char* flag : { "--snap-stride", "--host-cache-gib", "--qsa-key16", "--no-prompt-k4x2",
                              "--prompt-hc2" }) {
        NIBBLER_DATA_ROW(flag);
        NIBBLER_VERIFY(!installedCopyWide().supports(flag));
        NIBBLER_VERIFY(!installed041().supports(flag));
    }
    for (const char* flag : { "--prompt-chunk", "--kv8", "--prompt-r16", "--prompt-hc2",
                              "--prompt-gdnc", "--prompt-k4x2", "--prompt-a16", "--prompt-k8-min",
                              "--copy-wide", "--snap-stride", "--host-cache-gib",
                              "--qsa-key16" }) {
        NIBBLER_DATA_ROW(flag);
        NIBBLER_VERIFY(!installed021().supports(flag));
        NIBBLER_VERIFY(!old().supports(flag));
        // Not one every server has taken: unknown, it is not passed.
        NIBBLER_VERIFY(!ServerOptions().supports(flag));
    }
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
    const ServerLayout layout(kRoot);
    const ServerSettings defaults;
    const std::vector<std::string> args = ServerCommand::arguments(layout, defaults, everything());
    const std::vector<std::string> expected = { "--port",  "8085", "--ctx",  "196608",    "--slots",
                                                "8",       "--host", "127.0.0.1", "--models", kRootModels };
    NIBBLER_COMPARE(args.size(), expected.size());
    NIBBLER_VERIFY(args == expected);
    NIBBLER_VERIFY(ServerCommand::leftOut(defaults, old()).empty());
    NIBBLER_VERIFY(ServerCommand::leftOut(defaults, installed030()).empty());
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
    s.allowedHosts = { "nibbler.local", "*" };
    s.trustedOrigins = { "https://example.com" };
    s.promptK8 = "off";
    s.promptChunk = 16384;
    s.kv8 = true;
    s.promptK8Min = 0;
    s.copyWide = true;
    s.snapStride = true;
    s.hostCacheGib = 8;
    s.qsaKey16 = true;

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
    NIBBLER_VERIFY(!has(args, "--no-vision"));
    NIBBLER_VERIFY(has(args, "--no-image-fetch"));
    // Once for each host and origin.
    NIBBLER_COMPARE(countOf(args, "--allowed-host"), 2);
    NIBBLER_VERIFY(has(args, "nibbler.local"));
    NIBBLER_VERIFY(has(args, "*"));
    NIBBLER_COMPARE(valueOf(args, "--trusted-origin"), std::string("https://example.com"));
    NIBBLER_COMPARE(valueOf(args, "--prompt-chunk"), std::string("16384"));
    NIBBLER_COMPARE(countOf(args, "--kv8"), 1);
    NIBBLER_COMPARE(countOf(args, "--prompt-k8-min"), 1);
    NIBBLER_COMPARE(valueOf(args, "--prompt-k8-min"), std::string("0"));
    NIBBLER_COMPARE(countOf(args, "--copy-wide"), 1);
    NIBBLER_COMPARE(valueOf(args, "--copy-wide"), std::string("128"));
    NIBBLER_COMPARE(countOf(args, "--snap-stride"), 1);
    NIBBLER_COMPARE(valueOf(args, "--snap-stride"), std::string("8192"));
    NIBBLER_COMPARE(countOf(args, "--host-cache-gib"), 1);
    NIBBLER_COMPARE(valueOf(args, "--host-cache-gib"), std::string("8"));
    NIBBLER_COMPARE(countOf(args, "--qsa-key16"), 1);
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
    NIBBLER_VERIFY(line.find("--alias my-model") != std::string::npos);
    NIBBLER_VERIFY(line.find("--allowed-host \"*\"") == std::string::npos);
    NIBBLER_VERIFY(line.find("--allowed-host *") != std::string::npos);
    NIBBLER_VERIFY(line.find(" --prompt-chunk 16384") != std::string::npos);
    NIBBLER_VERIFY(line.find(" --kv8") != std::string::npos);
    NIBBLER_VERIFY(line.find(" --prompt-k8-min 0") != std::string::npos);
    NIBBLER_VERIFY(line.find(" --copy-wide 128") != std::string::npos);
    NIBBLER_VERIFY(line.find(" --snap-stride 8192") != std::string::npos);
    NIBBLER_VERIFY(line.find(" --host-cache-gib 8") != std::string::npos);
    NIBBLER_VERIFY(line.find(" --qsa-key16") != std::string::npos);
}

NIBBLER_TEST_CASE(theEightBitCacheIsPassedOnlyWhenOnAndTaken)
{
    const ServerLayout layout("C:/N");
    ServerSettings s;
    // Off, the default: nothing passed, the 16-bit cache.
    NIBBLER_VERIFY(!s.kv8);
    NIBBLER_VERIFY(!has(ServerCommand::arguments(layout, s, everything()), "--kv8"));

    s.kv8 = true;
    const std::vector<std::string> args = ServerCommand::arguments(layout, s, everything());
    NIBBLER_COMPARE(countOf(args, "--kv8"), 1);
    // A flag, with no value after it: the models folder comes before it,
    // so --kv8 is last or followed by another option.
    const auto at = std::find(args.begin(), args.end(), "--kv8");
    NIBBLER_VERIFY(at + 1 == args.end() || (at + 1)->rfind("--", 0) == 0);
    NIBBLER_VERIFY(ServerCommand::leftOut(s, everything()).empty());

    // The 0.3.0 server does not take it, and would end at it: left out,
    // and said.
    const std::vector<std::string> older = ServerCommand::arguments(layout, s, installed030());
    NIBBLER_VERIFY(!has(older, "--kv8"));
    NIBBLER_VERIFY(has(older, "--port"));
    NIBBLER_COMPARE(ServerCommand::leftOut(s, installed030()), (std::vector<std::string> { "--kv8" }));
    s.promptChunk = 16384;
    NIBBLER_COMPARE(ServerCommand::leftOut(s, installed030()),
                    (std::vector<std::string> { "--prompt-chunk", "--kv8" }));
    // Nor before the server has said what it takes.
    NIBBLER_VERIFY(!has(ServerCommand::arguments(layout, s, ServerOptions()), "--kv8"));
}

// The newer settings on, against 0.3.0: each said, in the order they would
// be passed.
NIBBLER_TEST_CASE(theNewerSettingsAreEachSaidToAnOlderServer)
{
    ServerSettings all;
    all.promptChunk = 16384;
    all.kv8 = true;
    all.promptK8Min = 0;
    all.copyWide = true;
    all.snapStride = true;
    all.hostCacheGib = 8;
    all.qsaKey16 = true;
    NIBBLER_COMPARE(ServerCommand::leftOut(all, installed030()),
                    (std::vector<std::string> { "--prompt-chunk", "--kv8", "--prompt-k8-min", "--copy-wide",
                                                "--snap-stride", "--host-cache-gib", "--qsa-key16" }));
}

NIBBLER_TEST_CASE(wideCopyRoundsArePassedOnlyWhenOnAndTaken)
{
    const ServerLayout layout("C:/N");
    ServerSettings s;
    // Off, the default: nothing passed, the server's own (off).
    NIBBLER_VERIFY(!s.copyWide);
    NIBBLER_VERIFY(!has(ServerCommand::arguments(layout, s, everything()), "--copy-wide"));
    NIBBLER_VERIFY(ServerCommand::commandLine(layout, s, everything()).find("--copy-wide")
                   == std::string::npos);

    // On: 128 rows, a value after the option.
    s.copyWide = true;
    const std::vector<std::string> args = ServerCommand::arguments(layout, s, everything());
    NIBBLER_COMPARE(countOf(args, "--copy-wide"), 1);
    NIBBLER_COMPARE(valueOf(args, "--copy-wide"), std::string("128"));
    NIBBLER_VERIFY(ServerCommand::commandLine(layout, s, everything()).find(" --copy-wide 128")
                   != std::string::npos);
    NIBBLER_VERIFY(ServerCommand::leftOut(s, everything()).empty());

    // A 0.4.1 server from before it, and 0.3.0, do not take it, and would
    // end at it: left out, and said.
    for (const ServerOptions& older : { installed041(), installed030() }) {
        const std::vector<std::string> olderArgs = ServerCommand::arguments(layout, s, older);
        NIBBLER_VERIFY(!has(olderArgs, "--copy-wide"));
        NIBBLER_VERIFY(!has(olderArgs, "128"));
        NIBBLER_VERIFY(has(olderArgs, "--port"));
        NIBBLER_COMPARE(ServerCommand::leftOut(s, older),
                        (std::vector<std::string> { "--copy-wide" }));
    }
    // Nor before the server has said what it takes.
    NIBBLER_VERIFY(!has(ServerCommand::arguments(layout, s, ServerOptions()), "--copy-wide"));
}

NIBBLER_TEST_CASE(theSnapshotsTheRamCacheAndTheIndexCopyArePassedOnlyWhenOnAndTaken)
{
    const ServerLayout layout("C:/N");
    // Off, the defaults: none passed, the server's own (off).
    const ServerSettings off;
    NIBBLER_VERIFY(!off.snapStride);
    NIBBLER_COMPARE(off.hostCacheGib, 0.0);
    NIBBLER_VERIFY(!off.qsaKey16);
    const std::string offLine = ServerCommand::commandLine(layout, off, everything());
    for (const char* flag : { "--snap-stride", "--host-cache-gib", "--qsa-key16" }) {
        NIBBLER_DATA_ROW(flag);
        NIBBLER_VERIFY(!has(ServerCommand::arguments(layout, off, everything()), flag));
        NIBBLER_VERIFY(offLine.find(flag) == std::string::npos);
    }

    struct Row {
        const char* flag;
        void (*set)(ServerSettings&);
        // The value after the option; empty for a flag alone.
        const char* value;
    };
    const Row rows[] = {
        { "--snap-stride", [](ServerSettings& s) { s.snapStride = true; }, "8192" },
        { "--host-cache-gib", [](ServerSettings& s) { s.hostCacheGib = 8; }, "8" },
        // A part of a GiB, as the server's double takes it: a point, not
        // the locale's comma.
        { "--host-cache-gib", [](ServerSettings& s) { s.hostCacheGib = 1.5; }, "1.5" },
        { "--qsa-key16", [](ServerSettings& s) { s.qsaKey16 = true; }, "" },
    };
    for (const Row& row : rows) {
        NIBBLER_DATA_ROW(std::string(row.flag) + " " + row.value);
        ServerSettings s;
        row.set(s);
        const std::vector<std::string> args = ServerCommand::arguments(layout, s, everything());
        NIBBLER_COMPARE(countOf(args, row.flag), 1);
        const auto at = std::find(args.begin(), args.end(), row.flag);
        if (*row.value) {
            NIBBLER_COMPARE(valueOf(args, row.flag), std::string(row.value));
            NIBBLER_VERIFY(ServerCommand::commandLine(layout, s, everything())
                               .find(" " + std::string(row.flag) + " " + row.value)
                           != std::string::npos);
        } else {
            // A flag, with no value after it.
            NIBBLER_VERIFY(at + 1 == args.end() || (at + 1)->rfind("--", 0) == 0);
        }
        NIBBLER_VERIFY(ServerCommand::leftOut(s, everything()).empty());

        // The servers before them -- with the wide copy rounds, 0.4.1
        // before those, 0.3.0 -- do not take them, and would end at them:
        // left out, and said.
        for (const ServerOptions& older : { installedCopyWide(), installed041(), installed030() }) {
            const std::vector<std::string> olderArgs = ServerCommand::arguments(layout, s, older);
            NIBBLER_VERIFY(!has(olderArgs, row.flag));
            NIBBLER_VERIFY(has(olderArgs, "--port"));
            NIBBLER_COMPARE(ServerCommand::leftOut(s, older),
                            (std::vector<std::string> { row.flag }));
        }
        // Nor before the server has said what it takes.
        NIBBLER_VERIFY(!has(ServerCommand::arguments(layout, s, ServerOptions()), row.flag));
    }
}

// The resume points' number and the lookup tables in the GPU share: passed
// where set, the number as it is (0 too), and only to a server that takes
// them (after 0.4.5).
NIBBLER_TEST_CASE(theResumePointsAndTheTablesOnTheGpuArePassedOnlyWhenSetAndTaken)
{
    const ServerLayout layout("C:/N");
    // The defaults: the server's own choice of resume points, the tables
    // pinned; neither passed.
    const ServerSettings off;
    NIBBLER_VERIFY(!off.snapshots);
    NIBBLER_VERIFY(!off.tablesGpu);
    for (const char* flag : { "--snapshots", "--tables-gpu" }) {
        NIBBLER_DATA_ROW(flag);
        NIBBLER_VERIFY(!has(ServerCommand::arguments(layout, off, everything()), flag));
        NIBBLER_VERIFY(ServerCommand::commandLine(layout, off, everything()).find(flag) == std::string::npos);
    }

    for (const int count : { 0, 8, 64 }) {
        NIBBLER_DATA_ROW("--snapshots " + std::to_string(count));
        ServerSettings s;
        s.snapshots = count;
        const std::vector<std::string> args = ServerCommand::arguments(layout, s, everything());
        NIBBLER_COMPARE(countOf(args, "--snapshots"), 1);
        NIBBLER_COMPARE(valueOf(args, "--snapshots"), std::to_string(count));
        NIBBLER_VERIFY(ServerCommand::commandLine(layout, s, everything())
                           .find(" --snapshots " + std::to_string(count))
                       != std::string::npos);
        NIBBLER_VERIFY(ServerCommand::leftOut(s, everything()).empty());
    }

    ServerSettings tables;
    tables.tablesGpu = true;
    const std::vector<std::string> args = ServerCommand::arguments(layout, tables, everything());
    NIBBLER_COMPARE(countOf(args, "--tables-gpu"), 1);
    // A flag alone, the last argument here.
    NIBBLER_COMPARE(args.back(), std::string("--tables-gpu"));
    NIBBLER_VERIFY(ServerCommand::commandLine(layout, tables, everything()).find(" --tables-gpu") != std::string::npos);

    // The released servers do not take them, and would end at them: left
    // out, and said.
    ServerSettings both = tables;
    both.snapshots = 8;
    for (const ServerOptions& older : { installed042(), installed041(), installed030() }) {
        const std::vector<std::string> olderArgs = ServerCommand::arguments(layout, both, older);
        NIBBLER_VERIFY(!has(olderArgs, "--snapshots"));
        NIBBLER_VERIFY(!has(olderArgs, "--tables-gpu"));
        NIBBLER_VERIFY(has(olderArgs, "--port"));
        NIBBLER_COMPARE(ServerCommand::leftOut(both, older),
                        (std::vector<std::string> { "--snapshots", "--tables-gpu" }));
    }
    // Nor before the server has said what it takes.
    NIBBLER_VERIFY(!has(ServerCommand::arguments(layout, both, ServerOptions()), "--snapshots"));
    NIBBLER_VERIFY(!has(ServerCommand::arguments(layout, both, ServerOptions()), "--tables-gpu"));
}

// The prompt slices: passed with their number of ms where set (the
// switch's 600, or one settings.json has), not at 0, the server's own;
// and only to a server after 0.4.6, which is the first to take them.
NIBBLER_TEST_CASE(thePromptSlicesArePassedOnlyWhenSetAndTaken)
{
    const ServerLayout layout("C:/N");
    const ServerSettings off;
    NIBBLER_COMPARE(off.promptSliceMs, 0);
    NIBBLER_VERIFY(!has(ServerCommand::arguments(layout, off, everything()), "--prompt-slice-ms"));
    NIBBLER_VERIFY(ServerCommand::commandLine(layout, off, everything()).find("--prompt-slice-ms")
                   == std::string::npos);
    NIBBLER_VERIFY(ServerCommand::leftOut(off, installed046()).empty());

    for (const int ms : { ServerLimits::kPromptSliceMs, 150, 60000 }) {
        NIBBLER_DATA_ROW(std::to_string(ms));
        ServerSettings s;
        s.promptSliceMs = ms;
        const std::vector<std::string> args = ServerCommand::arguments(layout, s, everything());
        NIBBLER_COMPARE(countOf(args, "--prompt-slice-ms"), 1);
        NIBBLER_COMPARE(valueOf(args, "--prompt-slice-ms"), std::to_string(ms));
        NIBBLER_VERIFY(ServerCommand::commandLine(layout, s, everything())
                           .find(" --prompt-slice-ms " + std::to_string(ms))
                       != std::string::npos);
        NIBBLER_VERIFY(ServerCommand::leftOut(s, everything()).empty());

        // The released servers do not take it, and would end at it: left
        // out, and said; the rest is passed.
        for (const ServerOptions& older : { installed046(), installed042(), installed030() }) {
            const std::vector<std::string> olderArgs = ServerCommand::arguments(layout, s, older);
            NIBBLER_VERIFY(!has(olderArgs, "--prompt-slice-ms"));
            NIBBLER_VERIFY(has(olderArgs, "--port"));
            NIBBLER_COMPARE(ServerCommand::leftOut(s, older),
                            (std::vector<std::string> { "--prompt-slice-ms" }));
        }
        // Nor before the server has said what it takes.
        NIBBLER_VERIFY(!has(ServerCommand::arguments(layout, s, ServerOptions()), "--prompt-slice-ms"));
    }
}

// The n-gram table on the SSD: --ngram-ssd where it is on, its page cache
// with it where set and not the server's own 1024, never without it; and
// only to a server that lists them (after 0.4.8). An older one is told
// nothing, and the start says so.
NIBBLER_TEST_CASE(theNgramTableOnTheSsdIsPassedOnlyWhenOnAndTaken)
{
    const ServerLayout layout("C:/N");
    const ServerSettings off;
    NIBBLER_VERIFY(!off.ngramSsd);
    for (const char* flag : { "--ngram-ssd", "--ngram-cache-mib" }) {
        NIBBLER_DATA_ROW(flag);
        NIBBLER_VERIFY(!has(ServerCommand::arguments(layout, off, everything()), flag));
        NIBBLER_VERIFY(ServerCommand::commandLine(layout, off, everything()).find(flag) == std::string::npos);
    }

    ServerSettings on;
    on.ngramSsd = true;
    std::vector<std::string> args = ServerCommand::arguments(layout, on, everything());
    NIBBLER_COMPARE(countOf(args, "--ngram-ssd"), 1);
    NIBBLER_VERIFY(!has(args, "--ngram-cache-mib"));
    NIBBLER_COMPARE(args.back(), std::string("--ngram-ssd"));
    NIBBLER_VERIFY(ServerCommand::commandLine(layout, on, everything()).find(" --ngram-ssd") != std::string::npos);
    NIBBLER_VERIFY(ServerCommand::leftOut(on, everything()).empty());

    // The server's own size is not said; any other is, after the switch.
    on.ngramCacheMib = ServerLimits::kNgramCacheMibDefault;
    NIBBLER_VERIFY(!has(ServerCommand::arguments(layout, on, everything()), "--ngram-cache-mib"));
    for (const int mib : { 64, 2048, 65536 }) {
        NIBBLER_DATA_ROW(std::to_string(mib));
        on.ngramCacheMib = mib;
        args = ServerCommand::arguments(layout, on, everything());
        NIBBLER_COMPARE(countOf(args, "--ngram-cache-mib"), 1);
        NIBBLER_COMPARE(valueOf(args, "--ngram-cache-mib"), std::to_string(mib));
        NIBBLER_VERIFY(ServerCommand::commandLine(layout, on, everything())
                           .find(" --ngram-ssd --ngram-cache-mib " + std::to_string(mib))
                       != std::string::npos);
        NIBBLER_VERIFY(ServerCommand::leftOut(on, everything()).empty());
    }

    // A size kept while the switch is off: nothing passed.
    ServerSettings sizedOff;
    sizedOff.ngramCacheMib = 2048;
    NIBBLER_VERIFY(!has(ServerCommand::arguments(layout, sizedOff, everything()), "--ngram-cache-mib"));
    NIBBLER_VERIFY(ServerCommand::leftOut(sizedOff, installed048()).empty());

    // The released servers do not take them, and would end at them: left
    // out, and said; the rest is passed.
    for (const ServerOptions& older : { installed048(), installed046(), installed042(), installed030(), old() }) {
        const std::vector<std::string> olderArgs = ServerCommand::arguments(layout, on, older);
        NIBBLER_VERIFY(!has(olderArgs, "--ngram-ssd"));
        NIBBLER_VERIFY(!has(olderArgs, "--ngram-cache-mib"));
        NIBBLER_VERIFY(has(olderArgs, "--port"));
        NIBBLER_COMPARE(ServerCommand::leftOut(on, older),
                        (std::vector<std::string> { "--ngram-ssd", "--ngram-cache-mib" }));
    }
    // Nor before the server has said what it takes.
    NIBBLER_VERIFY(!has(ServerCommand::arguments(layout, on, ServerOptions()), "--ngram-ssd"));
}

// The n-gram table in 5 or 4 bits: --ngram-bits with the number, only to a
// server that lists it; nothing at 8, the server's own, and nothing with
// the table on the SSD, which the server refuses beside it.
NIBBLER_TEST_CASE(theNgramTablesBitsArePassedOnlyWhereTakenAndNotWithTheSsd)
{
    const ServerLayout layout("C:/N");
    const ServerOptions takes = ServerOptions::parseHelp(kHelpNgramBits);
    NIBBLER_VERIFY(takes.supports("--ngram-bits"));
    NIBBLER_COMPARE(takes.flags.size(), everything().flags.size() + 1);

    ServerSettings s;
    NIBBLER_COMPARE(s.ngramBits, 8);
    NIBBLER_VERIFY(!has(ServerCommand::arguments(layout, s, takes), "--ngram-bits"));
    NIBBLER_VERIFY(ServerCommand::leftOut(s, everything()).empty());

    for (const int bits : { 5, 4 }) {
        NIBBLER_DATA_ROW(std::to_string(bits));
        s = ServerSettings();
        s.ngramBits = bits;
        const std::vector<std::string> args = ServerCommand::arguments(layout, s, takes);
        NIBBLER_COMPARE(countOf(args, "--ngram-bits"), 1);
        NIBBLER_COMPARE(valueOf(args, "--ngram-bits"), std::to_string(bits));
        // Ultra mode is no part of it.
        NIBBLER_VERIFY(!has(args, "--ultra"));
        NIBBLER_VERIFY(ServerCommand::commandLine(layout, s, takes).find(" --ngram-bits " + std::to_string(bits))
                       != std::string::npos);
        NIBBLER_VERIFY(ServerCommand::leftOut(s, takes).empty());

        // With the tables in the GPU's share too.
        s.tablesGpu = true;
        NIBBLER_COMPARE(valueOf(ServerCommand::arguments(layout, s, takes), "--ngram-bits"), std::to_string(bits));

        // An older server is told nothing, and the start says so.
        for (const ServerOptions& older : { everything(), installed048(), installed030() }) {
            NIBBLER_VERIFY(!has(ServerCommand::arguments(layout, s, older), "--ngram-bits"));
            const std::vector<std::string> left = ServerCommand::leftOut(s, older);
            NIBBLER_VERIFY(std::find(left.begin(), left.end(), "--ngram-bits") != left.end());
        }
        // Nor before the server has said what it takes.
        NIBBLER_VERIFY(!has(ServerCommand::arguments(layout, s, ServerOptions()), "--ngram-bits"));

        // On the SSD: that switch alone, and nothing said to be left out.
        s.ngramSsd = true;
        const std::vector<std::string> ssd = ServerCommand::arguments(layout, s, takes);
        NIBBLER_VERIFY(has(ssd, "--ngram-ssd"));
        NIBBLER_VERIFY(!has(ssd, "--ngram-bits"));
        NIBBLER_VERIFY(ServerCommand::leftOut(s, takes).empty());
    }
}

// The kernel forms of 2026-12-21 and the scale codes: the servers that
// list their ways back (--no-k8-tma, --no-qfuse, --no-pick-parts,
// --no-sc5) are never given one, nor the forms' own switches, whatever
// else the settings ask -- the new kernels work, and need no way back. So
// nothing of them is ever left out either.
NIBBLER_TEST_CASE(theKernelFormsAndTheScaleCodesAreNeverPassed)
{
    const ServerLayout layout("C:/N");
    const std::vector<const char*> ways = { "--no-k8-tma", "--no-qfuse", "--no-pick-parts", "--no-sc5" };
    // Listed by the servers that have them, the forms' own switches only
    // in passing.
    for (const char* flag : { "--no-k8-tma", "--no-qfuse", "--no-pick-parts" }) {
        NIBBLER_DATA_ROW(std::string("listed ") + flag);
        NIBBLER_VERIFY(kernelForms().supports(flag));
        NIBBLER_VERIFY(agents().supports(flag));
    }
    NIBBLER_VERIFY(corpus().supports("--no-sc5"));
    // Five more than the newer defaults' list, and --pick-parts, whose line
    // of the help starts with it; nothing else from the text around them.
    NIBBLER_COMPARE(kernelForms().flags.size(), newDefaults().flags.size() + 6);

    // Settings with everything on and set, Ultra mode with every part off.
    ServerSettings all = ServerSettings::defaultsFor(true);
    all.ultra = true;
    all.ultraParts = {};
    all.copyCorpusMib = 64;
    all.promptSliceMs = all.agentSliceMs = 600;
    all.unknownCallsAsText = all.imageFetchPrivate = true;
    for (const ServerSettings& s : { ServerSettings(), ServerSettings::defaultsFor(true), all }) {
        for (const ServerOptions& options : { kernelForms(), ultra(), corpus(), agents() }) {
            const std::vector<std::string> args = ServerCommand::arguments(layout, s, options);
            for (const char* flag : { "--no-k8-tma", "--no-qfuse", "--no-pick-parts", "--no-sc5", "--k8-tma",
                                      "--qfuse", "--pick-parts", "--sc5" }) {
                NIBBLER_DATA_ROW(std::string("never ") + flag);
                NIBBLER_VERIFY(!has(args, flag));
            }
            const std::string line = ServerCommand::commandLine(layout, s, options);
            for (const char* flag : ways)
                NIBBLER_VERIFY(line.find(flag) == std::string::npos);
            for (const std::string& left : ServerCommand::leftOut(s, newDefaults()))
                NIBBLER_VERIFY(std::find(ways.begin(), ways.end(), left) == ways.end());
        }
    }
}

// Ultra mode and its parts: --ultra where on, and after it, for each part
// turned off, the part's option (--ultra-accept 0, --ultra-accept-sampled
// 0, --no-gdn16), once each; a part on passes nothing (the server's own
// with Ultra mode). Without Ultra mode none of them, whatever the parts
// say; --gdn16 never. Each only to a server that takes it: one before Ultra
// mode is passed nothing of them, and they are said to be left out.
NIBBLER_TEST_CASE(ultraModeAndItsPartsArePassedOnlyWithItAndWhereTaken)
{
    const ServerLayout layout("C:/N");
    const ServerOptions options = ultra();
    const std::vector<const char*> listed = { "--ultra", "--no-gdn16", "--ultra-accept", "--ultra-accept-sampled" };
    for (const char* flag : listed) {
        NIBBLER_DATA_ROW(std::string("listed ") + flag);
        NIBBLER_VERIFY(options.supports(flag));
        NIBBLER_VERIFY(agents().supports(flag));
        NIBBLER_VERIFY(!kernelForms().supports(flag));
    }
    NIBBLER_VERIFY(options.newDefaults());
    // --gdn16, --block-verify, --ultra, --ultra-accept and
    // --ultra-accept-sampled at their lines' starts, --no-gdn16,
    // --no-block-verify and --no-ultra in passing.
    NIBBLER_COMPARE(options.flags.size(), kernelForms().flags.size() + 8);
    const std::vector<const char*> all = { "--ultra", "--no-ultra", "--gdn16", "--no-gdn16", "--ultra-accept",
                                           "--ultra-accept-sampled" };

    // Ultra mode off: nothing of it, its parts on or off, to any server;
    // nothing to leave out.
    ServerSettings partsOff = ServerSettings::defaultsFor(true);
    partsOff.ultraParts = {};
    for (const ServerSettings& off : { ServerSettings(), ServerSettings::defaultsFor(true), partsOff }) {
        for (const ServerOptions& server : { options, agents(), kernelForms(), old() }) {
            const std::vector<std::string> args = ServerCommand::arguments(layout, off, server);
            const std::vector<std::string> left = ServerCommand::leftOut(off, server);
            for (const char* flag : all) {
                NIBBLER_DATA_ROW(std::string("off ") + flag);
                NIBBLER_VERIFY(!has(args, flag));
                NIBBLER_VERIFY(!has(left, flag));
            }
        }
    }

    // On, every part on: --ultra alone, after the other options.
    ServerSettings on = ServerSettings::defaultsFor(true);
    on.ultra = true;
    for (const ServerOptions& server : { options, agents() }) {
        const std::vector<std::string> args = ServerCommand::arguments(layout, on, server);
        for (const char* flag : all)
            NIBBLER_COMPARE(countOf(args, flag), std::string(flag) == "--ultra" ? 1 : 0);
        NIBBLER_COMPARE(args.back(), std::string("--ultra"));
        NIBBLER_VERIFY(ServerCommand::leftOut(on, server).empty());
    }

    // One part off at a time: its option after --ultra, nothing else.
    struct Case {
        UltraPart part;
        const char* flag;
        const char* value;
    };
    const Case cases[] = {
        { UltraPart::GreedyAcceptance, "--ultra-accept", "0" },
        { UltraPart::SampledAcceptance, "--ultra-accept-sampled", "0" },
        { UltraPart::State16, "--no-gdn16", "" },
    };
    for (const Case& c : cases) {
        NIBBLER_DATA_ROW(c.flag);
        ServerSettings s = on;
        s.setUltraPart(c.part, false);
        const std::vector<std::string> args = ServerCommand::arguments(layout, s, options);
        for (const char* flag : all)
            NIBBLER_COMPARE(countOf(args, flag), std::string(flag) == "--ultra" || std::string(flag) == c.flag ? 1 : 0);
        if (*c.value)
            NIBBLER_COMPARE(valueOf(args, c.flag), std::string(c.value));
        const std::string expected = std::string(" --ultra ") + c.flag + (*c.value ? std::string(" ") + c.value : "");
        NIBBLER_VERIFY(ServerCommand::commandLine(layout, s, options).find(expected) != std::string::npos);
        NIBBLER_VERIFY(ServerCommand::leftOut(s, options).empty());
        // Without Ultra mode: nothing.
        ServerSettings without = s;
        without.ultra = false;
        NIBBLER_VERIFY(!has(ServerCommand::arguments(layout, without, options), c.flag));
        // A server before Ultra mode would end at them: left out, and said.
        for (const ServerOptions& older : { kernelForms(), newDefaults(), everything(), installed048(), old() }) {
            const std::vector<std::string> olderArgs = ServerCommand::arguments(layout, s, older);
            NIBBLER_VERIFY(!has(olderArgs, "--ultra"));
            NIBBLER_VERIFY(!has(olderArgs, c.flag));
            NIBBLER_VERIFY(has(olderArgs, "--port"));
            const std::vector<std::string> left = ServerCommand::leftOut(s, older);
            NIBBLER_VERIFY(has(left, "--ultra"));
            NIBBLER_VERIFY(has(left, c.flag));
        }
        // Nor before the server has said what it takes.
        NIBBLER_VERIFY(!has(ServerCommand::arguments(layout, s, ServerOptions()), c.flag));
    }

    // Every part off: all of them after --ultra, in their order, at the end
    // -- and so to the dry run, which plans the memory the start takes.
    ServerSettings none = on;
    none.ultraParts = {};
    const std::vector<std::string> args = ServerCommand::arguments(layout, none, options);
    const std::vector<std::string> tail = { "--ultra",  "--ultra-accept", "0", "--ultra-accept-sampled",
                                            "0",        "--no-gdn16" };
    NIBBLER_VERIFY(args.size() >= tail.size());
    if (args.size() >= tail.size())
        NIBBLER_COMPARE(std::vector<std::string>(args.end() - static_cast<ptrdiff_t>(tail.size()), args.end()), tail);
    NIBBLER_VERIFY(ServerCommand::commandLine(layout, none, options)
                       .find(" --ultra --ultra-accept 0 --ultra-accept-sampled 0 --no-gdn16")
                   != std::string::npos);
    NIBBLER_COMPARE(countOf(args, "--gdn16"), 0);
}

// The Mistral 5 Nano server (the stand-in as it) takes none of Ultra
// mode's options: a command line made for its options carries none of
// them, and they are said to be left out.
NIBBLER_TEST_CASE(theNanoServerTakesNoneOfUltraModesOptions)
{
    const ServerLayout layout("C:/N");
    std::string why;
    setVariable("FAKE_NIBBLER_HELP", "nano");
    const ServerOptions nano = ServerOptions::probe(FAKE_NIBBLER_EXE, &why);
    setVariable("FAKE_NIBBLER_HELP", nullptr);
    NIBBLER_VERIFY(nano.known);
    const std::vector<const char*> all = { "--ultra", "--no-ultra", "--gdn16", "--no-gdn16", "--ultra-accept",
                                           "--ultra-accept-sampled" };
    for (const char* flag : all) {
        NIBBLER_DATA_ROW(std::string("nano ") + flag);
        NIBBLER_VERIFY(!nano.supports(flag));
    }
    ServerSettings on = ServerSettings::defaultsFor(true);
    on.ultra = true;
    on.setUltraPart(UltraPart::State16, false);
    const std::vector<std::string> args = ServerCommand::arguments(layout, on, nano);
    for (const char* flag : all)
        NIBBLER_VERIFY(!has(args, flag));
    const std::vector<std::string> left = ServerCommand::leftOut(on, nano);
    for (const char* flag : { "--ultra", "--no-gdn16" })
        NIBBLER_VERIFY(has(left, flag));
}

// The copy corpus, from settings.json (no switch on the settings page):
// --copy-corpus N for a corpus above 0, only to a server that takes it,
// after Ultra mode's as the start scripts pass it; nothing for 0. A server
// without it -- Ultra mode's, of the same day -- is passed nothing of it,
// and it is said to be left out.
NIBBLER_TEST_CASE(theCopyCorpusIsTheFilesWordWhereTaken)
{
    const ServerLayout layout("C:/N");
    const ServerOptions options = corpus();
    for (const char* flag : { "--copy-corpus", "--no-copy-corpus", "--no-sc5" }) {
        NIBBLER_DATA_ROW(std::string("listed ") + flag);
        NIBBLER_VERIFY(options.supports(flag));
        NIBBLER_VERIFY(!ultra().supports(flag));
    }
    NIBBLER_VERIFY(options.newDefaults());
    // --no-sc5 and --copy-corpus at their lines' starts, --no-copy-corpus
    // in passing; --sc5 in passing is no "--no-", and not taken up.
    NIBBLER_VERIFY(!options.supports("--sc5"));
    NIBBLER_COMPARE(options.flags.size(), ultra().flags.size() + 3);

    const std::vector<const char*> all = { "--copy-corpus", "--no-copy-corpus" };
    // Left out, or 0: nothing of it, to any server.
    ServerSettings zero = ServerSettings::defaultsFor(true);
    zero.copyCorpusMib = 0;
    for (const ServerSettings& none : { ServerSettings(), ServerSettings::defaultsFor(true), zero }) {
        NIBBLER_VERIFY(none.copyCorpusMib == 0);
        const std::vector<std::string> args = ServerCommand::arguments(layout, none, options);
        for (const char* flag : all) {
            NIBBLER_DATA_ROW(std::string("unset ") + flag);
            NIBBLER_VERIFY(!has(args, flag));
        }
        NIBBLER_VERIFY(ServerCommand::leftOut(none, options).empty());
        NIBBLER_VERIFY(ServerCommand::leftOut(none, ultra()).empty());
    }

    for (const int mib : { 64, 1, 4096 }) {
        NIBBLER_DATA_ROW("--copy-corpus " + std::to_string(mib));
        ServerSettings s = ServerSettings::defaultsFor(true);
        s.copyCorpusMib = mib;
        const std::vector<std::string> args = ServerCommand::arguments(layout, s, options);
        NIBBLER_COMPARE(countOf(args, "--copy-corpus"), 1);
        NIBBLER_COMPARE(valueOf(args, "--copy-corpus"), std::to_string(mib));
        NIBBLER_VERIFY(ServerCommand::commandLine(layout, s, options).find(" --copy-corpus " + std::to_string(mib))
                       != std::string::npos);
        NIBBLER_VERIFY(ServerCommand::leftOut(s, options).empty());
        // A server before it would end at it: left out, and said.
        for (const ServerOptions& older : { ultra(), kernelForms(), newDefaults(), everything(), installed048(), old() }) {
            const std::vector<std::string> olderArgs = ServerCommand::arguments(layout, s, older);
            NIBBLER_VERIFY(!has(olderArgs, "--copy-corpus"));
            NIBBLER_VERIFY(has(olderArgs, "--port"));
            NIBBLER_VERIFY(has(ServerCommand::leftOut(s, older), "--copy-corpus"));
        }
        // Nor before the server has said what it takes.
        NIBBLER_VERIFY(!has(ServerCommand::arguments(layout, s, ServerOptions()), "--copy-corpus"));
    }

    // After Ultra mode's, in the start scripts' order.
    ServerSettings on = ServerSettings::defaultsFor(true);
    on.ultra = true;
    on.copyCorpusMib = 64;
    const std::vector<std::string> args = ServerCommand::arguments(layout, on, options);
    const std::vector<std::string> tail = { "--ultra", "--copy-corpus", "64" };
    NIBBLER_VERIFY(args.size() >= tail.size());
    if (args.size() >= tail.size())
        NIBBLER_COMPARE(std::vector<std::string>(args.end() - static_cast<ptrdiff_t>(tail.size()), args.end()), tail);
    NIBBLER_VERIFY(ServerCommand::commandLine(layout, on, options).find(" --ultra --copy-corpus 64")
                   != std::string::npos);
    // To Ultra mode's server, Ultra mode alone, and the corpus said.
    const std::vector<std::string> ultraArgs = ServerCommand::arguments(layout, on, ultra());
    NIBBLER_VERIFY(has(ultraArgs, "--ultra") && !has(ultraArgs, "--copy-corpus"));
    NIBBLER_COMPARE(ServerCommand::leftOut(on, ultra()), (std::vector<std::string>{ "--copy-corpus" }));
}

// The options of 2026-12-23: the agents' slices with their number of ms
// where set, not at 0; unknown tool calls as text where on; pictures from
// the local network only with the pictures and their fetching on, which
// it widens. Each only to a server that lists it; an older one is told
// nothing, and the start says so.
NIBBLER_TEST_CASE(theAgentsSlicesUnknownCallsAndLocalPicturesArePassedOnlyWhenSetAndTaken)
{
    const ServerLayout layout("C:/N");
    const ServerOptions options = agents();
    for (const char* flag : { "--agent-slice-ms", "--unknown-calls-as-text", "--image-fetch-private" }) {
        NIBBLER_DATA_ROW(std::string("listed ") + flag);
        NIBBLER_VERIFY(options.supports(flag));
        NIBBLER_VERIFY(!corpus().supports(flag));
    }
    NIBBLER_VERIFY(options.newDefaults());
    NIBBLER_COMPARE(options.flags.size(), corpus().flags.size() + 3);

    const std::vector<const char*> all = { "--agent-slice-ms", "--unknown-calls-as-text", "--image-fetch-private" };
    for (const ServerSettings& none : { ServerSettings(), ServerSettings::defaultsFor(true) }) {
        const std::vector<std::string> args = ServerCommand::arguments(layout, none, options);
        for (const char* flag : all) {
            NIBBLER_DATA_ROW(std::string("unset ") + flag);
            NIBBLER_VERIFY(!has(args, flag));
        }
        NIBBLER_VERIFY(ServerCommand::leftOut(none, options).empty());
        NIBBLER_VERIFY(ServerCommand::leftOut(none, corpus()).empty());
    }

    struct Case {
        const char* flag;
        const char* value;
        std::function<void(ServerSettings&)> set;
    };
    const Case cases[] = {
        { "--agent-slice-ms", "600", [](ServerSettings& s) { s.agentSliceMs = ServerLimits::kPromptSliceMs; } },
        { "--agent-slice-ms", "900", [](ServerSettings& s) { s.agentSliceMs = 900; } },
        { "--agent-slice-ms", "60000", [](ServerSettings& s) { s.agentSliceMs = 60000; } },
        { "--unknown-calls-as-text", "", [](ServerSettings& s) { s.unknownCallsAsText = true; } },
        { "--image-fetch-private", "", [](ServerSettings& s) { s.imageFetchPrivate = true; } },
    };
    for (const Case& c : cases) {
        NIBBLER_DATA_ROW(std::string(c.flag) + " " + c.value);
        ServerSettings s = ServerSettings::defaultsFor(true);
        c.set(s);
        const std::vector<std::string> args = ServerCommand::arguments(layout, s, options);
        for (const char* flag : all)
            NIBBLER_COMPARE(countOf(args, flag), std::string(flag) == c.flag ? 1 : 0);
        const std::string expected = *c.value ? std::string(" ") + c.flag + " " + c.value : std::string(" ") + c.flag;
        if (*c.value)
            NIBBLER_COMPARE(valueOf(args, c.flag), std::string(c.value));
        NIBBLER_VERIFY(ServerCommand::commandLine(layout, s, options).find(expected) != std::string::npos);
        NIBBLER_VERIFY(ServerCommand::leftOut(s, options).empty());
        // A server before them would end at it: left out, and said.
        for (const ServerOptions& older : { corpus(), ultra(), newDefaults(), everything(), installed048(), old() }) {
            const std::vector<std::string> olderArgs = ServerCommand::arguments(layout, s, older);
            NIBBLER_VERIFY(!has(olderArgs, c.flag));
            NIBBLER_VERIFY(has(olderArgs, "--port"));
            NIBBLER_VERIFY(has(ServerCommand::leftOut(s, older), c.flag));
        }
        NIBBLER_VERIFY(!has(ServerCommand::arguments(layout, s, ServerOptions()), c.flag));
    }

    // 0 is off: nothing, as with the key left out.
    ServerSettings zero = ServerSettings::defaultsFor(true);
    zero.agentSliceMs = 0;
    NIBBLER_VERIFY(!has(ServerCommand::arguments(layout, zero, options), "--agent-slice-ms"));
    // Both kinds of slices, each with its own number.
    ServerSettings slices = ServerSettings::defaultsFor(true);
    slices.promptSliceMs = 300;
    slices.agentSliceMs = 600;
    const std::vector<std::string> sliceArgs = ServerCommand::arguments(layout, slices, options);
    NIBBLER_COMPARE(valueOf(sliceArgs, "--prompt-slice-ms"), std::string("300"));
    NIBBLER_COMPARE(valueOf(sliceArgs, "--agent-slice-ms"), std::string("600"));

    // Pictures from the local network widen the fetching: with it off, or
    // the pictures off, there is nothing to widen, and nothing is passed
    // or said.
    ServerSettings local = ServerSettings::defaultsFor(true);
    local.imageFetchPrivate = true;
    local.imageFetch = false;
    {
        const std::vector<std::string> args = ServerCommand::arguments(layout, local, options);
        NIBBLER_VERIFY(has(args, "--no-image-fetch"));
        NIBBLER_VERIFY(!has(args, "--image-fetch-private"));
        NIBBLER_VERIFY(!has(ServerCommand::leftOut(local, corpus()), "--image-fetch-private"));
    }
    local.imageFetch = true;
    local.images = false;
    {
        const std::vector<std::string> args = ServerCommand::arguments(layout, local, options);
        NIBBLER_VERIFY(has(args, "--no-vision"));
        NIBBLER_VERIFY(!has(args, "--image-fetch-private"));
        NIBBLER_VERIFY(!has(ServerCommand::leftOut(local, corpus()), "--image-fetch-private"));
    }
}

// The options of 2026-12-24: the cache on demand where on; the folder of
// the conversations kept across a restart where set, quoted as a path, and
// its size only with it and above 0. Each only to a server that lists it;
// an older one is told nothing, and the start says so.
NIBBLER_TEST_CASE(theConversationsKeptOnDiskAndTheCacheOnDemandArePassedOnlyWhenSetAndTaken)
{
    const ServerLayout layout("C:/N");
    const ServerOptions options = kvDisk();
    const std::vector<const char*> all = { "--kv-disk-dir", "--kv-disk-gib", "--kv-on-demand" };
    for (const char* flag : { "--kv-disk-dir", "--kv-disk-gib", "--kv-on-demand", "--no-kv-on-demand" }) {
        NIBBLER_DATA_ROW(std::string("listed ") + flag);
        NIBBLER_VERIFY(options.supports(flag));
        NIBBLER_VERIFY(!agents().supports(flag));
    }
    NIBBLER_VERIFY(options.newDefaults());
    NIBBLER_COMPARE(options.flags.size(), agents().flags.size() + 4);

    // Unset: nothing of them, to any server; a size without a folder
    // neither.
    ServerSettings sizeOnly = ServerSettings::defaultsFor(true);
    sizeOnly.kvDiskGib = 16;
    for (const ServerSettings& none : { ServerSettings(), ServerSettings::defaultsFor(true), sizeOnly }) {
        const std::vector<std::string> args = ServerCommand::arguments(layout, none, options);
        for (const char* flag : all) {
            NIBBLER_DATA_ROW(std::string("unset ") + flag);
            NIBBLER_VERIFY(!has(args, flag));
        }
        NIBBLER_VERIFY(ServerCommand::leftOut(none, options).empty());
        NIBBLER_VERIFY(ServerCommand::leftOut(none, agents()).empty());
    }

    ServerSettings demand = ServerSettings::defaultsFor(true);
    demand.kvOnDemand = true;
    {
        const std::vector<std::string> args = ServerCommand::arguments(layout, demand, options);
        NIBBLER_COMPARE(countOf(args, "--kv-on-demand"), 1);
        NIBBLER_VERIFY(!has(args, "--kv-disk-dir") && !has(args, "--kv-disk-gib"));
        NIBBLER_VERIFY(ServerCommand::leftOut(demand, options).empty());
    }

    ServerSettings disk = ServerSettings::defaultsFor(true);
    disk.kvDiskDir = "C:/Data/Nibbler/kv disk";
    {
        // The folder native and quoted, as the other paths; the server's
        // own size, unsaid.
        const std::vector<std::string> args = ServerCommand::arguments(layout, disk, options);
        NIBBLER_COMPARE(valueOf(args, "--kv-disk-dir"), Paths::toNative(disk.kvDiskDir));
        NIBBLER_VERIFY(!has(args, "--kv-disk-gib"));
        NIBBLER_VERIFY(!has(args, "--kv-on-demand"));
        NIBBLER_VERIFY(ServerCommand::commandLine(layout, disk, options)
                           .find(" --kv-disk-dir \"" + Paths::toNative(disk.kvDiskDir) + "\"")
                       != std::string::npos);
        NIBBLER_VERIFY(ServerCommand::leftOut(disk, options).empty());
    }
    disk.kvDiskGib = 2.5;
    {
        const std::vector<std::string> args = ServerCommand::arguments(layout, disk, options);
        NIBBLER_COMPARE(valueOf(args, "--kv-disk-gib"), std::string("2.5"));
        NIBBLER_COMPARE(countOf(args, "--kv-disk-dir"), 1);
    }

    ServerSettings both = disk;
    both.kvOnDemand = true;
    for (const ServerOptions& older : { agents(), corpus(), ultra(), newDefaults(), everything(), installed048(), old() }) {
        // A server before them would end at them: left out, and said.
        const std::vector<std::string> olderArgs = ServerCommand::arguments(layout, both, older);
        for (const char* flag : all) {
            NIBBLER_DATA_ROW(std::string("older ") + flag);
            NIBBLER_VERIFY(!has(olderArgs, flag));
            NIBBLER_VERIFY(has(ServerCommand::leftOut(both, older), flag));
        }
        NIBBLER_VERIFY(has(olderArgs, "--port"));
    }
    for (const char* flag : all) {
        NIBBLER_DATA_ROW(std::string("not yet known ") + flag);
        NIBBLER_VERIFY(!has(ServerCommand::arguments(layout, both, ServerOptions()), flag));
    }
}

NIBBLER_TEST_CASE(shortPromptsOnTheEightBitPathArePassedOnlyWhenOnAndTaken)
{
    const ServerLayout layout("C:/N");
    ServerSettings s;
    // Off, the default: nothing passed, the server's 4096 in charge.
    NIBBLER_VERIFY(!s.promptK8Min);
    NIBBLER_VERIFY(!has(ServerCommand::arguments(layout, s, everything()), "--prompt-k8-min"));
    NIBBLER_VERIFY(ServerCommand::commandLine(layout, s, everything()).find("--prompt-k8-min")
                   == std::string::npos);

    // On: 0, every prompt; nought is a value, passed as one.
    s.promptK8Min = 0;
    const std::vector<std::string> args = ServerCommand::arguments(layout, s, everything());
    NIBBLER_COMPARE(countOf(args, "--prompt-k8-min"), 1);
    NIBBLER_COMPARE(valueOf(args, "--prompt-k8-min"), std::string("0"));
    NIBBLER_VERIFY(ServerCommand::commandLine(layout, s, everything()).find(" --prompt-k8-min 0")
                   != std::string::npos);
    NIBBLER_VERIFY(ServerCommand::leftOut(s, everything()).empty());
    // The 8-bit prompt path's own choice is the environment's, untouched.
    NIBBLER_COMPARE(ServerCommand::promptK8Value(s), std::string());

    // The 0.3.0 server does not take it, and would end at it: left out,
    // and said.
    const std::vector<std::string> older = ServerCommand::arguments(layout, s, installed030());
    NIBBLER_VERIFY(!has(older, "--prompt-k8-min"));
    NIBBLER_VERIFY(has(older, "--port"));
    NIBBLER_COMPARE(ServerCommand::leftOut(s, installed030()),
                    (std::vector<std::string> { "--prompt-k8-min" }));
    // Nor before the server has said what it takes.
    NIBBLER_VERIFY(!has(ServerCommand::arguments(layout, s, ServerOptions()), "--prompt-k8-min"));
}

NIBBLER_TEST_CASE(largerPromptChunksArePassedOnlyWhenOnAndTaken)
{
    const ServerLayout layout("C:/N");
    ServerSettings s;
    // Off, the default: nothing passed, the server's 8192 in charge.
    NIBBLER_COMPARE(s.promptChunk, 0);
    NIBBLER_VERIFY(!has(ServerCommand::arguments(layout, s, everything()), "--prompt-chunk"));
    NIBBLER_VERIFY(ServerCommand::commandLine(layout, s, everything()).find("--prompt-chunk")
                   == std::string::npos);

    s.promptChunk = ServerLimits::kPromptChunkLarge;
    const std::vector<std::string> args = ServerCommand::arguments(layout, s, everything());
    NIBBLER_COMPARE(countOf(args, "--prompt-chunk"), 1);
    NIBBLER_COMPARE(valueOf(args, "--prompt-chunk"), std::string("16384"));
    NIBBLER_VERIFY(ServerCommand::leftOut(s, everything()).empty());

    // The 0.3.0 server does not take it, and would end at it: left out,
    // and said.
    const std::vector<std::string> older = ServerCommand::arguments(layout, s, installed030());
    NIBBLER_VERIFY(!has(older, "--prompt-chunk"));
    NIBBLER_VERIFY(has(older, "--port"));
    NIBBLER_COMPARE(ServerCommand::leftOut(s, installed030()),
                    (std::vector<std::string> { "--prompt-chunk" }));
    // Nor before the server has said what it takes.
    NIBBLER_VERIFY(!has(ServerCommand::arguments(layout, s, ServerOptions()), "--prompt-chunk"));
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
    s.trustedOrigins = { "https://example.com" };
    s.alias = "kept";
    s.thinkingLoop = 12;
    const std::vector<std::string> args = ServerCommand::arguments(ServerLayout("C:/N"), s, old());
    NIBBLER_VERIFY(!has(args, "--no-vision"));
    NIBBLER_VERIFY(!has(args, "--answer-room"));
    NIBBLER_VERIFY(!has(args, "--trusted-origin"));
    // What it does take is there.
    NIBBLER_COMPARE(valueOf(args, "--alias"), std::string("kept"));
    NIBBLER_COMPARE(valueOf(args, "--thinking-loop"), std::string("12"));

    // And said: the settings it could not be given.
    const std::vector<std::string> left = ServerCommand::leftOut(s, old());
    NIBBLER_VERIFY(has(left, "--no-vision"));
    NIBBLER_VERIFY(has(left, "--answer-room"));
    NIBBLER_VERIFY(has(left, "--trusted-origin"));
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

// The side file off: --no-w4 where the server takes it, and no --w4-file
// (where one is named and there) either way. An older server is told
// nothing -- it would end at the option -- and the start says so; on, the
// default, passes nothing new.
NIBBLER_TEST_CASE(theSideFileOffIsPassedWhereTheServerTakesIt)
{
    TempDir dir("nibbler-command");
    const std::string w4 = dir.path() + "/dense-nvfp4.safetensors";
    {
        std::FILE* file = Paths::openFile(w4, "wb");
        NIBBLER_VERIFY(file != nullptr);
        std::fputs("weights", file);
        std::fclose(file);
    }
    const ServerLayout layout("C:/N");
    ServerSettings on;
    on.w4File = w4;
    NIBBLER_VERIFY(on.w4);
    const std::vector<std::string> onArgs = ServerCommand::arguments(layout, on, everything());
    NIBBLER_VERIFY(!has(onArgs, "--no-w4"));
    NIBBLER_COMPARE(valueOf(onArgs, "--w4-file"), Paths::toNative(w4));
    NIBBLER_VERIFY(ServerCommand::leftOut(on, installed048()).empty());

    ServerSettings off = on;
    off.w4 = false;
    const std::vector<std::string> offArgs = ServerCommand::arguments(layout, off, everything());
    NIBBLER_COMPARE(countOf(offArgs, "--no-w4"), 1);
    NIBBLER_VERIFY(!has(offArgs, "--w4-file"));
    NIBBLER_VERIFY(ServerCommand::commandLine(layout, off, everything()).find(" --no-w4") != std::string::npos);
    NIBBLER_VERIFY(ServerCommand::leftOut(off, everything()).empty());

    for (const ServerOptions& older : { installed048(), installed046(), installed030(), old() }) {
        const std::vector<std::string> olderArgs = ServerCommand::arguments(layout, off, older);
        NIBBLER_VERIFY(!has(olderArgs, "--no-w4"));
        NIBBLER_VERIFY(!has(olderArgs, "--w4-file"));
        NIBBLER_VERIFY(has(olderArgs, "--models"));
        NIBBLER_COMPARE(ServerCommand::leftOut(off, older), (std::vector<std::string> { "--no-w4" }));
    }
    // Nor before the server has said what it takes.
    NIBBLER_VERIFY(!has(ServerCommand::arguments(layout, off, ServerOptions()), "--no-w4"));
}

// A server with the newer defaults says so by its off switches, named in
// passing in its on switches' lines; the servers up to 0.4.8 name none of
// them, and neither does a list not read yet. A list kept and read back
// says the same.
NIBBLER_TEST_CASE(theNewerDefaultsAreToldByTheHelp)
{
    const ServerOptions next = newDefaults();
    NIBBLER_VERIFY(next.known);
    NIBBLER_VERIFY(next.newDefaults());
    for (const char* flag : { "--no-kv8", "--no-prompt-r16", "--no-prompt-hc2", "--no-prompt-gdnc",
                              "--no-prompt-a16", "--no-qsa-key16", "--no-w4", "--kv8", "--qsa-key16" }) {
        NIBBLER_DATA_ROW(flag);
        NIBBLER_VERIFY(next.supports(flag));
    }
    // Those six and nothing else besides what the newest lists: no
    // "--prompt-a16)" or such from the text around them.
    NIBBLER_COMPARE(next.flags.size(), everything().flags.size() + 6);
    NIBBLER_VERIFY(ServerOptions::fromText(next.toText()) == next);
    NIBBLER_VERIFY(ServerOptions::fromText(next.toText()).newDefaults());

    for (const ServerOptions& older : { everything(), installed048(), installed046(), installed030(), old() }) {
        NIBBLER_VERIFY(!older.newDefaults());
        NIBBLER_VERIFY(!older.supports("--no-kv8"));
    }
    NIBBLER_VERIFY(!ServerOptions().newDefaults());
}

// To a server with the newer defaults the four switches are said only
// where they differ from them: nothing at the defaults, every one off as
// its off switch (--copy-wide 0, --snap-stride 0). With the tables in the
// share the wide rounds and the index copy are off by default, and on is
// said. A server up to 0.4.8 is told what is on, as before, and never an
// off switch.
NIBBLER_TEST_CASE(aServerWithTheNewerDefaultsIsToldWhatDiffers)
{
    const ServerLayout layout("C:/N");
    const std::vector<const char*> switches = { "--kv8",       "--copy-wide", "--snap-stride",
                                                "--qsa-key16", "--no-kv8",    "--no-qsa-key16" };
    const ServerSettings defaults = ServerSettings::defaultsFor(true);
    NIBBLER_VERIFY(defaults.kv8 && defaults.copyWide && defaults.snapStride && defaults.qsaKey16);
    {
        const std::vector<std::string> args = ServerCommand::arguments(layout, defaults, newDefaults());
        for (const char* flag : switches) {
            NIBBLER_DATA_ROW(std::string("defaults ") + flag);
            NIBBLER_VERIFY(!has(args, flag));
        }
        NIBBLER_VERIFY(ServerCommand::leftOut(defaults, newDefaults()).empty());
    }

    ServerSettings off = defaults;
    off.kv8 = off.copyWide = off.snapStride = off.qsaKey16 = false;
    {
        const std::vector<std::string> args = ServerCommand::arguments(layout, off, newDefaults());
        for (const char* flag : { "--no-kv8", "--no-qsa-key16" }) {
            NIBBLER_DATA_ROW(std::string("off ") + flag);
            NIBBLER_COMPARE(countOf(args, flag), 1);
        }
        NIBBLER_COMPARE(valueOf(args, "--copy-wide"), std::string("0"));
        NIBBLER_COMPARE(valueOf(args, "--snap-stride"), std::string("0"));
        for (const char* flag : { "--kv8", "--qsa-key16" }) {
            NIBBLER_DATA_ROW(std::string("off, not on ") + flag);
            NIBBLER_VERIFY(!has(args, flag));
        }
        NIBBLER_VERIFY(ServerCommand::leftOut(off, newDefaults()).empty());
    }

    // The tables in the share: the wide rounds and the index copy off by
    // default, so not said; turned on, said.
    const ServerSettings tables = ServerSettings::defaultsFor(true, true);
    NIBBLER_VERIFY(!tables.copyWide && !tables.qsaKey16 && tables.kv8);
    {
        const std::vector<std::string> args = ServerCommand::arguments(layout, tables, newDefaults());
        NIBBLER_VERIFY(has(args, "--tables-gpu"));
        NIBBLER_VERIFY(!has(args, "--copy-wide"));
        NIBBLER_VERIFY(!has(args, "--qsa-key16"));
        NIBBLER_VERIFY(!has(args, "--no-qsa-key16"));
    }
    ServerSettings tablesOn = tables;
    tablesOn.copyWide = tablesOn.qsaKey16 = true;
    {
        const std::vector<std::string> args = ServerCommand::arguments(layout, tablesOn, newDefaults());
        NIBBLER_COMPARE(valueOf(args, "--copy-wide"), std::string("128"));
        NIBBLER_COMPARE(countOf(args, "--qsa-key16"), 1);
    }

    // The same switches on, to a server up to 0.4.8: each said, as before;
    // off, nothing.
    ServerSettings on = ServerSettings::defaultsFor(false);
    on.kv8 = on.copyWide = on.snapStride = on.qsaKey16 = true;
    {
        const std::vector<std::string> args = ServerCommand::arguments(layout, on, everything());
        for (const char* flag : { "--kv8", "--qsa-key16" }) {
            NIBBLER_DATA_ROW(std::string("older on ") + flag);
            NIBBLER_COMPARE(countOf(args, flag), 1);
        }
        NIBBLER_COMPARE(valueOf(args, "--copy-wide"), std::string("128"));
        NIBBLER_COMPARE(valueOf(args, "--snap-stride"), std::string("8192"));
    }
    {
        const std::vector<std::string> args =
            ServerCommand::arguments(layout, ServerSettings::defaultsFor(false), everything());
        for (const char* flag : switches) {
            NIBBLER_DATA_ROW(std::string("older defaults ") + flag);
            NIBBLER_VERIFY(!has(args, flag));
        }
    }
}

// The model folder: --model-dir beside --models, as a native path, where
// the settings name one, the folder is there and the server takes the
// option; a server without it is told nothing, and that is said.
NIBBLER_TEST_CASE(theModelFolderIsPassedWhereItIsThereAndTaken)
{
    TempDir dir("nibbler-command");
    const ServerLayout layout(kRoot);
    const std::string folder = dir.path() + "/My Models/nvidia-Qwen4-35B-NVFP4";
    std::filesystem::create_directories(Paths::toFsPath(folder));

    ServerSettings s;
    NIBBLER_VERIFY(!has(ServerCommand::arguments(layout, s, everything()), "--model-dir"));

    // As settings.json has it, and with the other slashes: one argument.
    for (const std::string& written : { Paths::toNative(folder), folder }) {
        s.modelDir = written;
        const std::vector<std::string> args = ServerCommand::arguments(layout, s, everything());
        NIBBLER_COMPARE(countOf(args, "--model-dir"), 1);
        NIBBLER_COMPARE(valueOf(args, "--model-dir"), Paths::toNative(folder));
        // The drafter and the side file are still the models folder's.
        NIBBLER_COMPARE(valueOf(args, "--models"), std::string(kRootModels));
    }
    const std::string line = ServerCommand::commandLine(layout, s, everything());
    NIBBLER_VERIFY(line.find(" --model-dir \"" + Paths::toNative(folder) + "\"") != std::string::npos);
    NIBBLER_VERIFY(ServerCommand::leftOut(s, everything()).empty());

    // Every server since 0.2.1 takes it.
    NIBBLER_VERIFY(has(ServerCommand::arguments(layout, s, installed021()), "--model-dir"));
    NIBBLER_VERIFY(ServerCommand::leftOut(s, installed021()).empty());
    // One before does not: not passed, and named as left out.
    NIBBLER_VERIFY(!has(ServerCommand::arguments(layout, s, old()), "--model-dir"));
    NIBBLER_COMPARE(ServerCommand::leftOut(s, old()), (std::vector<std::string> { "--model-dir" }));
    // Nor is it one of the options every server has taken.
    NIBBLER_VERIFY(!has(ServerCommand::arguments(layout, s, ServerOptions()), "--model-dir"));

    // A folder that is not there is not passed: the server would stop at
    // it, and the models folder's own may still do.
    s.modelDir = dir.path() + "/gone";
    NIBBLER_VERIFY(!has(ServerCommand::arguments(layout, s, everything()), "--model-dir"));
    NIBBLER_VERIFY(ServerCommand::leftOut(s, old()).empty());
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
    const std::string exe = dir.path() + "/bin/" + kServerExeName;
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
    NIBBLER_VERIFY(now.supports("--prompt-chunk"));
    NIBBLER_VERIFY(now.supports("--kv8"));
    NIBBLER_VERIFY(now.supports("--prompt-r16"));
    NIBBLER_VERIFY(now.supports("--prompt-gdnc"));
    NIBBLER_VERIFY(now.supports("--prompt-k4x2"));
    NIBBLER_VERIFY(now.supports("--prompt-a16"));
    NIBBLER_VERIFY(now.supports("--prompt-k8-min"));
    NIBBLER_VERIFY(now.supports("--copy-wide"));
    NIBBLER_VERIFY(now.supports("--snap-stride"));
    NIBBLER_VERIFY(now.supports("--host-cache-gib"));
    NIBBLER_VERIFY(now.supports("--qsa-key16"));
    NIBBLER_VERIFY(now.supports("--no-prompt-k4x2"));
    NIBBLER_VERIFY(now.supports("--prompt-hc2"));
    NIBBLER_VERIFY(now.supports("--plan"));
    NIBBLER_VERIFY(now.supports("--snapshots"));
    NIBBLER_VERIFY(now.supports("--tables-gpu"));
    NIBBLER_VERIFY(now.supports("--prompt-slice-ms"));
    NIBBLER_VERIFY(now.supports("--no-w4"));
    NIBBLER_VERIFY(now.supports("--ngram-ssd"));
    NIBBLER_VERIFY(now.supports("--ngram-cache-mib"));
    NIBBLER_VERIFY(now.supports("--alias"));

    // The master of 2026-12-22: Ultra mode, the 16-bit state and block
    // verification too, each with its off switch.
    setVariable("FAKE_NIBBLER_HELP", "ultra");
    const ServerOptions withUltra = ServerOptions::probe(exe, &why);
    setVariable("FAKE_NIBBLER_HELP", "kernelforms");
    const ServerOptions withKernels = ServerOptions::probe(exe, &why);
    setVariable("FAKE_NIBBLER_HELP", nullptr);
    NIBBLER_VERIFY(withUltra.known && withKernels.known);
    for (const char* flag : { "--ultra", "--no-ultra", "--block-verify", "--no-block-verify", "--gdn16",
                              "--no-gdn16", "--ultra-accept", "--ultra-accept-sampled" }) {
        NIBBLER_DATA_ROW(flag);
        NIBBLER_VERIFY(withUltra.supports(flag));
        NIBBLER_VERIFY(!withKernels.supports(flag));
        NIBBLER_VERIFY(!now.supports(flag));
    }
    NIBBLER_VERIFY(withUltra.supports("--no-pick-parts"));
    NIBBLER_COMPARE(withUltra.flags.size(), withKernels.flags.size() + 8);

    // Later that day: the copy corpus and the scale codes' off switch too;
    // the fake's help is the real one's, so it parses as the test's.
    setVariable("FAKE_NIBBLER_HELP", "corpus");
    const ServerOptions withCorpus = ServerOptions::probe(exe, &why);
    setVariable("FAKE_NIBBLER_HELP", nullptr);
    NIBBLER_VERIFY(withCorpus.known);
    for (const char* flag : { "--copy-corpus", "--no-copy-corpus", "--no-sc5" }) {
        NIBBLER_DATA_ROW(flag);
        NIBBLER_VERIFY(withCorpus.supports(flag));
        NIBBLER_VERIFY(!withUltra.supports(flag));
        NIBBLER_VERIFY(!now.supports(flag));
    }
    NIBBLER_VERIFY(withCorpus.supports("--ultra"));
    NIBBLER_COMPARE(withCorpus.flags.size(), withUltra.flags.size() + 3);
    // And takes them as the real one does: a corpus it takes and the codes
    // off run (its dry run here, which ends at once); a corpus beyond
    // 4096 MiB or not a number, or either option given to Ultra mode's
    // server, ends it with 2.
    const auto exitOf = [&exe](const char* stage, const std::vector<std::string>& args) {
        setVariable("FAKE_NIBBLER_HELP", stage);
        ConsoleProgram::Options run;
        run.timeoutMs = 10000;
        run.captureErrors = true;
        const ConsoleProgram::Result result = ConsoleProgram::run(exe, args, run);
        setVariable("FAKE_NIBBLER_HELP", nullptr);
        return result.started && !result.timedOut ? static_cast<int>(result.exitCode) : -1;
    };
    NIBBLER_COMPARE(exitOf("corpus", { "--plan", "--copy-corpus", "64", "--no-sc5" }), 0);
    NIBBLER_COMPARE(exitOf("corpus", { "--plan", "--copy-corpus", "4096" }), 0);
    NIBBLER_COMPARE(exitOf("corpus", { "--plan", "--copy-corpus", "4097" }), 2);
    NIBBLER_COMPARE(exitOf("corpus", { "--plan", "--copy-corpus", "-1" }), 2);
    NIBBLER_COMPARE(exitOf("ultra", { "--plan", "--copy-corpus", "64" }), 2);
    NIBBLER_COMPARE(exitOf("ultra", { "--plan", "--no-sc5" }), 2);

    // The master of 2026-12-23: the agents' slices, unknown tool calls as
    // text and pictures from the local network too. Taken by it, refused
    // by the server before; Ultra mode's acceptances as the real one
    // checks them.
    setVariable("FAKE_NIBBLER_HELP", "agents");
    const ServerOptions withAgents = ServerOptions::probe(exe, &why);
    setVariable("FAKE_NIBBLER_HELP", nullptr);
    NIBBLER_VERIFY(withAgents.known);
    for (const char* flag : { "--agent-slice-ms", "--unknown-calls-as-text", "--image-fetch-private" }) {
        NIBBLER_DATA_ROW(flag);
        NIBBLER_VERIFY(withAgents.supports(flag));
        NIBBLER_VERIFY(!withCorpus.supports(flag));
        NIBBLER_VERIFY(!now.supports(flag));
    }
    NIBBLER_VERIFY(withAgents.supports("--copy-corpus"));
    NIBBLER_COMPARE(withAgents.flags.size(), withCorpus.flags.size() + 3);
    NIBBLER_COMPARE(exitOf("agents", { "--plan", "--agent-slice-ms", "600", "--unknown-calls-as-text",
                                       "--image-fetch-private" }),
                    0);
    NIBBLER_COMPARE(exitOf("corpus", { "--plan", "--agent-slice-ms", "600" }), 2);
    NIBBLER_COMPARE(exitOf("corpus", { "--plan", "--unknown-calls-as-text" }), 2);
    NIBBLER_COMPARE(exitOf("corpus", { "--plan", "--image-fetch-private" }), 2);
    NIBBLER_COMPARE(exitOf("ultra", { "--plan", "--ultra", "--ultra-accept", "4,0.2", "--ultra-accept-sampled", "0" }),
                    0);
    NIBBLER_COMPARE(exitOf("ultra", { "--plan", "--ultra-accept", "17,0.1" }), 2);
    NIBBLER_COMPARE(exitOf("ultra", { "--plan", "--ultra-accept-sampled", "3,0" }), 2);
    NIBBLER_COMPARE(exitOf("kernelforms", { "--plan", "--ultra-accept", "3,0.1" }), 2);

    // The master of 2026-12-24: the conversations kept across a restart and
    // the cache on demand, with its off form; taken by it, refused before.
    setVariable("FAKE_NIBBLER_HELP", "kvdisk");
    const ServerOptions withKvDisk = ServerOptions::probe(exe, &why);
    setVariable("FAKE_NIBBLER_HELP", nullptr);
    NIBBLER_VERIFY(withKvDisk.known);
    for (const char* flag : { "--kv-disk-dir", "--kv-disk-gib", "--kv-on-demand", "--no-kv-on-demand" }) {
        NIBBLER_DATA_ROW(flag);
        NIBBLER_VERIFY(withKvDisk.supports(flag));
        NIBBLER_VERIFY(!withAgents.supports(flag));
        NIBBLER_VERIFY(!now.supports(flag));
    }
    NIBBLER_COMPARE(withKvDisk.flags.size(), withAgents.flags.size() + 4);
    NIBBLER_COMPARE(exitOf("kvdisk", { "--plan", "--kv-disk-dir", dir.path() + "/kv", "--kv-disk-gib", "4",
                                       "--kv-on-demand" }),
                    0);
    NIBBLER_COMPARE(exitOf("agents", { "--plan", "--kv-disk-dir", dir.path() + "/kv" }), 2);
    NIBBLER_COMPARE(exitOf("agents", { "--plan", "--kv-on-demand" }), 2);

    // The master of 2026-12-26: the n-gram table in 5 or 4 bits, refused
    // with the table on the SSD and by the servers before.
    setVariable("FAKE_NIBBLER_HELP", "ngrambits");
    const ServerOptions withBits = ServerOptions::probe(exe, &why);
    setVariable("FAKE_NIBBLER_HELP", nullptr);
    NIBBLER_VERIFY(withBits.known);
    NIBBLER_VERIFY(withBits.supports("--ngram-bits"));
    NIBBLER_VERIFY(!withKvDisk.supports("--ngram-bits"));
    NIBBLER_COMPARE(withBits.flags.size(), withKvDisk.flags.size() + 1);
    for (const char* bits : { "8", "5", "4" }) {
        NIBBLER_DATA_ROW(bits);
        NIBBLER_COMPARE(exitOf("ngrambits", { "--plan", "--ngram-bits", bits }), 0);
    }
    NIBBLER_COMPARE(exitOf("ngrambits", { "--plan", "--ngram-bits", "6" }), 2);
    NIBBLER_COMPARE(exitOf("ngrambits", { "--plan", "--ngram-bits", "5", "--ngram-ssd" }), 2);
    NIBBLER_COMPARE(exitOf("ngrambits", { "--plan", "--ngram-bits", "8", "--ngram-ssd" }), 0);
    NIBBLER_COMPARE(exitOf("kvdisk", { "--plan", "--ngram-bits", "5" }), 2);

    // 0.4.7 and 0.4.8: all but the side file's switch and the n-gram table
    // on the SSD.
    setVariable("FAKE_NIBBLER_HELP", "0.4.8");
    const ServerOptions v048 = ServerOptions::probe(exe, &why);
    setVariable("FAKE_NIBBLER_HELP", nullptr);
    NIBBLER_VERIFY(v048.known);
    NIBBLER_VERIFY(v048.supports("--prompt-slice-ms"));
    NIBBLER_VERIFY(v048.supports("--w4-file"));
    NIBBLER_VERIFY(!v048.supports("--no-w4"));
    NIBBLER_VERIFY(!v048.supports("--ngram-ssd"));
    NIBBLER_VERIFY(!v048.supports("--ngram-cache-mib"));
    NIBBLER_COMPARE(v048.flags.size() + 3, now.flags.size());

    // 0.4.3 to 0.4.6: all but the prompt slices.
    setVariable("FAKE_NIBBLER_HELP", "0.4.6");
    const ServerOptions v046 = ServerOptions::probe(exe, &why);
    setVariable("FAKE_NIBBLER_HELP", nullptr);
    NIBBLER_VERIFY(v046.known);
    NIBBLER_VERIFY(v046.supports("--plan"));
    NIBBLER_VERIFY(v046.supports("--snapshots"));
    NIBBLER_VERIFY(v046.supports("--tables-gpu"));
    NIBBLER_VERIFY(!v046.supports("--prompt-slice-ms"));
    NIBBLER_VERIFY(!v046.supports("--no-w4"));
    NIBBLER_COMPARE(v046.flags.size() + 4, now.flags.size());

    // 0.4.2: all but the faster hyper-connection kernels, the dry run, the
    // resume points' number and the tables in the GPU share.
    setVariable("FAKE_NIBBLER_HELP", "0.4.2");
    const ServerOptions v042 = ServerOptions::probe(exe, &why);
    setVariable("FAKE_NIBBLER_HELP", nullptr);
    NIBBLER_VERIFY(v042.known);
    NIBBLER_VERIFY(v042.supports("--no-prompt-k4x2"));
    NIBBLER_VERIFY(v042.supports("--prompt-r16"));
    NIBBLER_VERIFY(!v042.supports("--prompt-hc2"));
    NIBBLER_VERIFY(!v042.supports("--plan"));
    NIBBLER_VERIFY(!v042.supports("--snapshots"));
    NIBBLER_VERIFY(!v042.supports("--tables-gpu"));
    NIBBLER_COMPARE(v042.flags.size() + 8, now.flags.size());

    setVariable("FAKE_NIBBLER_HELP", "0.4.1");
    const ServerOptions v041 = ServerOptions::probe(exe, &why);
    setVariable("FAKE_NIBBLER_HELP", nullptr);
    NIBBLER_VERIFY(v041.known);
    NIBBLER_VERIFY(v041.supports("--prompt-k4x2"));
    NIBBLER_VERIFY(v041.supports("--qsa-key16"));
    NIBBLER_VERIFY(!v041.supports("--no-prompt-k4x2"));
    NIBBLER_VERIFY(!v041.supports("--prompt-hc2"));
    NIBBLER_VERIFY(!v041.supports("--plan"));
    NIBBLER_COMPARE(v041.flags.size() + 9, now.flags.size());

    setVariable("FAKE_NIBBLER_HELP", "0.3.0");
    const ServerOptions v030 = ServerOptions::probe(exe, &why);
    setVariable("FAKE_NIBBLER_HELP", nullptr);
    NIBBLER_VERIFY(v030.known);
    NIBBLER_VERIFY(v030.supports("--no-image-fetch"));
    NIBBLER_VERIFY(!v030.supports("--prompt-chunk"));
    NIBBLER_VERIFY(!v030.supports("--kv8"));
    NIBBLER_VERIFY(!v030.supports("--prompt-r16"));
    NIBBLER_VERIFY(!v030.supports("--prompt-hc2"));
    NIBBLER_VERIFY(!v030.supports("--prompt-gdnc"));
    NIBBLER_VERIFY(!v030.supports("--prompt-k4x2"));
    NIBBLER_VERIFY(!v030.supports("--prompt-a16"));
    NIBBLER_VERIFY(!v030.supports("--prompt-k8-min"));
    NIBBLER_VERIFY(!v030.supports("--copy-wide"));
    NIBBLER_VERIFY(!v030.supports("--snap-stride"));
    NIBBLER_VERIFY(!v030.supports("--host-cache-gib"));
    NIBBLER_VERIFY(!v030.supports("--qsa-key16"));
    NIBBLER_VERIFY(!v030.supports("--no-prompt-k4x2"));

    setVariable("FAKE_NIBBLER_HELP", "old");
    const ServerOptions before = ServerOptions::probe(exe, &why);
    setVariable("FAKE_NIBBLER_HELP", nullptr);
    NIBBLER_VERIFY(before.known);
    NIBBLER_VERIFY(!before.supports("--no-vision"));
    NIBBLER_VERIFY(!before.supports("--image-max-pixels"));
    NIBBLER_VERIFY(!before.supports("--no-image-fetch"));
    NIBBLER_VERIFY(!before.supports("--prompt-chunk"));
    NIBBLER_VERIFY(!before.supports("--kv8"));
    NIBBLER_VERIFY(!before.supports("--prompt-r16"));
    NIBBLER_VERIFY(!before.supports("--prompt-gdnc"));
    NIBBLER_VERIFY(!before.supports("--prompt-k4x2"));
    NIBBLER_VERIFY(!before.supports("--prompt-a16"));
    NIBBLER_VERIFY(!before.supports("--prompt-k8-min"));
    NIBBLER_VERIFY(!before.supports("--copy-wide"));
    NIBBLER_VERIFY(!before.supports("--snap-stride"));
    NIBBLER_VERIFY(!before.supports("--host-cache-gib"));
    NIBBLER_VERIFY(!before.supports("--qsa-key16"));
    NIBBLER_VERIFY(before.supports("--alias"));

    // A program that is not there: not known, and why.
    const ServerOptions none = ServerOptions::probe(dir.path() + "/bin/missing.exe", &why);
    NIBBLER_VERIFY(!none.known);
    NIBBLER_VERIFY(!why.empty());
}
