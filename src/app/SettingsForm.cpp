#include "SettingsForm.h"

#include "core/utils/Paths.h"
#include "server/ServerCommand.h"
#include "server/ServerMemory.h"

#include <cctype>
#include <charconv>
#include <iterator>
#include <optional>
#include <type_traits>

namespace nibbler {

namespace {

namespace L = ServerLimits;

std::string trimmed(const std::string& text)
{
    const size_t first = text.find_first_not_of(" \t\r\n");
    if (first == std::string::npos)
        return {};
    const size_t last = text.find_last_not_of(" \t\r\n");
    return text.substr(first, last - first + 1);
}

// A whole number, and nothing else but the spaces round it.
std::optional<long long> wholeNumber(const std::string& text)
{
    const std::string t = trimmed(text);
    if (t.empty() || t.size() > 18)
        return std::nullopt;
    long long value = 0;
    const char* begin = t.data();
    const char* end = t.data() + t.size();
    // from_chars takes a minus but not a plus.
    if (*begin == '+')
        ++begin;
    const auto result = std::from_chars(begin, end, value);
    if (result.ec != std::errc() || result.ptr != end)
        return std::nullopt;
    return value;
}

// A number with a point or a comma before its decimals.
std::optional<double> decimalNumber(const std::string& text)
{
    std::string t = trimmed(text);
    if (t.empty() || t.size() > 32)
        return std::nullopt;
    for (char& c : t)
        if (c == ',')
            c = '.';
    double value = 0;
    const auto result = std::from_chars(t.data(), t.data() + t.size(), value);
    if (result.ec != std::errc() || result.ptr != t.data() + t.size())
        return std::nullopt;
    return value;
}

bool inRange(const std::string& text, long long minimum, long long maximum)
{
    const std::optional<long long> value = wholeNumber(text);
    return value && *value >= minimum && *value <= maximum;
}

bool hasSpaceOrControl(const std::string& text)
{
    for (const char c : text)
        if (static_cast<unsigned char>(c) <= 0x20 || c == 0x7F)
            return true;
    return false;
}

bool hasControl(const std::string& text)
{
    for (const char c : text)
        if (static_cast<unsigned char>(c) < 0x20 || c == 0x7F)
            return true;
    return false;
}

// The items of a comma-separated list, trimmed, the empty ones left out.
std::vector<std::string> splitList(const std::string& text)
{
    std::vector<std::string> items;
    size_t start = 0;
    while (start <= text.size()) {
        size_t end = text.find_first_of(",;", start);
        if (end == std::string::npos)
            end = text.size();
        const std::string item = trimmed(text.substr(start, end - start));
        if (!item.empty())
            items.push_back(item);
        start = end + 1;
    }
    return items;
}

std::string joinList(const std::vector<std::string>& items)
{
    std::string out;
    for (const std::string& item : items)
        out += (out.empty() ? "" : ", ") + item;
    return out;
}

// A path as Explorer's "Copy as path" gives it: in quotes.
std::string unquoted(const std::string& text)
{
    std::string t = trimmed(text);
    if (t.size() >= 2 && t.front() == '"' && t.back() == '"')
        t = trimmed(t.substr(1, t.size() - 2));
    return t;
}

bool isFullPath(const std::string& path)
{
#ifdef _WIN32
    const auto separator = [](char c) { return c == '\\' || c == '/'; };
    // D:\... and \\server\share\...
    if (path.size() >= 3 && std::isalpha(static_cast<unsigned char>(path[0])) && path[1] == ':'
        && separator(path[2]))
        return true;
    return path.size() >= 3 && separator(path[0]) && separator(path[1]);
#else
    // /home/..., /mnt/...: from the root.
    return path.size() >= 2 && path[0] == '/';
#endif
}

// What the W4 file's row asks for where the text is no full path.
#ifdef _WIN32
constexpr const char* kW4PathExample =
    "Enter the full path of the side file or of its folder, such as D:\\Models\\w4\\dense-nvfp4.safetensors.";
#else
constexpr const char* kW4PathExample =
    "Enter the full path of the side file or of its folder, such as /home/you/models/w4/dense-nvfp4.safetensors.";
#endif

// The address answers this PC only.
bool isLocalOnly(const std::string& listen)
{
    const std::string t = trimmed(listen);
    return t.empty() || t == "127.0.0.1" || t == "localhost" || t == "::1";
}

std::string optionalText(const std::optional<long long>& value)
{
    return value ? std::to_string(*value) : std::string();
}

std::string optionalText(const std::optional<int>& value)
{
    return value ? std::to_string(*value) : std::string();
}

// The prompt chunk to save: the one settings.json had (`kept`) while the
// switch says the same of it, else the switch's.
int chunkOf(bool large, int kept)
{
    if (large == (kept == L::kPromptChunkLarge))
        return kept;
    return large ? L::kPromptChunkLarge : 0;
}

// The prompt slices to save: the number settings.json had (`kept`) while
// the switch says the same of it, the switch's own once it is turned on
// from off.
int sliceOf(bool on, int kept)
{
    return !on ? 0 : kept > 0 ? kept : L::kPromptSliceMs;
}

std::string tooLong()
{
    return "At most " + std::to_string(L::kTextMaxLength) + " characters.";
}

// The fields of Ultra mode's parts, in kUltraParts' order.
constexpr SettingsField kUltraFields[] = { SettingsField::UltraAccept, SettingsField::UltraAcceptSampled,
                                           SettingsField::Gdn16 };
static_assert(std::size(kUltraFields) == kUltraPartCount);

} // namespace

SettingsForm SettingsForm::fromSettings(const ServerSettings& s)
{
    SettingsForm form;
    form.port = std::to_string(s.port);
    form.listen = s.listen;
    form.lan = !isLocalOnly(s.listen);
    form.apiKey = s.apiKey;
    form.allowedHosts = joinList(s.allowedHosts);
    form.trustedOrigins = joinList(s.trustedOrigins);
    form.ctx = std::to_string(s.ctx);
    form.slots = std::to_string(s.slots);
    form.kvAuto = s.kvGib <= 0.0;
    form.kvGib = form.kvAuto ? std::string() : ServerCommand::numberText(s.kvGib);
    form.kvOnDemand = s.kvOnDemand;
    form.snapshots = optionalText(s.snapshots);
    form.tablesGpu = s.tablesGpu;
    form.ngramSsd = s.ngramSsd;
    form.ngramCacheMib = optionalText(s.ngramCacheMib);
    form.ngramBits = s.ngramBits;
    form.w4 = s.w4;
    form.w4File = s.w4File;
    form.promptK8 = s.promptK8;
    form.images = s.images;
    form.imageFetch = s.imageFetch;
    form.imageFetchPrivate = s.imageFetchPrivate;
    form.imageMaxPixels = optionalText(s.imageMaxPixels);
    form.imageCacheMib = optionalText(s.imageCacheMib);
    form.thinkingLoop = optionalText(s.thinkingLoop);
    form.answerRoom = optionalText(s.answerRoom);
    form.alias = s.alias;
    form.unknownCallsAsText = s.unknownCallsAsText;
    form.largePromptChunks = s.promptChunk == L::kPromptChunkLarge;
    form.promptChunk = s.promptChunk;
    form.kv8 = s.kv8;
    form.shortPromptsK8 = s.promptK8Min == 0;
    form.copyWide = s.copyWide;
    form.snapStride = s.snapStride;
    form.hostCacheGib = s.hostCacheGib > 0 ? ServerCommand::numberText(s.hostCacheGib) : std::string();
    form.copyCorpusMib = s.copyCorpusMib > 0 ? std::to_string(s.copyCorpusMib) : std::string();
    form.kvDisk = !s.kvDiskDir.empty();
    form.kvDiskDir = s.kvDiskDir;
    form.kvDiskGib = s.kvDiskGib > 0 ? ServerCommand::numberText(s.kvDiskGib) : std::string();
    form.qsaKey16 = s.qsaKey16;
    form.promptSlices = s.promptSliceMs > 0;
    form.promptSliceMs = s.promptSliceMs;
    form.agentSlices = s.agentSliceMs > 0;
    form.agentSliceMs = s.agentSliceMs;
    form.ultra = s.ultra;
    form.ultraParts = s.ultraParts;
    form.newDefaults = s.newDefaults;
    return form;
}

SettingsForm SettingsForm::defaults(bool newDefaults, bool tablesGpu)
{
    return fromSettings(ServerSettings::defaultsFor(newDefaults, tablesGpu));
}

SettingsForm SettingsForm::ownDefaults() const
{
    return defaults(newDefaults, tablesGpu);
}

void SettingsForm::setTablesGpu(bool on)
{
    const SettingsForm before = ownDefaults();
    const SettingsForm after = defaults(newDefaults, on);
    if (copyWide == before.copyWide)
        copyWide = after.copyWide;
    if (qsaKey16 == before.qsaKey16)
        qsaKey16 = after.qsaKey16;
    tablesGpu = on;
}

bool SettingsForm::isDefault(SettingsField field) const
{
    const SettingsForm d = ownDefaults();
    switch (field) {
    case SettingsField::Port: return trimmed(port) == d.port;
    case SettingsField::Lan: return lan == d.lan;
    case SettingsField::ApiKey: return apiKey.empty();
    case SettingsField::AllowedHosts: return splitList(allowedHosts).empty();
    case SettingsField::TrustedOrigins: return splitList(trustedOrigins).empty();
    case SettingsField::Ctx: return trimmed(ctx) == d.ctx;
    case SettingsField::Slots: return trimmed(slots) == d.slots;
    case SettingsField::KvGib: return kvAuto;
    case SettingsField::KvOnDemand: return kvOnDemand == d.kvOnDemand;
    case SettingsField::Snapshots: return trimmed(snapshots).empty();
    case SettingsField::TablesGpu: return !tablesGpu;
    case SettingsField::NgramSsd: return ngramSsd == d.ngramSsd;
    case SettingsField::NgramCacheMib: return trimmed(ngramCacheMib).empty();
    case SettingsField::NgramBits: return ngramBits == d.ngramBits;
    case SettingsField::W4: return w4 == d.w4;
    case SettingsField::W4File: return unquoted(w4File).empty();
    case SettingsField::PromptK8: return promptK8.empty();
    case SettingsField::Images: return images == d.images;
    case SettingsField::ImageFetch: return imageFetch == d.imageFetch;
    case SettingsField::ImageFetchPrivate: return imageFetchPrivate == d.imageFetchPrivate;
    case SettingsField::ImageMaxPixels: return trimmed(imageMaxPixels).empty();
    case SettingsField::ImageCacheMib: return trimmed(imageCacheMib).empty();
    case SettingsField::ThinkingLoop: return trimmed(thinkingLoop).empty();
    case SettingsField::AnswerRoom: return trimmed(answerRoom).empty();
    case SettingsField::Alias: return trimmed(alias).empty();
    case SettingsField::UnknownCallsAsText: return unknownCallsAsText == d.unknownCallsAsText;
    case SettingsField::PromptChunk:
        // As saved: a smaller chunk kept is no default.
        return chunkOf(largePromptChunks, promptChunk) == 0;
    case SettingsField::Kv8: return kv8 == d.kv8;
    case SettingsField::PromptK8Min: return shortPromptsK8 == d.shortPromptsK8;
    case SettingsField::CopyWide: return copyWide == d.copyWide;
    case SettingsField::SnapStride: return snapStride == d.snapStride;
    case SettingsField::HostCacheGib: {
        // 0 typed is off as much as nothing typed.
        const std::optional<double> gib = decimalNumber(hostCacheGib);
        return trimmed(hostCacheGib).empty() || (gib && *gib == 0);
    }
    case SettingsField::CopyCorpusMib: {
        const std::optional<long long> mib = wholeNumber(copyCorpusMib);
        return trimmed(copyCorpusMib).empty() || (mib && *mib == 0);
    }
    case SettingsField::KvDisk: return kvDisk == d.kvDisk;
    case SettingsField::KvDiskGib: return trimmed(kvDiskGib).empty();
    case SettingsField::QsaKey16: return qsaKey16 == d.qsaKey16;
    case SettingsField::PromptSliceMs: return promptSlices == d.promptSlices;
    case SettingsField::AgentSliceMs: return agentSlices == d.agentSlices;
    case SettingsField::Ultra: return ultra == d.ultra;
    case SettingsField::UltraAccept:
    case SettingsField::UltraAcceptSampled:
    case SettingsField::Gdn16: {
        const size_t part = static_cast<size_t>(*ultraPartOf(field));
        return ultraParts[part] == d.ultraParts[part];
    }
    }
    return true;
}

void SettingsForm::resetField(SettingsField field)
{
    const SettingsForm d = ownDefaults();
    switch (field) {
    case SettingsField::Port: port = d.port; break;
    case SettingsField::Lan: lan = d.lan; break;
    case SettingsField::ApiKey: apiKey.clear(); break;
    case SettingsField::AllowedHosts: allowedHosts.clear(); break;
    case SettingsField::TrustedOrigins: trustedOrigins.clear(); break;
    case SettingsField::Ctx: ctx = d.ctx; break;
    case SettingsField::Slots: slots = d.slots; break;
    case SettingsField::KvGib:
        kvAuto = true;
        kvGib.clear();
        break;
    case SettingsField::KvOnDemand: kvOnDemand = d.kvOnDemand; break;
    case SettingsField::Snapshots: snapshots.clear(); break;
    case SettingsField::TablesGpu: setTablesGpu(false); break;
    case SettingsField::NgramSsd: ngramSsd = d.ngramSsd; break;
    case SettingsField::NgramCacheMib: ngramCacheMib.clear(); break;
    case SettingsField::NgramBits: ngramBits = d.ngramBits; break;
    case SettingsField::W4: w4 = d.w4; break;
    case SettingsField::W4File: w4File.clear(); break;
    case SettingsField::PromptK8: promptK8.clear(); break;
    case SettingsField::Images: images = d.images; break;
    case SettingsField::ImageFetch: imageFetch = d.imageFetch; break;
    case SettingsField::ImageFetchPrivate: imageFetchPrivate = d.imageFetchPrivate; break;
    case SettingsField::ImageMaxPixels: imageMaxPixels.clear(); break;
    case SettingsField::ImageCacheMib: imageCacheMib.clear(); break;
    case SettingsField::ThinkingLoop: thinkingLoop.clear(); break;
    case SettingsField::AnswerRoom: answerRoom.clear(); break;
    case SettingsField::Alias: alias.clear(); break;
    case SettingsField::UnknownCallsAsText: unknownCallsAsText = d.unknownCallsAsText; break;
    case SettingsField::PromptChunk:
        largePromptChunks = d.largePromptChunks;
        promptChunk = d.promptChunk;
        break;
    case SettingsField::Kv8: kv8 = d.kv8; break;
    case SettingsField::PromptK8Min: shortPromptsK8 = d.shortPromptsK8; break;
    case SettingsField::CopyWide: copyWide = d.copyWide; break;
    case SettingsField::SnapStride: snapStride = d.snapStride; break;
    case SettingsField::HostCacheGib: hostCacheGib.clear(); break;
    case SettingsField::CopyCorpusMib: copyCorpusMib.clear(); break;
    case SettingsField::KvDisk: kvDisk = d.kvDisk; break;
    case SettingsField::KvDiskGib: kvDiskGib.clear(); break;
    case SettingsField::QsaKey16: qsaKey16 = d.qsaKey16; break;
    case SettingsField::PromptSliceMs: promptSlices = d.promptSlices; break;
    case SettingsField::AgentSliceMs: agentSlices = d.agentSlices; break;
    case SettingsField::Ultra: ultra = d.ultra; break;
    case SettingsField::UltraAccept:
    case SettingsField::UltraAcceptSampled:
    case SettingsField::Gdn16: {
        const size_t part = static_cast<size_t>(*ultraPartOf(field));
        ultraParts[part] = d.ultraParts[part];
        break;
    }
    }
}

std::string SettingsForm::problem(SettingsField field, const SideFileCheck& sideFile) const
{
    switch (field) {
    case SettingsField::Port:
        if (!inRange(port, L::kPortMin, L::kPortMax))
            return "Enter a whole number from 1 to 65535.";
        return {};
    case SettingsField::ApiKey:
        if (hasSpaceOrControl(apiKey))
            return "A key cannot have spaces in it.";
        if (static_cast<int>(apiKey.size()) > L::kTextMaxLength)
            return tooLong();
        return {};
    case SettingsField::AllowedHosts:
        for (const std::string& host : splitList(allowedHosts)) {
            if (hasSpaceOrControl(host) || static_cast<int>(host.size()) > L::kTextMaxLength)
                return "Enter host names separated by commas, such as nibbler.local.";
        }
        return {};
    case SettingsField::TrustedOrigins:
        for (const std::string& origin : splitList(trustedOrigins)) {
            const bool web = origin == "*" || origin.rfind("http://", 0) == 0
                          || origin.rfind("https://", 0) == 0;
            if (!web || hasSpaceOrControl(origin)
                || static_cast<int>(origin.size()) > L::kTextMaxLength)
                return "Enter web page origins separated by commas, such as https://example.com.";
        }
        return {};
    case SettingsField::Ctx:
        if (!inRange(ctx, L::kCtxMin, L::kCtxMax))
            return "Enter a whole number of tokens from 256 to 1048576.";
        return {};
    case SettingsField::Slots:
        if (!inRange(slots, L::kSlotsMin, L::kSlotsMax))
            return "Enter a whole number from 1 to 32.";
        return {};
    case SettingsField::KvGib: {
        if (kvAuto)
            return {};
        const std::optional<double> gib = decimalNumber(kvGib);
        if (!gib || *gib < L::kKvGibMin || *gib > L::kKvGibMax)
            return "Enter a number of GiB from 0.5 to 64, or leave it empty.";
        return {};
    }
    case SettingsField::Snapshots:
        if (!trimmed(snapshots).empty() && !inRange(snapshots, 0, L::kSnapshotsMax))
            return "Enter a whole number from 0 to " + std::to_string(L::kSnapshotsMax)
                 + ", or leave it empty.";
        return {};
    case SettingsField::HostCacheGib: {
        if (trimmed(hostCacheGib).empty())
            return {};
        const std::optional<double> gib = decimalNumber(hostCacheGib);
        if (!gib || *gib < 0 || *gib > L::kHostCacheGibMax)
            return "Enter a number of GiB from 0 to 32, or leave it empty.";
        return {};
    }
    case SettingsField::CopyCorpusMib:
        if (!trimmed(copyCorpusMib).empty() && !inRange(copyCorpusMib, 0, L::kCopyCorpusMibMax))
            return "Enter a whole number of MiB from 0 to " + std::to_string(L::kCopyCorpusMibMax)
                 + ", or leave it empty.";
        return {};
    case SettingsField::W4File: {
        const std::string path = unquoted(w4File);
        if (path.empty())
            return {};
        if (!isFullPath(path) || hasControl(path))
            return kW4PathExample;
        // A checkpoint's shard is a .safetensors too: the size tells it
        // from the side file, and a folder is taken as the file in it.
        return sideFile.check(path).problem;
    }
    case SettingsField::ImageMaxPixels:
        if (!trimmed(imageMaxPixels).empty()
            && !inRange(imageMaxPixels, L::kImagePixelsMin, L::kImagePixelsMax))
            return "Enter a whole number of pixels from 65536 to 4194304, or leave it empty.";
        return {};
    case SettingsField::ImageCacheMib:
        if (!trimmed(imageCacheMib).empty()
            && !inRange(imageCacheMib, L::kImageCacheMibMin, L::kImageCacheMibMax))
            return "Enter a whole number of MiB from 16 to 65536, or leave it empty.";
        return {};
    case SettingsField::KvDiskGib: {
        // Its row shows only with the switch on, as the n-gram page cache's.
        if (!kvDisk || trimmed(kvDiskGib).empty())
            return {};
        const std::optional<double> gib = decimalNumber(kvDiskGib);
        if (!gib || *gib <= 0 || *gib > L::kKvDiskGibMax)
            return "Enter a number of GiB above 0 and up to 1024, or leave it empty.";
        return {};
    }
    case SettingsField::NgramCacheMib:
        // Its row shows only with the table on the SSD: off, what it holds
        // is not held against Save.
        if (ngramSsd && !trimmed(ngramCacheMib).empty()
            && !inRange(ngramCacheMib, L::kNgramCacheMibMin, L::kNgramCacheMibMax))
            return "Enter a whole number of MiB from 64 to 65536, or leave it empty.";
        return {};
    case SettingsField::ThinkingLoop:
        if (!trimmed(thinkingLoop).empty() && !inRange(thinkingLoop, 0, L::kThinkingLoopMax))
            return "Enter a whole number from 0 to 65536, or leave it empty.";
        return {};
    case SettingsField::AnswerRoom:
        if (!trimmed(answerRoom).empty()
            && !inRange(answerRoom, L::kAnswerRoomMin, L::kAnswerRoomMax))
            return "Enter a whole number from -1 to 1048576, or leave it empty.";
        return {};
    case SettingsField::Alias: {
        const std::string name = trimmed(alias);
        if (hasSpaceOrControl(name))
            return "A model name cannot have spaces in it.";
        if (static_cast<int>(name.size()) > L::kTextMaxLength)
            return tooLong();
        return {};
    }
    case SettingsField::Lan:
    case SettingsField::PromptK8:
    case SettingsField::Images:
    case SettingsField::ImageFetch:
    case SettingsField::ImageFetchPrivate:
    case SettingsField::UnknownCallsAsText:
    case SettingsField::PromptChunk:
    case SettingsField::Kv8:
    case SettingsField::KvOnDemand:
    case SettingsField::KvDisk:
    case SettingsField::PromptK8Min:
    case SettingsField::CopyWide:
    case SettingsField::SnapStride:
    case SettingsField::QsaKey16:
    case SettingsField::TablesGpu:
    case SettingsField::NgramSsd:
    case SettingsField::NgramBits:
    case SettingsField::W4:
    case SettingsField::PromptSliceMs:
    case SettingsField::AgentSliceMs:
    case SettingsField::Ultra:
    case SettingsField::UltraAccept:
    case SettingsField::UltraAcceptSampled:
    case SettingsField::Gdn16:
        return {};
    }
    return {};
}

std::string SettingsForm::caution(SettingsField field) const
{
    if (field == SettingsField::ApiKey && lan && apiKey.empty())
        return "Without a key, anyone on your network can use the server.";
    if (field == SettingsField::PromptChunk && !largePromptChunks && promptChunk > 0
        && promptChunk != L::kPromptChunkLarge)
        return "settings.json sets chunks of " + std::to_string(promptChunk) + " tokens rather than "
             + std::to_string(L::kPromptChunkDefault) + "; kept while this is off.";
    if (field == SettingsField::PromptSliceMs && promptSlices && promptSliceMs > 0
        && promptSliceMs != L::kPromptSliceMs)
        return "settings.json sets " + std::to_string(promptSliceMs) + " ms rather than "
             + std::to_string(L::kPromptSliceMs) + "; kept while this is on.";
    if (field == SettingsField::AgentSliceMs && agentSlices) {
        // The server gives agents their own slice only where it is the
        // longer one.
        if (sliceOf(promptSlices, promptSliceMs) >= sliceOf(agentSlices, agentSliceMs))
            return "No effect while \"Agents: read long prompts in slices\" is on.";
        if (agentSliceMs > 0 && agentSliceMs != L::kPromptSliceMs)
            return "settings.json sets " + std::to_string(agentSliceMs) + " ms rather than "
                 + std::to_string(L::kPromptSliceMs) + "; kept while this is on.";
    }
    return {};
}

bool SettingsForm::valid(const SideFileCheck& sideFile) const
{
    for (const SettingsField field : allFields())
        if (!problem(field, sideFile).empty())
            return false;
    return true;
}

std::string SettingsForm::kvDiskFolder() const
{
    const std::string kept = unquoted(kvDiskDir);
    return kept.empty() ? Paths::toNative(ServerLayout::defaultKvDiskDir()) : kept;
}

std::string SettingsForm::w4Path() const
{
    return unquoted(w4File);
}

void SettingsForm::resolveW4File(const SideFileCheck& sideFile)
{
    const std::string path = w4Path();
    if (path.empty() || !problem(SettingsField::W4File, sideFile).empty())
        return;
    const SideFileCheck::Result found = sideFile.check(path);
    if (found.ok() && found.file != path)
        w4File = found.file;
}

ServerSettings SettingsForm::toSettings(const ServerSettings& base) const
{
    ServerSettings s = base;
    const auto ok = [this](SettingsField field) { return problem(field).empty(); };

    if (ok(SettingsField::Port))
        s.port = static_cast<int>(*wholeNumber(port));
    // The address kept where the choice is the same as it was: an address
    // of its own (one network card's) stays.
    s.listen = lan == !isLocalOnly(listen) ? listen : (lan ? "0.0.0.0" : "127.0.0.1");
    if (ok(SettingsField::ApiKey))
        s.apiKey = apiKey;
    if (ok(SettingsField::AllowedHosts))
        s.allowedHosts = splitList(allowedHosts);
    if (ok(SettingsField::TrustedOrigins))
        s.trustedOrigins = splitList(trustedOrigins);
    if (ok(SettingsField::Ctx))
        s.ctx = static_cast<int>(*wholeNumber(ctx));
    if (ok(SettingsField::Slots))
        s.slots = static_cast<int>(*wholeNumber(slots));
    if (ok(SettingsField::KvGib))
        s.kvGib = kvAuto ? 0.0 : *decimalNumber(kvGib);
    s.kvOnDemand = kvOnDemand;
    s.w4 = w4;
    if (ok(SettingsField::W4File))
        s.w4File = unquoted(w4File);
    s.promptK8 = promptK8 == "on" || promptK8 == "off" ? promptK8 : std::string();
    s.images = images;
    s.imageFetch = imageFetch;
    s.imageFetchPrivate = imageFetchPrivate;
    const auto optional = [this, &ok](SettingsField field, const std::string& text, auto& target) {
        if (!ok(field))
            return;
        if (trimmed(text).empty())
            target.reset();
        else
            target = static_cast<std::remove_reference_t<decltype(*target)>>(*wholeNumber(text));
    };
    optional(SettingsField::ImageMaxPixels, imageMaxPixels, s.imageMaxPixels);
    optional(SettingsField::ImageCacheMib, imageCacheMib, s.imageCacheMib);
    optional(SettingsField::ThinkingLoop, thinkingLoop, s.thinkingLoop);
    optional(SettingsField::AnswerRoom, answerRoom, s.answerRoom);
    if (ok(SettingsField::Alias))
        s.alias = trimmed(alias);
    s.unknownCallsAsText = unknownCallsAsText;
    s.promptChunk = chunkOf(largePromptChunks, promptChunk);
    s.kv8 = kv8;
    s.promptK8Min = shortPromptsK8 ? std::optional<int>(0) : std::nullopt;
    s.copyWide = copyWide;
    s.snapStride = snapStride;
    if (ok(SettingsField::HostCacheGib))
        s.hostCacheGib = trimmed(hostCacheGib).empty() ? 0.0 : *decimalNumber(hostCacheGib);
    if (ok(SettingsField::CopyCorpusMib))
        s.copyCorpusMib = trimmed(copyCorpusMib).empty() ? 0 : static_cast<int>(*wholeNumber(copyCorpusMib));
    s.kvDiskDir = kvDisk ? kvDiskFolder() : std::string();
    // A size the server takes, or none; anything else (typed, then the
    // switch turned off) keeps what `base` has, as the n-gram page cache.
    if (const std::optional<double> gib = decimalNumber(kvDiskGib); trimmed(kvDiskGib).empty())
        s.kvDiskGib = 0;
    else if (gib && *gib > 0 && *gib <= L::kKvDiskGibMax)
        s.kvDiskGib = *gib;
    s.qsaKey16 = qsaKey16;
    optional(SettingsField::Snapshots, snapshots, s.snapshots);
    s.tablesGpu = tablesGpu;
    s.ngramSsd = ngramSsd;
    // A size the server takes, or none; anything else (typed, then the
    // switch turned off) keeps what `base` has.
    if (trimmed(ngramCacheMib).empty())
        s.ngramCacheMib.reset();
    else if (inRange(ngramCacheMib, L::kNgramCacheMibMin, L::kNgramCacheMibMax))
        s.ngramCacheMib = static_cast<int>(*wholeNumber(ngramCacheMib));
    s.ngramBits = ngramSsd ? L::kNgramBitsDefault : ngramBits;
    s.newDefaults = newDefaults;
    s.promptSliceMs = sliceOf(promptSlices, promptSliceMs);
    s.agentSliceMs = sliceOf(agentSlices, agentSliceMs);
    s.ultra = ultra;
    s.ultraParts = ultraParts;
    return s;
}

const char* SettingsForm::optionOf(SettingsField field)
{
    // What each part's switch exists to say: that part off under Ultra
    // mode.
    if (const std::optional<UltraPart> part = ultraPartOf(field))
        return kUltraParts[static_cast<size_t>(*part)].offOption;
    switch (field) {
    case SettingsField::AllowedHosts: return "--allowed-host";
    case SettingsField::TrustedOrigins: return "--trusted-origin";
    case SettingsField::Images: return "--no-vision";
    case SettingsField::ImageFetch: return "--no-image-fetch";
    case SettingsField::ImageFetchPrivate: return "--image-fetch-private";
    case SettingsField::ImageMaxPixels: return "--image-max-pixels";
    case SettingsField::ImageCacheMib: return "--image-cache-mib";
    case SettingsField::ThinkingLoop: return "--thinking-loop";
    case SettingsField::AnswerRoom: return "--answer-room";
    case SettingsField::Alias: return "--alias";
    case SettingsField::UnknownCallsAsText: return "--unknown-calls-as-text";
    case SettingsField::PromptChunk: return "--prompt-chunk";
    case SettingsField::Kv8: return "--kv8";
    case SettingsField::PromptK8Min: return "--prompt-k8-min";
    case SettingsField::CopyWide: return "--copy-wide";
    case SettingsField::SnapStride: return "--snap-stride";
    case SettingsField::HostCacheGib: return "--host-cache-gib";
    case SettingsField::KvOnDemand: return "--kv-on-demand";
    case SettingsField::KvDisk: return "--kv-disk-dir";
    case SettingsField::KvDiskGib: return "--kv-disk-gib";
    case SettingsField::CopyCorpusMib: return "--copy-corpus";
    case SettingsField::QsaKey16: return "--qsa-key16";
    case SettingsField::Snapshots: return "--snapshots";
    case SettingsField::TablesGpu: return "--tables-gpu";
    case SettingsField::NgramSsd: return "--ngram-ssd";
    case SettingsField::NgramCacheMib: return "--ngram-cache-mib";
    case SettingsField::NgramBits: return "--ngram-bits";
    case SettingsField::W4: return "--no-w4";
    case SettingsField::PromptSliceMs: return "--prompt-slice-ms";
    case SettingsField::AgentSliceMs: return "--agent-slice-ms";
    case SettingsField::Ultra: return "--ultra";
    default: return "";
    }
}

const std::vector<SettingsField>& SettingsForm::allFields()
{
    static const std::vector<SettingsField> fields = {
        SettingsField::Port,           SettingsField::Lan,          SettingsField::ApiKey,
        SettingsField::AllowedHosts,   SettingsField::TrustedOrigins, SettingsField::Ctx,
        SettingsField::Slots,          SettingsField::KvGib,        SettingsField::KvOnDemand,
        SettingsField::Snapshots,
        SettingsField::TablesGpu,      SettingsField::NgramSsd,     SettingsField::NgramCacheMib,
        SettingsField::NgramBits,      SettingsField::W4,           SettingsField::W4File,
        SettingsField::PromptK8,       SettingsField::PromptChunk,  SettingsField::Kv8,
        SettingsField::PromptK8Min,    SettingsField::CopyWide,     SettingsField::SnapStride,
        SettingsField::HostCacheGib,   SettingsField::KvDisk,       SettingsField::KvDiskGib,
        SettingsField::CopyCorpusMib,  SettingsField::QsaKey16,
        SettingsField::PromptSliceMs,  SettingsField::AgentSliceMs, SettingsField::Ultra,
        SettingsField::UltraAccept,    SettingsField::UltraAcceptSampled, SettingsField::Gdn16,
        SettingsField::Images,         SettingsField::ImageFetch,   SettingsField::ImageFetchPrivate,
        SettingsField::ImageMaxPixels, SettingsField::ImageCacheMib, SettingsField::ThinkingLoop,
        SettingsField::AnswerRoom,     SettingsField::Alias,        SettingsField::UnknownCallsAsText,
    };
    return fields;
}

std::optional<UltraPart> SettingsForm::ultraPartOf(SettingsField field)
{
    for (size_t i = 0; i < kUltraPartCount; ++i)
        if (kUltraFields[i] == field)
            return static_cast<UltraPart>(i);
    return std::nullopt;
}

SettingsField SettingsForm::fieldOf(UltraPart part)
{
    return kUltraFields[static_cast<size_t>(part)];
}

namespace {

// The Performance card's switches, as one value to compare and to set.
struct PerformanceSwitches {
    bool promptK8, largePromptChunks, kv8, shortPromptsK8, copyWide, snapStride, qsaKey16;
    bool operator==(const PerformanceSwitches&) const = default;
};

PerformanceSwitches switchesOf(const SettingsForm& f)
{
    return { f.promptK8 != "off", f.largePromptChunks, f.kv8, f.shortPromptsK8, f.copyWide, f.snapStride,
             f.qsaKey16 };
}

// The preset for the server and the tables `form` is for.
PerformanceSwitches switchesFor(PerformancePreset preset, const SettingsForm& form)
{
    const PerformanceSwitches d = switchesOf(form.ownDefaults());
    PerformanceSwitches s = d;
    switch (preset) {
    case PerformancePreset::Reading:
        // Everything that reads prompts faster; the 8-bit path for short
        // prompts too is for testing, so it stays off.
        s.promptK8 = s.largePromptChunks = s.kv8 = s.snapStride = true;
        break;
    case PerformancePreset::Writing:
        s.qsaKey16 = true;
        break;
    case PerformancePreset::Editing:
        s.copyWide = s.qsaKey16 = true;
        break;
    case PerformancePreset::Everything:
        s = { true, true, true, true, true, true, true };
        break;
    case PerformancePreset::Default:
    case PerformancePreset::Custom:
        break;
    }
    return s;
}

} // namespace

PerformancePreset SettingsForm::performancePreset() const
{
    const PerformanceSwitches now = switchesOf(*this);
    for (const PerformancePreset preset : performancePresets())
        if (preset != PerformancePreset::Custom && switchesFor(preset, *this) == now)
            return preset;
    return PerformancePreset::Custom;
}

void SettingsForm::applyPerformancePreset(PerformancePreset preset)
{
    if (preset == PerformancePreset::Custom)
        return;
    const PerformanceSwitches s = switchesFor(preset, *this);
    // On is the server's own default for the 8-bit prompt path: its key
    // left out of settings.json, as the page's switch does it.
    promptK8 = s.promptK8 ? std::string() : std::string("off");
    largePromptChunks = s.largePromptChunks;
    kv8 = s.kv8;
    shortPromptsK8 = s.shortPromptsK8;
    copyWide = s.copyWide;
    snapStride = s.snapStride;
    qsaKey16 = s.qsaKey16;
}

const std::vector<PerformancePreset>& SettingsForm::performancePresets()
{
    static const std::vector<PerformancePreset> all = {
        PerformancePreset::Default, PerformancePreset::Reading, PerformancePreset::Writing,
        PerformancePreset::Editing, PerformancePreset::Everything, PerformancePreset::Custom,
    };
    return all;
}

const char* SettingsForm::presetName(PerformancePreset preset)
{
    switch (preset) {
    case PerformancePreset::Default: return "Default";
    case PerformancePreset::Reading: return "Faster reading";
    case PerformancePreset::Writing: return "Faster writing";
    case PerformancePreset::Editing: return "Faster editing";
    case PerformancePreset::Everything: return "Everything on";
    case PerformancePreset::Custom: return "Custom";
    }
    return "";
}

void SettingsForm::apply64GbSettings()
{
    // The server's docs/memory.md's start for 64 GB: the settings the form
    // takes from it, the rest left as they are.
    const SettingsForm recipe = fromSettings(ServerMemory::sixtyFourGbSettings());
    setTablesGpu(recipe.tablesGpu);
    ctx = recipe.ctx;
    slots = recipe.slots;
    kv8 = recipe.kv8;
    kvAuto = recipe.kvAuto;
    kvGib = recipe.kvGib;
    images = recipe.images;
    snapshots = recipe.snapshots;
    largePromptChunks = recipe.largePromptChunks;
    promptChunk = recipe.promptChunk;
    imageCacheMib = recipe.imageCacheMib;
}

bool SettingsForm::has64GbSettings() const
{
    // As the server would be started: what is typed, read as it is saved.
    const ServerSettings now = toSettings();
    const ServerSettings recipe = ServerMemory::sixtyFourGbSettings();
    // Pictures off is the recipe's leaner choice: the picture cache is then
    // no matter.
    return valid() && now.tablesGpu == recipe.tablesGpu && now.ctx == recipe.ctx && now.slots == recipe.slots
           && now.kv8 == recipe.kv8 && now.kvGib == recipe.kvGib
           && (!now.images || (now.images == recipe.images && now.imageCacheMib == recipe.imageCacheMib))
           && now.snapshots == recipe.snapshots && now.promptChunk == recipe.promptChunk;
}

} // namespace nibbler
