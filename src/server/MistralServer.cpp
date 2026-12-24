#include "MistralServer.h"

#include "ConsoleProgram.h"
#include "ModelInstaller.h"
#include "ServerLayout.h"
#include "core/utils/Paths.h"
#include "core/utils/StringUtils.h"
#include "net/GitHubRelease.h"
#include "net/HttpClient.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <set>
#include <system_error>

namespace nibbler {

using Json = nlohmann::json;
using OrderedJson = nlohmann::ordered_json;

// ---------------------------------------------------------------------
// ServerKinds
// ---------------------------------------------------------------------

const char* ServerKinds::key(ServerKind kind)
{
    return kind == ServerKind::Mistral ? "mistral" : "qwen";
}

ServerKind ServerKinds::fromKey(std::string_view key)
{
    return toLower(std::string(key)) == "mistral" ? ServerKind::Mistral : ServerKind::Qwen;
}

const char* ServerKinds::modelName(ServerKind kind)
{
    return kind == ServerKind::Mistral ? "Mistral 5 Nano" : "Qwen4-35B-A3B";
}

// ---------------------------------------------------------------------
// MistralSettings
// ---------------------------------------------------------------------

namespace {

// Each setting once, for the file both ways: its key, how to write it where
// it is not the default, and how to read it.
struct Reader {
    const Json& object;
    std::string* warning;

    void warn(const char* key)
    {
        if (warning)
            *warning += (warning->empty() ? "" : ", ") + std::string(key);
    }
    // Missing or null: as it is.
    const Json* find(const char* key)
    {
        const auto it = object.find(key);
        if (it == object.end() || it->is_null())
            return nullptr;
        return &*it;
    }
    void read(const char* key, int& value)
    {
        if (const Json* j = find(key)) {
            if (j->is_number_integer())
                value = j->get<int>();
            else
                warn(key);
        }
    }
    void read(const char* key, std::optional<int>& value)
    {
        if (const Json* j = find(key)) {
            if (j->is_number_integer())
                value = j->get<int>();
            else if (j->is_string() && j->get<std::string>() == "auto")
                value.reset();
            else
                warn(key);
        }
    }
    void read(const char* key, bool& value)
    {
        if (const Json* j = find(key)) {
            if (j->is_boolean())
                value = j->get<bool>();
            else
                warn(key);
        }
    }
    void read(const char* key, std::string& value)
    {
        if (const Json* j = find(key)) {
            if (j->is_string())
                value = j->get<std::string>();
            else
                warn(key);
        }
    }
    void read(const char* key, std::vector<std::string>& value)
    {
        if (const Json* j = find(key)) {
            if (!j->is_array()) {
                warn(key);
                return;
            }
            std::vector<std::string> list;
            for (const Json& item : *j) {
                if (!item.is_string()) {
                    warn(key);
                    return;
                }
                list.push_back(item.get<std::string>());
            }
            value = std::move(list);
        }
    }
};

template <typename T>
void put(OrderedJson& out, const char* key, const T& value, const T& defaultValue)
{
    if (value != defaultValue)
        out[key] = value;
}

void put(OrderedJson& out, const char* key, const std::optional<int>& value, const std::optional<int>& defaultValue)
{
    if (value == defaultValue)
        return;
    // Unset against a set default: said as the server's own choice.
    if (value)
        out[key] = *value;
    else
        out[key] = "auto";
}

} // namespace

std::string MistralSettings::toJson() const
{
    const MistralSettings d;
    OrderedJson out = OrderedJson::object();
    put(out, "port", port, d.port);
    put(out, "ctx", ctx, d.ctx);
    put(out, "slots", slots, d.slots);
    put(out, "listen", listen, d.listen);
    put(out, "apiKey", apiKey, d.apiKey);
    put(out, "trunk8", trunk8, d.trunk8);
    put(out, "head8", head8, d.head8);
    put(out, "headScreen", headScreen, d.headScreen);
    put(out, "trunk4", trunk4, d.trunk4);
    put(out, "trunk4Groups", trunk4Groups, d.trunk4Groups);
    put(out, "trunk4File", trunk4File, d.trunk4File);
    put(out, "promptT4x2", promptT4x2, d.promptT4x2);
    put(out, "promptA8", promptA8, d.promptA8);
    put(out, "promptMoe4", promptMoe4, d.promptMoe4);
    put(out, "kv8", kv8, d.kv8);
    put(out, "moeSparse", moeSparse, d.moeSparse);
    put(out, "mtp", mtp, d.mtp);
    put(out, "mtpHot", mtpHot, d.mtpHot);
    put(out, "mtpAuto", mtpAuto, d.mtpAuto);
    put(out, "copy", copy, d.copy);
    put(out, "copyWide", copyWide, d.copyWide);
    put(out, "copyCorpusMib", copyCorpusMib, d.copyCorpusMib);
    put(out, "expertS2", expertS2, d.expertS2);
    put(out, "expertsHostGib", expertsHostGib, d.expertsHostGib);
    put(out, "kvPool", kvPool, d.kvPool);
    put(out, "ctxStrict", ctxStrict, d.ctxStrict);
    put(out, "trunk4Skip", trunk4Skip, d.trunk4Skip);
    put(out, "cache", cache, d.cache);
    put(out, "snapshots", snapshots, d.snapshots);
    put(out, "snapStride", snapStride, d.snapStride);
    put(out, "promptChunk", promptChunk, d.promptChunk);
    put(out, "promptBudget", promptBudget, d.promptBudget);
    put(out, "alias", alias, d.alias);
    put(out, "thinkingLoop", thinkingLoop, d.thinkingLoop);
    put(out, "answerRoom", answerRoom, d.answerRoom);
    put(out, "allowedHosts", allowedHosts, d.allowedHosts);
    put(out, "trustedOrigins", trustedOrigins, d.trustedOrigins);
    put(out, "buildInfo", buildInfo, d.buildInfo);
    put(out, "unknownCallsAsText", unknownCallsAsText, d.unknownCallsAsText);
    put(out, "vision", vision, d.vision);
    put(out, "imageFetch", imageFetch, d.imageFetch);
    put(out, "imageFetchPrivate", imageFetchPrivate, d.imageFetchPrivate);
    put(out, "imageSize", imageSize, d.imageSize);
    put(out, "imageCacheMib", imageCacheMib, d.imageCacheMib);
    return out.dump();
}

MistralSettings MistralSettings::fromJson(std::string_view text, std::string* warning)
{
    MistralSettings s;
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
    Reader r { object, &wrong };
    r.read("port", s.port);
    r.read("ctx", s.ctx);
    r.read("slots", s.slots);
    r.read("listen", s.listen);
    r.read("apiKey", s.apiKey);
    r.read("trunk8", s.trunk8);
    r.read("head8", s.head8);
    r.read("headScreen", s.headScreen);
    r.read("trunk4", s.trunk4);
    r.read("trunk4Groups", s.trunk4Groups);
    r.read("trunk4File", s.trunk4File);
    r.read("promptT4x2", s.promptT4x2);
    r.read("promptA8", s.promptA8);
    r.read("promptMoe4", s.promptMoe4);
    r.read("kv8", s.kv8);
    r.read("moeSparse", s.moeSparse);
    r.read("mtp", s.mtp);
    r.read("mtpHot", s.mtpHot);
    r.read("mtpAuto", s.mtpAuto);
    r.read("copy", s.copy);
    r.read("copyWide", s.copyWide);
    r.read("copyCorpusMib", s.copyCorpusMib);
    r.read("expertS2", s.expertS2);
    r.read("expertsHostGib", s.expertsHostGib);
    r.read("kvPool", s.kvPool);
    r.read("ctxStrict", s.ctxStrict);
    r.read("trunk4Skip", s.trunk4Skip);
    r.read("cache", s.cache);
    r.read("snapshots", s.snapshots);
    r.read("snapStride", s.snapStride);
    r.read("promptChunk", s.promptChunk);
    r.read("promptBudget", s.promptBudget);
    r.read("alias", s.alias);
    r.read("thinkingLoop", s.thinkingLoop);
    r.read("answerRoom", s.answerRoom);
    r.read("allowedHosts", s.allowedHosts);
    r.read("trustedOrigins", s.trustedOrigins);
    r.read("buildInfo", s.buildInfo);
    r.read("unknownCallsAsText", s.unknownCallsAsText);
    r.read("vision", s.vision);
    r.read("imageFetch", s.imageFetch);
    r.read("imageFetchPrivate", s.imageFetchPrivate);
    r.read("imageSize", s.imageSize);
    r.read("imageCacheMib", s.imageCacheMib);
    if (warning && !wrong.empty())
        *warning = "not as the setting takes it, the default used: " + wrong;
    return s;
}

// ---------------------------------------------------------------------
// The checks
// ---------------------------------------------------------------------

namespace {

std::string range(int lo, int hi)
{
    return format("%d to %d", lo, hi);
}

// "gdp,dsa": each a group the server knows, once.
bool validGroups(const std::string& text)
{
    if (trimmed(text).empty() || toLower(trimmed(text)) == "all")
        return true;
    std::set<std::string> seen;
    for (const std::string& part : split(text, ',')) {
        const std::string group = toLower(trimmed(part));
        const bool known = std::any_of(std::begin(MistralLimits::kTrunk4Groups), std::end(MistralLimits::kTrunk4Groups),
                                       [&group](const char* name) { return group == name; });
        if (!known || !seen.insert(group).second)
            return false;
    }
    return true;
}

// "0-2,12,38-39": block numbers and ranges, as the server's parse_blocks
// takes them; empty for none.
bool validBlocks(const std::string& text)
{
    const std::string list = trimmed(text);
    if (list.empty() || list == "none")
        return true;
    for (const std::string& part : split(list, ',')) {
        const size_t dash = part.find('-');
        const auto number = [](const std::string& digits, int* out) {
            if (digits.empty() || digits.size() > 2
                || !std::all_of(digits.begin(), digits.end(), [](char c) { return c >= '0' && c <= '9'; }))
                return false;
            *out = 0;
            for (const char c : digits)
                *out = *out * 10 + (c - '0');
            return true;
        };
        int first = 0;
        int last = 0;
        if (!number(part.substr(0, dash), &first))
            return false;
        last = first;
        if (dash != std::string::npos && !number(part.substr(dash + 1), &last))
            return false;
        if (last < first || last >= MistralLimits::kBlocks)
            return false;
    }
    return true;
}

} // namespace

std::vector<MistralProblem> mistralProblems(const MistralSettings& s, int qwenPort)
{
    using namespace MistralLimits;
    std::vector<MistralProblem> out;
    const auto add = [&out](const char* field, std::string message) { out.push_back({ field, std::move(message) }); };
    if (s.port < 1 || s.port > 65535)
        add("port", "A port is a number from 1 to 65535.");
    else if (qwenPort > 0 && s.port == qwenPort)
        add("port", format("Port %d is the Qwen server's. Each server needs a port of its own.", s.port));
    if (s.ctx < kCtxMin || s.ctx > kCtxMax)
        add("ctx", "The context takes " + range(kCtxMin, kCtxMax) + " tokens.");
    if (s.slots < kSlotsMin || s.slots > kSlotsMax)
        add("slots", "Requests at once: " + range(kSlotsMin, kSlotsMax) + ".");
    if (trimmed(s.listen).empty())
        add("listen", "The server needs an address to listen on.");
    if (s.trunk4 && !validGroups(s.trunk4Groups))
        add("trunk4Groups", "The groups are gdp, dsa, dense, shared, latent and mtp, joined by commas.");
    if (s.trunk4) {
        if (const std::string why = MistralCheck::trunk4FileProblem(s.trunk4File); !why.empty())
            add("trunk4File", why);
        if (!validBlocks(s.trunk4Skip))
            add("trunk4Skip", "Block numbers 0 to 39 and ranges (0-2), joined by commas.");
    }
    if (s.promptA8 < 0 || s.promptA8 > 2)
        add("promptA8", "The 8-bit prompt rows are off (0), a scale per row (1) or a scale per 32 values (2).");
    if (s.mtp < 0 || s.mtp > kMtpMax)
        add("mtp", "MTP drafts: " + range(0, kMtpMax) + " a round.");
    if (s.mtpHot < 0 || s.mtpHot > kMtpHotMax)
        add("mtpHot", "Frequent ids: " + range(0, kMtpHotMax) + " (0: the whole head).");
    if (s.copy != 0 && (s.copy < kCopyMin || s.copy > kCopyMax))
        add("copy", "Copy drafts: 0 (off) or " + range(kCopyMin, kCopyMax) + " a round.");
    if (s.copyCorpusMib < 0 || s.copyCorpusMib > kCopyCorpusMibMax)
        add("copyCorpusMib", "Drafts from earlier requests take " + range(0, kCopyCorpusMibMax) + " MiB (0: off).");
    if (s.expertsHostGib < 0 || s.expertsHostGib > kExpertsHostGibMax)
        add("expertsHostGib", "Experts in RAM take " + range(0, kExpertsHostGibMax) + " GiB (0: off).");
    if (s.snapshots && (*s.snapshots < 0 || *s.snapshots > kSnapshotsMax))
        add("snapshots", "Snapshots per request: " + range(0, kSnapshotsMax) + ".");
    if (s.snapStride < 0 || s.snapStride > kSnapStrideMax)
        add("snapStride", "The snapshot stride takes " + range(0, kSnapStrideMax) + " tokens (0: off).");
    if (s.promptChunk < 0 || s.promptChunk > kPromptRowsMax)
        add("promptChunk", "Prompt rows per pass: " + range(0, kPromptRowsMax) + " (0: the engine's).");
    if (s.promptBudget < 0 || s.promptBudget > kPromptRowsMax)
        add("promptBudget", "Prompt rows per round: " + range(0, kPromptRowsMax) + " (0: a whole chunk).");
    if (s.thinkingLoop && (*s.thinkingLoop < 0 || *s.thinkingLoop > kThinkingLoopMax))
        add("thinkingLoop", "The thinking loop takes " + range(0, kThinkingLoopMax) + " tokens (0: never).");
    if (s.answerRoom && (*s.answerRoom < kAnswerRoomMin || *s.answerRoom > kAnswerRoomMax))
        add("answerRoom", "The answer room takes " + range(kAnswerRoomMin, kAnswerRoomMax) + " tokens.");
    if (s.imageSize && (*s.imageSize < kImageSizeMin || *s.imageSize > kImageSizeMax))
        add("imageSize", "The longer side takes " + range(kImageSizeMin, kImageSizeMax) + " pixels.");
    if (s.imageCacheMib && (*s.imageCacheMib < kImageCacheMibMin || *s.imageCacheMib > kImageCacheMibMax))
        add("imageCacheMib", "The picture cache takes " + range(kImageCacheMibMin, kImageCacheMibMax) + " MiB.");
    return out;
}

// ---------------------------------------------------------------------
// MistralCommand
// ---------------------------------------------------------------------

namespace {

// Each option the settings set, with its values, in the start script's
// order; the four every start has first.
std::vector<std::pair<std::string, std::vector<std::string>>> optionsOf(const MistralSettings& s,
                                                                        const std::string& modelFolder,
                                                                        bool forLog)
{
    std::vector<std::pair<std::string, std::vector<std::string>>> out;
    const auto add = [&out](const char* flag, std::vector<std::string> values = {}) {
        out.emplace_back(flag, std::move(values));
    };
    add("--port", { std::to_string(s.port) });
    add("--slots", { std::to_string(s.slots) });
    add("--host", { s.listen });
    add("--models", { Paths::toNative(modelFolder) });
    if (s.ctx > 0)
        add("--ctx", { std::to_string(s.ctx) });
    if (!s.apiKey.empty())
        add("--api-key", { forLog ? std::string("(hidden)") : s.apiKey });
    if (s.trunk8)
        add("--trunk8");
    if (s.head8)
        add("--head8");
    if (s.head8 && s.headScreen)
        add("--head-screen");
    if (s.trunk4) {
        const std::string groups = trimmed(s.trunk4Groups);
        if (groups.empty() || toLower(groups) == "all")
            add("--trunk4");
        else
            add("--trunk4", { groups });
        if (!s.trunk4File.empty())
            add("--trunk4-file", { Paths::toNative(s.trunk4File) });
        if (const std::string skip = trimmed(s.trunk4Skip); !skip.empty())
            add("--trunk4-skip", { skip });
    }
    if (s.mtp > 0)
        add("--mtp", { std::to_string(s.mtp) });
    if (s.mtp > 0 && s.mtpHot > 0)
        add("--mtp-hot", { std::to_string(s.mtpHot) });
    if (s.mtp > 0 && s.mtpAuto)
        add("--mtp-auto");
    if (s.copy > 0)
        add("--copy", { std::to_string(s.copy) });
    if (s.copyWide && s.copy >= MistralLimits::kCopyWideMinCopy)
        add("--copy-wide", { std::to_string(MistralLimits::kCopyWideRows) });
    if (s.copy > 0 && s.copyCorpusMib > 0)
        add("--copy-corpus", { std::to_string(s.copyCorpusMib) });
    if (s.ctxStrict)
        add("--ctx-strict");
    if (s.cache && s.snapStride > 0)
        add("--snap-stride", { std::to_string(s.snapStride) });
    if (s.cache && s.snapshots)
        add("--snapshots", { std::to_string(*s.snapshots) });
    if (s.promptChunk > 0)
        add("--prompt-chunk", { std::to_string(s.promptChunk) });
    if (s.promptBudget > 0)
        add("--prompt-budget", { std::to_string(s.promptBudget) });
    if (s.trunk8 && s.promptA8 > 0)
        add("--prompt-a8", { std::to_string(s.promptA8) });
    if (s.promptMoe4)
        add("--prompt-moe4");
    if (s.trunk4 && s.promptT4x2)
        add("--prompt-t4x2");
    if (s.kv8)
        add("--kv8");
    if (s.kvPool)
        add("--kv-pool");
    if (s.moeSparse)
        add("--moe-sparse");
    if (s.moeSparse && !s.expertS2)
        add("--no-expert-s2");
    if (s.moeSparse && s.expertsHostGib > 0)
        add("--experts-host-gib", { std::to_string(s.expertsHostGib) });
    if (!s.cache)
        add("--no-cache");
    if (!s.alias.empty())
        add("--alias", { s.alias });
    if (s.thinkingLoop)
        add("--thinking-loop", { std::to_string(*s.thinkingLoop) });
    if (s.answerRoom)
        add("--answer-room", { std::to_string(*s.answerRoom) });
    for (const std::string& host : s.allowedHosts)
        add("--allowed-host", { host });
    for (const std::string& origin : s.trustedOrigins)
        add("--trusted-origin", { origin });
    if (!s.buildInfo.empty())
        add("--build-info", { s.buildInfo });
    if (s.unknownCallsAsText)
        add("--unknown-calls-as-text");
    if (!s.vision) {
        add("--no-vision");
    } else {
        // Without pictures the server has no use for these.
        if (!s.imageFetch)
            add("--no-image-fetch");
        else if (s.imageFetchPrivate)
            add("--image-fetch-private");
        if (s.imageSize)
            add("--image-size", { std::to_string(*s.imageSize) });
        if (s.imageCacheMib)
            add("--image-cache-mib", { std::to_string(*s.imageCacheMib) });
    }
    return out;
}

// The server's own four: every build of it has them.
bool alwaysTaken(const std::string& flag)
{
    return flag == "--port" || flag == "--slots" || flag == "--host" || flag == "--models";
}

bool taken(const ServerOptions& options, const std::string& flag)
{
    if (!options.known || alwaysTaken(flag))
        return true;
    return std::binary_search(options.flags.begin(), options.flags.end(), flag);
}

} // namespace

std::vector<std::string> MistralCommand::arguments(const MistralSettings& settings, const std::string& modelFolder,
                                                   const ServerOptions& options, bool forLog)
{
    std::vector<std::string> out;
    for (const auto& [flag, values] : optionsOf(settings, modelFolder, forLog)) {
        if (!taken(options, flag))
            continue;
        out.push_back(flag);
        out.insert(out.end(), values.begin(), values.end());
    }
    return out;
}

std::string MistralCommand::commandLine(const std::string& exe, const MistralSettings& settings,
                                        const std::string& modelFolder, const ServerOptions& options, bool forLog)
{
    std::string line = ConsoleProgram::quoteArgument(Paths::toNative(exe));
    for (const std::string& argument : arguments(settings, modelFolder, options, forLog))
        line += " " + ConsoleProgram::quoteArgument(argument);
    return line;
}

std::vector<std::string> MistralCommand::leftOut(const MistralSettings& settings, const ServerOptions& options)
{
    std::vector<std::string> out;
    for (const auto& option : optionsOf(settings, std::string(), true))
        if (!taken(options, option.first) && std::find(out.begin(), out.end(), option.first) == out.end())
            out.push_back(option.first);
    return out;
}

// ---------------------------------------------------------------------
// MistralCheck
// ---------------------------------------------------------------------

namespace {

// What every build of the Mistral 5 Nano server says in its usage, and
// what only a build without the engine carries.
constexpr std::string_view kMistralUsage = "the Nibbler server for Mistral 5 Nano";
constexpr std::string_view kFakeOnlyMark = "built without src/nano; start with --fake";
// The checkpoint's folders the server looks for in a folder given.
constexpr const char* kCheckpointNames[] = { "mistral-5-nano", "Mistral-5-Nano-95B-A7B-Preview" };

bool isDir(const std::string& path)
{
    std::error_code error;
    return !path.empty() && std::filesystem::is_directory(Paths::toFsPath(path), error);
}

bool isCheckpoint(const std::string& folder)
{
    return Paths::isFile(folder + "/tekken.json") && Paths::isFile(folder + "/params.json");
}

// Whether the file holds `mark`, read in pieces with an overlap.
bool fileHolds(const std::string& path, std::string_view mark)
{
    std::FILE* file = Paths::openFile(path, "rb");
    if (!file)
        return false;
    constexpr size_t kPiece = 4u << 20;
    std::string buffer;
    std::string piece(kPiece, '\0');
    bool found = false;
    while (!found) {
        const size_t n = std::fread(piece.data(), 1, piece.size(), file);
        if (n == 0)
            break;
        buffer.append(piece.data(), n);
        found = buffer.find(mark) != std::string::npos;
        if (buffer.size() > mark.size())
            buffer.erase(0, buffer.size() - mark.size());
    }
    std::fclose(file);
    return found;
}

} // namespace

std::string MistralCheck::findExe(const std::string& folder)
{
    if (folder.empty())
        return {};
    const std::string root = ModelFolder::normalized(folder);
    for (const std::string& candidate : { root + "/" + kServerExeName, root + "/bin/" + kServerExeName })
        if (Paths::isFile(candidate))
            return candidate;
    return {};
}

MistralCheck::ServerProbe MistralCheck::readHelp(std::string_view helpText)
{
    ServerProbe probe;
    probe.options = ServerOptions::parseHelp(helpText);
    probe.ran = probe.options.known;
    probe.mistral = helpText.find(kMistralUsage) != std::string_view::npos;
    // "nibbler 0.4.8 - the Nibbler server for Mistral 5 Nano"
    const size_t at = helpText.find("nibbler ");
    if (at != std::string_view::npos) {
        const size_t begin = at + 8;
        size_t end = begin;
        while (end < helpText.size() && (std::isdigit(static_cast<unsigned char>(helpText[end])) || helpText[end] == '.'))
            ++end;
        if (end > begin)
            probe.version = std::string(helpText.substr(begin, end - begin));
    }
    if (!probe.ran)
        probe.problem = std::string("The program's --help listed no options: it is not a Nibbler server.");
    else if (!probe.mistral)
        probe.problem = "This is not the Mistral 5 Nano server: its --help does not name Mistral 5 Nano. "
                        "The Qwen server is installed by the setup's Qwen path.";
    return probe;
}

MistralCheck::ServerProbe MistralCheck::probe(const std::string& exe, int timeoutMs)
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
    probe = readHelp(result.output);
    if (probe.ran && probe.mistral && fileHolds(exe, kFakeOnlyMark)) {
        probe.fakeOnly = true;
        probe.problem = "This build of the server has no Mistral 5 Nano engine: it cannot load the model. "
                        "Use a build with the engine.";
    }
    return probe;
}

MistralCheck::ModelCheck MistralCheck::checkModel(const std::string& picked)
{
    ModelCheck check;
    if (picked.empty() || !isDir(picked)) {
        check.problem = "The model folder is not there.";
        return check;
    }
    const std::string root = ModelFolder::normalized(picked);
    std::string folder;
    if (isCheckpoint(root))
        folder = root;
    for (const char* name : kCheckpointNames)
        if (folder.empty() && isCheckpoint(root + "/" + name))
            folder = root + "/" + name;
    if (folder.empty()) {
        const bool tekken = Paths::isFile(root + "/tekken.json");
        check.problem = tekken ? "This folder has tekken.json but no params.json: it is not the whole checkpoint."
                               : "This is not the Mistral 5 Nano checkpoint: it needs params.json and tekken.json, "
                                 "here or in a folder mistral-5-nano in it.";
        return check;
    }
    check.folder = folder;
    std::string params;
    if (!Paths::readFile(folder + "/params.json", &params) || !Json::parse(params, nullptr, false).is_object()) {
        check.problem = "params.json in this folder is not the checkpoint's: it is not a JSON object.";
        return check;
    }

    // The shards, and what an index says should be there.
    std::set<std::string> present;
    std::vector<std::string> indexes;
    std::error_code error;
    for (const auto& entry : std::filesystem::directory_iterator(Paths::toFsPath(folder), error)) {
        std::error_code e;
        if (!entry.is_regular_file(e))
            continue;
        const std::string name = Paths::fromFsPath(entry.path().filename());
        const std::string lower = toLower(name);
        if (lower.ends_with(".safetensors")) {
            present.insert(name);
            ++check.shards;
            check.bytes += static_cast<int64_t>(entry.file_size(e));
        } else if (lower.ends_with(".safetensors.index.json")) {
            indexes.push_back(name);
        }
    }
    if (check.shards == 0) {
        check.problem = "The checkpoint's weights are missing: there is no .safetensors file in " + Paths::toNative(folder)
                      + ".";
        return check;
    }
    for (const std::string& index : indexes) {
        std::string text;
        Paths::readFile(folder + "/" + index, &text);
        const Json doc = Json::parse(text, nullptr, false);
        const auto map = doc.is_object() ? doc.find("weight_map") : doc.end();
        if (!doc.is_object() || map == doc.end() || !map->is_object())
            continue;
        std::set<std::string> wanted;
        for (const auto& item : map->items())
            if (item.value().is_string())
                wanted.insert(item.value().get<std::string>());
        for (const std::string& shard : wanted) {
            if (!present.count(shard)) {
                check.problem = "A shard of the checkpoint is missing: " + shard + " (" + index + " names it).";
                return check;
            }
        }
    }
    check.ok = true;
    return check;
}

std::string MistralCheck::trunk4FileProblem(const std::string& path)
{
    if (path.empty())
        return {};
    if (!Paths::isFile(path))
        return "The side file is not there.";
    if (!toLower(path).ends_with(".safetensors"))
        return "The side file is a .safetensors file.";
    return {};
}

// ---------------------------------------------------------------------
// MistralRelease
// ---------------------------------------------------------------------

std::string MistralRelease::packageName(const std::string& version)
{
#ifdef _WIN32
    return std::string(kAssetPrefix) + "-" + version + "-win-arm64.zip";
#else
    return std::string(kAssetPrefix) + "-" + version + "-linux-arm64.tar.gz";
#endif
}

namespace {

MistralRelease::Lookup noRelease(std::string why)
{
    MistralRelease::Lookup lookup;
    lookup.none = true;
    lookup.error = std::move(why);
    return lookup;
}

// The package of a release, its SHA-256 from the digest or `sums`.
MistralRelease::Lookup lookupOf(const GitHubRelease::Release& release, const std::string& sums)
{
    const std::string wanted = MistralRelease::packageName(release.version);
    const GitHubRelease::Asset* zip = GitHubRelease::findAsset(release, wanted);
    if (!zip || zip->url.empty())
        return noRelease(format("Release %s has no %s.", release.tag.c_str(), wanted.c_str()));
    ServerReleaseInfo info;
    info.tag = release.tag;
    info.version = release.version;
    info.name = release.name.empty() ? "Nibbler for Mistral 5 Nano " + release.version : release.name;
    info.pageUrl = release.pageUrl;
    info.zipName = zip->name;
    info.zipUrl = zip->url;
    info.zipSize = zip->size;
    info.zipSha256 = zip->sha256.empty() ? GitHubRelease::sha256FromSums(sums, zip->name) : zip->sha256;
    info.programOnly = true;
    // Nothing is installed that the release does not name a SHA-256 for.
    if (info.zipSha256.empty())
        return noRelease(format("Release %s gives no SHA-256 for %s.", release.tag.c_str(), wanted.c_str()));
    MistralRelease::Lookup lookup;
    lookup.release = std::move(info);
    return lookup;
}

} // namespace

MistralRelease::Lookup MistralRelease::fromJson(const std::string& json, const std::string& sums)
{
    std::string error;
    const std::optional<GitHubRelease::Release> release = GitHubRelease::parse(json, &error);
    if (!release) {
        Lookup lookup;
        lookup.error = error;
        return lookup;
    }
    return lookupOf(*release, sums);
}

MistralRelease::Lookup MistralRelease::fetchLatest(const std::string& url)
{
    std::string error;
    const std::optional<GitHubRelease::Release> release =
        GitHubRelease::fetchLatest(url, "the Mistral 5 Nano server", &error);
    if (!release) {
        // GitHub's 404: nothing published, or the repository not public.
        Lookup lookup;
        lookup.none = error.find("has been published") != std::string::npos;
        lookup.error = error;
        return lookup;
    }
    std::string sums;
    const std::string wanted = packageName(release->version);
    const GitHubRelease::Asset* zip = GitHubRelease::findAsset(*release, wanted);
    if (zip && zip->sha256.empty()) {
        if (const GitHubRelease::Asset* file = GitHubRelease::findAsset(*release, "SHA256SUMS")) {
            Http::Options options;
            options.maxBodyBytes = 1u << 20;
            const Http::Response response = Http::get(file->url, options);
            if (response.ok())
                sums = response.body;
        }
    }
    return lookupOf(*release, sums);
}

// ---------------------------------------------------------------------
// MistralModel
// ---------------------------------------------------------------------

ModelManifest MistralModel::manifest()
{
    struct Entry {
        const char* name;
        int64_t size;
        const char* sha256;
    };
    // From the repository at kCommit: the LFS SHA-256s the Hub gives, and
    // for the two files that are not in LFS their own, hashed once.
    static const Entry kFiles[] = {
        { "params.json", 3908, "71eac6d54e6636845b090254b840e7950992e0be5ff4a0fe0ef5e8fa03b4a297" },
        { "tekken.json", 33528416, "27aeaa4a09f008272de4fb4636d39e11822ac0fe6b6c7431344a191d8f1bb70c" },
        { "consolidated.safetensors.index.json", 5169469,
          "9e0350894488e0523c593261ce9a952fb89ef2c8b086ad75cba7943c848bd36c" },
        { "consolidated-00001-of-00004.safetensors", 19998636842LL,
          "f7a6ffbcbe96242076b318ede8d13e9e38564722a32408d8518a8120ba25ba3e" },
        { "consolidated-00002-of-00004.safetensors", 19978548978LL,
          "6b7d762f3d42c0814af95b8072eeb80cf6fdf84bce5a11872cc76d8d7b5f156e" },
        { "consolidated-00003-of-00004.safetensors", 19998712196LL,
          "c223213ae9037270e62d21d140c9df7dea0811c7f7cd5586b2cb1eeb59e3e1c5" },
        { "consolidated-00004-of-00004.safetensors", 3314684526LL,
          "259048d286b6ba23b26c9664336be73976a7d9f296ac975420152c9a26b5bf54" },
    };
    ModelManifest manifest;
    manifest.format = 1;
    for (const Entry& entry : kFiles) {
        ModelFile file;
        file.dir = kDir;
        file.name = entry.name;
        file.size = entry.size;
        file.sha256 = entry.sha256;
        file.repo = kRepo;
        file.commit = kCommit;
        file.path = entry.name;
        manifest.files.push_back(std::move(file));
    }
    return manifest;
}

ModelManifest MistralModel::trunk4Manifest()
{
    ModelFile file;
    file.dir = kTrunk4Dir;
    file.name = kTrunk4Name;
    file.size = kTrunk4Size;
    file.sha256 = kTrunk4Sha256;
    file.repo = kTrunk4Repo;
    file.commit = kTrunk4Commit;
    file.path = kTrunk4Name;
    ModelManifest manifest;
    manifest.format = 1;
    manifest.files.push_back(std::move(file));
    return manifest;
}

} // namespace nibbler
