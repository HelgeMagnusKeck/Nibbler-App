#include "ServerInstallation.h"

#include "core/logging/LogCategories.h"
#include "core/utils/Paths.h"
#include "core/utils/StringUtils.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <charconv>
#include <climits>
#include <cmath>
#include <optional>
#include <vector>

namespace nibbler::ServerInstallation {

namespace {

using Json = nlohmann::json;
using OrderedJson = nlohmann::ordered_json;

// The keys written first, in the server installer's order. kvGib is
// known too, but has its own rule (writeSettings()).
constexpr const char* kBaseKeys[] = { "port", "ctx", "slots", "listen", "apiKey" };

bool isBaseKey(const std::string& key)
{
    for (const char* known : kBaseKeys)
        if (key == known)
            return true;
    return false;
}

// A string or a number as text; empty for anything else.
std::string textOf(const Json& object, const char* key)
{
    const auto it = object.find(key);
    if (it == object.end())
        return {};
    if (it->is_string())
        return trimmed(it->get<std::string>());
    if (it->is_number())
        return it->dump();
    return {};
}

// A value as PowerShell's [int] and [double] take it: a number, or a
// string that is one. Nothing for anything else.
std::optional<double> numberOf(const Json& value)
{
    if (value.is_number())
        return value.get<double>();
    if (value.is_string()) {
        const std::string text = trimmed(value.get<std::string>());
        double number = 0;
        const char* end = text.data() + text.size();
        const auto [at, error] = std::from_chars(text.data(), end, number);
        if (!text.empty() && error == std::errc() && at == end && std::isfinite(number))
            return number;
    }
    return std::nullopt;
}

// Null, an empty string or a missing key: start-nibbler.ps1 tests each
// value for truth before it takes it, and these are false.
bool isUnset(const Json& object, const char* key)
{
    const auto it = object.find(key);
    return it == object.end() || it->is_null()
           || (it->is_string() && trimmed(it->get<std::string>()).empty());
}

void readWhole(const Json& object, const char* key, int maximum, int* target,
               std::vector<std::string>* problems)
{
    if (isUnset(object, key))
        return;
    const std::optional<double> number = numberOf(object[key]);
    if (!number || *number < 0 || *number > maximum) {
        problems->push_back(format("%s is not a number from 1 to %d", key, maximum));
        return;
    }
    // 0 is false to the start script as well, and takes the default.
    const long long whole = std::llround(*number);
    if (whole > 0)
        *target = static_cast<int>(whole);
}

void readText(const Json& object, const char* key, std::string* target,
              std::vector<std::string>* problems)
{
    if (isUnset(object, key))
        return;
    const Json& value = object[key];
    if (!value.is_string()) {
        problems->push_back(format("%s is not text", key));
        return;
    }
    *target = value.get<std::string>();
}

// A number of GiB (kvGib, hostCacheGib) as a person would write it: 4
// rather than 4.0.
OrderedJson gibValue(double gib)
{
    if (std::isfinite(gib) && gib == std::floor(gib) && std::abs(gib) < 1e15)
        return OrderedJson(static_cast<long long>(gib));
    return OrderedJson(gib);
}

// ---- the server's other options ----

// A whole number from `minimum` to `maximum`, where the key is there and
// not null: 0 and -1 are values here (thinkingLoop 0 is "never"), not the
// default. A number written as text is taken, as PowerShell takes it.
template <typename T>
void readOption(const Json& object, const char* key, long long minimum, long long maximum,
                std::optional<T>* target, std::vector<std::string>* problems)
{
    const auto it = object.find(key);
    if (it == object.end() || it->is_null()
        || (it->is_string() && trimmed(it->get<std::string>()).empty()))
        return;
    const std::optional<double> number = numberOf(*it);
    if (!number || *number != std::floor(*number) || *number < static_cast<double>(minimum)
        || *number > static_cast<double>(maximum)) {
        problems->push_back(format("%s is not a whole number from %lld to %lld", key, minimum, maximum));
        return;
    }
    *target = static_cast<T>(*number);
}

// true or false, or the words, as PowerShell compares them; the key left
// out leaves `target` at its default.
void readFlag(const Json& object, const char* key, bool* target, std::vector<std::string>* problems)
{
    const auto it = object.find(key);
    if (it == object.end() || it->is_null())
        return;
    if (it->is_boolean()) {
        *target = it->get<bool>();
        return;
    }
    if (it->is_string()) {
        const std::string word = toLower(trimmed(it->get<std::string>()));
        if (word == "true" || word == "false") {
            *target = word == "true";
            return;
        }
    }
    problems->push_back(format("%s is not true or false", key));
}

// A list of text: an array of strings, or one string for a list of one,
// as the start script's @(...) takes either. Empty entries are dropped.
void readList(const Json& object, const char* key, std::vector<std::string>* target,
              std::vector<std::string>* problems)
{
    const auto it = object.find(key);
    if (it == object.end() || it->is_null())
        return;
    std::vector<std::string> out;
    const auto take = [&out](const Json& item) {
        if (!item.is_string())
            return false;
        const std::string text = trimmed(item.get<std::string>());
        if (!text.empty())
            out.push_back(text);
        return true;
    };
    bool ok = true;
    if (it->is_array()) {
        for (const Json& item : *it)
            ok = take(item) && ok;
    } else {
        ok = take(*it);
    }
    if (!ok) {
        problems->push_back(format("%s is not a list of text", key));
        return;
    }
    *target = std::move(out);
}

// The options' keys, in the order a file that has none of them gets them.
// Keys of options the App no longer has (promptR16, buildInfo, ...) are
// not among them: a file's such key stays as it is and is not passed.
constexpr const char* kOptionKeys[] = { "alias",          "images",        "imageFetch",   "imageFetchPrivate",
                                        "imageMaxPixels", "imageCacheMib", "thinkingLoop", "answerRoom",
                                        "unknownCallsAsText", "allowedHosts", "trustedOrigins", "promptK8",
                                        "promptChunk",    "kv8",           "promptK8Min",  "copyWide",
                                        "snapStride",     "hostCacheGib",  "qsaKey16",     "snapshots",
                                        "tablesGpu",      "promptSliceMs", "agentSliceMs", "w4",
                                        "ngramSsd",       "ngramCacheMib", "k8Tma",        "qfuse",
                                        "pickParts",      "gdn16",         "ultra",        "ultraAccept",
                                        "ultraAcceptSampled", "copyCorpusMib", "sc5" };

bool isOptionKey(const std::string& key)
{
    for (const char* known : kOptionKeys)
        if (key == known)
            return true;
    return false;
}

OrderedJson listValue(const std::vector<std::string>& items)
{
    OrderedJson array = OrderedJson::array();
    for (const std::string& item : items)
        array.push_back(item);
    return array;
}

// An option's value as settings.json keeps it; nothing where the setting
// is at its default, which leaves the key out of the file.
std::optional<OrderedJson> optionValue(const ServerSettings& s, const std::string& key)
{
    // The four switches whose defaults are the server generation's.
    const ServerSettings d = ServerSettings::defaultsFor(s.newDefaults, s.tablesGpu);
    if (key == "alias" && !s.alias.empty())
        return OrderedJson(s.alias);
    if (key == "images" && !s.images)
        return OrderedJson(false);
    if (key == "imageFetch" && !s.imageFetch)
        return OrderedJson(false);
    // Kept with the pictures or their fetching off, as the picture cache
    // is: the server is given it only with both on.
    if (key == "imageFetchPrivate" && s.imageFetchPrivate)
        return OrderedJson(true);
    if (key == "imageMaxPixels" && s.imageMaxPixels)
        return OrderedJson(*s.imageMaxPixels);
    if (key == "imageCacheMib" && s.imageCacheMib)
        return OrderedJson(*s.imageCacheMib);
    if (key == "thinkingLoop" && s.thinkingLoop)
        return OrderedJson(*s.thinkingLoop);
    if (key == "answerRoom" && s.answerRoom)
        return OrderedJson(*s.answerRoom);
    if (key == "unknownCallsAsText" && s.unknownCallsAsText)
        return OrderedJson(true);
    if (key == "allowedHosts" && !s.allowedHosts.empty())
        return listValue(s.allowedHosts);
    if (key == "trustedOrigins" && !s.trustedOrigins.empty())
        return listValue(s.trustedOrigins);
    if (key == "promptK8" && (s.promptK8 == "on" || s.promptK8 == "off"))
        return OrderedJson(s.promptK8);
    if (key == "promptChunk" && s.promptChunk > 0)
        return OrderedJson(s.promptChunk);
    if (key == "kv8" && s.kv8 != d.kv8)
        return OrderedJson(s.kv8);
    if (key == "promptK8Min" && s.promptK8Min == 0)
        return OrderedJson(0);
    if (key == "copyWide" && s.copyWide != d.copyWide)
        return OrderedJson(s.copyWide ? ServerLimits::kCopyWideRows : 0);
    if (key == "snapStride" && s.snapStride != d.snapStride)
        return OrderedJson(s.snapStride ? ServerLimits::kSnapStride : 0);
    if (key == "hostCacheGib" && s.hostCacheGib > 0)
        return gibValue(s.hostCacheGib);
    if (key == "qsaKey16" && s.qsaKey16 != d.qsaKey16)
        return OrderedJson(s.qsaKey16);
    if (key == "snapshots" && s.snapshots)
        return OrderedJson(*s.snapshots);
    if (key == "tablesGpu" && s.tablesGpu)
        return OrderedJson(true);
    if (key == "promptSliceMs" && s.promptSliceMs > 0)
        return OrderedJson(s.promptSliceMs);
    if (key == "agentSliceMs" && s.agentSliceMs > 0)
        return OrderedJson(s.agentSliceMs);
    // On is the default, which servers have always run: the key is written
    // only as false.
    if (key == "w4" && !s.w4)
        return OrderedJson(false);
    if (key == "ngramSsd" && s.ngramSsd)
        return OrderedJson(true);
    // Kept while the table is in memory, as the picture cache is with the
    // pictures off: the start script passes it only with ngramSsd.
    if (key == "ngramCacheMib" && s.ngramCacheMib)
        return OrderedJson(*s.ngramCacheMib);
    // The kernel forms of 2026-12-21: on by default, each written only
    // where it goes back to the form before it.
    if (key == "k8Tma" && !s.k8Tma)
        return OrderedJson(false);
    if (key == "qfuse" && !s.qfuse)
        return OrderedJson(false);
    if (key == "pickParts" && !s.pickParts)
        return OrderedJson(false);
    // Ultra mode, off by default: written only as true. The 16-bit state
    // either way, as set.
    if (key == "gdn16" && s.gdn16)
        return OrderedJson(*s.gdn16);
    if (key == "ultra" && s.ultra)
        return OrderedJson(true);
    // Its acceptances as text, as the server takes them; kept with Ultra
    // mode off, as the 16-bit state is.
    if (key == "ultraAccept" && !s.ultraAccept.empty())
        return OrderedJson(s.ultraAccept);
    if (key == "ultraAcceptSampled" && !s.ultraAcceptSampled.empty())
        return OrderedJson(s.ultraAcceptSampled);
    // The copy corpus, off by default: written only above 0. The scale
    // codes, on by default: written only as false.
    if (key == "copyCorpusMib" && s.copyCorpusMib > 0)
        return OrderedJson(s.copyCorpusMib);
    if (key == "sc5" && !s.sc5)
        return OrderedJson(false);
    return std::nullopt;
}

// Whether a key the file has says what the settings say, for the keys
// whose meaning when left out depends on the server: such a key is kept
// as it is rather than dropped as "the default". Only in settings for an
// older server: there an off the newer servers need said ("kv8": false)
// is the older default, and would be lost; for a newer server the
// default leaves the file, as on does. w4 either way.
bool saysTheSame(const ServerSettings& s, const std::string& key, const OrderedJson& value)
{
    // The server's installers write it either way.
    if (key == "w4")
        return value.is_boolean() && value.get<bool>() == s.w4;
    // Ultra mode off, spelled out by hand: kept, so a file written for the
    // start scripts comes through a save as it was.
    if (key == "ultra")
        return value.is_boolean() && value.get<bool>() == s.ultra;
    if (s.newDefaults)
        return false;
    const auto flag = [&value](bool setting) { return value.is_boolean() && value.get<bool>() == setting; };
    const auto count = [&value](bool setting) {
        return value.is_number() && value.get<double>() >= 0 && (value.get<double>() > 0) == setting;
    };
    if (key == "kv8") return flag(s.kv8);
    if (key == "qsaKey16") return flag(s.qsaKey16);
    if (key == "copyWide") return count(s.copyWide);
    if (key == "snapStride") return count(s.snapStride);
    return false;
}

} // namespace

InstalledServer inspect(const ServerLayout& layout)
{
    InstalledServer server;
    server.present = Paths::isFile(layout.exe());
    server.hasManifest = Paths::isFile(layout.manifestFile());

    std::string text;
    if (!Paths::readFile(layout.packageFile(), &text))
        return server;
    const Json package = Json::parse(text, nullptr, false);
    if (package.is_discarded() || !package.is_object())
        return server;
    server.version = textOf(package, "version");
    server.commit = textOf(package, "commit");
    server.vcRuntime = textOf(package, "vcRuntime");
#ifndef _WIN32
    server.glibc = textOf(package, "glibc");
    server.cuda = textOf(package, "cuda");
#endif
    return server;
}

ServerSettings readSettings(const ServerLayout& layout, std::string* warning, bool newDefaults)
{
    ServerSettings settings = ServerSettings::defaultsFor(newDefaults);
    if (warning)
        warning->clear();

    std::string text;
    if (!Paths::readFile(layout.settingsFile(), &text))
        return settings;
    const Json file = Json::parse(text, nullptr, false);
    if (file.is_discarded() || !file.is_object()) {
        if (warning)
            *warning = file.is_discarded()
                ? "settings.json is not valid JSON; the defaults are used."
                : "settings.json does not hold a JSON object; the defaults are used.";
        return settings;
    }

    std::vector<std::string> problems;
    readWhole(file, "port", 65535, &settings.port, &problems);
    readWhole(file, "ctx", INT_MAX, &settings.ctx, &problems);
    readWhole(file, "slots", INT_MAX, &settings.slots, &problems);
    readText(file, "listen", &settings.listen, &problems);
    // An empty key is no key: the default, and the default is none.
    readText(file, "apiKey", &settings.apiKey, &problems);
    if (!isUnset(file, "kvGib")) {
        const std::optional<double> kvGib = numberOf(file["kvGib"]);
        if (!kvGib)
            problems.push_back("kvGib is not a number");
        // Below 0 is what 0 is to the start script: the server sizes it.
        else
            settings.kvGib = std::max(0.0, *kvGib);
    }
    readText(file, "w4File", &settings.w4File, &problems);
    readText(file, "modelDir", &settings.modelDir, &problems);
    settings.modelDir = trimmed(settings.modelDir);

    namespace L = ServerLimits;
    readText(file, "alias", &settings.alias, &problems);
    settings.alias = trimmed(settings.alias);
    readFlag(file, "images", &settings.images, &problems);
    readFlag(file, "imageFetch", &settings.imageFetch, &problems);
    readOption(file, "imageMaxPixels", L::kImagePixelsMin, L::kImagePixelsMax,
               &settings.imageMaxPixels, &problems);
    readOption(file, "imageCacheMib", L::kImageCacheMibMin, L::kImageCacheMibMax,
               &settings.imageCacheMib, &problems);
    readOption(file, "thinkingLoop", 0, L::kThinkingLoopMax, &settings.thinkingLoop, &problems);
    readOption(file, "answerRoom", L::kAnswerRoomMin, L::kAnswerRoomMax, &settings.answerRoom,
               &problems);
    readList(file, "allowedHosts", &settings.allowedHosts, &problems);
    readList(file, "trustedOrigins", &settings.trustedOrigins, &problems);
    if (!isUnset(file, "promptK8")) {
        std::string word;
        readText(file, "promptK8", &word, &problems);
        word = toLower(trimmed(word));
        // The start script takes these two and passes nothing for anything
        // else.
        if (word == "on" || word == "off")
            settings.promptK8 = word;
        else if (file["promptK8"].is_string())
            problems.push_back("promptK8 is not \"on\" or \"off\"");
    }
    if (!isUnset(file, "promptChunk")) {
        // A chunk the server takes: 16384, the larger one the settings'
        // switch sets, or a smaller one, kept as it is; 0 and 8192 are the
        // server's own, as left out. Anything else -- another number, text
        // -- is read as off, and said.
        const std::optional<double> chunk = numberOf(file["promptChunk"]);
        const bool taken = chunk
            && std::find(L::kPromptChunks.begin(), L::kPromptChunks.end(), *chunk) != L::kPromptChunks.end();
        if (taken && *chunk != L::kPromptChunkDefault)
            settings.promptChunk = static_cast<int>(*chunk);
        else if (!taken && (!chunk || *chunk != 0))
            problems.push_back("promptChunk is not 64, 256, 1024, 4096, 8192, 16384 or 0");
    }
    // true or false; left out or null is the default. Anything else -- the
    // words, a number -- is read as the default, and said.
    // True where the file set it.
    const auto readSwitch = [&](const char* key, bool* target) {
        const auto it = file.find(key);
        if (it == file.end() || it->is_null())
            return false;
        if (it->is_boolean()) {
            *target = it->get<bool>();
            return true;
        }
        problems.push_back(format("%s is not true or false", key));
        return false;
    };
    readSwitch("kv8", &settings.kv8);
    if (!isUnset(file, "promptK8Min")) {
        // 0, every prompt, is the one value the settings know; left out is
        // the server's own 4096. Anything else -- another number, text --
        // is read as left out, and said.
        const std::optional<double> least = numberOf(file["promptK8Min"]);
        if (least && *least == 0)
            settings.promptK8Min = 0;
        else
            problems.push_back("promptK8Min is not 0");
    }
    bool copyWideSet = false;
    if (!isUnset(file, "copyWide")) {
        // A number of rows: any above 0 is on (the settings write 128), 0
        // is off, as left out. Anything else -- true or false, other text,
        // below 0 -- is read as off, and said.
        const std::optional<double> rows = numberOf(file["copyWide"]);
        if (rows && *rows >= 0) {
            settings.copyWide = *rows > 0;
            copyWideSet = true;
        } else
            problems.push_back("copyWide is not a number of rows or 0");
    }
    if (!isUnset(file, "snapStride")) {
        // A number of tokens, as copyWide's rows: any above 0 is on (the
        // settings write 8192), 0 is off, as left out. Anything else --
        // true or false, other text, below 0 -- is read as off, and said.
        const std::optional<double> tokens = numberOf(file["snapStride"]);
        if (tokens && *tokens >= 0)
            settings.snapStride = *tokens > 0;
        else
            problems.push_back("snapStride is not a number of tokens or 0");
    }
    if (!isUnset(file, "hostCacheGib")) {
        // GiB of Windows RAM, as the start script's [double] takes them; 0
        // is off, as left out. Anything else -- true or false, other text,
        // below 0 -- is read as off, and said. More than the settings
        // offer is kept as it is: the server takes it, and the settings
        // page says so where it is edited.
        const std::optional<double> gib = numberOf(file["hostCacheGib"]);
        if (gib && *gib >= 0)
            settings.hostCacheGib = *gib;
        else
            problems.push_back("hostCacheGib is not a number of GiB or 0");
    }
    const bool qsaKey16Set = readSwitch("qsaKey16", &settings.qsaKey16);
    // A number of resume points, 0 none; left out, or "auto" as the
    // server's option has it, is the server's own choice.
    if (const auto it = file.find("snapshots");
        it == file.end() || !it->is_string() || toLower(trimmed(it->get<std::string>())) != "auto")
        readOption(file, "snapshots", 0, L::kSnapshotsMax, &settings.snapshots, &problems);
    readSwitch("tablesGpu", &settings.tablesGpu);
    // With the tables in the share the newer servers leave the wide rounds
    // and the index copy off unless the file turns them on.
    if (settings.tablesGpu && newDefaults) {
        if (!copyWideSet)
            settings.copyWide = false;
        if (!qsaKey16Set)
            settings.qsaKey16 = false;
    }
    // The side file: left out, null or true is on; false is off.
    readSwitch("w4", &settings.w4);
    // The prompt slices, for every writer and for unwatched ones only:
    // milliseconds, as the start scripts' [double] takes them, any from 0
    // (off, as left out) to the server's 60000 kept as it is, to the whole
    // ms. Anything else -- true or false, other text, below 0 or above
    // 60000 -- is read as off, and said.
    const auto readSlice = [&](const char* key, int* target) {
        if (isUnset(file, key))
            return;
        const std::optional<double> ms = numberOf(file[key]);
        if (ms && *ms >= 0 && *ms <= L::kPromptSliceMsMax)
            *target = static_cast<int>(std::llround(*ms));
        else
            problems.push_back(format("%s is not a number of ms from 0 to %d", key, L::kPromptSliceMsMax));
    };
    readSlice("promptSliceMs", &settings.promptSliceMs);
    readSlice("agentSliceMs", &settings.agentSliceMs);
    // The n-gram table on the SSD: true or false, left out or null off;
    // its page cache a whole number of MiB the server takes.
    readSwitch("ngramSsd", &settings.ngramSsd);
    readOption(file, "ngramCacheMib", L::kNgramCacheMibMin, L::kNgramCacheMibMax, &settings.ngramCacheMib,
               &problems);
    // The kernel forms of 2026-12-21, as the start scripts take them: true
    // or false, left out or null on. Anything else is read as on, and
    // said, where the start scripts pass nothing for it.
    readSwitch("k8Tma", &settings.k8Tma);
    readSwitch("qfuse", &settings.qfuse);
    readSwitch("pickParts", &settings.pickParts);
    // Ultra mode: true or false, left out or null off; gdn16 true or
    // false, left out or null the server's own. Anything else is read as
    // left out, and said, where the start scripts pass nothing for it.
    readSwitch("ultra", &settings.ultra);
    if (bool gdn16 = false; readSwitch("gdn16", &gdn16))
        settings.gdn16 = gdn16;
    // Its acceptances: text the server takes, "K,A" or "0" (a number 0
    // too), left out, null or empty the server's own. Anything else is
    // read as left out, and said: the server would end at it.
    const auto readAcceptance = [&](const char* key, std::string* target) {
        if (isUnset(file, key))
            return;
        const Json& value = file[key];
        std::optional<std::string> taken;
        if (value.is_string())
            taken = L::ultraAcceptOf(value.get<std::string>());
        else if (value.is_number() && value.get<double>() == 0)
            taken = "0";
        if (taken)
            *target = *taken;
        else
            problems.push_back(format("%s is not K,A (K from 0 to %d, A above 0 up to 1) or 0", key,
                                      L::kUltraAcceptTopKMax));
    };
    readAcceptance("ultraAccept", &settings.ultraAccept);
    readAcceptance("ultraAcceptSampled", &settings.ultraAcceptSampled);
    // The copy corpus: a whole number of MiB the server takes, a number
    // written as text too (as the start scripts take it), 0 off as left
    // out; anything else is read as off, and said. The scale codes: true
    // or false, left out or null on, anything else read as on, and said.
    std::optional<int> copyCorpusMib;
    readOption(file, "copyCorpusMib", 0, L::kCopyCorpusMibMax, &copyCorpusMib, &problems);
    settings.copyCorpusMib = copyCorpusMib.value_or(0);
    readSwitch("sc5", &settings.sc5);
    // Of 2026-12-23, as the start scripts take them: true or false, left
    // out or null off; anything else is read as off, and said, where the
    // scripts pass nothing for it.
    readSwitch("imageFetchPrivate", &settings.imageFetchPrivate);
    readSwitch("unknownCallsAsText", &settings.unknownCallsAsText);

    if (warning && !problems.empty()) {
        std::string joined;
        for (const std::string& problem : problems)
            joined += (joined.empty() ? "" : "; ") + problem;
        *warning = "settings.json: " + joined + ". The default is used instead.";
    }
    return settings;
}

bool writeSettings(const ServerLayout& layout, const ServerSettings& settings, std::string* error)
{
    const std::string file = layout.settingsFile();

    OrderedJson out = OrderedJson::object();
    out["port"] = settings.port;
    out["ctx"] = settings.ctx;
    out["slots"] = settings.slots;
    out["listen"] = settings.listen;
    out["apiKey"] = settings.apiKey;

    std::string text;
    if (Paths::readFile(file, &text)) {
        const OrderedJson old = OrderedJson::parse(text, nullptr, false);
        if (!old.is_discarded() && old.is_object()) {
            // The other keys where they were, after the known ones: the
            // server's installer merges the file into its defaults the
            // same way.
            for (const auto& item : old.items()) {
                if (isBaseKey(item.key()))
                    continue;
                // An option where it was, or out of the file once it is
                // back at its default.
                if (isOptionKey(item.key())) {
                    if (std::optional<OrderedJson> value = optionValue(settings, item.key()))
                        out[item.key()] = std::move(*value);
                    else if (saysTheSame(settings, item.key(), item.value()))
                        out[item.key()] = item.value();
                    continue;
                }
                // No model folder is no key: the start script and the
                // server's installer then take the models folder's own.
                if (item.key() == "modelDir") {
                    if (!settings.modelDir.empty())
                        out["modelDir"] = settings.modelDir;
                    continue;
                }
                out[item.key()] = item.key() == "kvGib"    ? gibValue(settings.kvGib)
                                  : item.key() == "w4File" ? OrderedJson(settings.w4File)
                                                           : item.value();
            }
        } else {
            // The user may have meant something by it; it is kept beside
            // the new file rather than lost.
            std::string why;
            if (!Paths::writeFileAtomically(file + ".bad", text, &why)) {
                if (error)
                    *error = "settings.json is not valid JSON, and could not be kept as "
                             "settings.json.bad: " + why;
                return false;
            }
            logWarning(lcServer) << "settings.json is not valid JSON; kept as settings.json.bad in"
                                 << loggablePath(layout.root);
        }
    }
    if (!out.contains("kvGib") && settings.kvGib != 0)
        out["kvGib"] = gibValue(settings.kvGib);
    if (!out.contains("w4File") && !settings.w4File.empty())
        out["w4File"] = settings.w4File;
    if (!out.contains("modelDir") && !settings.modelDir.empty())
        out["modelDir"] = settings.modelDir;
    for (const char* key : kOptionKeys) {
        if (out.contains(key))
            continue;
        if (std::optional<OrderedJson> value = optionValue(settings, key))
            out[key] = std::move(*value);
    }

    if (!Paths::makePath(layout.root)) {
        if (error)
            *error = "the folder could not be made";
        return false;
    }
    // Text that is not UTF-8 in a key kept from the file is written with
    // U+FFFD rather than refused.
    const std::string json =
        out.dump(2, ' ', false, OrderedJson::error_handler_t::replace);
#ifdef _WIN32
    return Paths::writeFileAtomically(file, replaceAll(json, "\n", "\r\n") + "\r\n", error);
#else
    // Linux line ends, as install.sh writes the file.
    return Paths::writeFileAtomically(file, json + "\n", error);
#endif
}

} // namespace nibbler::ServerInstallation
