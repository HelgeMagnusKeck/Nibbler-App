#pragma once

#include "SideFileCheck.h"
#include "server/ServerLayout.h"

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace nibbler {

// The Performance card's presets: each sets every switch of the card (the
// RAM for evicted conversations aside, an amount the user picks; the
// prompt slices, both kinds, which trade one request's speed for the
// others' and are a matter of how many run at once, not of what they do;
// the copy corpus, which lets one user's speed hint at another's text; the
// conversations kept on disk across a restart, which hold what users wrote;
// and Ultra mode, which changes the written text: choices no preset makes
// for the user). Custom is what any other mix of them is.
enum class PerformancePreset {
    // The server's own defaults.
    Default,
    // Every option that makes prompts read faster.
    Reading,
    // Writing new code faster: the 16-bit attention index, on the
    // defaults (wide copy rounds do nothing for new code).
    Writing,
    // Edits and rewrites faster: wide copy rounds, which check long
    // verbatim stretches 128 tokens a step, and the 16-bit attention
    // index, on the defaults.
    Editing,
    // Every switch of the presets on.
    Everything,
    Custom,
};

// The settings page's fields, one for each row.
enum class SettingsField {
    Port,
    Lan,
    ApiKey,
    AllowedHosts,
    TrustedOrigins,
    Ctx,
    Slots,
    KvGib,
    KvOnDemand,
    Snapshots,
    TablesGpu,
    NgramSsd,
    NgramCacheMib,
    NgramBits,
    W4,
    W4File,
    PromptK8,
    PromptChunk,
    Kv8,
    PromptK8Min,
    CopyWide,
    SnapStride,
    HostCacheGib,
    // The conversations kept across a restart (kvDiskDir), and the most
    // their folder holds (kvDiskGib; its row shows only with the switch on).
    KvDisk,
    KvDiskGib,
    CopyCorpusMib,
    QsaKey16,
    PromptSliceMs,
    AgentSliceMs,
    Ultra,
    // Ultra mode's parts (kUltraParts, ultraPartOf()), a switch each.
    UltraAccept,
    UltraAcceptSampled,
    Gdn16,
    Images,
    ImageFetch,
    ImageFetchPrivate,
    ImageMaxPixels,
    ImageCacheMib,
    ThinkingLoop,
    AnswerRoom,
    Alias,
    UnknownCallsAsText,
};

// The server's settings as the settings page holds them while they are
// edited: what can be typed as the text typed, what is switched as a
// switch. It reads them from ServerSettings, says what is wrong with each
// field against what the server takes (ServerLimits), and makes
// ServerSettings of them again.
//
// An empty optional field is the server's own default, and leaves its key
// out of settings.json.
struct SettingsForm {
    // ---- network ----
    std::string port;
    // Answering the local network (0.0.0.0) rather than this PC only.
    bool lan = false;
    // The address the settings had, kept while `lan` says the same of it.
    std::string listen = "127.0.0.1";
    std::string apiKey;
    // Comma-separated.
    std::string allowedHosts;
    std::string trustedOrigins;
    // ---- the model and its memory ----
    std::string ctx;
    std::string slots;
    // The server sizes the cache; `kvGib` is kept for when it is off.
    bool kvAuto = true;
    std::string kvGib;
    // The cache takes GPU memory as conversations need it (kvOnDemand).
    bool kvOnDemand = false;
    // Resume points of the conversation cache; empty is the server's own
    // choice (snapshots).
    std::string snapshots;
    // The lookup tables in the GPU's share (tablesGpu): experimental, for
    // PCs with 64 GB.
    bool tablesGpu = false;
    // The n-gram table on the SSD behind a page cache of plain RAM
    // (ngramSsd), and that cache in MiB, empty for the server's own
    // (ngramCacheMib; its row shows only with the switch on).
    bool ngramSsd = false;
    std::string ngramCacheMib;
    // The bits that table is kept in (ngramBits), one of
    // ServerLimits::kNgramBits. No choice with the table on the SSD, where
    // it stays as it is in the files: what was picked is kept here for when
    // that is off again, and the settings are given the default.
    int ngramBits = 8;
    // The dense W4 side file used at all (w4); on by default.
    bool w4 = true;
    std::string w4File;
    // "", "on" or "off".
    std::string promptK8;
    // Long prompts read in the larger chunks (ServerLimits::kPromptChunkLarge);
    // the chunk settings.json had, kept while the switch says the same of
    // it (a smaller one, as the settings for 64 GB may set, while it is
    // off), as `listen` is kept while `lan` does (0 for the server's own).
    bool largePromptChunks = false;
    int promptChunk = 0;
    // The conversation cache as 8-bit codes.
    bool kv8 = false;
    // Every prompt read on the 8-bit path, not only the long ones
    // (promptK8Min 0).
    bool shortPromptsK8 = false;
    // Wide copy rounds: up to 128 rows verified after a copy from the
    // prompt (copyWide).
    bool copyWide = false;
    // Snapshots along long reads, for new questions about the same long
    // document (snapStride).
    bool snapStride = false;
    // GiB of Windows RAM for the conversations the GPU's cache evicts;
    // empty or 0 is off (hostCacheGib).
    std::string hostCacheGib;
    // The cached conversations kept across a restart (kvDiskDir): the
    // folder settings.json had, kept while the switch is on, as `listen` is
    // kept while `lan` says the same of it; empty, or the switch turned on
    // from off, is ServerLayout::defaultKvDiskDir(). The most it holds in
    // GiB, empty for the server's own (kvDiskGib), kept while it is off.
    bool kvDisk = false;
    std::string kvDiskDir;
    std::string kvDiskGib;
    // The folder `kvDisk` saves to: the one kept, or the default one.
    std::string kvDiskFolder() const;
    // MiB of RAM for the copy corpus, drafts from earlier requests; empty
    // or 0 is off (copyCorpusMib).
    std::string copyCorpusMib;
    // Writing's attention picked from a 16-bit copy of the index
    // (qsaKey16).
    bool qsaKey16 = false;
    // Long prompts read in slices of ServerLimits::kPromptSliceMs while
    // others write (promptSliceMs), for many agents at once; the number
    // settings.json had, kept while the switch says the same of it, as
    // `listen` is kept while `lan` does (0 where it had none).
    bool promptSlices = false;
    int promptSliceMs = 0;
    // The same while only unwatched requests write (agentSliceMs), kept
    // the same way.
    bool agentSlices = false;
    int agentSliceMs = 0;
    // Ultra mode (ultra): faster writing for text that changes a little.
    // Not the presets': a choice about the text, not about the kind of
    // work.
    bool ultra = false;
    // Its parts, by UltraPart (ultraParts), each on by default. Their
    // switches show only under Ultra mode; kept while it is off, as the
    // n-gram page cache is with its table in memory.
    UltraParts ultraParts = kAllUltraPartsOn;
    // ---- pictures ----
    bool images = true;
    bool imageFetch = true;
    // Picture links to any address, the local network's too
    // (imageFetchPrivate).
    bool imageFetchPrivate = false;
    std::string imageMaxPixels;
    std::string imageCacheMib;
    // ---- thinking ----
    std::string thinkingLoop;
    std::string answerRoom;
    // ---- compatibility ----
    std::string alias;
    // Calls to tools the request does not offer sent as text
    // (unknownCallsAsText).
    bool unknownCallsAsText = false;
    // ---- which server the settings are for ----
    // One with the newer defaults (ServerSettings::newDefaults): kv8, wide
    // copy rounds, snapshot stride and the 16-bit index copy on unless
    // turned off. No row of its own; it decides what each switch's default
    // is.
    bool newDefaults = false;

    static SettingsForm fromSettings(const ServerSettings& settings);
    // What a settings.json with none of the keys gives: for an older
    // server, or for one with the newer defaults and the lookup tables in
    // the GPU share or not.
    static SettingsForm defaults(bool newDefaults = false, bool tablesGpu = false);
    // The defaults for this form's server and tables.
    SettingsForm ownDefaults() const;
    // The lookup tables in the share or not: with the newer defaults the
    // wide copy rounds and the index copy go off with them, and on again
    // without, where they are at the default.
    void setTablesGpu(bool on);

    // Whether `field` is at its default; puts it back to it.
    bool isDefault(SettingsField field) const;
    void resetField(SettingsField field);

    // What is wrong with `field` as it stands, in a sentence; empty where
    // nothing is. `sideFile` looks at the W4 file's path -- a file, which
    // has to have the side file's size where models.json gives it, or a
    // folder that holds the side file (SideFileCheck::check) -- where it
    // looks at the disk; without that only the path's text is checked.
    std::string problem(SettingsField field, const SideFileCheck& sideFile = {}) const;
    // What is worth saying of `field` though it can be saved so: the local
    // network without a key; a smaller prompt chunk, or prompt slices of
    // another length, that settings.json has and the switch keeps; agents'
    // slices no longer than the slices every writer gets, which leave them
    // nothing to do.
    std::string caution(SettingsField field) const;
    // Every field without a problem.
    bool valid(const SideFileCheck& sideFile = {}) const;
    // The W4 file's path as typed, without the quotes Explorer's "Copy as
    // path" puts round it; empty for the models folder's.
    std::string w4Path() const;
    // A W4 file typed as its folder becomes the side file's path in it,
    // which is what is saved (the server's --w4-file takes a file); any
    // other path stays as it is.
    void resolveW4File(const SideFileCheck& sideFile);

    // The settings the form says. Of a valid form; a field with a problem
    // keeps what `base` has.
    ServerSettings toSettings(const ServerSettings& base = ServerSettings()) const;

    bool operator==(const SettingsForm&) const = default;

    // The server option `field` is passed as ("--no-vision"), for asking
    // whether the server takes it; empty for those every server takes and
    // for the one that is no option (PromptK8, an environment variable).
    static const char* optionOf(SettingsField field);
    // Every field, in the page's order.
    static const std::vector<SettingsField>& allFields();
    // The part of Ultra mode a field's switch stands for; none for the
    // other fields. And the other way round.
    static std::optional<UltraPart> ultraPartOf(SettingsField field);
    static SettingsField fieldOf(UltraPart part);

    // ---- the Performance card's presets ----
    // The preset the switches match; Custom for none.
    PerformancePreset performancePreset() const;
    // Sets the switches as `preset` has them; Custom changes nothing.
    void applyPerformancePreset(PerformancePreset preset);
    // The presets in the drop-down's order, and their names there.
    static const std::vector<PerformancePreset>& performancePresets();
    static const char* presetName(PerformancePreset preset);

    // ---- the settings for PCs with 64 GB (experimental) ----
    // The server's docs/memory.md, "64 GB machines": the lookup tables in
    // the GPU's share (which needs a 48 GB share), 80K tokens of context,
    // one request at once, the 8-bit conversation cache of 1 GiB, prompt
    // chunks of 4,096 tokens, 8 resume points, pictures with a 32 MiB
    // cache. Applying them sets those fields and no other; whether the
    // form has them all, pictures off (the leaner choice) counting as
    // theirs too.
    void apply64GbSettings();
    bool has64GbSettings() const;
};

} // namespace nibbler
