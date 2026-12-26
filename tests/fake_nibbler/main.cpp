// A stand-in for the Nibbler server, for the tests of ServerProcess: the
// real one takes the GPU, and a test must never start it.
//
// The tests copy it to <folder>\bin\nibbler.exe (on Linux
// <folder>/bin/nibbler), since the server is told by its image's name. It takes the real server's arguments -- and, as the
// real one does, prints its usage and ends with 2 at one it does not know;
// --help prints the same usage and ends with 0. It uses --port, --host,
// --ctx, --slots, --api-key, --models and --w4-file and takes the rest
// without acting on them, but ends with 2, as the real one does, at a
// --prompt-chunk other than 64, 256, 1024, 4096, 8192 or 16384. It
// prints the real one's first line, then its arguments ("fake:
// arguments: ...") and NIBBLER_PROMPT_K8 where that is set ("fake:
// NIBBLER_PROMPT_K8=1"), for the tests to read in its log; it reads the
// model files as the real loader does -- so that the process's read
// counter moves -- and then answers /health, /slots, /metrics and /props
// (the context a request gets and the slots) in the real server's JSON,
// with counters that grow over time so that speeds come out, until it is
// killed. Plain Win32 and Winsock, or POSIX on
// Linux: nothing of the application's.
//
// The environment steers it:
//
//   FAKE_NIBBLER_READ=<ms>          reads every file under --models once,
//                                   in 1 MB pieces, <ms> apart (0: at once)
//   FAKE_NIBBLER_UNBUFFERED=1       reads them as the real loader does:
//                                   unbuffered and overlapped, through an
//                                   I/O completion port
//   FAKE_NIBBLER_DELAY_MS=<ms>     waits this long before it listens
//   FAKE_NIBBLER_FAIL=<message>     prints the message to stderr and exits
//                                   with 1 before it listens, as the real
//                                   one does on a PC it cannot run on
//   FAKE_NIBBLER_EXIT_AFTER_MS=<ms> dies this long after it began to listen
//   FAKE_NIBBLER_HELP=old           is a server from before 0.2: no
//                                   --no-vision, --no-image-fetch or
//                                   --image-* options
//   FAKE_NIBBLER_HELP=0.2.1         is the 0.2.1 server: all of them but
//                                   --no-image-fetch, --prompt-chunk,
//                                   --kv8, --prompt-r16, --prompt-gdnc,
//                                   --prompt-k4x2, --prompt-a16,
//                                   --prompt-k8-min, --copy-wide,
//                                   --snap-stride, --host-cache-gib and
//                                   --qsa-key16
//   FAKE_NIBBLER_HELP=0.3.0         is the 0.3.0 server: all of them but
//                                   --prompt-chunk, --kv8, --prompt-r16,
//                                   --prompt-gdnc, --prompt-k4x2,
//                                   --prompt-a16, --prompt-k8-min,
//                                   --copy-wide, --snap-stride,
//                                   --host-cache-gib and --qsa-key16
//   FAKE_NIBBLER_HELP=0.4.1         is a server up to 0.4.1: all of them
//                                   but --no-prompt-k4x2, --prompt-hc2
//                                   and --plan
//   FAKE_NIBBLER_HELP=0.4.2         is the 0.4.2 server: all but
//                                   --prompt-hc2, --plan, --snapshots and
//                                   --tables-gpu
//   FAKE_NIBBLER_HELP=0.4.6         is a server from 0.4.3 to 0.4.6: all
//                                   but --prompt-slice-ms and --no-w4,
//                                   and no engine.cache in /metrics
//   FAKE_NIBBLER_HELP=0.4.8         is a server 0.4.7 or 0.4.8: all but
//                                   --no-w4, --ngram-ssd and
//                                   --ngram-cache-mib
//   FAKE_NIBBLER_HELP=newdefaults   is a server with the newer defaults
//                                   (the server's master of 2026-12-20):
//                                   all of them, and --no-kv8,
//                                   --no-prompt-r16, --no-prompt-hc2,
//                                   --no-prompt-gdnc, --no-prompt-a16 and
//                                   --no-qsa-key16, named in passing in
//                                   the lines of the options they turn off
//   FAKE_NIBBLER_HELP=kernelforms   is the server's master of 2026-12-21:
//                                   all of newdefaults', and the kernel
//                                   forms' ways back, --no-k8-tma,
//                                   --no-qfuse, --hc2-level N, --sel8
//                                   v3|v1 and --no-pick-parts
//   FAKE_NIBBLER_HELP=ultra         is the server's master of 2026-12-22:
//                                   all of kernelforms', and --gdn16,
//                                   --block-verify, --ultra and
//                                   --ultra-accept[-sampled], with
//                                   --no-gdn16, --no-block-verify and
//                                   --no-ultra named in passing
//   FAKE_NIBBLER_HELP=corpus        is the server's master later that day:
//                                   all of ultra's, and --no-sc5 and
//                                   --copy-corpus N, with
//                                   --no-copy-corpus named in passing;
//                                   --copy-corpus outside 0..4096 ends it
//                                   with 2, as the real one does
//   FAKE_NIBBLER_HELP=agents        is the server's master of 2026-12-23:
//                                   all of corpus', and --agent-slice-ms N,
//                                   --unknown-calls-as-text and
//                                   --image-fetch-private
//   FAKE_NIBBLER_HELP=kvdisk        is the server's master of 2026-12-24:
//                                   all of agents', and --kv-disk-dir DIR,
//                                   --kv-disk-gib G and --kv-on-demand,
//                                   with --no-kv-on-demand named in
//                                   passing; and the clean stop: on
//                                   Windows the event
//                                   Local\nibbler-stop-<pid>, on Linux
//                                   SIGTERM, has it print "fake: clean
//                                   stop" and end with 0. A plan with
//                                   --kv-disk-dir and no --host-cache-gib
//                                   names a host tier of 2 GiB, as the
//                                   real one reads kept conversations
//                                   back through one
//   FAKE_NIBBLER_HELP=ngrambits     is the server's master of 2026-12-26:
//                                   all of kvdisk's, and --ngram-bits N:
//                                   8, 5 or 4, and 5 and 4 not together
//                                   with --ngram-ssd, or it ends with 2
//   FAKE_NIBBLER_STOP=ignore        that stage ignores the clean stop
//                                   (its event is there, or SIGTERM is
//                                   ignored), so only a kill ends it
//   FAKE_NIBBLER_HELP=nano          is the Mistral 5 Nano server (also where
//                                   a file fake-nano lies beside the
//                                   program, so that one test can run a
//                                   Qwen and a Nano stand-in at once): its
//                                   usage and options (--trunk8, --head8,
//                                   --mtp, ...; --trunk4, --prompt-a8 and
//                                   --head-screen with a value or
//                                   without), a --models folder that must
//                                   hold tekken.json and params.json (or
//                                   a folder mistral-5-nano in it), and a
//                                   --plan that answers "ok":false
//   FAKE_NIBBLER_HELP=nano-k8tma    is the Mistral 5 Nano server of
//                                   2026-12-21 (also where the file
//                                   fake-nano beside the program says
//                                   k8tma): all of nano's, and
//                                   --no-k8-tma / --k8-tma
//   FAKE_NIBBLER_HELP=nano-current  is its 0.4.13 (fake-nano: current)
//   FAKE_NIBBLER_HELP=nano-noplan   is a Mistral 5 Nano server whose --help
//                                   lists no --plan (fake-nano: noplan),
//                                   otherwise nano's
//   FAKE_NIBBLER_HELP=nano-plan     is the Mistral 5 Nano server with a
//                                   memory plan (fake-nano: plan): all of
//                                   current's, and a --plan in the Qwen
//                                   server's JSON with the parts (see the
//                                   Nano plan below)
//   FAKE_NIBBLER_HELP=nano-pool     is the Mistral 5 Nano server of
//                                   2026-12-24 (fake-nano: pool): all of
//                                   plan's, and --kv-pool, --no-kv-pool,
//                                   --experts-host-gib G, --copy-corpus N
//                                   and --no-copy-corpus; its plan names
//                                   kvPool and pinnedExperts
//   FAKE_NIBBLER_HELP=nano-kvdisk   is the Mistral 5 Nano server of
//                                   2026-12-25 (fake-nano: kvdisk): all of
//                                   pool's, --kv-disk-dir DIR,
//                                   --kv-disk-gib G, and the clean stop as
//                                   kvdisk's
//   FAKE_NIBBLER_HELP=nano-router8  is the Mistral 5 Nano server of
//                                   2026-12-26 (fake-nano: router8): all
//                                   of kvdisk's, and --router8,
//                                   --prompt-gdpc, --prompt-dsa8 and
//                                   --mtp-sample
//   FAKE_NIBBLER_HELP=cascade       is the Nemotron Cascade-3 server 0.4.12
//                                   (also where a file fake-cascade lies
//                                   beside the program): the Qwen server's
//                                   first line, its options listed and
//                                   ignored, a plan without figures
//   FAKE_NIBBLER_HELP=cascade-plan  is the one after it (fake-cascade:
//                                   plan): its first line names the model,
//                                   --help lists what it acts on alone, a
//                                   plan with the parts, the clean stop
//   FAKE_NIBBLER_HELP=cascade-draft is that one with --copy-wide N and
//                                   --drafter-dir DIR (fake-cascade: draft)
//   FAKE_NIBBLER_HELP=cascade-slots is that one with --slots N, each request
//                                   with a cache of its own in the plan
//                                   (fake-cascade: slots)
//   FAKE_NIBBLER_PLAN=<json>        what --plan prints (with 0 for an
//                                   answer with "ok":true, 1 otherwise);
//                                   without it, a plan that fits
//   FAKE_NIBBLER_PLAN_LOG=<file>    each --plan appends its arguments
//                                   there, one line each
//   FAKE_NIBBLER_RUNNING=<port>[:uncounted][:pid=<n>]
//                                   a stand-in "runs" on <port> (process
//                                   <n>, 4242 unless said): a plan
//                                   asked with that --port names it
//                                   (system.runningServer), counted as
//                                   stopped, or found but not counted
//   FAKE_NIBBLER_ROOM=<tokens>      the context the GPU has room for, all
//                                   requests together: a request gets that
//                                   over the requests, in steps of 4096,
//                                   at most --ctx, as the Mistral server
//                                   takes what fits -- in /props's n_ctx
//                                   and the Nano plan's context. Unset:
//                                   all of --ctx
//
// --plan, as the real one's, prints its answer on one line and ends
// before it reads or listens: a plan of 1.0 GiB of cache per slot, in the
// real one's parts, which follow the memory options (see the plan below).
// With --ngram-ssd the n-gram table's 19.07 GiB leave the tables (pinned,
// or on the GPU with --tables-gpu) and its page cache is named as
// hostNgramCache (--ngram-cache-mib, 1024 MiB unless said; outside 64 to
// 65536 it ends with 2, as the real one does).
// Unset, it is the newest server, with --prompt-slice-ms, --no-w4 and
// --ngram-ssd (not yet released) as well, and the conversation cache's
// counters in /metrics (engine.cache) -- but the older defaults, which the
// tests take for granted; FAKE_NIBBLER_HELP=newdefaults is the server's
// master with them all.

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#else
#include <arpa/inet.h>
#include <dirent.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <csignal>
#include <cwchar>
#include <vector>
#endif

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <iterator>
#include <string>
#include <string_view>
#include <thread>

namespace {

using Clock = std::chrono::steady_clock;

struct Options {
    int port = 8085;
    std::string host = "127.0.0.1";
    int ctx = 196608;
    int slots = 8;
    std::string apiKey;
    std::wstring models;
    std::wstring w4File;
};

// The context a request gets: --ctx, or less where FAKE_NIBBLER_ROOM says
// the room is short (see the list above).
int contextTaken(const Options& options)
{
    const char* room = std::getenv("FAKE_NIBBLER_ROOM");
    if (!room || !*room || options.slots < 1)
        return options.ctx;
    const long long each = std::atoll(room) / options.slots / 4096 * 4096;
    return static_cast<int>(std::min<long long>(options.ctx, each));
}

#ifdef _WIN32
std::string narrow(const std::wstring& text)
{
    if (text.empty())
        return {};
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                                         nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), size,
                        nullptr, nullptr);
    return out;
}
#else
// UTF-32 to UTF-8, and back: the arguments are taken as the Windows
// version takes them, wide.
std::string narrow(const std::wstring& text)
{
    std::string out;
    for (const wchar_t wide : text) {
        const unsigned long c = static_cast<unsigned long>(wide);
        if (c < 0x80) {
            out += static_cast<char>(c);
        } else if (c < 0x800) {
            out += static_cast<char>(0xC0 | (c >> 6));
            out += static_cast<char>(0x80 | (c & 0x3F));
        } else if (c < 0x10000) {
            out += static_cast<char>(0xE0 | (c >> 12));
            out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (c & 0x3F));
        } else {
            out += static_cast<char>(0xF0 | (c >> 18));
            out += static_cast<char>(0x80 | ((c >> 12) & 0x3F));
            out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (c & 0x3F));
        }
    }
    return out;
}

std::wstring widen(const std::string& text)
{
    std::wstring out;
    for (size_t i = 0; i < text.size();) {
        const unsigned char lead = static_cast<unsigned char>(text[i]);
        const int extra = lead < 0x80 ? 0 : lead < 0xE0 ? 1 : lead < 0xF0 ? 2 : 3;
        unsigned long c = extra == 0 ? lead : lead & (0x3F >> extra);
        for (int k = 1; k <= extra && i + static_cast<size_t>(k) < text.size(); ++k)
            c = (c << 6) | (static_cast<unsigned char>(text[i + static_cast<size_t>(k)]) & 0x3F);
        out += static_cast<wchar_t>(c);
        i += static_cast<size_t>(extra) + 1;
    }
    return out;
}
#endif

int environmentNumber(const char* name, int fallback)
{
    const char* value = std::getenv(name);
    return value && *value ? std::atoi(value) : fallback;
}

// Which server it is: the newest, 0.3.0 (without --prompt-chunk, --kv8,
// --prompt-r16, --prompt-gdnc, --prompt-k4x2, --prompt-a16, --prompt-k8-min, --copy-wide,
// --snap-stride, --host-cache-gib and --qsa-key16), 0.2.1 (without --no-image-fetch either), or one from before 0.2
// (without any picture option); 0.4.1 has all but --no-prompt-k4x2, --prompt-hc2 and --plan, 0.4.2 all but
// --prompt-hc2 and --plan, 0.4.6 all but --prompt-slice-ms and --no-w4, 0.4.8 all but --no-w4.
enum Since { kAlways, kVision, kImageFetch, kAfter030, kAfter041, kAfter042, kAfter046, kAfter048, kNewDefaults,
             kKernelForms, kUltra, kCorpus, kAgents, kKvDisk, kNgramBits };

Since newest()
{
    const char* help = std::getenv("FAKE_NIBBLER_HELP");
    if (help && std::string(help) == "old")
        return kAlways;
    if (help && std::string(help) == "0.2.1")
        return kVision;
    if (help && std::string(help) == "0.3.0")
        return kImageFetch;
    if (help && std::string(help) == "0.4.1")
        return kAfter030;
    if (help && std::string(help) == "0.4.2")
        return kAfter041;
    if (help && std::string(help) == "0.4.6")
        return kAfter042;
    if (help && std::string(help) == "0.4.8")
        return kAfter046;
    if (help && std::string(help) == "newdefaults")
        return kNewDefaults;
    if (help && std::string(help) == "kernelforms")
        return kKernelForms;
    if (help && std::string(help) == "ultra")
        return kUltra;
    if (help && std::string(help) == "corpus")
        return kCorpus;
    if (help && std::string(help) == "agents")
        return kAgents;
    if (help && std::string(help) == "kvdisk")
        return kKvDisk;
    if (help && std::string(help) == "ngrambits")
        return kNgramBits;
    return kAfter048;
}

// The real server's options, as its --help lists them: those that take a
// value, those that do not, and the server that brought them. An
// --ultra-accept[-sampled] the real one refuses (K outside 0..16, or A
// outside (0, 1] after a K above 0) ends it with 2, as the real one does.
struct Known {
    const wchar_t* name;
    bool takesValue;
    Since since;
};

constexpr Known kKnown[] = {
    { L"--fake", false, kAlways },          { L"--host", true, kAlways },
    { L"--port", true, kAlways },           { L"--alias", true, kAlways },
    { L"--models", true, kAlways },         { L"--model-dir", true, kAlways },
    { L"--drafter-dir", true, kAlways },    { L"--w4-file", true, kAlways },
    { L"--api-key", true, kAlways },        { L"--ctx", true, kAlways },
    { L"--slots", true, kAlways },          { L"--kv-gib", true, kAlways },
    { L"--build-info", true, kAlways },     { L"--late-system-as-user", false, kAlways },
    { L"--answer-room", true, kAlways },    { L"--thinking-loop", true, kAlways },
    { L"--allowed-host", true, kAlways },   { L"--trusted-origin", true, kAlways },
    { L"--no-vision", false, kVision },     { L"--image-max-pixels", true, kVision },
    { L"--image-cache-mib", true, kVision }, { L"--no-image-fetch", false, kImageFetch },
    { L"--prompt-chunk", true, kAfter030 },  { L"--kv8", false, kAfter030 },
    { L"--prompt-r16", false, kAfter030 },   { L"--prompt-gdnc", false, kAfter030 },
    { L"--prompt-k4x2", false, kAfter030 },  { L"--prompt-a16", false, kAfter030 },
    { L"--prompt-k8-min", true, kAfter030 }, { L"--copy-wide", true, kAfter030 },
    { L"--snap-stride", true, kAfter030 },   { L"--host-cache-gib", true, kAfter030 },
    { L"--qsa-key16", false, kAfter030 },    { L"--no-prompt-k4x2", false, kAfter041 },
    { L"--prompt-hc2", false, kAfter042 },   { L"--plan", false, kAfter042 },
    { L"--snapshots", true, kAfter042 },     { L"--tables-gpu", false, kAfter042 },
    { L"--prompt-slice-ms", true, kAfter046 }, { L"--no-w4", false, kAfter048 },
    { L"--ngram-ssd", false, kAfter048 },   { L"--ngram-cache-mib", true, kAfter048 },
    { L"--no-kv8", false, kNewDefaults },   { L"--no-prompt-r16", false, kNewDefaults },
    { L"--no-prompt-hc2", false, kNewDefaults }, { L"--no-prompt-gdnc", false, kNewDefaults },
    { L"--no-prompt-a16", false, kNewDefaults }, { L"--no-qsa-key16", false, kNewDefaults },
    { L"--no-k8-tma", false, kKernelForms }, { L"--k8-tma", false, kKernelForms },
    { L"--no-qfuse", false, kKernelForms },  { L"--qfuse", false, kKernelForms },
    { L"--hc2-level", true, kKernelForms },  { L"--sel8", true, kKernelForms },
    { L"--no-pick-parts", false, kKernelForms }, { L"--pick-parts", false, kKernelForms },
    { L"--gdn16", false, kUltra },          { L"--no-gdn16", false, kUltra },
    { L"--block-verify", false, kUltra },   { L"--no-block-verify", false, kUltra },
    { L"--ultra", false, kUltra },          { L"--no-ultra", false, kUltra },
    { L"--ultra-accept", true, kUltra },    { L"--ultra-accept-sampled", true, kUltra },
    { L"--no-sc5", false, kCorpus },         { L"--sc5", false, kCorpus },
    { L"--copy-corpus", true, kCorpus },     { L"--no-copy-corpus", false, kCorpus },
    { L"--agent-slice-ms", true, kAgents },  { L"--unknown-calls-as-text", false, kAgents },
    { L"--image-fetch-private", false, kAgents },
    { L"--kv-disk-dir", true, kKvDisk },     { L"--kv-disk-gib", true, kKvDisk },
    { L"--kv-on-demand", false, kKvDisk },   { L"--no-kv-on-demand", false, kKvDisk },
    { L"--ngram-bits", true, kNgramBits },
};

// The Mistral 5 Nano server's options, as its --help lists them.
constexpr Known kNano[] = {
    { L"--fake", false, kAlways },          { L"--host", true, kAlways },
    { L"--port", true, kAlways },           { L"--alias", true, kAlways },
    { L"--models", true, kAlways },         { L"--model-dir", true, kAlways },
    { L"--plan", false, kAlways },          { L"--api-key", true, kAlways },
    { L"--ctx", true, kAlways },            { L"--slots", true, kAlways },
    { L"--no-cache", false, kAlways },      { L"--snapshots", true, kAlways },
    { L"--snap-stride", true, kAlways },    { L"--prompt-chunk", true, kAlways },
    { L"--prompt-budget", true, kAlways },  { L"--trunk8", false, kAlways },
    { L"--head8", false, kAlways },         { L"--trunk4", false, kAlways },
    { L"--trunk4-skip", true, kAlways },    { L"--trunk4-file", true, kAlways },
    { L"--prompt-a8", false, kAlways },     { L"--prompt-moe4", false, kAlways },
    { L"--prompt-t4x2", false, kAlways },   { L"--kv8", false, kAlways },
    { L"--moe-sparse", false, kAlways },    { L"--mtp", true, kAlways },
    { L"--mtp-hot", true, kAlways },        { L"--copy", true, kAlways },
    { L"--head-screen", false, kAlways },   { L"--build-info", true, kAlways },
    { L"--answer-room", true, kAlways },    { L"--thinking-loop", true, kAlways },
    { L"--allowed-host", true, kAlways },   { L"--trusted-origin", true, kAlways },
};
// The Qwen option an App may pass by default before it has read the list:
// every released build takes it, those before 0.4.13 without effect.
constexpr Known kNanoIgnored[] = {
    { L"--copy-wide", true, kAlways },
};
// And those of its build of 2026-12-21 (pr-nano-1).
constexpr Known kNanoK8Tma[] = {
    { L"--no-k8-tma", false, kAlways }, { L"--k8-tma", false, kAlways },
};
// And those of its build of 2026-12-23 (0.4.13), besides the above.
constexpr Known kNanoCurrent[] = {
    { L"--ctx-strict", false, kAlways },      { L"--expert-s2", false, kAlways },
    { L"--no-expert-s2", false, kAlways },    { L"--mtp-auto", false, kAlways },
    { L"--copy-wide", true, kAlways },        { L"--unknown-calls-as-text", false, kAlways },
    { L"--no-vision", false, kAlways },       { L"--image-size", true, kAlways },
    { L"--image-cache-mib", true, kAlways },  { L"--no-image-fetch", false, kAlways },
    { L"--image-fetch-private", false, kAlways },
};
// And those of its build of 2026-12-24, besides the above.
constexpr Known kNanoPool[] = {
    { L"--kv-pool", false, kAlways },        { L"--no-kv-pool", false, kAlways },
    { L"--experts-host-gib", true, kAlways }, { L"--copy-corpus", true, kAlways },
    { L"--no-copy-corpus", false, kAlways },
};
// And those of its build of 2026-12-25, besides the above.
constexpr Known kNanoKvDisk[] = {
    { L"--kv-disk-dir", true, kAlways },     { L"--kv-disk-gib", true, kAlways },
};
// And those of its build of 2026-12-26, besides the above.
constexpr Known kNanoRouter8[] = {
    { L"--router8", false, kAlways },        { L"--prompt-gdpc", false, kAlways },
    { L"--prompt-dsa8", false, kAlways },    { L"--mtp-sample", false, kAlways },
};

// Which Mistral 5 Nano server it is, if one: FAKE_NIBBLER_HELP=nano,
// nano-k8tma or nano-current, or a file fake-nano beside the program
// (saying k8tma or current for the newer ones).
enum class Nano { None, NoPlan, First, K8Tma, Current, Plan, Pool, KvDisk, Router8 };

// The Nemotron Cascade-3 server's, all of its versions'.
constexpr Known kCascade[] = {
    { L"--host", true, kAlways },         { L"--port", true, kAlways },
    { L"--alias", true, kAlways },        { L"--model-dir", true, kAlways },
    { L"--api-key", true, kAlways },      { L"--ctx", true, kAlways },
    { L"--warm-hold", true, kAlways },
    { L"--answer-room", true, kAlways },  { L"--thinking-loop", true, kAlways },
    { L"--allowed-host", true, kAlways }, { L"--trusted-origin", true, kAlways },
    { L"--prompt-chunk", true, kAlways }, { L"--plan", false, kAlways },
};
// The Qwen engine's that 0.4.12 lists, and does nothing with.
constexpr Known kCascadeIgnored[] = {
    { L"--kv8", false, kAlways },         { L"--no-kv8", false, kAlways },
    { L"--snapshots", true, kAlways },    { L"--snap-stride", true, kAlways },
    { L"--host-cache-gib", true, kAlways }, { L"--tables-gpu", false, kAlways },
    { L"--copy-wide", true, kAlways },    { L"--drafter-dir", true, kAlways },
    { L"--slots", true, kAlways },
};
// What the one after it acts on besides.
constexpr Known kCascadePlan[] = {
    { L"--kv8", false, kAlways },         { L"--no-kv8", false, kAlways },
    { L"--snapshots", true, kAlways },    { L"--snap-stride", true, kAlways },
    { L"--host-cache-gib", true, kAlways }, { L"--copy", false, kAlways },
    { L"--no-copy", false, kAlways },     { L"--unknown-calls-as-text", false, kAlways },
};
constexpr Known kCascadeDraft[] = {
    { L"--copy-wide", true, kAlways },    { L"--drafter-dir", true, kAlways },
    { L"--prompt-4bit", false, kAlways }, { L"--no-prompt-4bit", false, kAlways },
};
constexpr Known kCascadeSlots[] = {
    { L"--slots", true, kAlways },
};

// Which Nemotron Cascade-3 server it is, if one: by FAKE_NIBBLER_HELP or a
// file fake-cascade beside the program (see the list above).
enum class Cascade { None, First, Plan, Draft, Slots };

Cascade cascadeKind()
{
    static const Cascade kind = [] {
        const char* help = std::getenv("FAKE_NIBBLER_HELP");
        if (help && std::string(help) == "cascade")
            return Cascade::First;
        if (help && std::string(help) == "cascade-plan")
            return Cascade::Plan;
        if (help && std::string(help) == "cascade-draft")
            return Cascade::Draft;
        if (help && std::string(help) == "cascade-slots")
            return Cascade::Slots;
#ifdef _WIN32
        std::wstring path(32768, L'\0');
        path.resize(GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size())));
        path = path.substr(0, path.find_last_of(L"\\/") + 1) + L"fake-cascade";
        std::FILE* file = _wfopen(path.c_str(), L"rb");
#else
        char path[4096] = {};
        const ssize_t n = readlink("/proc/self/exe", path, sizeof(path) - 1);
        std::string self(path, n > 0 ? static_cast<size_t>(n) : 0);
        self = self.substr(0, self.find_last_of('/') + 1) + "fake-cascade";
        std::FILE* file = n > 0 ? std::fopen(self.c_str(), "rb") : nullptr;
#endif
        if (!file)
            return Cascade::None;
        char text[16] = {};
        const size_t got = std::fread(text, 1, sizeof(text) - 1, file);
        std::fclose(file);
        const std::string_view said(text, got);
        return said.starts_with("slots")   ? Cascade::Slots
               : said.starts_with("draft") ? Cascade::Draft
               : said.starts_with("plan")  ? Cascade::Plan
                                           : Cascade::First;
    }();
    return kind;
}

bool cascade()
{
    return cascadeKind() != Cascade::None;
}

Nano nanoKind()
{
    static const Nano kind = [] {
        const char* help = std::getenv("FAKE_NIBBLER_HELP");
        if (help && std::string(help) == "nano")
            return Nano::First;
        if (help && std::string(help) == "nano-k8tma")
            return Nano::K8Tma;
        if (help && std::string(help) == "nano-current")
            return Nano::Current;
        if (help && std::string(help) == "nano-plan")
            return Nano::Plan;
        if (help && std::string(help) == "nano-pool")
            return Nano::Pool;
        if (help && std::string(help) == "nano-kvdisk")
            return Nano::KvDisk;
        if (help && std::string(help) == "nano-router8")
            return Nano::Router8;
        if (help && std::string(help) == "nano-noplan")
            return Nano::NoPlan;
#ifdef _WIN32
        std::wstring path(32768, L'\0');
        const DWORD n = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
        path.resize(n);
        path = path.substr(0, path.find_last_of(L"\\/") + 1) + L"fake-nano";
        std::FILE* file = _wfopen(path.c_str(), L"rb");
#else
        char path[4096] = {};
        const ssize_t n = readlink("/proc/self/exe", path, sizeof(path) - 1);
        if (n <= 0)
            return Nano::None;
        std::string self(path, static_cast<size_t>(n));
        self = self.substr(0, self.find_last_of('/') + 1) + "fake-nano";
        std::FILE* file = std::fopen(self.c_str(), "rb");
#endif
        if (!file)
            return Nano::None;
        char text[16] = {};
        const size_t got = std::fread(text, 1, sizeof(text) - 1, file);
        std::fclose(file);
        const std::string_view said(text, got);
        return said.starts_with("noplan")    ? Nano::NoPlan
             : said.starts_with("router8")   ? Nano::Router8
             : said.starts_with("kvdisk")    ? Nano::KvDisk
             : said.starts_with("pool")      ? Nano::Pool
             : said.starts_with("plan")      ? Nano::Plan
             : said.starts_with("current") ? Nano::Current
             : said.starts_with("k8tma")   ? Nano::K8Tma
                                           : Nano::First;
    }();
    return kind;
}

bool nano()
{
    return nanoKind() != Nano::None;
}

// The Nano server's options that take a value where one follows that is
// no option: --trunk4 [GROUPS], --prompt-a8 [N], --head-screen [C].
bool optionalValue(const std::wstring& name)
{
    return nano() && (name == L"--trunk4" || name == L"--prompt-a8" || name == L"--head-screen");
}

const Known* known(const std::wstring& name)
{
    if (cascade()) {
        for (const Known& option : kCascade)
            if (name == option.name)
                return &option;
        for (const Known& option : kCascadeIgnored)
            if (name == option.name && cascadeKind() == Cascade::First)
                return &option;
        for (const Known& option : kCascadePlan)
            if (name == option.name && cascadeKind() >= Cascade::Plan)
                return &option;
        for (const Known& option : kCascadeDraft)
            if (name == option.name && cascadeKind() >= Cascade::Draft)
                return &option;
        for (const Known& option : kCascadeSlots)
            if (name == option.name && cascadeKind() >= Cascade::Slots)
                return &option;
        return nullptr;
    }
    if (nano()) {
        if (nanoKind() == Nano::NoPlan && name == L"--plan")
            return nullptr;
        for (const Known& option : kNano)
            if (name == option.name)
                return &option;
        for (const Known& option : kNanoIgnored)
            if (name == option.name)
                return &option;
        for (const Known& option : kNanoK8Tma)
            if (name == option.name && nanoKind() >= Nano::K8Tma)
                return &option;
        for (const Known& option : kNanoCurrent)
            if (name == option.name && nanoKind() >= Nano::Current)
                return &option;
        for (const Known& option : kNanoPool)
            if (name == option.name && nanoKind() >= Nano::Pool)
                return &option;
        for (const Known& option : kNanoKvDisk)
            if (name == option.name && nanoKind() >= Nano::KvDisk)
                return &option;
        for (const Known& option : kNanoRouter8)
            if (name == option.name && nanoKind() >= Nano::Router8)
                return &option;
        return nullptr;
    }
    for (const Known& option : kKnown)
        if (name == option.name && option.since <= newest())
            return &option;
    return nullptr;
}

// The usage, laid out as the real server's: one "  --option" line each.
void nanoUsage()
{
    std::printf("nibbler 0.4.8 - the Nibbler server for Mistral 5 Nano (fake)\n");
    std::printf("  --fake                 serve with the fake engine (no GPU)\n"
                "  --host ADDR            listen address (127.0.0.1; 0.0.0.0 for the LAN)\n"
                "  --port N               port (8086)\n"
                "  --alias NAME           model id (mistral-5-nano)\n"
                "  --models DIR           the Mistral 5 Nano checkpoint folder (params.json, tekken.json, the shards)\n"
                "  --model-dir DIR        the same as --models\n");
    if (nanoKind() != Nano::NoPlan)
        std::printf("  --plan                 answers {\"ok\":false,...}: there is no memory plan for Mistral 5 Nano\n");
    std::printf("  --api-key KEY          require this key on every route but /health\n"
                "  --ctx N                context in tokens per request (131072; up to 2097152)\n"
                "  --slots N              requests at once (4; the Nano engine takes 1..32)\n"
                "  --no-cache             no conversation cache\n"
                "  --snapshots N          conversation cache: state snapshots per slot (2; 0..8)\n"
                "  --snap-stride N        conversation cache: also a snapshot every N tokens of a long read (0 = off)\n"
                "  --prompt-chunk N       prompt rows per pass of the Nano engine (0: its default; up to 16384)\n"
                "  --prompt-budget N      Nano engine: prompt rows per round while other requests write\n"
                "  --trunk8               Nano engine: the block linears as 8-bit rows\n"
                "  --head8                Nano engine: the output head as 8-bit rows\n"
                "  --trunk4 [GROUPS]      Nano engine: block linears as NVFP4\n"
                "  --trunk4-skip BLOCKS   Nano engine, with --trunk4: blocks left out\n"
                "  --trunk4-file PATH     Nano engine, with --trunk4: calibrated NVFP4 values\n"
                "  --prompt-a8 [N]        Nano engine, with --trunk8: prompt chunks on 8-bit rows\n");
    if (nanoKind() >= Nano::K8Tma)
        std::printf("  --no-k8-tma            Nano engine, with --prompt-a8 2: its 8-bit products on the tiles before the TMA-fed\n"
                    "                         ones (the same numbers, reads 2-3 %% slower; NIBBLER_K8_TMA=0; --k8-tma on, the default)\n");
    std::printf("  --prompt-moe4          Nano engine: prompt chunks run the routed experts on 4-bit rows\n"
                "  --prompt-t4x2          Nano engine, with --trunk4: prompt chunks on two-term FP4 rows\n"
                "  --kv8                  Nano engine: the attention caches' K and V in FP8\n"
                "  --moe-sparse           Nano engine: the routed experts' w2 read only the hidden units in use\n"
                "  --mtp N                Nano engine: multi-token prediction, N draft tokens per round (0..3)\n"
                "  --mtp-hot K            Nano engine, with --mtp: drafts scored over K frequent token ids only\n"
                "  --copy N               Nano engine: copy drafts, up to N per round (2..32; 0 off)\n"
                "  --head-screen [C]      Nano engine, with --head8: decode rows scored by a 4-bit screen\n"
                "  --build-info TEXT      /props build_info\n"
                "  --answer-room N        tokens of a request's cap kept for the answer\n"
                "  --thinking-loop N      this many equal tokens in a row end the thinking (256; 0 off)\n"
                "  --allowed-host NAME    without a key: a Host name to answer besides IPs and localhost\n"
                "  --trusted-origin URL   without a key: a web page origin allowed to POST\n");
    if (nanoKind() >= Nano::Current) {
        std::printf("  --ctx-strict           Nano engine: a --ctx that does not fit stops the start\n"
                    "  --no-expert-s2         Nano engine, with --moe-sparse: the experts' block scales as E4M3 bytes\n"
                    "  --mtp-auto             Nano engine, with --mtp N: each round drafts 0..N tokens\n"
                    "  --copy-wide R          Nano engine, with --copy 16 or more: wide copy windows of up to R rows\n"
                    "  --unknown-calls-as-text\n"
                    "                         a call to a tool the request does not offer goes out as text\n"
                    "  --no-vision            no images: no image encoder\n"
                    "  --image-size N         the longer side pictures are scaled down to (1540, the most)\n"
                    "  --image-cache-mib N    the embedding cache of encoder rows (256)\n"
                    "  --no-image-fetch       no downloads: http(s) image URLs are refused\n"
                    "  --image-fetch-private  URLs may lead to any address\n");
        if (nanoKind() >= Nano::Pool)
            std::printf("  --kv-pool              Nano engine: the attention caches as one pool shared by all slots (the same tokens;\n"
                        "                         option, default off)\n"
                        "  --experts-host-gib G   Nano engine, with --moe-sparse: G GiB of the least chosen routed experts read\n"
                        "                         from pinned host memory instead of the GPU share (0 off)\n"
                        "  --copy-corpus N        Nano engine, with --copy: keep N MiB (1..4096; 0 off, the default; --no-copy-corpus)\n"
                        "                         of what earlier requests wrote, for later requests to copy drafts from\n");
        if (nanoKind() >= Nano::KvDisk)
            std::printf("  --kv-disk-dir DIR      Nano engine: keep the cached conversations across a restart: a clean stop writes\n"
                        "                         them to DIR, a later start reads one back when a request continues it\n"
                        "  --kv-disk-gib G        the most DIR holds, newest conversations first (default 8)\n");
        // Worded as the real one's: each names the option it goes with.
        if (nanoKind() >= Nano::Router8)
            std::printf("  --router8              Nano engine, with --trunk8: the expert routers as 8-bit rows too\n"
                        "  --prompt-gdpc          Nano engine: prompt chunks run the GDP layers' recurrence in chunks of 16 tokens\n"
                        "  --prompt-dsa8          Nano engine, with --kv8 (nothing without it): prompt chunks run the attention on\n"
                        "                         8-bit tensor cores\n"
                        "  --mtp-sample           Nano engine, with --mtp N: drafts of sampled requests (temperature > 0) drawn\n"
                        "                         from the draft head's distribution and tested against the model's\n");
        std::printf("Video is not served. The Qwen engine's options (--prompt-*, --host-cache-gib,\n"
                    "--qsa-key16, --tables-gpu, --kv-gib, --w4-file, --drafter-dir, --image-max-pixels) are\n"
                    "accepted and change nothing.\n");
        return;
    }
    std::printf("Images and video are not served (text only). The Qwen engine's options (--prompt-*,\n"
                "--copy-wide, --host-cache-gib, --qsa-key16, --tables-gpu, --kv-gib, --w4-file, --drafter-dir, --image-*,\n"
                "--no-vision, --no-image-fetch, --late-system-as-user) are accepted and change nothing.\n");
}

void usage()
{
    if (cascadeKind() >= Cascade::Plan) {
        // Laid out as the real one's: a switch's two forms in one line, the
        // text below a long name.
        std::printf("nibbler 0.4.14 - the Nibbler server for Nemotron Cascade-3 (fake)\n"
                    "\nThe server:\n"
                    "  --host ADDR              listen address (127.0.0.1; 0.0.0.0 for the LAN)\n"
                    "  --port N                 port (8086)\n"
                    "  --alias NAME             model id\n"
                    "  --api-key KEY            require this key on every route but /health\n"
                    "  --allowed-host NAME      without a key: a Host name to answer (\"*\" any)\n"
                    "  --trusted-origin URL     without a key: a web page origin allowed to POST (\"*\" any)\n"
                    "  --model-dir DIR          the checkpoint's folder\n"
                    "  --plan                   print what a start takes as one line of JSON and end\n"
                    "\nReplies:\n"
                    "  --answer-room N          tokens of a thinking request's cap kept for the answer\n"
                    "  --thinking-loop N        this many equal tokens in a row end the thinking (256; 0 off)\n"
                    "  --unknown-calls-as-text\n"
                    "                           a call to a tool the request does not offer goes out as text\n"
                    "\nMemory (--plan shows what each takes):\n"
                    "  --ctx N                  context in tokens (262144)\n");
        if (cascadeKind() >= Cascade::Slots)
            std::printf("  --slots N                requests written at the same time (1; at most 8), further ones wait\n");
        std::printf("  --kv8, --no-kv8          the conversation cache as 8-bit codes (default on)\n"
                    "  --snapshots N|auto       resume points (auto: 6)\n"
                    "  --snap-stride N          a resume point every N tokens of a long read too (0: none)\n"
                    "  --host-cache-gib N       pinned system RAM for conversations (0 off)\n"
                    "\nPerformance:\n"
                    "  --copy, --no-copy        speculation from the text itself (default on)\n");
        if (cascadeKind() >= Cascade::Draft)
            std::printf("  --copy-wide N            rows a round of a confirmed copy may check (64; 0 off)\n"
                        "  --drafter-dir DIR        DFlash 2 draft model\n"
                        "  --prompt-4bit, --no-prompt-4bit\n"
                        "                           prompts read faster, slightly different numbers (default off)\n");
        std::printf("  --prompt-chunk N         largest prompt chunk in tokens (16384)\n"
                    "  --warm-hold S            keep the GPU at full clocks for S seconds after each request\n");
        return;
    }
    if (cascade()) {
        // Its first line does not name the model; the options of its own do.
        std::printf("nibbler 0.4.12 - the Nibbler server (fake)\n"
                    "  --host ADDR            listen address (127.0.0.1; 0.0.0.0 for the LAN)\n"
                    "  --port N               port (8086)\n"
                    "  --alias NAME           model id\n"
                    "  --model-dir DIR        checkpoint folder\n"
                    "  --api-key KEY          require this key on every route but /health\n"
                    "  --ctx N                context (262144)\n"
                    "  --slots N              requests at once\n"
                    "  --plan                 print what a start with these options would take on this PC\n"
                    "  --drafter-dir DIR      DFlash 2 drafter folder\n"
                    "  --warm-hold S          Cascade-3: keep the GPU at full clocks for S seconds after a request\n"
                    "  --prompt-chunk N       largest prompt chunk in tokens (default 16384)\n"
                    "  --kv8                  the conversation cache as 8-bit codes (--no-kv8: 16-bit)\n"
                    "  --copy-wide N          a round may verify up to N tokens of a copy\n"
                    "  --snap-stride N        long prompts also keep a snapshot every N tokens\n"
                    "  --host-cache-gib N     keep conversations the GPU cache evicts in N GiB\n"
                    "  --tables-gpu           experimental, for machines with 64 GB\n"
                    "  --snapshots N|auto     resume points of the conversation cache\n"
                    "  --answer-room N        tokens of a thinking request's cap kept for the answer\n"
                    "  --thinking-loop N      this many equal tokens in a row end the thinking (256; 0 off)\n"
                    "  --allowed-host NAME    without a key: a Host name to answer (\"*\" any)\n"
                    "  --trusted-origin URL   without a key: a web page origin allowed to POST (\"*\" any)\n");
        return;
    }
    if (nano()) {
        nanoUsage();
        return;
    }
    std::printf("nibbler - the Nibbler server (fake)\n");
    std::printf("  --fake                 serve with the fake engine (no GPU)\n"
                "  --host ADDR            listen address (127.0.0.1; 0.0.0.0 for the LAN)\n"
                "  --port N               port (8086)\n"
                "  --alias NAME           model id (qwen4-35b-a3b-nibbler)\n"
                "  --models DIR           models folder\n"
                "                         (default: the program's ..\\models if it exists)\n"
                "  --model-dir DIR        checkpoint folder\n"
                "  --drafter-dir DIR      DFlash 2 drafter folder\n"
                "  --w4-file FILE         dense_w4 side file\n"
                "  --api-key KEY          require this key on every route but /health\n"
                "  --ctx N                context (524288)\n"
                "  --slots N              requests at once (8)\n"
                "  --kv-gib G             memory for the conversation cache in GiB (0: auto)\n"
                "  --build-info TEXT      /props build_info\n"
                "  --late-system-as-user  system messages after the first become user turns\n"
                "  --answer-room N        tokens of a thinking request's cap kept for the answer\n"
                "  --thinking-loop N      this many equal tokens in a row end the thinking (256; 0 off)\n"
                "  --allowed-host NAME    without a key: a Host name to answer (\"*\" any)\n"
                "  --trusted-origin URL   without a key: a web page origin allowed to POST (\"*\" any)\n");
    if (newest() >= kVision)
        std::printf("  --no-vision            no images and video\n"
                    "  --image-max-pixels N   larger pictures are resized down to this many pixels\n"
                    "                         (4194304 = 2048 x 2048, also the most)\n"
                    "  --image-cache-mib N    the embedding cache of tower rows (512)\n");
    if (newest() >= kImageFetch)
        std::printf("  --no-image-fetch       do not fetch pictures from http(s) links\n");
    if (newest() >= kAfter030)
        std::printf("  --prompt-chunk N       largest prompt chunk in tokens: 64, 256, 1024, 4096, 8192\n"
                    "                         or 16384 (8192)\n"
                    "  --kv8                  the attention KV cache as 8-bit codes (16-bit without)\n"
                    "  --prompt-r16           long prompts (4,096 tokens and more) keep the model's inner streams in 16-bit while\n"
                    "                         they are read: reads them faster, changes the numbers slightly (default: 32-bit)\n"
                    "  --prompt-gdnc          prompts read with the GDN scan in chunked form on tensor cores (16 tokens at a time,\n"
                    "                         16-bit operands; maybe faster reading, changes the numbers slightly; under test,\n"
                    "                         default: the exact token-by-token scan)\n"
                    "  --prompt-k4x2          prompts read on the 8-bit path (4,096 tokens and more, see --prompt-k8-min) run\n"
                    "                         the routed experts' inputs as two 4-bit terms each (both products on the 4-bit\n"
                    "                         tensor rate, the weights as stored): reads them faster, closer to 16-bit than\n"
                    "                         8-bit inputs (default: on)\n");
    if (newest() >= kAfter041)
        std::printf("  --no-prompt-k4x2       prompts read on the 8-bit path run the routed experts' inputs in 8-bit, as servers\n"
                    "                         up to 0.4.1 did by default\n");
    if (newest() >= kAfter030)
        std::printf("  --prompt-a16           with --kv8: prompts read on the 8-bit path (4,096 tokens and more, see\n"
                    "                         --prompt-k8-min) run their attention with 16-bit q and weights (one tensor-core\n"
                    "                         product instead of two): changes the numbers slightly (default: off)\n"
                    "  --prompt-k8-min N      prompts of N tokens and more are read on the 8-bit path (default 4096; 0: every\n"
                    "                         prompt). 0 read the writing tests' ~1K-token prompts 13-21 %% faster with writing\n"
                    "                         speed about the same (2026-12-16); --prompt-r16 and --prompt-gdnc follow it\n"
                    "  --copy-wide N          after a confirmed copy from the prompt, a round of one request may verify up to\n"
                    "                         N rows (0 off, 64, 128; default off): long verbatim rewrites 36-47 %% faster, the\n"
                    "                         same tokens; edits that change every few lines about the same; +0.6 GB GPU memory\n"
                    "  --qsa-key16            writing picks the attended groups from a 16-bit copy of the index keys (the same\n"
                    "                         groups, the same tokens): +4 %% at 128K tokens, +16 %% at 512K, +30 %% at 1M; the copy\n"
                    "                         takes 660 bytes per token inside --kv-gib (5 %% fewer tokens fit; default off)\n"
                    "  --snap-stride N        long prompts also keep a snapshot every N tokens (whole prompt chunks) and where\n"
                    "                         they leave the cached prefix: a new conversation about the same long document\n"
                    "                         resumes near its end; 0 off (default); no extra GPU memory\n"
                    "  --host-cache-gib N     keep conversations the GPU cache evicts in N GiB of Windows RAM (pinned, taken at\n"
                    "                         start; 0 off, the default): a later turn copies them back instead of reading the\n"
                    "                         whole prompt again; the same tokens. 1 GiB holds ~92K tokens with --kv8\n");
    if (newest() >= kAfter042)
        std::printf("  --prompt-hc2           with --prompt-r16: those prompts' hyper-connection reads run the faster kernels\n"
                    "                         (the fold once, cheaper gates): reads them a few %% faster, changes the numbers in\n"
                    "                         the last bits (default: off)\n"
                    "  --plan                 print what a start with these options would take on this PC as one line of JSON\n"
                    "  --tables-gpu           experimental, for machines with 64 GB: the model's lookup tables (embedding, n-gram\n"
                    "                         table, drafter codebooks, 20.3 GiB) go into the GPU's memory share (default off)\n"
                    "  --snapshots N|auto     resume points of the conversation cache (74.4 MiB of pinned memory each); auto\n"
                    "                         (default): 32, or 64 when there is room; 0: none\n");
    if (newest() >= kAfter046)
        std::printf("  --prompt-slice-ms N    while other requests write, a prompt read goes on for up to N ms between two of\n"
                    "                         their rounds (0..60000; default 0: one chunk part per round)\n");
    if (newest() >= kAfter048)
        std::printf("  --no-w4                dense_w4 off: the side file is not loaded, even where it is there\n"
                    "  --ngram-ssd            keep the 19 GiB n-gram table on the SSD instead of pinned Windows RAM or, with\n"
                    "                         --tables-gpu, the GPU share: a page cache holds the rows in use (the same tokens;\n"
                    "                         default off)\n"
                    "  --ngram-cache-mib N    with --ngram-ssd: the page cache in MiB (default 1024)\n");
    // The real one names its off switches in the lines of the options they
    // turn off, never at a line's start.
    if (newest() >= kNewDefaults)
        std::printf("                         the 8-bit cache, the prompt options, the wide rounds, the snapshot stride and\n"
                    "                         the index copy are on by default (--no-kv8 keeps it 16-bit; --no-prompt-r16,\n"
                    "                         --no-prompt-hc2 off; --no-prompt-gdnc runs the exact scan; --no-prompt-a16 off;\n"
                    "                         --no-qsa-key16 off; --copy-wide 0, --snap-stride 0)\n");
    // As the real one lists them: the off switches at the lines' starts,
    // the on forms in passing.
    if (newest() >= kKernelForms)
        std::printf("  --no-k8-tma            long prompts' 8-bit dense products on the tiles before the TMA-fed ones (reads\n"
                    "                         ~1 %% slower; NIBBLER_K8_TMA=0; --k8-tma on)\n"
                    "  --no-qfuse             long prompts' GDN scan and attention write 16-bit rows that a quantization pass\n"
                    "                         reads back, instead of the 8-bit rows themselves (reads ~2 %% slower;\n"
                    "                         NIBBLER_QFUSE=0; --qfuse on)\n"
                    "  --hc2-level N          with --prompt-hc2: its kernels' level, 3 (default) or 2, the kernels before the\n"
                    "                         tensor copies (reads ~2-3 %% slower; NIBBLER_PROMPT_HC2=2)\n"
                    "  --sel8 v3|v1           long prompts' 8-bit attention: v3 (default) or v1, the kernel before it (reads\n"
                    "                         ~2-3 %% slower at 32K; NIBBLER_SEL8=v1)\n"
                    "  --no-pick-parts        writing beyond 256K tokens of context picks the attended groups in one block per\n"
                    "                         row instead of several (~3-7 %% slower attention there; NIBBLER_PICK_PARTS=0;\n"
                    "                         --pick-parts on)\n");
    // As the real one lists them: the on switches at the lines' starts, the
    // off forms in passing.
    if (newest() >= kUltra)
        std::printf("  --gdn16                keep the linear attention layers' state in 16 bits (bf16): 31.5 MB less per slot\n"
                    "                         and per snapshot, the text changes slightly (default off; on with --ultra,\n"
                    "                         --no-gdn16 keeps it off there)\n"
                    "  --block-verify         sampled requests (temperature > 0) check the drafted block as a whole instead of\n"
                    "                         token by token: the same distribution of text, at least as many drafts kept on\n"
                    "                         average (default off; --no-block-verify)\n"
                    "  --ultra                Ultra mode: speed levers that change the written text a little (lossy; default\n"
                    "                         off, --no-ultra). Also turns on --gdn16.\n"
                    "  --ultra-accept K,A     with --ultra: the lossy acceptance's top K (1..16) and probability ratio A (0..1];\n"
                    "                         0 turns it off (default 3,0.1)\n"
                    "  --ultra-accept-sampled K,A\n"
                    "                         with --ultra: the same for sampled requests (default 3,0.1; 0 off)\n");
    // As the real one lists them: the scale codes' off switch at its line's
    // start, the on form in passing; the corpus's off form in passing.
    if (newest() >= kCorpus)
        std::printf("  --no-sc5               the routed experts' block scales as loaded (8-bit) instead of 5-bit codes: the same\n"
                    "                         tokens, ~4 %% more expert bytes per round (NIBBLER_SC5=0; --sc5 on, the default)\n"
                    "  --copy-corpus N        keep N MiB (1..4096; 0 off, the default; --no-copy-corpus) of what earlier requests\n"
                    "                         read new and wrote, and let later requests draft from it: a retried request or a\n"
                    "                         file written again in another conversation copies the earlier reply (the same\n"
                    "                         tokens; 64 MiB hold ~4M tokens). Requests then run faster when their text matches\n"
                    "                         another client's, a timing side channel between users: requests with a\n"
                    "                         cache_salt neither add to it nor read from it\n");
    if (newest() >= kAgents)
        std::printf("  --agent-slice-ms N     the same, but only while no writing request is watched: a stream without tools\n"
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
                    "                         fe80::/10) or other special addresses is refused, also by way of a name\n");
    // As the real one lists them: the on switch at its line's start, the
    // off form in passing.
    if (newest() >= kKvDisk)
        std::printf("  --kv-disk-dir DIR      keep the cached conversations across a restart: a clean stop (Ctrl+C, SIGTERM, the\n"
                    "                         stop event) writes them to DIR, a later start reads one back when a request\n"
                    "                         continues it, instead of reading the whole prompt again; the same tokens\n"
                    "  --kv-disk-gib G        the most DIR holds, newest conversations first (default 8)\n"
                    "  --kv-on-demand         the conversation cache takes GPU memory as conversations need it instead of its\n"
                    "                         whole size at start (the same tokens). Default off, --no-kv-on-demand\n");
    if (newest() >= kNgramBits)
        std::printf("  --ngram-bits N         keep the n-gram table in 5 or 4 bits, 13.1 or 10.7 instead of 19.1 GiB of pinned\n"
                    "                         Windows RAM or, with --tables-gpu, of the GPU share, at the same speed; the text\n"
                    "                         changes slightly. Default 8, the table as it is in the files; 5 and 4 not\n"
                    "                         together with --ngram-ssd\n");
    std::printf("  --fake-speed T       fake: tokens written per second per request (150)\n");
}

#ifdef _WIN32
constexpr DWORD kPiece = 1u << 20;

// One file through the cache, in pieces; the bytes read.
long long readBuffered(const std::wstring& path, char* buffer, int delayMs)
{
    const HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                    FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return 0;
    long long total = 0;
    DWORD got = 0;
    while (ReadFile(file, buffer, kPiece, &got, nullptr) && got > 0) {
        total += got;
        if (delayMs > 0)
            Sleep(static_cast<DWORD>(delayMs));
    }
    CloseHandle(file);
    return total;
}

// One file past the cache, overlapped, each piece's end taken from a
// completion port: the real loader's way, whose reads the process's
// counter has to show as well.
long long readUnbuffered(const std::wstring& path, char* alignedBuffer, int delayMs)
{
    const HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                    FILE_FLAG_NO_BUFFERING | FILE_FLAG_OVERLAPPED | FILE_FLAG_SEQUENTIAL_SCAN,
                                    nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return 0;
    const HANDLE port = CreateIoCompletionPort(file, nullptr, 1, 1);
    long long total = 0;
    unsigned long long offset = 0;
    while (port) {
        OVERLAPPED overlapped = {};
        overlapped.Offset = static_cast<DWORD>(offset);
        overlapped.OffsetHigh = static_cast<DWORD>(offset >> 32);
        if (!ReadFile(file, alignedBuffer, kPiece, nullptr, &overlapped) && GetLastError() != ERROR_IO_PENDING)
            break;
        DWORD got = 0;
        ULONG_PTR key = 0;
        OVERLAPPED* done = nullptr;
        if (!GetQueuedCompletionStatus(port, &got, &key, &done, INFINITE) || got == 0)
            break;
        total += got;
        offset += got;
        if (delayMs > 0)
            Sleep(static_cast<DWORD>(delayMs));
        if (got < kPiece)
            break;
    }
    CloseHandle(file);
    if (port)
        CloseHandle(port);
    return total;
}

// Every file under `folder`, read once in pieces; the bytes read.
long long readAll(const std::wstring& folder, char* buffer, bool unbuffered, int delayMs)
{
    long long total = 0;
    WIN32_FIND_DATAW entry;
    const HANDLE find = FindFirstFileW((folder + L"\\*").c_str(), &entry);
    if (find == INVALID_HANDLE_VALUE)
        return 0;
    do {
        const std::wstring name = entry.cFileName;
        if (name == L"." || name == L"..")
            continue;
        const std::wstring path = folder + L"\\" + name;
        if (entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
            total += readAll(path, buffer, unbuffered, delayMs);
        else
            total += unbuffered ? readUnbuffered(path, buffer, delayMs) : readBuffered(path, buffer, delayMs);
    } while (FindNextFileW(find, &entry));
    FindClose(find);
    return total;
}

using Socket = SOCKET;
#else
constexpr size_t kPiece = 1u << 20;

// One file in pieces, `delayMs` apart; the bytes read. O_DIRECT would be the
// loader's way past the cache; the process's read counter shows either.
long long readOne(const std::string& path, char* buffer, int delayMs)
{
    const int file = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (file < 0)
        return 0;
    long long total = 0;
    ssize_t got = 0;
    while ((got = read(file, buffer, kPiece)) > 0) {
        total += got;
        if (delayMs > 0)
            std::this_thread::sleep_for(std::chrono::milliseconds(delayMs));
    }
    close(file);
    return total;
}

long long readAll(const std::string& folder, char* buffer, int delayMs)
{
    long long total = 0;
    DIR* directory = opendir(folder.c_str());
    if (!directory)
        return 0;
    while (const dirent* entry = readdir(directory)) {
        const std::string name = entry->d_name;
        if (name == "." || name == "..")
            continue;
        const std::string path = folder + "/" + name;
        struct stat info = {};
        if (stat(path.c_str(), &info) != 0)
            continue;
        total += S_ISDIR(info.st_mode) ? readAll(path, buffer, delayMs) : readOne(path, buffer, delayMs);
    }
    closedir(directory);
    return total;
}

using Socket = int;
#endif

bool sendAll(Socket s, const std::string& data)
{
    size_t at = 0;
    while (at < data.size()) {
        const int sent = send(s, data.data() + at, static_cast<int>(data.size() - at), 0);
        if (sent <= 0)
            return false;
        at += static_cast<size_t>(sent);
    }
    return true;
}

// What the server would report `seconds` after it began to listen: one
// request a second on slot 0, read in its first 0.3 s (800 tokens of
// 1000, the rest reused from the cache) and written in the rest (100
// tokens), the finished ones in the totals.
struct Counters {
    long long finished = 0;
    bool prefill = true;
    long long prefillDone = 0;
    long long generated = 0;
};

Counters countersAt(double seconds)
{
    Counters c;
    c.finished = static_cast<long long>(std::floor(seconds));
    const double into = seconds - static_cast<double>(c.finished);
    c.prefill = into < 0.3;
    c.prefillDone = c.prefill ? 200 + static_cast<long long>(800 * into / 0.3) : 1000;
    c.generated = c.prefill ? 0 : static_cast<long long>(100 * (into - 0.3) / 0.7);
    return c;
}

std::string slotsJson(const Options& options, double seconds)
{
    const Counters c = countersAt(seconds);
    std::string out = "[";
    for (int i = 0; i < options.slots; ++i) {
        if (i > 0)
            out += ", ";
        char row[1024];
        if (i == 0) {
            std::snprintf(row, sizeof(row),
                          "{\"id\": 0, \"n_ctx\": %d, \"is_processing\": true, \"state\": \"%s\", "
                          "\"api\": \"chat\", \"model\": \"qwen4-35b-a3b-nibbler\", \"tok_s\": %.1f, "
                          "\"generated\": %lld, \"max_tokens\": 4096, \"prompt_tokens\": 1000, "
                          "\"prefill_done\": %lld, \"reused\": 200, \"ttft_s\": null, \"draft_len\": null, "
                          "\"ctx_used\": %lld, \"drafts_offered\": 0, \"drafts_accepted\": 0, "
                          "\"started\": 0, \"path\": \"/v1/chat/completions\", \"prompt_ms\": null, "
                          "\"accept_pos\": null, \"accept_hist\": null, \"hit\": null}",
                          options.ctx, c.prefill ? "prefill" : "decoding", c.prefill ? 0.0 : 100.0,
                          c.generated, c.prefillDone, c.prefillDone + c.generated);
        } else {
            std::snprintf(row, sizeof(row),
                          "{\"id\": %d, \"n_ctx\": %d, \"is_processing\": false, \"state\": \"idle\", "
                          "\"api\": null, \"model\": null, \"tok_s\": 0, \"generated\": 0, "
                          "\"max_tokens\": null, \"prompt_tokens\": 0, \"prefill_done\": 0, "
                          "\"reused\": null, \"ttft_s\": null, \"draft_len\": null, \"ctx_used\": 0, "
                          "\"drafts_offered\": null, \"drafts_accepted\": null, \"started\": null, "
                          "\"path\": null, \"prompt_ms\": null, \"accept_pos\": null, "
                          "\"accept_hist\": null, \"hit\": null}",
                          i, options.ctx);
        }
        out += row;
    }
    return out + "]";
}

std::string metricsJson(const Options& options, double seconds, long long since)
{
    const Counters c = countersAt(seconds);
    // The conversation cache's counters, as servers after 0.4.6 report
    // them: each finished request a lookup, three of four of them hits.
    char cache[512] = "";
    if (newest() >= kAfter046)
        std::snprintf(cache, sizeof(cache),
                      ", \"cache\": {\"conversations\": %d, \"idle\": %d, \"lookups\": %lld, \"hits\": %lld, "
                      "\"tokens_reused\": %lld, \"evictions\": %lld, \"snapshots_used\": %d, \"snapshots\": 64, "
                      "\"snapshots_taken\": %lld, \"host_conversations\": 0, \"host_saves\": 0, "
                      "\"host_restores\": 0}",
                      options.slots, options.slots / 2, c.finished, c.finished * 3 / 4, 200 * c.finished,
                      c.finished / 10, options.slots * 2, 2 * c.finished);
    char out[1536];
    std::snprintf(out, sizeof(out),
                  "{\"requests\": [], \"totals\": {\"since\": %lld, \"requests\": %lld, "
                  "\"prompt\": %lld, \"reused\": %lld, \"written\": %lld, \"prompt_ms\": 0, "
                  "\"decode_ms\": 0, \"cost_input_per_million\": 0, \"cost_output_per_million\": 0, "
                  "\"cost_cache_write_per_million\": 0, \"cost_cache_hit_per_million\": 0, "
                  "\"cost_usd\": 0}, \"engine\": {\"eos_ids\": [248046, 248044], \"slots\": %d, "
                  "\"queued\": 0, \"rounds\": 0, \"text_prompt\": 0%s}}",
                  since, c.finished, 1000 * c.finished, 200 * c.finished, 100 * c.finished,
                  options.slots, cache);
    return out;
}

void serve(Socket client, const Options& options, Clock::time_point listening, long long since)
{
    std::string head;
    char buffer[4096];
    while (head.find("\r\n\r\n") == std::string::npos && head.size() < 65536) {
        const int got = recv(client, buffer, sizeof(buffer), 0);
        if (got <= 0)
            break;
        head.append(buffer, static_cast<size_t>(got));
    }
    std::string path;
    {
        const size_t a = head.find(' ');
        const size_t b = a == std::string::npos ? a : head.find(' ', a + 1);
        if (b != std::string::npos)
            path = head.substr(a + 1, b - a - 1);
    }
    std::string authorization;
    {
        std::string lower = head;
        for (char& ch : lower)
            ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        const size_t at = lower.find("\r\nauthorization:");
        if (at != std::string::npos) {
            size_t from = at + 16;
            while (from < head.size() && head[from] == ' ')
                ++from;
            authorization = head.substr(from, head.find("\r\n", from) - from);
        }
    }

    const double seconds = std::chrono::duration<double>(Clock::now() - listening).count();
    int status = 200;
    std::string body;
    const bool guarded = path == "/slots" || path == "/metrics";
    if (guarded && !options.apiKey.empty() && authorization != "Bearer " + options.apiKey) {
        status = 401;
        body = "{\"error\": {\"message\": \"invalid api key\", \"type\": \"authentication_error\"}}";
    } else if (path == "/health" || path == "/api/health") {
        char text[256];
        std::snprintf(text, sizeof(text),
                      "{\"status\": \"ok\", \"max_context\": %d, \"model\": \"qwen4-35b-a3b-nibbler\", "
                      "\"images\": false, \"api_key\": %s, \"loaded\": true, \"loading\": false, "
                      "\"service\": \"nibbler\", \"percent\": null, \"swap\": null}",
                      options.ctx, options.apiKey.empty() ? "false" : "true");
        body = text;
    } else if (path == "/slots") {
        body = slotsJson(options, seconds);
    } else if (path == "/metrics") {
        body = metricsJson(options, seconds, since);
    } else if (path == "/props") {
        char text[256];
        std::snprintf(text, sizeof(text),
                      "{\"default_generation_settings\": {\"n_ctx\": %d}, \"total_slots\": %d, "
                      "\"build_info\": \"fake\", \"nibbler\": {}}",
                      contextTaken(options), options.slots);
        body = text;
    } else {
        status = 404;
        body = "{\"error\": {\"message\": \"not found\"}}";
    }

    const char* reason = status == 200 ? "OK" : status == 401 ? "Unauthorized" : "Not Found";
    std::string out = "HTTP/1.1 " + std::to_string(status) + " " + reason + "\r\n";
    out += "Content-Type: application/json\r\n";
    out += "Content-Length: " + std::to_string(body.size()) + "\r\n";
    out += "Connection: close\r\n\r\n";
    out += body;
    sendAll(client, out);
#ifdef _WIN32
    shutdown(client, SD_SEND);
    closesocket(client);
#else
    shutdown(client, SHUT_WR);
    close(client);
#endif
}

// The clean stop ignored (FAKE_NIBBLER_STOP=ignore; see the list above).
bool ignoresStop()
{
    const char* stop = std::getenv("FAKE_NIBBLER_STOP");
    return stop && std::string(stop) == "ignore";
}

#ifndef _WIN32
// SIGTERM, the clean stop: said, then ended, with async-signal-safe calls
// alone.
void onStop(int)
{
    static const char line[] = "fake: clean stop\n";
    const ssize_t written = write(STDOUT_FILENO, line, sizeof(line) - 1);
    (void)written;
    _exit(0);
}
#endif

// The newer servers' clean stop, from the start on (see the list above).
void armCleanStop()
{
    if (cascade()  ? cascadeKind() < Cascade::Plan
        : nano()   ? nanoKind() < Nano::KvDisk
                   : newest() < kKvDisk)
        return;
#ifdef _WIN32
    const std::wstring name = L"Local\\nibbler-stop-" + std::to_wstring(GetCurrentProcessId());
    const HANDLE stop = CreateEventW(nullptr, TRUE, FALSE, name.c_str());
    if (!stop || ignoresStop())
        return;
    std::thread([stop] {
        WaitForSingleObject(stop, INFINITE);
        std::printf("fake: clean stop\n");
        ExitProcess(0);
    }).detach();
#else
    std::signal(SIGTERM, ignoresStop() ? SIG_IGN : onStop);
#endif
}

int run(int argc, wchar_t** argv)
{
    // Unbuffered, as the log is read while the process runs, and a killed
    // process flushes nothing.
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::setvbuf(stderr, nullptr, _IONBF, 0);

    Options options;
    std::string arguments;
    bool plan = false;
    // What the plan's memory follows.
    struct {
        bool vision = true;
        bool kv8 = false;
        bool qsaKey16 = false;
        bool copyWide = false;
        bool largeChunks = false;
        bool tablesGpu = false;
        bool ngramSsd = false;
        double ngramCacheMib = 1024;
        int ngramBits = 8;
        int snapshots = -1;
        double kvGib = 0;
        double hostCacheGib = 0;
        double imageCacheMib = 512;
        // Conversations kept on the disk (--kv-disk-dir).
        bool kvDisk = false;
        // The Nano server's: its conversation cache and MTP drafts, the
        // shared pool and the experts in pinned RAM.
        bool cache = true;
        int mtp = 0;
        bool kvPool = false;
        double expertsHostGib = 0;
        // The Cascade server's.
        bool no8Bit = false;
        bool drafter = false;
        int promptChunk = 16384;
    } memory;
    for (int i = 1; i < argc; ++i) {
        const std::wstring name = argv[i];
        const Known* option = known(name);
        // As the real one: anything it does not know -- --help among them
        // -- prints the usage and ends it, with 0 for --help.
        if (!option || (option->takesValue && i + 1 >= argc)) {
            usage();
            return name == L"--help" || name == L"-h" ? 0 : 2;
        }
        arguments += (arguments.empty() ? "" : " ") + narrow(name);
        if (optionalValue(name)) {
            if (i + 1 < argc && argv[i + 1][0] != L'-')
                arguments += " [" + narrow(argv[++i]) + "]";
            continue;
        }
        if (name == L"--plan")
            plan = true;
        else if (name == L"--no-vision")
            memory.vision = false;
        else if (name == L"--kv8")
            memory.kv8 = true;
        else if (name == L"--no-kv8")
            memory.no8Bit = true;
        else if (name == L"--qsa-key16")
            memory.qsaKey16 = true;
        else if (name == L"--tables-gpu")
            memory.tablesGpu = true;
        else if (name == L"--ngram-ssd")
            memory.ngramSsd = true;
        else if (name == L"--no-cache")
            memory.cache = false;
        else if (name == L"--kv-pool")
            memory.kvPool = true;
        else if (name == L"--no-kv-pool")
            memory.kvPool = false;
        if (!option->takesValue)
            continue;
        const std::wstring value = argv[++i];
        arguments += " [" + (name == L"--api-key" ? std::string("key") : narrow(value)) + "]";
        if (name == L"--port")
            options.port = static_cast<int>(std::wcstol(value.c_str(), nullptr, 10));
        else if (name == L"--host")
            options.host = narrow(value);
        else if (name == L"--ctx")
            options.ctx = static_cast<int>(std::wcstol(value.c_str(), nullptr, 10));
        else if (name == L"--slots")
            options.slots = static_cast<int>(std::wcstol(value.c_str(), nullptr, 10));
        else if (name == L"--api-key")
            options.apiKey = narrow(value);
        else if (name == L"--models" || ((nano() || cascade()) && name == L"--model-dir"))
            options.models = value;
        else if (name == L"--w4-file")
            options.w4File = value;
        else if (name == L"--kv-gib")
            memory.kvGib = std::wcstod(value.c_str(), nullptr);
        else if (name == L"--host-cache-gib")
            memory.hostCacheGib = std::wcstod(value.c_str(), nullptr);
        else if (name == L"--image-cache-mib")
            memory.imageCacheMib = std::wcstod(value.c_str(), nullptr);
        else if (name == L"--copy-wide")
            memory.copyWide = true;
        else if (name == L"--drafter-dir")
            memory.drafter = true;
        else if (name == L"--mtp")
            memory.mtp = static_cast<int>(std::wcstol(value.c_str(), nullptr, 10));
        else if (name == L"--kv-disk-dir")
            memory.kvDisk = !value.empty();
        else if (name == L"--experts-host-gib") {
            memory.expertsHostGib = std::wcstod(value.c_str(), nullptr);
            // As the real one: GiB from 0 to 1024.
            if (memory.expertsHostGib < 0 || memory.expertsHostGib > 1024) {
                std::fprintf(stderr, "nibbler: --experts-host-gib %s: GiB from 0 to 1024\n", narrow(value).c_str());
                return 2;
            }
        }
        else if (name == L"--ngram-bits") {
            memory.ngramBits = static_cast<int>(std::wcstol(value.c_str(), nullptr, 10));
            // As the real one: no other number of bits.
            if (memory.ngramBits != 8 && memory.ngramBits != 5 && memory.ngramBits != 4) {
                std::fprintf(stderr, "nibbler: --ngram-bits must be 8, 5 or 4, not %s\n", narrow(value).c_str());
                return 2;
            }
        }
        else if (name == L"--ngram-cache-mib") {
            memory.ngramCacheMib = std::wcstod(value.c_str(), nullptr);
            // As the real one: checked with the other arguments.
            if (memory.ngramCacheMib < 64 || memory.ngramCacheMib > 65536) {
                std::fprintf(stderr, "nibbler: --ngram-cache-mib must be 64..65536\n");
                return 2;
            }
        }
        else if (name == L"--copy-corpus") {
            // As the real one: up to four digits, 0..4096, or it ends.
            const bool digits = !value.empty() && value.size() <= 4
                && value.find_first_not_of(L"0123456789") == std::wstring::npos;
            if (!digits || std::wcstol(value.c_str(), nullptr, 10) > 4096) {
                std::fprintf(stderr, "nibbler: --copy-corpus takes MiB 0..4096 (0 off), not %s\n", narrow(value).c_str());
                return 2;
            }
        }
        else if (name == L"--ultra-accept" || name == L"--ultra-accept-sampled") {
            // As the real one: K from 0 to 16; after a K above 0, an A
            // where a comma gives one, above 0 up to 1.
            const long k = std::wcstol(value.c_str(), nullptr, 10);
            const size_t comma = value.find(L',');
            const double a = comma == std::wstring::npos ? -1 : std::wcstod(value.c_str() + comma + 1, nullptr);
            if (k < 0 || k > 16 || (k > 0 && comma != std::wstring::npos && !(a > 0 && a <= 1))) {
                std::fprintf(stderr, "nibbler: %s takes K,A with K 0..16 and A in (0, 1], not %s\n",
                             narrow(name).c_str(), narrow(value).c_str());
                return 2;
            }
        }
        else if (name == L"--snapshots") {
            const long count = std::wcstol(value.c_str(), nullptr, 10);
            memory.snapshots = value == L"auto" ? -1 : count < 0 ? 0 : static_cast<int>(count);
        }
        else if (name == L"--prompt-chunk") {
            memory.largeChunks = value == L"16384";
            memory.promptChunk = static_cast<int>(std::wcstol(value.c_str(), nullptr, 10));
            // As the real one: any other value ends it.
            const std::wstring_view allowed[] = { L"64", L"256", L"1024", L"4096", L"8192", L"16384" };
            if (!cascade() && std::find(std::begin(allowed), std::end(allowed), value) == std::end(allowed)) {
                std::fprintf(stderr, "nibbler: --prompt-chunk must be 64, 256, 1024, 4096, 8192 or 16384\n");
                return 2;
            }
        }
    }
    options.slots = options.slots < 1 ? 1 : options.slots > 64 ? 64 : options.slots;
    // As the real one: checked with the other arguments.
    if (memory.ngramBits != 8 && memory.ngramSsd) {
        std::fprintf(stderr, "nibbler: --ngram-bits %d and --ngram-ssd exclude each other\n", memory.ngramBits);
        return 2;
    }

    if (nanoKind() >= Nano::Plan && plan) {
        // The Nano server with a memory plan, in the Qwen server's JSON:
        // weights 30 GiB, its cache 0.5 GiB per 16K tokens of context (1 GiB
        // without --kv8), 0.25 GiB per slot, the MTP head's 0.3 GiB with
        // --mtp, 2 GiB of other buffers, the vision tower's 1.5 GiB (its
        // weights' 0.5 GiB pinned, as the buffers); pinned besides, its
        // snapshots of 0.25 GiB each (--snapshots per slot, 3 unless said;
        // none with --no-cache). No tables, but the experts --experts-host-gib
        // puts in pinned RAM (pinnedExperts, of the tables). With --kv-pool
        // the requests share a pool of a quarter more than their contexts
        // together, one up to --ctx of it (kvPool, kvTokens).
        const double gib = 1073741824.0;
        const double kvPool = options.ctx / 16384.0 * (memory.kv8 ? 0.5 : 1.0);
        const double slotsBytes = 0.25 * options.slots;
        const double drafter = memory.mtp > 0 ? 0.3 : 0.0;
        const double other = 2.0;
        const double engine = kvPool + slotsBytes + drafter + other;
        const double vision = memory.vision ? 1.5 : 0.0;
        const double buffers = memory.vision ? 0.5 : 0.0;
        const int perSlot = memory.snapshots >= 0 ? memory.snapshots : 3;
        const int snapshotCount = memory.cache ? perSlot * options.slots : 0;
        const double snapshots = snapshotCount * 0.25;
        const double experts = nanoKind() >= Nano::Pool ? memory.expertsHostGib : 0.0;
        char expertsPart[64] = "";
        if (nanoKind() >= Nano::Pool)
            std::snprintf(expertsPart, sizeof(expertsPart), "\"pinnedExperts\":%.1f,", experts * gib);
        const bool pool = nanoKind() >= Nano::Pool && memory.kvPool;
        const long long poolTokens = static_cast<long long>(contextTaken(options)) * options.slots * 5 / 4;
        const long long kvTokens = pool ? poolTokens : options.ctx;
        const long long context = pool ? std::min<long long>(options.ctx, poolTokens) : contextTaken(options);
        char poolPart[32] = "";
        if (nanoKind() >= Nano::Pool)
            std::snprintf(poolPart, sizeof(poolPart), ",\"kvPool\":%s", pool ? "true" : "false");
        std::fprintf(stderr, "fake: arguments: %s\n", arguments.c_str());
        if (const char* log = std::getenv("FAKE_NIBBLER_PLAN_LOG"); log && *log) {
            if (FILE* file = std::fopen(log, "ab")) {
                std::fprintf(file, "%s\n", arguments.c_str());
                std::fclose(file);
            }
        }
        std::printf("{\"format\":1,\"ok\":true,\"error\":\"\",\"system\":{\"gpuShare\":68719476736,"
                    "\"gpuShareUsed\":1610612736,\"sharedGpuMemory\":49905668096,\"sharedGpuMemoryUsed\":85899345,"
                    "\"ramTotal\":67085537280,\"ramFree\":53687091200,\"ramInstalled\":137438953472},"
                    "\"need\":{\"device\":%.1f,\"deviceWeights\":%.1f,\"deviceEngine\":%.1f,\"deviceVision\":%.1f,"
                    "\"engineKvPool\":%.1f,\"engineSlots\":%.1f,\"engineDrafter\":%.1f,\"engineOther\":%.1f,"
                    "\"pinned\":%.1f,\"pinnedTables\":%.1f,%s\"pinnedSnapshots\":%.1f,\"pinnedHostTier\":0,"
                    "\"pinnedBuffers\":%.1f},"
                    "\"plan\":{\"kvGib\":%.2f,\"kvAuto\":false,\"kvTokens\":%lld,\"snapshots\":%d,"
                    "\"snapshotsAuto\":false,\"context\":%lld,\"slots\":%d%s},"
                    "\"advice\":{\"minShareGb\":48,\"maxShareGb\":88,\"text\":\"\"}}\n",
                    (30.0 + engine + vision) * gib, 30.0 * gib, engine * gib, vision * gib, kvPool * gib,
                    slotsBytes * gib, drafter * gib, other * gib, (experts + snapshots + buffers) * gib,
                    experts * gib, expertsPart, snapshots * gib, buffers * gib, kvPool, kvTokens, snapshotCount,
                    context, options.slots, poolPart);
        return 0;
    }
    if (cascade()) {
        // As the real one: no model, no start.
        const std::string folder = narrow(options.models);
        std::FILE* config = nullptr;
#ifdef _WIN32
        config = _wfopen((options.models + L"\\config.json").c_str(), L"rb");
#else
        config = std::fopen((folder + "/config.json").c_str(), "rb");
#endif
        if (!config) {
            std::fprintf(stderr, "nibbler: no checkpoint in %s\n", folder.c_str());
            return 1;
        }
        std::fclose(config);
    }
    if (cascade() && plan) {
        std::fprintf(stderr, "fake: arguments: %s\n", arguments.c_str());
        if (const char* log = std::getenv("FAKE_NIBBLER_PLAN_LOG"); log && *log) {
            if (FILE* file = std::fopen(log, "ab")) {
                std::fprintf(file, "%s\n", arguments.c_str());
                std::fclose(file);
            }
        }
        if (cascadeKind() == Cascade::First) {
            // As the real 0.4.12: no figures.
            std::printf("{\"ok\":true,\"engine\":\"nemotron-h\",\"model_dir\":\"\",\"max_context\":%d}\n", options.ctx);
            return 0;
        }
        if (const char* answer = std::getenv("FAKE_NIBBLER_PLAN"); answer && *answer) {
            std::printf("%s\n", answer);
            return std::string(answer).find("\"ok\":true") != std::string::npos ? 0 : 1;
        }
        // In the real one's parts: weights 17.5 GiB, 3,168 bytes a token of
        // context (6,144 with --no-kv8) and the live state of 0.1 GiB, both
        // for each request at once, 0.9 GiB for a prompt chunk of 16384
        // rows, a draft model of 0.8 GiB, 0.5 GiB of buffers; pinned: the
        // embedding table of 0.7 GiB, 48 MiB a snapshot (unless said 4 and 2
        // for each request at once), the host tier and 0.1 GiB of buffers.
        const double gib = 1073741824.0;
        const int bytesPerToken = memory.no8Bit ? 6144 : 3168;
        const int slots = cascadeKind() >= Cascade::Slots ? std::clamp(options.slots, 1, 8) : 1;
        const double kv = static_cast<double>(slots) * options.ctx * bytesPerToken;
        const double prompt = 0.9 * gib * std::clamp(memory.promptChunk, 64, 16384) / 16384.0;
        const double drafter = memory.drafter ? 0.8 * gib : 0.0;
        const double state = slots * 0.1 * gib, other = 0.5 * gib, weights = 17.5 * gib, embedding = 0.7 * gib;
        const double engine = kv + state + prompt + drafter + other;
        const int count = memory.snapshots >= 0 ? memory.snapshots : 4 + 2 * slots;
        const double each = 48.0 * 1048576.0;
        const double hostTier = memory.hostCacheGib * gib, buffers = 0.1 * gib;
        char running[256] = "";
        if (const char* on = std::getenv("FAKE_NIBBLER_RUNNING"); on && *on && std::atoi(on) == options.port)
            std::snprintf(running, sizeof(running), ",\"runningServer\":{\"pid\":4242,\"port\":%d,\"counted\":true,"
                          "\"device\":20000000000,\"pinned\":1100000000,\"ram\":1200000000}", options.port);
        std::printf("{\"format\":1,\"ok\":true,\"error\":\"\",\"system\":{\"gpuShare\":68719476736,"
                    "\"gpuShareUsed\":1610612736,\"sharedGpuMemory\":49905668096,\"sharedGpuMemoryUsed\":85899345,"
                    "\"ramTotal\":67085537280,\"ramFree\":53687091200,\"ramInstalled\":137438953472,"
                    "\"unified\":false%s},"
                    "\"need\":{\"device\":%.0f,\"deviceWeights\":%.0f,\"deviceExperts\":%.0f,\"deviceStaging\":0,"
                    "\"deviceTables\":0,\"deviceEngine\":%.0f,\"deviceVision\":0,\"deviceHeadroom\":268435456,"
                    "\"engineKvPool\":%.0f,\"engineSlots\":%.0f,\"enginePrompt\":%.0f,\"engineDrafter\":%.0f,"
                    "\"engineOther\":%.0f,\"pinned\":%.0f,\"pinnedTables\":%.0f,\"pinnedExperts\":0,"
                    "\"pinnedSnapshots\":%.0f,\"pinnedHostTier\":%.0f,\"pinnedBuffers\":%.0f,\"pinnedStaging\":268435456,"
                    "\"hostNgramCache\":0,\"freeShare\":%.0f},",
                    running, weights + engine, weights, 14.6 * gib, engine, kv, state, prompt, drafter, other,
                    embedding + count * each + hostTier + buffers, embedding, count * each, hostTier, buffers,
                    68719476736.0 - 1610612736.0 - weights - engine);
        std::printf("\"plan\":{\"context\":%d,\"contextAsked\":%d,\"slots\":%d,\"snapshots\":%d,\"snapshotsAuto\":%s,"
                    "\"snapshotBytes\":%.0f,\"kvTokens\":%d,\"kvGib\":%.3f,\"kvPool\":false,\"kvAuto\":false,"
                    "\"kv8\":%s,\"promptChunk\":%d,\"bytesPerToken\":%d,\"hostCacheTokens\":%.0f,\"expertsGpu\":2944,"
                    "\"expertsTotal\":2944,\"why\":\"\"},"
                    "\"advice\":{\"minShareGb\":24,\"maxShareGb\":104,\"installedGib\":128,\"text\":\"\"}}\n",
                    contextTaken({ .ctx = options.ctx, .slots = slots }), options.ctx, slots, count,
                    memory.snapshots >= 0 ? "false" : "true", each, options.ctx * slots, kv / gib,
                    memory.no8Bit ? "false" : "true", memory.promptChunk, bytesPerToken, hostTier / bytesPerToken);
        return 0;
    }
    if (nano() && plan) {
        // As the real one: no memory plan, said in the plan's shape.
        std::printf("{\"format\":1,\"ok\":false,\"error\":\"no memory plan for Mistral 5 Nano: the engine fits "
                    "its context to the free GPU memory at start\"}\n");
        return 1;
    }
    if (nano()) {
        // The checkpoint folder as the real one finds it: the folder, or a
        // folder mistral-5-nano in it, with tekken.json and params.json.
        const auto isCheckpoint = [](const std::wstring& dir) {
#ifdef _WIN32
            return GetFileAttributesW((dir + L"\\tekken.json").c_str()) != INVALID_FILE_ATTRIBUTES
                && GetFileAttributesW((dir + L"\\params.json").c_str()) != INVALID_FILE_ATTRIBUTES;
#else
            struct stat st {};
            return ::stat(narrow(dir + L"/tekken.json").c_str(), &st) == 0
                && ::stat(narrow(dir + L"/params.json").c_str(), &st) == 0;
#endif
        };
#ifdef _WIN32
        const std::wstring sub = options.models + L"\\mistral-5-nano";
#else
        const std::wstring sub = options.models + L"/mistral-5-nano";
#endif
        if (!options.models.empty() && !isCheckpoint(options.models) && isCheckpoint(sub))
            options.models = sub;
        if (options.models.empty() || !isCheckpoint(options.models)) {
            std::fprintf(stderr, "nibbler: no Mistral 5 Nano checkpoint in %s: it needs tekken.json and params.json\n",
                         narrow(options.models).c_str());
            return 1;
        }
        std::printf("nibbler: checkpoint %s\n", narrow(options.models).c_str());
    }
    if (plan) {
        // Its arguments on the error output, for the tests; the answer
        // alone on the standard output, as the real one's.
        std::fprintf(stderr, "fake: arguments: %s\n", arguments.c_str());
        if (const char* log = std::getenv("FAKE_NIBBLER_PLAN_LOG"); log && *log) {
            if (FILE* file = std::fopen(log, "ab")) {
                std::fprintf(file, "%s\n", arguments.c_str());
                std::fclose(file);
            }
        }
        if (const char* answer = std::getenv("FAKE_NIBBLER_PLAN"); answer && *answer) {
            std::printf("%s\n", answer);
            return std::string(answer).find("\"ok\":true") != std::string::npos ? 0 : 1;
        }
        // 30.0 GiB on the GPU and 22.5 GiB pinned at the defaults, in the
        // real one's parts: weights 16, the engine's buffers 4.4 (0.4 more
        // a million tokens of context past 192K, 0.5 more with wide copy
        // rounds, 1.0 with the larger chunks), a cache of 1 GiB a slot
        // unless set (49,344 tokens a GiB, twice with --kv8, 3 % fewer with
        // --qsa-key16) and the vision tower's 1.1 GiB with its picture
        // cache; pinned: tables 20 (on the GPU with --tables-gpu, named
        // there as deviceTables; 19.07 of them on the SSD with --ngram-ssd,
        // 5.96 or 8.34 fewer with --ngram-bits 5 or 4),
        // 32 snapshots of 74.4 MiB (or as many as --snapshots says), buffers
        // and the host tier; the n-gram page cache as hostNgramCache, by
        // servers that have the option.
        const double gib = 1073741824.0;
        const double kv = memory.kvGib > 0 ? memory.kvGib : static_cast<double>(options.slots);
        const double rest = 4.4 + (options.ctx - 196608) / 1048576.0 * 0.4 + (memory.copyWide ? 0.5 : 0.0)
            + (memory.largeChunks ? 1.0 : 0.0);
        const double vision = memory.vision ? 1.1 + memory.imageCacheMib / 1024.0 : 0.0;
        const double weights = 16.0;
        const double notInMemory = memory.ngramSsd         ? 19.07
                                 : memory.ngramBits == 5 ? 5.96
                                 : memory.ngramBits == 4 ? 8.34
                                                         : 0.0;
        const double tables = 20.0 - notInMemory, buffers = 0.175;
        const int snapshotCount = memory.snapshots >= 0 ? memory.snapshots : 32;
        const double snapshots = snapshotCount * 74.4 / 1024.0;
        const double onDevice = memory.tablesGpu ? tables : 0.0;
        const double pinnedTables = memory.tablesGpu ? 0.0 : tables;
        char deviceTables[64] = "";
        if (memory.tablesGpu)
            std::snprintf(deviceTables, sizeof(deviceTables), "\"deviceTables\":%.1f,", tables * gib);
        char ngramCache[64] = "";
        if (newest() >= kAfter048)
            std::snprintf(ngramCache, sizeof(ngramCache), ",\"hostNgramCache\":%.1f",
                          memory.ngramSsd ? memory.ngramCacheMib * 1048576.0 : 0.0);
        const double tokensPerGib = 49344.0 * (memory.kv8 ? 2.0 : 1.0) * (memory.qsaKey16 ? 0.97 : 1.0);
        // The host tier: as set, or the 2 GiB kept conversations are read
        // back through.
        const double hostTier = memory.hostCacheGib > 0 ? memory.hostCacheGib : memory.kvDisk ? 2.0 : 0.0;
        // A "running" stand-in on the plan's --port, as servers from 0.4.6
        // name it: counted as stopped, or (":uncounted", as on Linux) found
        // but not counted.
        char running[256] = "";
        if (const char* on = std::getenv("FAKE_NIBBLER_RUNNING"); on && *on && std::atoi(on) == options.port) {
            const char* pidAt = std::strstr(on, ":pid=");
            const int pid = pidAt ? std::atoi(pidAt + 5) : 4242;
            if (std::strstr(on, ":uncounted"))
                std::snprintf(running, sizeof(running), ",\"runningServer\":{\"pid\":%d,\"port\":%d,"
                              "\"counted\":false}", pid, options.port);
            else
                std::snprintf(running, sizeof(running), ",\"runningServer\":{\"pid\":%d,\"port\":%d,"
                              "\"counted\":true,\"device\":46300000000,\"pinned\":27000000000,"
                              "\"ram\":1200000000}", pid, options.port);
        }
        std::printf("{\"format\":1,\"ok\":true,\"error\":\"\",\"system\":{\"gpuShare\":68719476736,"
                    "\"gpuShareUsed\":1610612736,\"sharedGpuMemory\":49905668096,\"sharedGpuMemoryUsed\":85899345,"
                    "\"ramTotal\":67085537280,\"ramFree\":53687091200,\"ramInstalled\":137438953472%s},"
                    "\"need\":{\"device\":%.1f,\"deviceWeights\":%.1f,%s\"deviceEngine\":%.1f,\"deviceVision\":%.1f,"
                    "\"pinned\":%.1f,\"pinnedTables\":%.1f,\"pinnedSnapshots\":%.1f,\"pinnedHostTier\":%.1f,"
                    "\"pinnedBuffers\":%.1f%s},"
                    "\"plan\":{\"kvGib\":%.2f,\"kvAuto\":%s,\"kvTokens\":%lld,\"snapshots\":%d,"
                    "\"snapshotsAuto\":%s,\"context\":%d,"
                    "\"slots\":%d},\"advice\":{\"minShareGb\":32,\"maxShareGb\":88,\"text\":\"\"}}\n",
                    running, (weights + onDevice + rest + kv + vision) * gib, (weights + onDevice) * gib,
                    deviceTables,
                    (rest + kv) * gib, vision * gib, (pinnedTables + snapshots + buffers + hostTier) * gib,
                    pinnedTables * gib, snapshots * gib, hostTier * gib, buffers * gib, ngramCache, kv,
                    memory.kvGib > 0 ? "false" : "true", static_cast<long long>(kv * tokensPerGib), snapshotCount,
                    memory.snapshots >= 0 ? "false" : "true", options.ctx, options.slots);
        return 0;
    }

    // The real one's line, with the side file as it names one given apart.
    const std::string side = options.w4File.empty() ? std::string()
                                                    : ", side file " + narrow(options.w4File) + " (--w4-file)";
    if (!nano() && !cascade())
        std::printf("nibbler: model files: %s (--models)%s\n", narrow(options.models).c_str(), side.c_str());
    // What it was given, each value in brackets, for the tests.
    std::printf("fake: arguments: %s\n", arguments.c_str());
    if (const char* k8 = std::getenv("NIBBLER_PROMPT_K8"))
        std::printf("fake: NIBBLER_PROMPT_K8=%s\n", k8);
    armCleanStop();

    if (const char* failure = std::getenv("FAKE_NIBBLER_FAIL"); failure && *failure) {
        std::fprintf(stderr, "nibbler: %s\n", failure);
        return 1;
    }

    const Clock::time_point loadBegan = Clock::now();
    long long read = 0;
    if (const int delay = environmentNumber("FAKE_NIBBLER_READ", -1); delay >= 0 && !options.models.empty()) {
#ifdef _WIN32
        // Page-aligned, as reads past the cache want their buffer.
        void* buffer = VirtualAlloc(nullptr, kPiece, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        if (buffer) {
            read = readAll(options.models, static_cast<char*>(buffer),
                           environmentNumber("FAKE_NIBBLER_UNBUFFERED", 0) != 0, delay);
            VirtualFree(buffer, 0, MEM_RELEASE);
        }
#else
        std::vector<char> buffer(kPiece);
        read = readAll(narrow(options.models), buffer.data(), delay);
#endif
    }
    if (const int delay = environmentNumber("FAKE_NIBBLER_DELAY_MS", 0); delay > 0)
        std::this_thread::sleep_for(std::chrono::milliseconds(delay));
    const double loadSeconds = std::chrono::duration<double>(Clock::now() - loadBegan).count();
    std::printf("load %.2f s (%.2f GB/s), fake engine\n", loadSeconds,
                loadSeconds > 0 ? static_cast<double>(read) / 1e9 / loadSeconds : 0.0);

#ifdef _WIN32
    WSADATA data;
    if (WSAStartup(MAKEWORD(2, 2), &data) != 0) {
        std::fprintf(stderr, "nibbler: no sockets\n");
        return 1;
    }
    const SOCKET listener = WSASocketW(AF_INET, SOCK_STREAM, IPPROTO_TCP, nullptr, 0,
                                       WSA_FLAG_OVERLAPPED | WSA_FLAG_NO_HANDLE_INHERIT);
    sockaddr_in address = {};
    address.sin_family = AF_INET;
    address.sin_port = htons(static_cast<u_short>(options.port));
    if (inet_pton(AF_INET, options.host.c_str(), &address.sin_addr) != 1)
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (listener == INVALID_SOCKET
        || bind(listener, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0
        || listen(listener, SOMAXCONN) != 0) {
        std::fprintf(stderr, "nibbler: cannot listen on %s:%d (error %d)\n", options.host.c_str(),
                     options.port, WSAGetLastError());
        return 1;
    }
#else
    const int listener = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    // As the real one on Linux: the port binds at once while the last
    // run's connections linger in TIME_WAIT.
    const int on = 1;
    if (listener >= 0)
        setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
    sockaddr_in address = {};
    address.sin_family = AF_INET;
    address.sin_port = htons(static_cast<uint16_t>(options.port));
    if (inet_pton(AF_INET, options.host.c_str(), &address.sin_addr) != 1)
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (listener < 0 || bind(listener, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0
        || listen(listener, SOMAXCONN) != 0) {
        std::fprintf(stderr, "nibbler: cannot listen on %s:%d (errno %d)\n", options.host.c_str(), options.port,
                     errno);
        return 1;
    }
#endif
    const Clock::time_point listening = Clock::now();
    const long long since = static_cast<long long>(std::time(nullptr));
    std::printf("nibbler: engine, fake on http://%s:%d, context %d\n", options.host.c_str(),
                options.port, options.ctx);

    if (const int after = environmentNumber("FAKE_NIBBLER_EXIT_AFTER_MS", 0); after > 0) {
        std::thread([after] {
            std::this_thread::sleep_for(std::chrono::milliseconds(after));
            std::fprintf(stderr, "nibbler: fake engine failure after %d ms\n", after);
#ifdef _WIN32
            ExitProcess(3);
#else
            std::_Exit(3);
#endif
        }).detach();
    }

#ifdef _WIN32
    while (true) {
        const SOCKET client = accept(listener, nullptr, nullptr);
        if (client == INVALID_SOCKET)
            break;
        serve(client, options, listening, since);
    }
    closesocket(listener);
    WSACleanup();
#else
    while (true) {
        const int client = accept4(listener, nullptr, nullptr, SOCK_CLOEXEC);
        if (client < 0) {
            if (errno == EINTR)
                continue;
            break;
        }
        serve(client, options, listening, since);
    }
    close(listener);
#endif
    return 0;
}

} // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t** argv)
{
    return run(argc, argv);
}
#else
int main(int argc, char** argv)
{
    std::vector<std::wstring> wide;
    for (int i = 0; i < argc; ++i)
        wide.push_back(widen(argv[i]));
    std::vector<wchar_t*> pointers;
    for (std::wstring& argument : wide)
        pointers.push_back(argument.data());
    pointers.push_back(nullptr);
    return run(argc, pointers.data());
}
#endif
