// Which options the installed server takes (its --help), and the command
// line its settings make for it.
#include "ServerCommand.h"

#include "ConsoleProgram.h"
#include "core/utils/Paths.h"
#include "core/utils/StringUtils.h"

#include <algorithm>
#include <charconv>
#include <filesystem>
#include <system_error>

namespace nibbler {

namespace {

bool isSpace(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' || c == '\f';
}

// The option a line of --help names: its first word, where that starts
// with "--" and has a letter after it, and is made of letters, digits and
// dashes; empty otherwise. A line that goes on from the one before can
// start with an option in passing ("--prompt-k8-min) run ...").
std::string flagOf(std::string_view line)
{
    size_t at = 0;
    while (at < line.size() && isSpace(line[at]))
        ++at;
    if (line.substr(at, 2) != "--" || at + 2 >= line.size())
        return {};
    size_t end = at + 2;
    while (end < line.size() && !isSpace(line[end]) && line[end] != '=' && line[end] != ',')
        ++end;
    // "--" alone, before a space, is no option.
    if (end - at < 3)
        return {};
    const std::string_view flag = line.substr(at, end - at);
    const char first = flag[2];
    if (!((first >= 'a' && first <= 'z') || (first >= 'A' && first <= 'Z')))
        return {};
    for (const char c : flag)
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-'))
            return {};
    return std::string(flag);
}

// One argument as the C runtime and CommandLineToArgvW read it back:
// quoted where it has to be, or always, with backslashes doubled only
// before a quote. A path ending in a backslash is the case that matters.
std::string quoted(const std::string& argument, bool always = false)
{
    if (!always && !argument.empty() && argument.find_first_of(" \t\n\v\"") == std::string::npos)
        return argument;
    std::string out = "\"";
    size_t backslashes = 0;
    for (const char c : argument) {
        if (c == '\\') {
            ++backslashes;
            continue;
        }
        if (c == '"')
            out.append(backslashes * 2 + 1, '\\');
        else
            out.append(backslashes, '\\');
        out += c;
        backslashes = 0;
    }
    out.append(backslashes * 2, '\\');
    out += '"';
    return out;
}

bool isFolder(const std::string& path)
{
    std::error_code error;
    return std::filesystem::is_directory(Paths::toFsPath(path), error);
}

// One option and its value, if it has one; `path` is quoted always.
struct Argument {
    std::string option;
    std::string value;
    bool hasValue = false;
    bool path = false;
};

std::vector<Argument> build(const ServerLayout& layout, const ServerSettings& s,
                            const ServerOptions& options, bool forLog)
{
    std::vector<Argument> out;
    const auto add = [&](const char* option, std::string value, bool path = false) {
        if (options.supports(option))
            out.push_back({ option, std::move(value), true, path });
    };
    const auto flag = [&](const char* option) {
        if (options.supports(option))
            out.push_back({ option, {}, false, false });
    };

    // The installer's settings, as the server's start script passes them.
    add("--port", std::to_string(s.port));
    add("--ctx", std::to_string(s.ctx));
    add("--slots", std::to_string(s.slots));
    add("--host", s.listen.empty() ? std::string("127.0.0.1") : s.listen);
    if (!s.apiKey.empty())
        add("--api-key", forLog ? std::string("(hidden)") : s.apiKey);
    if (s.kvGib > 0)
        add("--kv-gib", ServerCommand::numberText(s.kvGib));
    add("--models", Paths::toNative(layout.modelsDir()), true);
    // A missing one is left out (the start says so in the log): the server
    // would otherwise run without its W4 matrices, slower, rather than with
    // the models folder's. None at all with the side file off.
    if (s.w4 && !s.w4File.empty() && Paths::isFile(s.w4File))
        add("--w4-file", Paths::toNative(s.w4File), true);
    // The side file off: said where the server takes it (servers after
    // 0.4.8). An older one is told nothing, and uses the models folder's
    // file where it is there -- which the application then no longer
    // downloads.
    if (!s.w4)
        flag("--no-w4");
    // The checkpoint in a folder of the user's own. A missing one is left
    // out too (the start says so in the log), and the server then reads
    // the models folder's, or says that there is none.
    if (!s.modelDir.empty() && isFolder(s.modelDir))
        add("--model-dir", Paths::toNative(s.modelDir), true);

    // The rest, each only where it is not the server's default.
    if (!s.alias.empty())
        add("--alias", s.alias);
    if (!s.images) {
        flag("--no-vision");
    } else {
        // Without pictures the server has no use for these.
        if (!s.imageFetch)
            flag("--no-image-fetch");
        // Nor for the addresses links may lead to without fetching them.
        else if (s.imageFetchPrivate)
            flag("--image-fetch-private");
        if (s.imageMaxPixels)
            add("--image-max-pixels", std::to_string(*s.imageMaxPixels));
        if (s.imageCacheMib)
            add("--image-cache-mib", std::to_string(*s.imageCacheMib));
    }
    if (s.thinkingLoop)
        add("--thinking-loop", std::to_string(*s.thinkingLoop));
    if (s.answerRoom)
        add("--answer-room", std::to_string(*s.answerRoom));
    if (s.unknownCallsAsText)
        flag("--unknown-calls-as-text");
    for (const std::string& host : s.allowedHosts)
        add("--allowed-host", host);
    for (const std::string& origin : s.trustedOrigins)
        add("--trusted-origin", origin);
    if (s.promptChunk > 0)
        add("--prompt-chunk", std::to_string(s.promptChunk));
    // A server with the newer defaults is told what differs from them; an
    // older one, whose switches are all off by default, what is on.
    const bool newDefaults = options.newDefaults();
    const ServerSettings d = ServerSettings::defaultsFor(newDefaults, s.tablesGpu);
    if (s.kv8 != d.kv8)
        flag(s.kv8 ? "--kv8" : "--no-kv8");
    if (s.promptK8Min)
        add("--prompt-k8-min", std::to_string(*s.promptK8Min));
    if (s.copyWide != d.copyWide)
        add("--copy-wide", s.copyWide ? std::to_string(ServerLimits::kCopyWideRows) : std::string("0"));
    if (s.snapStride != d.snapStride)
        add("--snap-stride", s.snapStride ? std::to_string(ServerLimits::kSnapStride) : std::string("0"));
    if (s.hostCacheGib > 0)
        add("--host-cache-gib", ServerCommand::numberText(s.hostCacheGib));
    if (s.qsaKey16 != d.qsaKey16)
        flag(s.qsaKey16 ? "--qsa-key16" : "--no-qsa-key16");
    if (s.snapshots)
        add("--snapshots", std::to_string(*s.snapshots));
    if (s.tablesGpu)
        flag("--tables-gpu");
    if (s.promptSliceMs > 0)
        add("--prompt-slice-ms", std::to_string(s.promptSliceMs));
    if (s.agentSliceMs > 0)
        add("--agent-slice-ms", std::to_string(s.agentSliceMs));
    // The cache's size means nothing without the table on the SSD; at the
    // server's own size it is not said.
    if (s.ngramSsd) {
        flag("--ngram-ssd");
        if (s.ngramCacheMib && *s.ngramCacheMib != ServerLimits::kNgramCacheMibDefault)
            add("--ngram-cache-mib", std::to_string(*s.ngramCacheMib));
    } else if (s.ngramBits != ServerLimits::kNgramBitsDefault) {
        // The server refuses the two together: the table on the SSD stays
        // as it is in the files.
        add("--ngram-bits", std::to_string(s.ngramBits));
    }
    // Ultra mode where the server takes it (its master of 2026-12-22,
    // after 0.4.11), and after it each of its parts turned off; the parts
    // only with it, which alone they belong to.
    if (s.ultra) {
        flag("--ultra");
        for (size_t i = 0; i < kUltraPartCount; ++i) {
            const UltraPartInfo& part = kUltraParts[i];
            if (s.ultraParts[i])
                continue;
            if (part.offValue)
                add(part.offOption, part.offValue);
            else
                flag(part.offOption);
        }
    }
    // The copy corpus (after Ultra mode, the same day), as the start
    // scripts pass it: only above 0, where the server takes it.
    if (s.copyCorpusMib > 0)
        add("--copy-corpus", std::to_string(s.copyCorpusMib));
    // The cache on demand, and the conversations kept across a restart: the
    // folder only where set, its size only with it, as the start scripts
    // pass them. The server makes the folder, readable by the user alone.
    if (s.kvOnDemand)
        flag("--kv-on-demand");
    if (!s.kvDiskDir.empty()) {
        add("--kv-disk-dir", Paths::toNative(s.kvDiskDir), true);
        if (s.kvDiskGib > 0 && options.supports("--kv-disk-dir"))
            add("--kv-disk-gib", ServerCommand::numberText(s.kvDiskGib));
    }
    return out;
}

} // namespace

// ---------------------------------------------------------------------
// ServerOptions
// ---------------------------------------------------------------------

const std::vector<std::string>& ServerOptions::baseFlags()
{
    static const std::vector<std::string> flags = { "--api-key", "--ctx",   "--host",    "--kv-gib",
                                                    "--models",  "--port", "--slots", "--w4-file" };
    return flags;
}

bool ServerOptions::supports(std::string_view flag) const
{
    const std::vector<std::string>& list = known ? flags : baseFlags();
    return std::binary_search(list.begin(), list.end(), flag);
}

bool ServerOptions::newDefaults() const
{
    return known && supports("--no-kv8");
}

ServerOptions ServerOptions::parseHelp(std::string_view help)
{
    ServerOptions options;
    // Without the Mistral server's sentence on the Qwen options it accepts
    // and ignores: a line of it may start with one ("--copy-wide, ...").
    std::string kept(help);
    if (const size_t from = kept.find("The Qwen engine's options ("); from != std::string::npos) {
        constexpr std::string_view kEnd = "change nothing";
        const size_t to = kept.find(kEnd, from);
        kept.erase(from, to == std::string::npos ? std::string::npos : to + kEnd.size() - from);
    }
    const std::string_view text = kept;
    // Every "--no-..." in passing, where it starts a word.
    for (size_t at = text.find("--no-"); at != std::string_view::npos; at = text.find("--no-", at + 1)) {
        if (at > 0 && !isSpace(text[at - 1]) && text[at - 1] != '(' && text[at - 1] != ';'
            && text[at - 1] != ',')
            continue;
        size_t end = at;
        while (end < text.size() && !isSpace(text[end]) && text[end] != ')' && text[end] != ','
               && text[end] != ';' && text[end] != '.')
            ++end;
        std::string flag = flagOf(text.substr(at, end - at));
        if (!flag.empty())
            options.flags.push_back(std::move(flag));
    }
    size_t start = 0;
    while (start <= text.size()) {
        size_t end = text.find('\n', start);
        if (end == std::string_view::npos)
            end = text.size();
        std::string flag = flagOf(text.substr(start, end - start));
        if (!flag.empty())
            options.flags.push_back(std::move(flag));
        start = end + 1;
    }
    std::sort(options.flags.begin(), options.flags.end());
    options.flags.erase(std::unique(options.flags.begin(), options.flags.end()), options.flags.end());
    options.known = !options.flags.empty();
    return options;
}

ServerOptions ServerOptions::probe(const std::string& exe, std::string* error, int timeoutMs)
{
    ConsoleProgram::Options run;
    run.timeoutMs = timeoutMs;
    // Some builds print their usage on the error output.
    run.captureErrors = true;
    run.maxOutputBytes = 256 * 1024;
    const ConsoleProgram::Result result = ConsoleProgram::run(exe, { "--help" }, run);
    if (!result.started || result.timedOut) {
        if (error)
            *error = result.error.empty() ? std::string(kServerExeName) + " --help did not run" : result.error;
        return {};
    }
    // The usage is what matters, whatever the exit code: a server that
    // does not know --help prints it all the same, and ends with 2.
    ServerOptions options = parseHelp(result.output);
    if (!options.known && error)
        *error = std::string(kServerExeName) + " --help listed no options";
    return options;
}

std::string ServerOptions::toText() const
{
    std::string out;
    for (const std::string& flag : flags)
        out += (out.empty() ? "" : " ") + flag;
    return known ? out : std::string();
}

ServerOptions ServerOptions::fromText(std::string_view text)
{
    std::string lines(text);
    std::replace(lines.begin(), lines.end(), ' ', '\n');
    return parseHelp(lines);
}

// ---------------------------------------------------------------------
// ServerCommand
// ---------------------------------------------------------------------

namespace ServerCommand {

std::vector<std::string> arguments(const ServerLayout& layout, const ServerSettings& settings,
                                   const ServerOptions& options, bool forLog)
{
    std::vector<std::string> out;
    for (Argument& argument : build(layout, settings, options, forLog)) {
        out.push_back(std::move(argument.option));
        if (argument.hasValue)
            out.push_back(std::move(argument.value));
    }
    return out;
}

std::string commandLine(const ServerLayout& layout, const ServerSettings& settings,
                        const ServerOptions& options, bool forLog)
{
    std::string line = quoted(Paths::toNative(layout.exe()), true);
    for (const Argument& argument : build(layout, settings, options, forLog)) {
        line += ' ';
        line += argument.option;
        if (!argument.hasValue)
            continue;
        line += ' ';
        line += quoted(argument.value, argument.path);
    }
    return line;
}

std::vector<std::string> leftOut(const ServerSettings& settings, const ServerOptions& options)
{
    // Everything the settings ask for, as an application that may pass
    // anything would pass it, against what this server takes.
    ServerOptions everything;
    everything.known = true;
    // Of the server's generation: the newer defaults' off switches.
    if (options.newDefaults())
        for (const char* flag : { "--no-kv8", "--no-qsa-key16" })
            everything.flags.push_back(flag);
    for (const char* flag :
         { "--alias", "--allowed-host", "--answer-room", "--api-key", "--copy-wide", "--ctx", "--host",
           "--host-cache-gib", "--image-cache-mib", "--image-max-pixels", "--kv-gib", "--kv8", "--model-dir",
           "--models", "--ngram-bits", "--ngram-cache-mib", "--ngram-ssd", "--no-image-fetch", "--no-vision",
           "--no-w4", "--port",
           "--prompt-chunk", "--prompt-k8-min", "--prompt-slice-ms", "--qsa-key16", "--slots", "--snap-stride",
           "--snapshots", "--tables-gpu", "--thinking-loop", "--trusted-origin", "--w4-file", "--ultra",
           "--copy-corpus", "--image-fetch-private", "--unknown-calls-as-text", "--agent-slice-ms",
           "--kv-on-demand", "--kv-disk-dir", "--kv-disk-gib" })
        everything.flags.push_back(flag);
    for (const UltraPartInfo& part : kUltraParts)
        everything.flags.push_back(part.offOption);
    std::sort(everything.flags.begin(), everything.flags.end());

    std::vector<std::string> out;
    for (const Argument& argument : build(ServerLayout(), settings, everything, true)) {
        if (argument.option == "--models" || options.supports(argument.option))
            continue;
        if (std::find(out.begin(), out.end(), argument.option) == out.end())
            out.push_back(argument.option);
    }
    return out;
}

std::string promptK8Value(const ServerSettings& settings)
{
    if (settings.promptK8 == "on")
        return "1";
    if (settings.promptK8 == "off")
        return "0";
    return {};
}

std::string numberText(double value)
{
    char buffer[32];
    const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value);
    return std::string(buffer, result.ptr);
}

} // namespace ServerCommand
} // namespace nibbler
