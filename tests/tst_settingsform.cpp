#define NIBBLER_TEST_SUITE "TestSettingsForm"
#include "NibblerTest.h"

#include "app/SettingsForm.h"
#include "core/utils/Paths.h"
#include "server/ServerMemory.h"

#include <algorithm>
#include <functional>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

// The settings page's form: what it reads of the server's settings, what
// it says is wrong with each field against what the server takes, and the
// settings it makes of them again -- an empty optional field the server's
// own default, its key left out of settings.json.

using namespace nibbler;

namespace {

// One field set to `text` either is taken or is refused with `message`.
struct Case {
    SettingsField field;
    const char* text;
    // Empty: taken.
    const char* message;
};

std::string& textOf(SettingsForm& form, SettingsField field)
{
    switch (field) {
    case SettingsField::Port: return form.port;
    case SettingsField::ApiKey: return form.apiKey;
    case SettingsField::AllowedHosts: return form.allowedHosts;
    case SettingsField::TrustedOrigins: return form.trustedOrigins;
    case SettingsField::Ctx: return form.ctx;
    case SettingsField::Slots: return form.slots;
    case SettingsField::KvGib: return form.kvGib;
    case SettingsField::Snapshots: return form.snapshots;
    case SettingsField::HostCacheGib: return form.hostCacheGib;
    case SettingsField::CopyCorpusMib: return form.copyCorpusMib;
    case SettingsField::UltraAccept: return form.ultraAccept;
    case SettingsField::UltraAcceptSampled: return form.ultraAcceptSampled;
    case SettingsField::NgramCacheMib: return form.ngramCacheMib;
    case SettingsField::W4File: return form.w4File;
    case SettingsField::ImageMaxPixels: return form.imageMaxPixels;
    case SettingsField::ImageCacheMib: return form.imageCacheMib;
    case SettingsField::ThinkingLoop: return form.thinkingLoop;
    case SettingsField::AnswerRoom: return form.answerRoom;
    case SettingsField::Alias: return form.alias;
    default: return form.promptK8;
    }
}

void checkCases(const std::vector<Case>& cases)
{
    for (const Case& c : cases) {
        NIBBLER_DATA_ROW(std::to_string(static_cast<int>(c.field)) + " = '" + c.text + "'");
        SettingsForm form = SettingsForm::defaults();
        form.kvAuto = c.field != SettingsField::KvGib;
        textOf(form, c.field) = c.text;
        NIBBLER_COMPARE(form.problem(c.field), std::string(c.message));
        NIBBLER_COMPARE(form.valid(), std::string(c.message).empty());
    }
}

// Every setting away from its default.
ServerSettings everythingSet()
{
    ServerSettings s;
    s.port = 9000;
    s.ctx = 65536;
    s.slots = 4;
    s.listen = "0.0.0.0";
    s.apiKey = "secret-key";
    s.kvGib = 12.5;
    // A full path as the platform writes one.
#ifdef _WIN32
    s.w4File = "D:\\Models\\dense-nvfp4.safetensors";
#else
    s.w4File = "/home/me/models/w4/dense-nvfp4.safetensors";
#endif
    s.alias = "my-model";
    s.unknownCallsAsText = true;
    s.images = false;
    s.imageFetch = false;
    s.imageFetchPrivate = true;
    s.imageMaxPixels = 1048576;
    s.imageCacheMib = 256;
    s.thinkingLoop = 0;
    s.answerRoom = -1;
    s.allowedHosts = { "nibbler.local", "my-pc" };
    s.trustedOrigins = { "https://example.com" };
    s.promptK8 = "off";
    s.promptChunk = 16384;
    s.kv8 = true;
    s.promptK8Min = 0;
    s.copyWide = true;
    s.snapStride = true;
    s.hostCacheGib = 8;
    s.qsaKey16 = true;
    s.snapshots = 16;
    s.tablesGpu = true;
    s.promptSliceMs = 600;
    s.agentSliceMs = 600;
    s.copyCorpusMib = 64;
    // On by default: away from it is off.
    s.w4 = false;
    s.ngramSsd = true;
    s.ngramCacheMib = 2048;
    // The kernel forms, on by default: away from them is the forms before.
    s.k8Tma = false;
    s.qfuse = false;
    s.pickParts = false;
    // Ultra mode on, its 16-bit state turned off under it, its acceptances
    // the user's own.
    s.ultra = true;
    s.gdn16 = false;
    s.ultraAccept = "4,0.2";
    s.ultraAcceptSampled = "0";
    return s;
}

} // namespace

NIBBLER_TEST_CASE(theDefaultsAreTheServers)
{
    const SettingsForm form = SettingsForm::defaults();
    NIBBLER_COMPARE(form.port, std::string("8085"));
    NIBBLER_COMPARE(form.ctx, std::string("196608"));
    NIBBLER_COMPARE(form.slots, std::string("8"));
    NIBBLER_VERIFY(!form.lan);
    NIBBLER_COMPARE(form.listen, std::string("127.0.0.1"));
    NIBBLER_VERIFY(form.kvAuto);
    NIBBLER_COMPARE(form.kvGib, std::string());
    NIBBLER_VERIFY(form.images);
    // Pictures from links: on.
    NIBBLER_VERIFY(form.imageFetch);
    // The server's own prompt chunk, 8192.
    NIBBLER_VERIFY(!form.largePromptChunks);
    // The 16-bit conversation cache.
    NIBBLER_VERIFY(!form.kv8);
    // Short prompts on the 4-bit path, the server's 4096.
    NIBBLER_VERIFY(!form.shortPromptsK8);
    // Narrow copy rounds, the server's own.
    NIBBLER_VERIFY(!form.copyWide);
    // No snapshots along reads, no RAM cache, no index copy: the server's
    // own.
    NIBBLER_VERIFY(!form.snapStride);
    NIBBLER_VERIFY(!form.qsaKey16);
    // The tables pinned; the resume points the server's own choice.
    NIBBLER_VERIFY(!form.tablesGpu);
    // No prompt slices of either kind: the server's own.
    NIBBLER_VERIFY(!form.promptSlices);
    NIBBLER_COMPARE(form.promptSliceMs, 0);
    NIBBLER_VERIFY(!form.agentSlices);
    NIBBLER_COMPARE(form.agentSliceMs, 0);
    // Picture links to public addresses only, unknown tool calls as calls.
    NIBBLER_VERIFY(!form.imageFetchPrivate);
    NIBBLER_VERIFY(!form.unknownCallsAsText);
    // The n-gram table in memory, its page cache the server's own.
    NIBBLER_VERIFY(!form.ngramSsd);
    // The kernel forms of 2026-12-21 all on.
    NIBBLER_VERIFY(form.k8Tma && form.qfuse && form.pickParts);
    // Ultra mode off, the 16-bit state the server's own: their keys left
    // out.
    NIBBLER_VERIFY(!form.ultra);
    NIBBLER_VERIFY(!form.gdn16);
    for (const std::string* text :
         { &form.apiKey, &form.allowedHosts, &form.trustedOrigins, &form.w4File, &form.promptK8,
           &form.imageMaxPixels, &form.imageCacheMib, &form.thinkingLoop, &form.answerRoom,
           &form.alias, &form.hostCacheGib, &form.snapshots, &form.ngramCacheMib, &form.copyCorpusMib,
           &form.ultraAccept, &form.ultraAcceptSampled })
        NIBBLER_COMPARE(*text, std::string());
    for (const SettingsField field : SettingsForm::allFields()) {
        NIBBLER_DATA_ROW(std::to_string(static_cast<int>(field)));
        NIBBLER_VERIFY(form.isDefault(field));
        NIBBLER_COMPARE(form.problem(field), std::string());
        NIBBLER_COMPARE(form.caution(field), std::string());
    }
    NIBBLER_VERIFY(form.valid());
    // And make a settings.json with none of the keys.
    NIBBLER_VERIFY(form.toSettings() == ServerSettings());
}

NIBBLER_TEST_CASE(numbersAreHeldToWhatTheServerTakes)
{
    const char* const port = "Enter a whole number from 1 to 65535.";
    const char* const ctx = "Enter a whole number of tokens from 256 to 1048576.";
    const char* const slots = "Enter a whole number from 1 to 32.";
    checkCases({
        { SettingsField::Port, "1", "" },
        { SettingsField::Port, "65535", "" },
        { SettingsField::Port, " 8086 ", "" },
        { SettingsField::Port, "+8086", "" },
        { SettingsField::Port, "0", port },
        { SettingsField::Port, "65536", port },
        { SettingsField::Port, "-1", port },
        { SettingsField::Port, "", port },
        { SettingsField::Port, "80a", port },
        { SettingsField::Port, "8.5", port },
        { SettingsField::Port, "99999999999999999999999", port },
        { SettingsField::Ctx, "256", "" },
        { SettingsField::Ctx, "1048576", "" },
        { SettingsField::Ctx, "255", ctx },
        { SettingsField::Ctx, "1048577", ctx },
        { SettingsField::Ctx, "192K", ctx },
        { SettingsField::Slots, "1", "" },
        { SettingsField::Slots, "32", "" },
        { SettingsField::Slots, "0", slots },
        { SettingsField::Slots, "33", slots },
    });
}

NIBBLER_TEST_CASE(theCacheTakesGibWithAPointOrAComma)
{
    const char* const gib = "Enter a number of GiB from 0.5 to 64, or leave it empty.";
    checkCases({
        { SettingsField::KvGib, "0.5", "" },
        { SettingsField::KvGib, "0,5", "" },
        { SettingsField::KvGib, "64", "" },
        { SettingsField::KvGib, " 12.25 ", "" },
        { SettingsField::KvGib, "0.4", gib },
        { SettingsField::KvGib, "64.5", gib },
        { SettingsField::KvGib, "lots", gib },
        { SettingsField::KvGib, "", gib },
    });
    // Sized by the server, the text is not looked at.
    SettingsForm form = SettingsForm::defaults();
    form.kvGib = "lots";
    NIBBLER_VERIFY(form.kvAuto);
    NIBBLER_COMPARE(form.problem(SettingsField::KvGib), std::string());
    NIBBLER_COMPARE(form.toSettings().kvGib, 0.0);
    // A comma is read as the point.
    form.kvAuto = false;
    form.kvGib = "12,5";
    NIBBLER_COMPARE(form.toSettings().kvGib, 12.5);
    NIBBLER_VERIFY(!form.isDefault(SettingsField::KvGib));
}

// The RAM cache: GiB from 0 to 32, with a point or a comma; empty or 0 is
// off, and leaves the key out.
NIBBLER_TEST_CASE(theRamCacheTakesGibFrom0To32)
{
    const char* const gib = "Enter a number of GiB from 0 to 32, or leave it empty.";
    checkCases({
        { SettingsField::HostCacheGib, "", "" },
        { SettingsField::HostCacheGib, "  ", "" },
        { SettingsField::HostCacheGib, "0", "" },
        { SettingsField::HostCacheGib, "8", "" },
        { SettingsField::HostCacheGib, "0,5", "" },
        { SettingsField::HostCacheGib, " 2.5 ", "" },
        { SettingsField::HostCacheGib, "32", "" },
        { SettingsField::HostCacheGib, "32.5", gib },
        { SettingsField::HostCacheGib, "-1", gib },
        { SettingsField::HostCacheGib, "lots", gib },
        { SettingsField::HostCacheGib, "8 GiB", gib },
    });
    SettingsForm form = SettingsForm::defaults();
    NIBBLER_VERIFY(form.isDefault(SettingsField::HostCacheGib));
    NIBBLER_COMPARE(form.toSettings().hostCacheGib, 0.0);
    // 0 typed is off, as nothing typed.
    form.hostCacheGib = "0";
    NIBBLER_VERIFY(form.isDefault(SettingsField::HostCacheGib));
    NIBBLER_VERIFY(form.toSettings() == ServerSettings());
    // A comma is read as the point; nothing else moves.
    form.hostCacheGib = "8,5";
    NIBBLER_VERIFY(!form.isDefault(SettingsField::HostCacheGib));
    ServerSettings on = form.toSettings();
    NIBBLER_COMPARE(on.hostCacheGib, 8.5);
    on.hostCacheGib = 0;
    NIBBLER_VERIFY(on == ServerSettings());
    // Shown as the server reads it.
    ServerSettings eight;
    eight.hostCacheGib = 8;
    NIBBLER_COMPARE(SettingsForm::fromSettings(eight).hostCacheGib, std::string("8"));
    // More than the page offers, from the file: shown, and asked to be
    // changed before it is saved; what was saved stays meanwhile.
    ServerSettings more;
    more.hostCacheGib = 48;
    SettingsForm fromFile = SettingsForm::fromSettings(more);
    NIBBLER_COMPARE(fromFile.hostCacheGib, std::string("48"));
    NIBBLER_COMPARE(fromFile.problem(SettingsField::HostCacheGib), std::string(gib));
    NIBBLER_COMPARE(fromFile.toSettings(more).hostCacheGib, 48.0);
    // Back to the default: empty, off.
    form.resetField(SettingsField::HostCacheGib);
    NIBBLER_COMPARE(form.hostCacheGib, std::string());
    NIBBLER_COMPARE(form.toSettings(eight).hostCacheGib, 0.0);
}

// The copy corpus: a whole number of MiB from 0 to 4096; empty or 0 is
// off, and leaves the key out. Not one of the presets'.
NIBBLER_TEST_CASE(theCopyCorpusTakesMibFrom0To4096)
{
    const char* const mib = "Enter a whole number of MiB from 0 to 4096, or leave it empty.";
    checkCases({
        { SettingsField::CopyCorpusMib, "", "" },
        { SettingsField::CopyCorpusMib, "  ", "" },
        { SettingsField::CopyCorpusMib, "0", "" },
        { SettingsField::CopyCorpusMib, "1", "" },
        { SettingsField::CopyCorpusMib, " 64 ", "" },
        { SettingsField::CopyCorpusMib, "4096", "" },
        { SettingsField::CopyCorpusMib, "4097", mib },
        { SettingsField::CopyCorpusMib, "-1", mib },
        { SettingsField::CopyCorpusMib, "1.5", mib },
        { SettingsField::CopyCorpusMib, "64 MiB", mib },
    });
    SettingsForm form = SettingsForm::defaults();
    NIBBLER_VERIFY(form.isDefault(SettingsField::CopyCorpusMib));
    NIBBLER_COMPARE(form.toSettings().copyCorpusMib, 0);
    // 0 typed is off, as nothing typed.
    form.copyCorpusMib = "0";
    NIBBLER_VERIFY(form.isDefault(SettingsField::CopyCorpusMib));
    NIBBLER_VERIFY(form.toSettings() == ServerSettings());
    form.copyCorpusMib = " 64 ";
    NIBBLER_VERIFY(!form.isDefault(SettingsField::CopyCorpusMib));
    const ServerSettings on = form.toSettings();
    NIBBLER_COMPARE(on.copyCorpusMib, 64);
    {
        ServerSettings rest = on;
        rest.copyCorpusMib = 0;
        NIBBLER_VERIFY(rest == ServerSettings());
    }
    NIBBLER_COMPARE(SettingsForm::fromSettings(on).copyCorpusMib, std::string("64"));
    // A number with a problem keeps what was saved.
    form.copyCorpusMib = "lots";
    NIBBLER_COMPARE(form.toSettings(on).copyCorpusMib, 64);
    // Back to the default: empty, off.
    form.resetField(SettingsField::CopyCorpusMib);
    NIBBLER_COMPARE(form.copyCorpusMib, std::string());
    NIBBLER_COMPARE(form.toSettings(on).copyCorpusMib, 0);
    // The presets leave it as it is, and match as without it.
    SettingsForm preset = SettingsForm::defaults(true);
    preset.copyCorpusMib = "64";
    NIBBLER_COMPARE(static_cast<int>(preset.performancePreset()), static_cast<int>(PerformancePreset::Default));
    for (const PerformancePreset p : SettingsForm::performancePresets()) {
        NIBBLER_DATA_ROW(SettingsForm::presetName(p));
        preset.applyPerformancePreset(p);
        NIBBLER_COMPARE(preset.copyCorpusMib, std::string("64"));
    }
}

NIBBLER_TEST_CASE(optionalNumbersMayBeLeftEmpty)
{
    const char* const pixels =
        "Enter a whole number of pixels from 65536 to 4194304, or leave it empty.";
    const char* const cache = "Enter a whole number of MiB from 16 to 65536, or leave it empty.";
    const char* const loop = "Enter a whole number from 0 to 65536, or leave it empty.";
    const char* const room = "Enter a whole number from -1 to 1048576, or leave it empty.";
    checkCases({
        { SettingsField::ImageMaxPixels, "", "" },
        { SettingsField::ImageMaxPixels, "  ", "" },
        { SettingsField::ImageMaxPixels, "65536", "" },
        { SettingsField::ImageMaxPixels, "4194304", "" },
        { SettingsField::ImageMaxPixels, "65535", pixels },
        { SettingsField::ImageMaxPixels, "4194305", pixels },
        { SettingsField::ImageCacheMib, "", "" },
        { SettingsField::ImageCacheMib, "16", "" },
        { SettingsField::ImageCacheMib, "65536", "" },
        { SettingsField::ImageCacheMib, "15", cache },
        { SettingsField::ImageCacheMib, "65537", cache },
        // 0 is a value: never end the thinking.
        { SettingsField::ThinkingLoop, "", "" },
        { SettingsField::ThinkingLoop, "0", "" },
        { SettingsField::ThinkingLoop, "65536", "" },
        { SettingsField::ThinkingLoop, "-1", loop },
        { SettingsField::ThinkingLoop, "65537", loop },
        // -1 the server's own rule, 0 no room kept.
        { SettingsField::AnswerRoom, "", "" },
        { SettingsField::AnswerRoom, "-1", "" },
        { SettingsField::AnswerRoom, "0", "" },
        { SettingsField::AnswerRoom, "1048576", "" },
        { SettingsField::AnswerRoom, "-2", room },
        { SettingsField::AnswerRoom, "1048577", room },
    });
    // 0 is not the default: it is passed.
    SettingsForm form = SettingsForm::defaults();
    form.thinkingLoop = "0";
    form.answerRoom = "0";
    NIBBLER_VERIFY(!form.isDefault(SettingsField::ThinkingLoop));
    NIBBLER_VERIFY(!form.isDefault(SettingsField::AnswerRoom));
    const ServerSettings s = form.toSettings();
    NIBBLER_VERIFY(s.thinkingLoop.has_value() && *s.thinkingLoop == 0);
    NIBBLER_VERIFY(s.answerRoom.has_value() && *s.answerRoom == 0);
    // Emptied, the key goes again.
    form.thinkingLoop = " ";
    NIBBLER_VERIFY(!form.toSettings(s).thinkingLoop.has_value());
}

NIBBLER_TEST_CASE(textIsOneLineAndNotTooLong)
{
    const std::string longest(256, 'k');
    const std::string tooLong(257, 'k');
    const char* const atMost = "At most 256 characters.";
    checkCases({
        { SettingsField::ApiKey, "abc-123", "" },
        { SettingsField::ApiKey, longest.c_str(), "" },
        { SettingsField::ApiKey, tooLong.c_str(), atMost },
        { SettingsField::ApiKey, "two words", "A key cannot have spaces in it." },
        { SettingsField::ApiKey, " lead", "A key cannot have spaces in it." },
        { SettingsField::ApiKey, "tab\tin", "A key cannot have spaces in it." },
        // A name's spaces round it are trimmed, not in it.
        { SettingsField::Alias, " my-model ", "" },
        { SettingsField::Alias, "my model", "A model name cannot have spaces in it." },
        { SettingsField::Alias, tooLong.c_str(), atMost },
    });
    SettingsForm form = SettingsForm::defaults();
    form.alias = "  my-model ";
    const ServerSettings s = form.toSettings();
    NIBBLER_COMPARE(s.alias, std::string("my-model"));
}

NIBBLER_TEST_CASE(listsAreSeparatedByCommas)
{
    const char* const hosts = "Enter host names separated by commas, such as nibbler.local.";
    const char* const origins =
        "Enter web page origins separated by commas, such as https://example.com.";
    checkCases({
        { SettingsField::AllowedHosts, "nibbler.local, my-pc ;other", "" },
        { SettingsField::AllowedHosts, "*", "" },
        { SettingsField::AllowedHosts, "two words", hosts },
        { SettingsField::TrustedOrigins, "https://example.com, http://my-pc:3000, *", "" },
        { SettingsField::TrustedOrigins, "example.com", origins },
        { SettingsField::TrustedOrigins, "ftp://example.com", origins },
        { SettingsField::TrustedOrigins, "https://two words", origins },
    });
    SettingsForm form = SettingsForm::defaults();
    form.allowedHosts = "nibbler.local, my-pc ;other";
    form.trustedOrigins = " https://example.com ,";
    ServerSettings s = form.toSettings();
    NIBBLER_COMPARE(s.allowedHosts, (std::vector<std::string> { "nibbler.local", "my-pc", "other" }));
    NIBBLER_COMPARE(s.trustedOrigins, (std::vector<std::string> { "https://example.com" }));
    // Read back, one comma and a space apart.
    NIBBLER_COMPARE(SettingsForm::fromSettings(s).allowedHosts,
                    std::string("nibbler.local, my-pc, other"));
    // Only commas: nothing, the default.
    form.allowedHosts = " , ;";
    NIBBLER_VERIFY(form.isDefault(SettingsField::AllowedHosts));
    NIBBLER_COMPARE(form.toSettings(s).allowedHosts, std::vector<std::string>());
}

NIBBLER_TEST_CASE(theW4FileIsAFullPathToAFile)
{
#ifdef _WIN32
    const char* const full =
        "Enter the full path of the side file or of its folder, such as D:\\Models\\w4\\dense-nvfp4.safetensors.";
    checkCases({
        { SettingsField::W4File, "", "" },
        { SettingsField::W4File, "D:\\Models\\w4.safetensors", "" },
        { SettingsField::W4File, "d:/Models/w4.safetensors", "" },
        { SettingsField::W4File, "\\\\server\\share\\w4.safetensors", "" },
        // As Explorer's "Copy as path" gives it.
        { SettingsField::W4File, "\"D:\\My Models\\w4.safetensors\"", "" },
        { SettingsField::W4File, "w4.safetensors", full },
        { SettingsField::W4File, "D:w4.safetensors", full },
        { SettingsField::W4File, "\\Models\\w4.safetensors", full },
    });
#else
    // From the root, as Linux writes a full path.
    const char* const full = "Enter the full path of the side file or of its folder, such as "
                             "/home/you/models/w4/dense-nvfp4.safetensors.";
    checkCases({
        { SettingsField::W4File, "", "" },
        { SettingsField::W4File, "/home/me/models/w4/dense-nvfp4.safetensors", "" },
        { SettingsField::W4File, "\"/mnt/My Models/w4.safetensors\"", "" },
        { SettingsField::W4File, "w4.safetensors", full },
        { SettingsField::W4File, "models/w4.safetensors", full },
        { SettingsField::W4File, "D:\\Models\\w4.safetensors", full },
    });
#endif

    // Whether the file is there is asked where the page can say.
#ifdef _WIN32
    const std::string typed = "\"D:\\My Models\\w4.safetensors\"";
    const std::string path = "D:\\My Models\\w4.safetensors";
    const std::string relative = "w4.safetensors";
#else
    const std::string typed = "\"/mnt/My Models/w4.safetensors\"";
    const std::string path = "/mnt/My Models/w4.safetensors";
    const std::string relative = "w4.safetensors";
#endif
    SettingsForm form = SettingsForm::defaults();
    int asked = 0;
    std::string askedFor;
    SideFileCheck missing;
    missing.fileSize = [&](const std::string& at) -> std::optional<int64_t> {
        ++asked;
        askedFor = at;
        return std::nullopt;
    };
    missing.filesIn = [](const std::string&) -> std::optional<std::vector<std::string>> { return std::nullopt; };
    SideFileCheck there = missing;
    there.fileSize = [](const std::string&) -> std::optional<int64_t> { return 7; };
    form.w4File = typed;
    NIBBLER_COMPARE(form.problem(SettingsField::W4File, missing), std::string("There is no file at this path."));
    NIBBLER_COMPARE(askedFor, path);
    NIBBLER_VERIFY(!form.valid(missing));
    NIBBLER_VERIFY(form.valid(there));
    NIBBLER_COMPARE(form.w4Path(), path);
    // Saved without its quotes.
    NIBBLER_COMPARE(form.toSettings().w4File, path);
    // Empty is the models folder's, and nothing is looked for.
    asked = 0;
    form.w4File = "  ";
    NIBBLER_COMPARE(form.problem(SettingsField::W4File, missing), std::string());
    NIBBLER_COMPARE(asked, 0);
    NIBBLER_VERIFY(form.isDefault(SettingsField::W4File));
    // Nor where the path is no path.
    form.w4File = relative;
    NIBBLER_COMPARE(form.problem(SettingsField::W4File, missing), std::string(full));
    NIBBLER_COMPARE(asked, 0);
}

namespace {

// A disk with the checkpoint's folder (four shards of 20 GB) and a folder
// with the side file, as the settings page's form is given it.
SideFileCheck diskWithShards(int64_t sideBytes)
{
    static const std::map<std::string, int64_t> files = {
        { "/models/ckpt/model-00001-of-00004.safetensors", 20480480000 },
        { "/models/ckpt/model-00002-of-00004.safetensors", 20480480001 },
        { "/models/side/dense-nvfp4.safetensors", 764667344 },
    };
    const auto key = [](std::string path) {
        for (char& c : path)
            if (c == '\\')
                c = '/';
        // "D:/models/..." on Windows, "/models/..." on Linux: the same.
        if (path.size() > 2 && path[1] == ':')
            path = path.substr(2);
        while (path.size() > 1 && path.back() == '/')
            path.pop_back();
        return path;
    };
    SideFileCheck check;
    check.size = sideBytes;
    check.fileSize = [key](const std::string& path) -> std::optional<int64_t> {
        const auto it = files.find(key(path));
        if (it == files.end())
            return std::nullopt;
        return it->second;
    };
    check.filesIn = [key](const std::string& folder) -> std::optional<std::vector<std::string>> {
        const std::string prefix = key(folder) + "/";
        std::vector<std::string> names;
        for (const auto& [path, bytes] : files)
            if (path.rfind(prefix, 0) == 0)
                names.push_back(path.substr(prefix.size()));
        if (names.empty())
            return std::nullopt;
        return names;
    };
    return check;
}

#ifdef _WIN32
const char* const kRoot = "D:";
#else
const char* const kRoot = "";
#endif

std::string under(const std::string& path)
{
    return Paths::toNative(kRoot + path);
}

} // namespace

// A checkpoint's shard picked as the W4 file: a problem that says it is
// not the side file, by its size, where models.json gives that.
NIBBLER_TEST_CASE(aCheckpointShardIsNoW4File)
{
    const SideFileCheck disk = diskWithShards(764667344);
    SettingsForm form = SettingsForm::defaults();
    form.w4File = under("/models/ckpt/model-00001-of-00004.safetensors");
    NIBBLER_COMPARE(form.problem(SettingsField::W4File, disk),
                    std::string("This is not the W4 side file: it has 20,480,480,000 bytes; dense-nvfp4.safetensors "
                                "has 764,667,344. Checkpoint files don't work here."));
    NIBBLER_VERIFY(!form.valid(disk));
    // Left as it is.
    form.resolveW4File(disk);
    NIBBLER_COMPARE(form.w4File, under("/models/ckpt/model-00001-of-00004.safetensors"));
    // The checkpoint's folder typed: no side file in it.
    form.w4File = under("/models/ckpt");
    NIBBLER_COMPARE(form.problem(SettingsField::W4File, disk),
                    std::string("No W4 side file in this folder: it is dense-nvfp4.safetensors (729 MB). The "
                                "checkpoint's model-*.safetensors files are not a side file."));
    // The side file itself.
    form.w4File = under("/models/side/dense-nvfp4.safetensors");
    NIBBLER_COMPARE(form.problem(SettingsField::W4File, disk), std::string());
    NIBBLER_VERIFY(form.valid(disk));
}

// A folder typed for the W4 file: taken, and saved as the side file in it,
// which is what the server's --w4-file takes.
NIBBLER_TEST_CASE(aW4FolderTypedIsSavedAsTheSideFileInIt)
{
    const SideFileCheck disk = diskWithShards(764667344);
    SettingsForm form = SettingsForm::defaults();
    form.w4File = "\"" + under("/models/side") + "\"";
    NIBBLER_COMPARE(form.problem(SettingsField::W4File, disk), std::string());
    NIBBLER_VERIFY(form.valid(disk));
    form.resolveW4File(disk);
    NIBBLER_COMPARE(form.w4File, under("/models/side/dense-nvfp4.safetensors"));
    NIBBLER_COMPARE(form.toSettings().w4File, under("/models/side/dense-nvfp4.safetensors"));
    // A file stays as it was typed.
    form.w4File = under("/models/side/dense-nvfp4.safetensors");
    form.resolveW4File(disk);
    NIBBLER_COMPARE(form.w4File, under("/models/side/dense-nvfp4.safetensors"));
    // Without a disk to look at, nothing changes.
    form.w4File = under("/models/side");
    form.resolveW4File(SideFileCheck());
    NIBBLER_COMPARE(form.w4File, under("/models/side"));
}

// Without models.json the App does not know the side file's size: any
// file there is taken.
NIBBLER_TEST_CASE(withoutModelsJsonTheW4FilesSizeIsNotChecked)
{
    const SideFileCheck disk = diskWithShards(0);
    SettingsForm form = SettingsForm::defaults();
    form.w4File = under("/models/ckpt/model-00001-of-00004.safetensors");
    NIBBLER_COMPARE(form.problem(SettingsField::W4File, disk), std::string());
    NIBBLER_VERIFY(form.valid(disk));
}

NIBBLER_TEST_CASE(theNetworkChoiceKeepsAnAddressOfItsOwn)
{
    ServerSettings s;
    s.listen = "0.0.0.0";
    NIBBLER_VERIFY(SettingsForm::fromSettings(s).lan);
    for (const char* local : { "127.0.0.1", "localhost", "::1", "" }) {
        NIBBLER_DATA_ROW(local);
        s.listen = local;
        NIBBLER_VERIFY(!SettingsForm::fromSettings(s).lan);
    }

    // One network card's address is the network too; kept while the
    // choice stays, this PC only where it is switched off.
    s.listen = "192.168.1.20";
    SettingsForm form = SettingsForm::fromSettings(s);
    NIBBLER_VERIFY(form.lan);
    NIBBLER_COMPARE(form.toSettings(s).listen, std::string("192.168.1.20"));
    form.lan = false;
    NIBBLER_COMPARE(form.toSettings(s).listen, std::string("127.0.0.1"));
    NIBBLER_VERIFY(form.isDefault(SettingsField::Lan));
    // And the other way: localhost stays localhost, the network is
    // 0.0.0.0.
    s.listen = "localhost";
    form = SettingsForm::fromSettings(s);
    NIBBLER_COMPARE(form.toSettings(s).listen, std::string("localhost"));
    form.lan = true;
    NIBBLER_COMPARE(form.toSettings(s).listen, std::string("0.0.0.0"));
    NIBBLER_VERIFY(!form.isDefault(SettingsField::Lan));
}

NIBBLER_TEST_CASE(theNetworkWithoutAKeyIsACaution)
{
    SettingsForm form = SettingsForm::defaults();
    form.lan = true;
    const std::string caution = "Without a key, anyone on your network can use the server.";
    NIBBLER_COMPARE(form.caution(SettingsField::ApiKey), caution);
    // A caution, not a problem: it can be saved so.
    NIBBLER_COMPARE(form.problem(SettingsField::ApiKey), std::string());
    NIBBLER_VERIFY(form.valid());
    for (const SettingsField field : SettingsForm::allFields()) {
        if (field != SettingsField::ApiKey)
            NIBBLER_COMPARE(form.caution(field), std::string());
    }
    form.apiKey = "secret";
    NIBBLER_COMPARE(form.caution(SettingsField::ApiKey), std::string());
    form.apiKey.clear();
    form.lan = false;
    NIBBLER_COMPARE(form.caution(SettingsField::ApiKey), std::string());
}

NIBBLER_TEST_CASE(everySettingRoundTrips)
{
    const ServerSettings s = everythingSet();
    const SettingsForm form = SettingsForm::fromSettings(s);
    NIBBLER_COMPARE(form.port, std::string("9000"));
    NIBBLER_VERIFY(form.lan);
    NIBBLER_VERIFY(!form.kvAuto);
    NIBBLER_COMPARE(form.kvGib, std::string("12.5"));
    NIBBLER_COMPARE(form.imageMaxPixels, std::string("1048576"));
    NIBBLER_COMPARE(form.imageCacheMib, std::string("256"));
    NIBBLER_COMPARE(form.thinkingLoop, std::string("0"));
    NIBBLER_COMPARE(form.answerRoom, std::string("-1"));
    NIBBLER_COMPARE(form.allowedHosts, std::string("nibbler.local, my-pc"));
    NIBBLER_COMPARE(form.trustedOrigins, std::string("https://example.com"));
    NIBBLER_COMPARE(form.promptK8, std::string("off"));
    NIBBLER_VERIFY(!form.images);
    NIBBLER_VERIFY(!form.imageFetch);
    NIBBLER_VERIFY(form.largePromptChunks);
    NIBBLER_VERIFY(form.kv8);
    NIBBLER_VERIFY(form.shortPromptsK8);
    NIBBLER_VERIFY(form.copyWide);
    NIBBLER_VERIFY(form.snapStride);
    NIBBLER_COMPARE(form.hostCacheGib, std::string("8"));
    NIBBLER_VERIFY(form.qsaKey16);
    NIBBLER_COMPARE(form.snapshots, std::string("16"));
    NIBBLER_VERIFY(form.tablesGpu);
    NIBBLER_VERIFY(form.promptSlices);
    NIBBLER_VERIFY(form.agentSlices);
    NIBBLER_COMPARE(form.agentSliceMs, 600);
    NIBBLER_COMPARE(form.copyCorpusMib, std::string("64"));
    NIBBLER_VERIFY(form.imageFetchPrivate);
    NIBBLER_VERIFY(form.unknownCallsAsText);
    NIBBLER_VERIFY(!form.w4);
    NIBBLER_VERIFY(form.ngramSsd);
    NIBBLER_COMPARE(form.ngramCacheMib, std::string("2048"));
    NIBBLER_VERIFY(!form.k8Tma && !form.qfuse && !form.pickParts);
    NIBBLER_VERIFY(form.ultra);
    NIBBLER_VERIFY(form.gdn16 == std::optional<bool>(false));
    NIBBLER_COMPARE(form.ultraAccept, std::string("4,0.2"));
    NIBBLER_COMPARE(form.ultraAcceptSampled, std::string("0"));
    NIBBLER_VERIFY(form.valid());
    for (const SettingsField field : SettingsForm::allFields()) {
        NIBBLER_DATA_ROW(std::to_string(static_cast<int>(field)));
        NIBBLER_VERIFY(!form.isDefault(field));
    }
    // Made into settings again, from nothing: all of it.
    NIBBLER_VERIFY(form.toSettings(ServerSettings()) == s);
}

NIBBLER_TEST_CASE(eachFieldGoesBackToItsDefault)
{
    SettingsForm form = SettingsForm::fromSettings(everythingSet());
    for (const SettingsField field : SettingsForm::allFields()) {
        NIBBLER_DATA_ROW(std::to_string(static_cast<int>(field)));
        form.resetField(field);
        NIBBLER_VERIFY(form.isDefault(field));
    }
    NIBBLER_VERIFY(form.kvAuto);
    NIBBLER_COMPARE(form.kvGib, std::string());
    // Every key back to the server's default, the address this PC's.
    NIBBLER_VERIFY(form.toSettings(everythingSet()) == ServerSettings());
}

NIBBLER_TEST_CASE(aFieldWithAProblemKeepsWhatWasSaved)
{
    const ServerSettings saved = everythingSet();
    SettingsForm form = SettingsForm::fromSettings(saved);
    form.port = "port";
    form.imageMaxPixels = "5";
    form.slots = "6";
    NIBBLER_VERIFY(!form.valid());
    const ServerSettings s = form.toSettings(saved);
    NIBBLER_COMPARE(s.port, 9000);
    NIBBLER_VERIFY(s.imageMaxPixels == saved.imageMaxPixels);
    // The others are taken.
    NIBBLER_COMPARE(s.slots, 6);
    // Only on and off are choices; anything else is the build's own.
    form.promptK8 = "maybe";
    NIBBLER_COMPARE(form.toSettings(saved).promptK8, std::string());
    form.promptK8 = "on";
    NIBBLER_COMPARE(form.toSettings(saved).promptK8, std::string("on"));
}

NIBBLER_TEST_CASE(largerPromptChunksAreASwitchFor16384)
{
    SettingsForm form = SettingsForm::defaults();
    NIBBLER_VERIFY(form.isDefault(SettingsField::PromptChunk));
    NIBBLER_COMPARE(form.problem(SettingsField::PromptChunk), std::string());
    NIBBLER_COMPARE(form.toSettings().promptChunk, 0);

    form.largePromptChunks = true;
    NIBBLER_VERIFY(!form.isDefault(SettingsField::PromptChunk));
    NIBBLER_VERIFY(form.valid());
    const ServerSettings on = form.toSettings();
    NIBBLER_COMPARE(on.promptChunk, ServerLimits::kPromptChunkLarge);
    NIBBLER_COMPARE(on.promptChunk, 16384);
    // Nothing else changes with it.
    ServerSettings rest = on;
    rest.promptChunk = 0;
    NIBBLER_VERIFY(rest == ServerSettings());
    NIBBLER_VERIFY(SettingsForm::fromSettings(on).largePromptChunks);

    // Off again: 0, the server's own, whatever was saved.
    form.largePromptChunks = false;
    NIBBLER_COMPARE(form.toSettings(on).promptChunk, 0);
    form.largePromptChunks = true;
    form.resetField(SettingsField::PromptChunk);
    NIBBLER_VERIFY(!form.largePromptChunks);
    NIBBLER_COMPARE(form.toSettings(on).promptChunk, 0);

    // Only 16384 is the switch on: another chunk shows as off.
    ServerSettings other;
    other.promptChunk = 8192;
    NIBBLER_VERIFY(!SettingsForm::fromSettings(other).largePromptChunks);
}

// A smaller chunk settings.json has (64, 256, 1024 or 4096; the settings
// for 64 GB may set one): kept while the switch is off, and said; on, the
// larger chunk; off again, the smaller one back. Reset to defaults drops
// it.
NIBBLER_TEST_CASE(aSmallerPromptChunkIsKeptWhileTheSwitchIsOff)
{
    ServerSettings saved;
    saved.promptChunk = 4096;
    SettingsForm form = SettingsForm::fromSettings(saved);
    NIBBLER_VERIFY(!form.largePromptChunks);
    NIBBLER_COMPARE(form.promptChunk, 4096);
    NIBBLER_VERIFY(!form.isDefault(SettingsField::PromptChunk));
    NIBBLER_COMPARE(form.problem(SettingsField::PromptChunk), std::string());
    NIBBLER_COMPARE(form.caution(SettingsField::PromptChunk),
                    std::string("settings.json sets chunks of 4096 tokens rather than 8192; kept while this is off."));
    NIBBLER_VERIFY(form.toSettings(saved) == saved);
    NIBBLER_VERIFY(form.toSettings() == saved);

    form.largePromptChunks = true;
    NIBBLER_COMPARE(form.toSettings(saved).promptChunk, 16384);
    NIBBLER_COMPARE(form.caution(SettingsField::PromptChunk), std::string());
    form.largePromptChunks = false;
    NIBBLER_COMPARE(form.toSettings(saved).promptChunk, 4096);

    form.resetField(SettingsField::PromptChunk);
    NIBBLER_VERIFY(form.isDefault(SettingsField::PromptChunk));
    NIBBLER_COMPARE(form.toSettings(saved).promptChunk, 0);
    NIBBLER_COMPARE(form.caution(SettingsField::PromptChunk), std::string());

    // 16384 saved and the switch turned off: the server's own, no caution.
    ServerSettings large;
    large.promptChunk = 16384;
    SettingsForm fromLarge = SettingsForm::fromSettings(large);
    fromLarge.largePromptChunks = false;
    NIBBLER_COMPARE(fromLarge.toSettings(large).promptChunk, 0);
    NIBBLER_VERIFY(fromLarge.isDefault(SettingsField::PromptChunk));
    NIBBLER_COMPARE(fromLarge.caution(SettingsField::PromptChunk), std::string());
}

// The prompt slices: a switch for 600 ms. A number settings.json has --
// 600 or another set by hand -- is kept while the switch is on, and one
// other than 600 is said; off is 0, the key left out; on again, the
// number back; on from nothing, 600. Not one of the presets'.
NIBBLER_TEST_CASE(thePromptSlicesAreASwitchThatKeepsAHandSetNumber)
{
    SettingsForm form = SettingsForm::defaults();
    NIBBLER_VERIFY(form.isDefault(SettingsField::PromptSliceMs));
    NIBBLER_COMPARE(form.problem(SettingsField::PromptSliceMs), std::string());
    NIBBLER_COMPARE(form.toSettings().promptSliceMs, 0);

    form.promptSlices = true;
    NIBBLER_VERIFY(!form.isDefault(SettingsField::PromptSliceMs));
    NIBBLER_VERIFY(form.valid());
    const ServerSettings on = form.toSettings();
    NIBBLER_COMPARE(on.promptSliceMs, ServerLimits::kPromptSliceMs);
    NIBBLER_COMPARE(on.promptSliceMs, 600);
    NIBBLER_COMPARE(form.caution(SettingsField::PromptSliceMs), std::string());
    // Nothing else changes with it.
    ServerSettings rest = on;
    rest.promptSliceMs = 0;
    NIBBLER_VERIFY(rest == ServerSettings());
    NIBBLER_VERIFY(SettingsForm::fromSettings(on).promptSlices);
    form.promptSlices = false;
    NIBBLER_COMPARE(form.toSettings(on).promptSliceMs, 0);

    // Set by hand: 300 in settings.json shows the switch on, is kept as it
    // is, and said.
    ServerSettings hand;
    hand.promptSliceMs = 300;
    SettingsForm byHand = SettingsForm::fromSettings(hand);
    NIBBLER_VERIFY(byHand.promptSlices);
    NIBBLER_COMPARE(byHand.promptSliceMs, 300);
    NIBBLER_VERIFY(!byHand.isDefault(SettingsField::PromptSliceMs));
    NIBBLER_VERIFY(byHand.toSettings(hand) == hand);
    NIBBLER_VERIFY(byHand.toSettings() == hand);
    NIBBLER_COMPARE(byHand.caution(SettingsField::PromptSliceMs),
                    std::string("settings.json sets 300 ms rather than 600; kept while this is on."));
    // Off: 0, and nothing said.
    byHand.promptSlices = false;
    NIBBLER_COMPARE(byHand.toSettings(hand).promptSliceMs, 0);
    NIBBLER_VERIFY(byHand.isDefault(SettingsField::PromptSliceMs));
    NIBBLER_COMPARE(byHand.caution(SettingsField::PromptSliceMs), std::string());
    // On again: the number back, not 600.
    byHand.promptSlices = true;
    NIBBLER_COMPARE(byHand.toSettings(hand).promptSliceMs, 300);
    // Reset to defaults: off.
    byHand.resetField(SettingsField::PromptSliceMs);
    NIBBLER_VERIFY(!byHand.promptSlices);
    NIBBLER_COMPARE(byHand.toSettings(hand).promptSliceMs, 0);

    // The presets leave it as it is, and it leaves them as they are.
    SettingsForm preset = SettingsForm::defaults();
    preset.promptSlices = true;
    NIBBLER_COMPARE(static_cast<int>(preset.performancePreset()), static_cast<int>(PerformancePreset::Default));
    for (const PerformancePreset p : SettingsForm::performancePresets()) {
        NIBBLER_DATA_ROW(SettingsForm::presetName(p));
        preset.applyPerformancePreset(p);
        NIBBLER_VERIFY(preset.promptSlices);
    }
    preset.promptSlices = false;
    preset.applyPerformancePreset(PerformancePreset::Everything);
    NIBBLER_VERIFY(!preset.promptSlices);
}

// The agents' slices: a switch for 600 ms, as the prompt slices are; a
// number settings.json has is kept while it is on, and one other than 600
// is said; off is 0, the key left out. Where every writer's slices are as
// long it does nothing, which is said. Not one of the presets'.
NIBBLER_TEST_CASE(theAgentSlicesAreASwitchThatKeepsAHandSetNumber)
{
    SettingsForm form = SettingsForm::defaults();
    NIBBLER_VERIFY(form.isDefault(SettingsField::AgentSliceMs));
    NIBBLER_COMPARE(form.problem(SettingsField::AgentSliceMs), std::string());
    NIBBLER_COMPARE(form.toSettings().agentSliceMs, 0);

    form.agentSlices = true;
    NIBBLER_VERIFY(!form.isDefault(SettingsField::AgentSliceMs));
    NIBBLER_VERIFY(form.valid());
    const ServerSettings on = form.toSettings();
    NIBBLER_COMPARE(on.agentSliceMs, ServerLimits::kPromptSliceMs);
    NIBBLER_COMPARE(form.caution(SettingsField::AgentSliceMs), std::string());
    // Nothing else changes with it, the prompt slices neither.
    ServerSettings rest = on;
    rest.agentSliceMs = 0;
    NIBBLER_VERIFY(rest == ServerSettings());
    NIBBLER_VERIFY(SettingsForm::fromSettings(on).agentSlices);
    NIBBLER_VERIFY(!SettingsForm::fromSettings(on).promptSlices);
    form.agentSlices = false;
    NIBBLER_COMPARE(form.toSettings(on).agentSliceMs, 0);
    form.agentSlices = true;
    form.resetField(SettingsField::AgentSliceMs);
    NIBBLER_VERIFY(!form.agentSlices);
    NIBBLER_VERIFY(form.isDefault(SettingsField::AgentSliceMs));
    NIBBLER_COMPARE(form.toSettings(on).agentSliceMs, 0);

    // Set by hand: kept while on, and said; on again, the number back.
    ServerSettings hand;
    hand.agentSliceMs = 900;
    SettingsForm byHand = SettingsForm::fromSettings(hand);
    NIBBLER_VERIFY(byHand.agentSlices);
    NIBBLER_COMPARE(byHand.agentSliceMs, 900);
    NIBBLER_VERIFY(byHand.toSettings(hand) == hand);
    NIBBLER_VERIFY(byHand.toSettings() == hand);
    NIBBLER_COMPARE(byHand.caution(SettingsField::AgentSliceMs),
                    std::string("settings.json sets 900 ms rather than 600; kept while this is on."));
    byHand.agentSlices = false;
    NIBBLER_COMPARE(byHand.toSettings(hand).agentSliceMs, 0);
    NIBBLER_COMPARE(byHand.caution(SettingsField::AgentSliceMs), std::string());
    byHand.agentSlices = true;
    NIBBLER_COMPARE(byHand.toSettings(hand).agentSliceMs, 900);

    // Every writer's slices as long or longer leave it nothing to do: said,
    // and saved all the same.
    const std::string idle = "No effect while \"Agents: read long prompts in slices\" is on.";
    SettingsForm both = SettingsForm::defaults();
    both.agentSlices = both.promptSlices = true;
    NIBBLER_COMPARE(both.caution(SettingsField::AgentSliceMs), idle);
    NIBBLER_COMPARE(both.problem(SettingsField::AgentSliceMs), std::string());
    NIBBLER_VERIFY(both.valid());
    NIBBLER_COMPARE(both.toSettings().agentSliceMs, 600);
    NIBBLER_COMPARE(both.caution(SettingsField::PromptSliceMs), std::string());
    // Longer than theirs, it acts.
    ServerSettings longer;
    longer.promptSliceMs = 300;
    longer.agentSliceMs = 600;
    NIBBLER_COMPARE(SettingsForm::fromSettings(longer).caution(SettingsField::AgentSliceMs), std::string());
    longer.agentSliceMs = 300;
    NIBBLER_COMPARE(SettingsForm::fromSettings(longer).caution(SettingsField::AgentSliceMs), idle);
    // Off, nothing is said of it.
    both.agentSlices = false;
    NIBBLER_COMPARE(both.caution(SettingsField::AgentSliceMs), std::string());

    // The presets leave it as it is, and it leaves them as they are.
    SettingsForm preset = SettingsForm::defaults();
    preset.agentSlices = true;
    NIBBLER_COMPARE(static_cast<int>(preset.performancePreset()), static_cast<int>(PerformancePreset::Default));
    for (const PerformancePreset p : SettingsForm::performancePresets()) {
        NIBBLER_DATA_ROW(SettingsForm::presetName(p));
        preset.applyPerformancePreset(p);
        NIBBLER_VERIFY(preset.agentSlices);
    }
}

NIBBLER_TEST_CASE(shortPromptsOnTheEightBitPathAreASwitchFor0)
{
    SettingsForm form = SettingsForm::defaults();
    NIBBLER_VERIFY(form.isDefault(SettingsField::PromptK8Min));
    NIBBLER_COMPARE(form.problem(SettingsField::PromptK8Min), std::string());
    NIBBLER_VERIFY(!form.toSettings().promptK8Min);

    form.shortPromptsK8 = true;
    NIBBLER_VERIFY(!form.isDefault(SettingsField::PromptK8Min));
    NIBBLER_VERIFY(form.valid());
    const ServerSettings on = form.toSettings();
    NIBBLER_VERIFY(on.promptK8Min.has_value());
    NIBBLER_COMPARE(on.promptK8Min.value_or(-1), 0);
    // Nothing else changes with it.
    ServerSettings rest = on;
    rest.promptK8Min.reset();
    NIBBLER_VERIFY(rest == ServerSettings());
    NIBBLER_VERIFY(SettingsForm::fromSettings(on).shortPromptsK8);

    // Off again: left out, the server's own 4096, whatever was saved.
    form.shortPromptsK8 = false;
    NIBBLER_VERIFY(!form.toSettings(on).promptK8Min);
    form.shortPromptsK8 = true;
    form.resetField(SettingsField::PromptK8Min);
    NIBBLER_VERIFY(!form.shortPromptsK8);
    NIBBLER_VERIFY(!form.toSettings(on).promptK8Min);

    // Only 0 is the switch on: another value (none is read from the file)
    // shows as off.
    ServerSettings other;
    other.promptK8Min = ServerLimits::kPromptK8MinDefault;
    NIBBLER_VERIFY(!SettingsForm::fromSettings(other).shortPromptsK8);
    other.promptK8Min = 1024;
    NIBBLER_VERIFY(!SettingsForm::fromSettings(other).shortPromptsK8);
}

NIBBLER_TEST_CASE(theEightBitCacheIsASwitch)
{
    SettingsForm form = SettingsForm::defaults();
    NIBBLER_VERIFY(form.isDefault(SettingsField::Kv8));
    NIBBLER_COMPARE(form.problem(SettingsField::Kv8), std::string());
    NIBBLER_VERIFY(!form.toSettings().kv8);

    form.kv8 = true;
    NIBBLER_VERIFY(!form.isDefault(SettingsField::Kv8));
    NIBBLER_VERIFY(form.valid());
    const ServerSettings on = form.toSettings();
    NIBBLER_VERIFY(on.kv8);
    ServerSettings rest = on;
    rest.kv8 = false;
    NIBBLER_VERIFY(rest == ServerSettings());
    NIBBLER_VERIFY(SettingsForm::fromSettings(on).kv8);

    form.kv8 = false;
    NIBBLER_VERIFY(!form.toSettings(on).kv8);
    form.kv8 = true;
    form.resetField(SettingsField::Kv8);
    NIBBLER_VERIFY(!form.kv8);
    NIBBLER_VERIFY(!form.toSettings(on).kv8);
}

// The wide copy rounds, the snapshots along long reads, the index copy and
// the tables in the share: switches as the 8-bit cache is.
NIBBLER_TEST_CASE(theReadingSwitchesAreSwitches)
{
    struct Row {
        SettingsField field;
        bool SettingsForm::* formFlag;
        bool ServerSettings::* settingsFlag;
    };
    const Row rows[] = {
        { SettingsField::CopyWide, &SettingsForm::copyWide, &ServerSettings::copyWide },
        { SettingsField::SnapStride, &SettingsForm::snapStride, &ServerSettings::snapStride },
        { SettingsField::QsaKey16, &SettingsForm::qsaKey16, &ServerSettings::qsaKey16 },
        { SettingsField::TablesGpu, &SettingsForm::tablesGpu, &ServerSettings::tablesGpu },
    };
    for (const Row& row : rows) {
        NIBBLER_DATA_ROW(std::to_string(static_cast<int>(row.field)));
        SettingsForm form = SettingsForm::defaults();
        NIBBLER_VERIFY(form.isDefault(row.field));
        NIBBLER_COMPARE(form.problem(row.field), std::string());
        NIBBLER_VERIFY(!(form.toSettings().*row.settingsFlag));

        form.*row.formFlag = true;
        NIBBLER_VERIFY(!form.isDefault(row.field));
        NIBBLER_VERIFY(form.valid());
        const ServerSettings on = form.toSettings();
        NIBBLER_VERIFY(on.*row.settingsFlag);
        // Nothing else moved.
        ServerSettings rest = on;
        rest.*row.settingsFlag = false;
        NIBBLER_VERIFY(rest == ServerSettings());
        NIBBLER_VERIFY(SettingsForm::fromSettings(on).*row.formFlag);

        form.*row.formFlag = false;
        NIBBLER_VERIFY(!(form.toSettings(on).*row.settingsFlag));
        form.*row.formFlag = true;
        form.resetField(row.field);
        NIBBLER_VERIFY(!(form.*row.formFlag));
        NIBBLER_VERIFY(!(form.toSettings(on).*row.settingsFlag));
    }
}

// The n-gram table on the SSD: a switch, off by default; its page cache
// whole MiB from 64 to 65536, empty for the server's 1024 -- checked only
// with the switch on, since its row shows only then.
NIBBLER_TEST_CASE(theNgramTableOnTheSsdHasAPageCacheInMib)
{
    SettingsForm form = SettingsForm::defaults();
    NIBBLER_VERIFY(form.isDefault(SettingsField::NgramSsd));
    NIBBLER_VERIFY(form.isDefault(SettingsField::NgramCacheMib));
    NIBBLER_VERIFY(!form.toSettings().ngramSsd);
    NIBBLER_VERIFY(!form.toSettings().ngramCacheMib);

    form.ngramSsd = true;
    NIBBLER_VERIFY(!form.isDefault(SettingsField::NgramSsd));
    NIBBLER_VERIFY(form.valid());
    ServerSettings on = form.toSettings();
    NIBBLER_VERIFY(on.ngramSsd);
    // The server's own cache: no key.
    NIBBLER_VERIFY(!on.ngramCacheMib);
    on.ngramSsd = false;
    NIBBLER_VERIFY(on == ServerSettings());

    const char* const mib = "Enter a whole number of MiB from 64 to 65536, or leave it empty.";
    struct Row {
        const char* text;
        const char* message;
    };
    for (const Row& row : { Row { "", "" }, Row { "64", "" }, Row { "1024", "" }, Row { " 4096 ", "" },
                            Row { "65536", "" }, Row { "63", mib }, Row { "65537", mib }, Row { "0", mib },
                            Row { "1.5", mib }, Row { "lots", mib } }) {
        NIBBLER_DATA_ROW(std::string("'") + row.text + "'");
        form.ngramCacheMib = row.text;
        NIBBLER_COMPARE(form.problem(SettingsField::NgramCacheMib), std::string(row.message));
        NIBBLER_COMPARE(form.valid(), std::string(row.message).empty());
    }
    form.ngramCacheMib = "2048";
    NIBBLER_VERIFY(!form.isDefault(SettingsField::NgramCacheMib));
    const ServerSettings sized = form.toSettings();
    NIBBLER_VERIFY(sized.ngramCacheMib == std::optional<int>(2048));
    NIBBLER_VERIFY(SettingsForm::fromSettings(sized).ngramSsd);
    NIBBLER_COMPARE(SettingsForm::fromSettings(sized).ngramCacheMib, std::string("2048"));

    // Off, a size that is no size is not held against Save, and the one
    // saved stays; a good one is kept for the next time it is on.
    form.ngramSsd = false;
    form.ngramCacheMib = "lots";
    NIBBLER_COMPARE(form.problem(SettingsField::NgramCacheMib), std::string());
    NIBBLER_VERIFY(form.valid());
    const ServerSettings off = form.toSettings(sized);
    NIBBLER_VERIFY(!off.ngramSsd);
    NIBBLER_VERIFY(off.ngramCacheMib == std::optional<int>(2048));
    form.ngramCacheMib = "512";
    NIBBLER_VERIFY(form.toSettings(sized).ngramCacheMib == std::optional<int>(512));

    form.resetField(SettingsField::NgramSsd);
    form.resetField(SettingsField::NgramCacheMib);
    NIBBLER_VERIFY(form.toSettings(sized) == ServerSettings());
}

// The side file: on by default, a switch, off away from it; the W4 file's
// path is a field of its own, kept as it is either way.
NIBBLER_TEST_CASE(theSideFileIsASwitchThatIsOnByDefault)
{
    SettingsForm form = SettingsForm::defaults();
    NIBBLER_VERIFY(form.w4);
    NIBBLER_VERIFY(form.isDefault(SettingsField::W4));
    NIBBLER_COMPARE(form.problem(SettingsField::W4), std::string());
    NIBBLER_VERIFY(form.toSettings().w4);

    form.w4 = false;
#ifdef _WIN32
    const std::string w4File = "D:\\Models\\dense-nvfp4.safetensors";
#else
    const std::string w4File = "/home/me/models/w4/dense-nvfp4.safetensors";
#endif
    form.w4File = w4File;
    NIBBLER_VERIFY(!form.isDefault(SettingsField::W4));
    NIBBLER_VERIFY(form.valid());
    const ServerSettings off = form.toSettings();
    NIBBLER_VERIFY(!off.w4);
    NIBBLER_COMPARE(off.w4File, w4File);
    ServerSettings rest = off;
    rest.w4 = true;
    rest.w4File.clear();
    NIBBLER_VERIFY(rest == ServerSettings());
    NIBBLER_VERIFY(!SettingsForm::fromSettings(off).w4);

    form.resetField(SettingsField::W4);
    NIBBLER_VERIFY(form.w4);
    NIBBLER_VERIFY(form.toSettings(off).w4);
    // Not one of the presets': it is no matter of what kind of work.
    for (const PerformancePreset preset : SettingsForm::performancePresets()) {
        SettingsForm presetForm = SettingsForm::defaults();
        presetForm.w4 = false;
        presetForm.applyPerformancePreset(preset);
        NIBBLER_VERIFY(!presetForm.w4);
    }
}

// The kernel forms of 2026-12-21: three switches, each on by default, for
// every server generation and with the tables anywhere; off is the form
// before; nothing to type wrong; no preset touches them, and the presets
// do not look at them.
NIBBLER_TEST_CASE(theKernelFormsAreSwitchesThatAreOnByDefault)
{
    const std::vector<SettingsField> fields = { SettingsField::K8Tma, SettingsField::Qfuse,
                                                SettingsField::PickParts };
    for (const bool newer : { false, true }) {
        for (const bool tables : { false, true }) {
            const SettingsForm d = SettingsForm::defaults(newer, tables);
            NIBBLER_VERIFY(d.k8Tma && d.qfuse && d.pickParts);
            const ServerSettings s = d.toSettings(ServerSettings::defaultsFor(newer, tables));
            NIBBLER_VERIFY(s.k8Tma && s.qfuse && s.pickParts);
        }
    }

    struct Case {
        SettingsField field;
        bool SettingsForm::*flag;
        std::function<bool(const ServerSettings&)> isOff;
    };
    const Case cases[] = {
        { SettingsField::K8Tma, &SettingsForm::k8Tma, [](const ServerSettings& s) { return !s.k8Tma; } },
        { SettingsField::Qfuse, &SettingsForm::qfuse, [](const ServerSettings& s) { return !s.qfuse; } },
        { SettingsField::PickParts, &SettingsForm::pickParts, [](const ServerSettings& s) { return !s.pickParts; } },
    };
    for (const Case& c : cases) {
        NIBBLER_DATA_ROW(std::to_string(static_cast<int>(c.field)));
        SettingsForm form = SettingsForm::defaults(true);
        NIBBLER_VERIFY(form.isDefault(c.field));
        NIBBLER_COMPARE(form.problem(c.field), std::string());
        NIBBLER_COMPARE(form.caution(c.field), std::string());
        form.*c.flag = false;
        NIBBLER_VERIFY(!form.isDefault(c.field));
        NIBBLER_VERIFY(form.valid());
        // That one off, nothing else.
        const ServerSettings off = form.toSettings(ServerSettings::defaultsFor(true));
        NIBBLER_VERIFY(c.isOff(off));
        for (const Case& other : cases)
            if (other.field != c.field)
                NIBBLER_VERIFY(!other.isOff(off));
        NIBBLER_VERIFY(SettingsForm::fromSettings(off) == form);
        // The presets leave it as it is, and still match their switches.
        NIBBLER_COMPARE(static_cast<int>(form.performancePreset()), static_cast<int>(PerformancePreset::Default));
        for (const PerformancePreset preset : SettingsForm::performancePresets()) {
            SettingsForm presetForm = form;
            presetForm.applyPerformancePreset(preset);
            NIBBLER_VERIFY(!(presetForm.*c.flag));
            // The same preset matched as with every kernel form on (with
            // the newer defaults Faster writing is the Default's switches).
            SettingsForm reference = SettingsForm::defaults(true);
            reference.applyPerformancePreset(preset);
            NIBBLER_COMPARE(static_cast<int>(presetForm.performancePreset()),
                            static_cast<int>(reference.performancePreset()));
        }
        // Back to on.
        form.resetField(c.field);
        NIBBLER_VERIFY(form.*c.flag);
        NIBBLER_VERIFY(form.isDefault(c.field));
        NIBBLER_VERIFY(!c.isOff(form.toSettings(off)));
        NIBBLER_VERIFY(form.toSettings(off) == ServerSettings::defaultsFor(true));
    }
    // The tables in and out change none of them.
    SettingsForm form = SettingsForm::defaults(true);
    form.k8Tma = form.pickParts = false;
    form.setTablesGpu(true);
    NIBBLER_VERIFY(!form.k8Tma && !form.pickParts && form.qfuse);
    for (const SettingsField field : fields)
        NIBBLER_VERIFY(std::find(SettingsForm::allFields().begin(), SettingsForm::allFields().end(), field)
                       != SettingsForm::allFields().end());
}

// Ultra mode and its 16-bit state: off by default for every server
// generation and with the tables anywhere, their keys left out. Ultra mode
// is a switch; the state keeps the file's word (true or false) until it is
// set, and a reset leaves its key out. The state turned off under Ultra
// mode stays off with Ultra mode off, as settings.json then says it. No
// preset touches them, and the presets do not look at them.
NIBBLER_TEST_CASE(ultraModeAndItsStateAreOffByDefault)
{
    const SettingsField fields[] = { SettingsField::Ultra, SettingsField::Gdn16 };
    for (const bool newer : { false, true }) {
        for (const bool tables : { false, true }) {
            NIBBLER_DATA_ROW(std::string(newer ? "newer" : "older") + (tables ? ", tables in the share" : ""));
            const SettingsForm d = SettingsForm::defaults(newer, tables);
            NIBBLER_VERIFY(!d.ultra && !d.gdn16);
            for (const SettingsField field : fields) {
                NIBBLER_VERIFY(d.isDefault(field));
                NIBBLER_COMPARE(d.problem(field), std::string());
                NIBBLER_COMPARE(d.caution(field), std::string());
            }
            const ServerSettings s = d.toSettings(ServerSettings::defaultsFor(newer, tables));
            NIBBLER_VERIFY(!s.ultra && !s.gdn16);
        }
    }

    // Ultra mode on: that alone, its state the server's own (16-bit).
    const ServerSettings base = ServerSettings::defaultsFor(true);
    SettingsForm form = SettingsForm::defaults(true);
    form.ultra = true;
    NIBBLER_VERIFY(!form.isDefault(SettingsField::Ultra));
    NIBBLER_VERIFY(form.isDefault(SettingsField::Gdn16));
    NIBBLER_VERIFY(form.valid());
    const ServerSettings ultra = form.toSettings(base);
    NIBBLER_VERIFY(ultra.ultra && !ultra.gdn16);
    {
        ServerSettings rest = ultra;
        rest.ultra = false;
        NIBBLER_VERIFY(rest == base);
    }
    NIBBLER_VERIFY(SettingsForm::fromSettings(ultra) == form);

    // Its state off: false, kept with Ultra mode off as well.
    form.gdn16 = false;
    NIBBLER_VERIFY(!form.isDefault(SettingsField::Gdn16));
    NIBBLER_VERIFY(form.toSettings(ultra).gdn16 == std::optional<bool>(false));
    form.ultra = false;
    const ServerSettings stateOff = form.toSettings(ultra);
    NIBBLER_VERIFY(!stateOff.ultra);
    NIBBLER_VERIFY(stateOff.gdn16 == std::optional<bool>(false));
    form.resetField(SettingsField::Gdn16);
    NIBBLER_VERIFY(form.isDefault(SettingsField::Gdn16));
    NIBBLER_VERIFY(!form.toSettings(stateOff).gdn16);

    // A file's word, true or false, stays as it is, and is no default.
    for (const bool word : { false, true }) {
        NIBBLER_DATA_ROW(std::string("the file says ") + (word ? "true" : "false"));
        ServerSettings file = base;
        file.gdn16 = word;
        const SettingsForm read = SettingsForm::fromSettings(file);
        NIBBLER_VERIFY(read.gdn16 == std::optional<bool>(word));
        NIBBLER_VERIFY(!read.isDefault(SettingsField::Gdn16));
        NIBBLER_VERIFY(read.toSettings(file) == file);
    }

    // The presets leave both as they are, and match as without them.
    SettingsForm all = SettingsForm::defaults(true);
    all.ultra = true;
    all.gdn16 = false;
    NIBBLER_COMPARE(static_cast<int>(all.performancePreset()), static_cast<int>(PerformancePreset::Default));
    for (const PerformancePreset preset : SettingsForm::performancePresets()) {
        NIBBLER_DATA_ROW(std::string("preset ") + SettingsForm::presetName(preset));
        SettingsForm f = all;
        f.applyPerformancePreset(preset);
        NIBBLER_VERIFY(f.ultra);
        NIBBLER_VERIFY(f.gdn16 == std::optional<bool>(false));
        SettingsForm reference = SettingsForm::defaults(true);
        reference.applyPerformancePreset(preset);
        NIBBLER_COMPARE(static_cast<int>(f.performancePreset()), static_cast<int>(reference.performancePreset()));
    }
    // Nor do the tables in the share or the settings for 64 GB machines.
    all.setTablesGpu(true);
    all.apply64GbSettings();
    NIBBLER_VERIFY(all.ultra);
    NIBBLER_VERIFY(all.gdn16 == std::optional<bool>(false));
    // Reset to defaults, field by field: both off, their keys out.
    for (const SettingsField field : SettingsForm::allFields())
        all.resetField(field);
    NIBBLER_VERIFY(!all.ultra && !all.gdn16);
    for (const SettingsField field : fields)
        NIBBLER_VERIFY(std::find(SettingsForm::allFields().begin(), SettingsForm::allFields().end(), field)
                       != SettingsForm::allFields().end());
}

// Ultra mode's acceptances: "K,A", K from 0 to 16 and A above 0 up to 1,
// or 0; empty is the server's own (3,0.1), the key left out. Checked only
// under Ultra mode, whose rows they are, and kept while it is off; saved as
// the server is given them, without spaces. A text with a problem keeps
// what was saved. No preset touches them.
NIBBLER_TEST_CASE(ultraModesAcceptancesAreKAOrNought)
{
    const std::string message =
        "Enter K,A such as 3,0.1 (K from 0 to 16, A above 0 up to 1), 0 for off, or leave it empty.";
    struct Accept {
        const char* text;
        // What is saved; nullptr: refused.
        const char* saved;
    };
    const Accept cases[] = {
        { "", "" },           { "  ", "" },          { "0", "0" },          { " 0 ", "0" },
        { "3,0.1", "3,0.1" }, { " 4 , 0.25 ", "4,0.25" }, { "16,1", "16,1" }, { "0,0.5", "0,0.5" },
        { "17,0.1", nullptr }, { "3,0", nullptr },    { "3,1.5", nullptr },  { "3", nullptr },
        { "-1,0.1", nullptr }, { "3,-0.1", nullptr }, { "3,0.1,2", nullptr }, { "3;0.1", nullptr },
        { "a,b", nullptr },   { "3,1e-1", nullptr },  { "3,0,1", nullptr },  { ",0.1", nullptr },
        { "3,", nullptr },    { "0,0", nullptr },     { "+3,0.1", nullptr }, { "3,inf", nullptr },
    };
    for (const SettingsField field : { SettingsField::UltraAccept, SettingsField::UltraAcceptSampled }) {
        const bool greedy = field == SettingsField::UltraAccept;
        for (const Accept& c : cases) {
            NIBBLER_DATA_ROW(std::string(greedy ? "greedy" : "sampled") + " = '" + c.text + "'");
            SettingsForm form = SettingsForm::defaults(true);
            form.ultra = true;
            textOf(form, field) = c.text;
            NIBBLER_COMPARE(form.problem(field), c.saved ? std::string() : message);
            NIBBLER_COMPARE(form.valid(), c.saved != nullptr);
            NIBBLER_VERIFY(ServerLimits::ultraAcceptOf(c.text).has_value() == (c.saved && *c.saved));
            ServerSettings base = ServerSettings::defaultsFor(true);
            (greedy ? base.ultraAccept : base.ultraAcceptSampled) = "2,0.5";
            const ServerSettings s = form.toSettings(base);
            NIBBLER_COMPARE(greedy ? s.ultraAccept : s.ultraAcceptSampled, std::string(c.saved ? c.saved : "2,0.5"));
            // The other one untouched.
            NIBBLER_COMPARE(greedy ? s.ultraAcceptSampled : s.ultraAccept, std::string());
            // Ultra mode off: their rows hidden, nothing held against Save.
            form.ultra = false;
            NIBBLER_COMPARE(form.problem(field), std::string());
            NIBBLER_VERIFY(form.valid());
        }
    }

    const ServerSettings base = ServerSettings::defaultsFor(true);
    SettingsForm form = SettingsForm::defaults(true);
    for (const SettingsField field : { SettingsField::UltraAccept, SettingsField::UltraAcceptSampled }) {
        NIBBLER_VERIFY(form.isDefault(field));
        NIBBLER_COMPARE(form.caution(field), std::string());
    }
    form.ultra = true;
    form.ultraAccept = " 4 , 0.25 ";
    form.ultraAcceptSampled = "0";
    NIBBLER_VERIFY(!form.isDefault(SettingsField::UltraAccept));
    NIBBLER_VERIFY(!form.isDefault(SettingsField::UltraAcceptSampled));
    const ServerSettings set = form.toSettings(base);
    NIBBLER_COMPARE(set.ultraAccept, std::string("4,0.25"));
    NIBBLER_COMPARE(set.ultraAcceptSampled, std::string("0"));
    {
        ServerSettings rest = set;
        rest.ultra = false;
        rest.ultraAccept.clear();
        rest.ultraAcceptSampled.clear();
        NIBBLER_VERIFY(rest == base);
    }
    // Read back as saved.
    const SettingsForm read = SettingsForm::fromSettings(set);
    NIBBLER_COMPARE(read.ultraAccept, std::string("4,0.25"));
    NIBBLER_COMPARE(read.ultraAcceptSampled, std::string("0"));
    NIBBLER_VERIFY(read.toSettings(set) == set);
    // Kept with Ultra mode off, as its 16-bit state is.
    form.ultra = false;
    const ServerSettings off = form.toSettings(set);
    NIBBLER_VERIFY(!off.ultra);
    NIBBLER_COMPARE(off.ultraAccept, std::string("4,0.25"));
    NIBBLER_COMPARE(off.ultraAcceptSampled, std::string("0"));
    // A text with a problem, then Ultra mode off: what was saved stays.
    form.ultraAccept = "lots";
    NIBBLER_COMPARE(form.toSettings(set).ultraAccept, std::string("4,0.25"));
    // The presets leave them as they are.
    SettingsForm preset = read;
    for (const PerformancePreset p : SettingsForm::performancePresets()) {
        NIBBLER_DATA_ROW(std::string("preset ") + SettingsForm::presetName(p));
        preset.applyPerformancePreset(p);
        NIBBLER_COMPARE(preset.ultraAccept, std::string("4,0.25"));
        NIBBLER_COMPARE(preset.ultraAcceptSampled, std::string("0"));
    }
    // Reset: empty, the server's own, the keys out.
    form.resetField(SettingsField::UltraAccept);
    form.resetField(SettingsField::UltraAcceptSampled);
    NIBBLER_VERIFY(form.isDefault(SettingsField::UltraAccept));
    NIBBLER_VERIFY(form.isDefault(SettingsField::UltraAcceptSampled));
    const ServerSettings reset = form.toSettings(set);
    NIBBLER_VERIFY(reset.ultraAccept.empty() && reset.ultraAcceptSampled.empty());
}

// Pictures from the local network and unknown tool calls as text: switches,
// off by default for every server generation, on that alone, off again
// with a reset. No preset touches them. Where links may lead is kept with
// the pictures or their fetching off: the server is not told then
// (ServerCommand), but the choice stays.
NIBBLER_TEST_CASE(localPicturesAndUnknownCallsAsTextAreSwitchesOffByDefault)
{
    struct Case {
        SettingsField field;
        bool SettingsForm::*flag;
        bool ServerSettings::*setting;
    };
    const Case cases[] = {
        { SettingsField::ImageFetchPrivate, &SettingsForm::imageFetchPrivate, &ServerSettings::imageFetchPrivate },
        { SettingsField::UnknownCallsAsText, &SettingsForm::unknownCallsAsText, &ServerSettings::unknownCallsAsText },
    };
    for (const Case& c : cases) {
        NIBBLER_DATA_ROW(std::to_string(static_cast<int>(c.field)));
        for (const bool newer : { false, true }) {
            const SettingsForm d = SettingsForm::defaults(newer);
            NIBBLER_VERIFY(!(d.*c.flag));
            NIBBLER_VERIFY(d.isDefault(c.field));
            NIBBLER_COMPARE(d.problem(c.field), std::string());
            NIBBLER_COMPARE(d.caution(c.field), std::string());
        }
        const ServerSettings base = ServerSettings::defaultsFor(true);
        SettingsForm form = SettingsForm::defaults(true);
        form.*c.flag = true;
        NIBBLER_VERIFY(!form.isDefault(c.field));
        NIBBLER_VERIFY(form.valid());
        const ServerSettings on = form.toSettings(base);
        NIBBLER_VERIFY(on.*c.setting);
        ServerSettings rest = on;
        rest.*c.setting = false;
        NIBBLER_VERIFY(rest == base);
        NIBBLER_VERIFY(SettingsForm::fromSettings(on) == form);
        NIBBLER_COMPARE(static_cast<int>(form.performancePreset()), static_cast<int>(PerformancePreset::Default));
        form.applyPerformancePreset(PerformancePreset::Everything);
        NIBBLER_VERIFY(form.*c.flag);
        form.resetField(c.field);
        NIBBLER_VERIFY(!(form.*c.flag));
        NIBBLER_VERIFY(!(form.toSettings(on).*c.setting));
    }
    SettingsForm form = SettingsForm::defaults();
    form.imageFetchPrivate = true;
    form.imageFetch = false;
    NIBBLER_VERIFY(form.toSettings().imageFetchPrivate);
    form.images = false;
    NIBBLER_VERIFY(form.toSettings().imageFetchPrivate);
}

// The resume points: empty is the server's own choice; a whole number from
// 0 (none) to the settings' most is passed as it is.
NIBBLER_TEST_CASE(theResumePointsAreANumberOrTheServersChoice)
{
    const std::string message = "Enter a whole number from 0 to 256, or leave it empty.";
    checkCases({
        { SettingsField::Snapshots, "", "" },
        { SettingsField::Snapshots, "  ", "" },
        { SettingsField::Snapshots, "0", "" },
        { SettingsField::Snapshots, "8", "" },
        { SettingsField::Snapshots, " 64 ", "" },
        { SettingsField::Snapshots, "256", "" },
        { SettingsField::Snapshots, "257", message.c_str() },
        { SettingsField::Snapshots, "-1", message.c_str() },
        { SettingsField::Snapshots, "8.5", message.c_str() },
        { SettingsField::Snapshots, "auto", message.c_str() },
    });

    SettingsForm form = SettingsForm::defaults();
    NIBBLER_VERIFY(form.isDefault(SettingsField::Snapshots));
    NIBBLER_VERIFY(!form.toSettings().snapshots);
    // Nought is a value: no resume points at all.
    form.snapshots = "0";
    NIBBLER_VERIFY(!form.isDefault(SettingsField::Snapshots));
    const ServerSettings none = form.toSettings();
    NIBBLER_VERIFY(none.snapshots == std::optional<int>(0));
    ServerSettings rest = none;
    rest.snapshots.reset();
    NIBBLER_VERIFY(rest == ServerSettings());
    NIBBLER_COMPARE(SettingsForm::fromSettings(none).snapshots, std::string("0"));
    // A number with a problem keeps what was saved.
    form.snapshots = "lots";
    NIBBLER_VERIFY(form.toSettings(none).snapshots == std::optional<int>(0));
    form.resetField(SettingsField::Snapshots);
    NIBBLER_COMPARE(form.snapshots, std::string());
    NIBBLER_VERIFY(!form.toSettings(none).snapshots);
}

// The settings for PCs with 64 GB: the server's docs/memory.md's start,
// filled in over whatever was there, every other field left as it was.
NIBBLER_TEST_CASE(the64GbSettingsFillInTheServersRecipe)
{
    SettingsForm form = SettingsForm::fromSettings(everythingSet());
    form.ctx = "1048576";
    form.slots = "8";
    form.kvAuto = true;
    form.kvGib.clear();
    form.images = true;
    form.kv8 = false;
    form.tablesGpu = false;
    form.snapshots.clear();
    // A smaller chunk and a picture cache of the user's own: the recipe
    // has 4,096 tokens and 32 MiB.
    form.largePromptChunks = false;
    form.promptChunk = 1024;
    form.imageCacheMib = "256";
    NIBBLER_VERIFY(!form.has64GbSettings());
    const SettingsForm before = form;

    form.apply64GbSettings();
    NIBBLER_VERIFY(form.has64GbSettings());
    NIBBLER_VERIFY(form.valid());
    const ServerSettings s = form.toSettings();
    NIBBLER_VERIFY(s.tablesGpu);
    NIBBLER_COMPARE(s.ctx, 81920);
    NIBBLER_COMPARE(s.slots, 1);
    NIBBLER_VERIFY(s.kv8);
    NIBBLER_COMPARE(s.kvGib, 1.0);
    NIBBLER_VERIFY(s.images);
    NIBBLER_VERIFY(s.snapshots == std::optional<int>(8));
    NIBBLER_VERIFY(!form.kvAuto);
    NIBBLER_COMPARE(form.kvGib, std::string("1"));
    const ServerSettings recipe = ServerMemory::sixtyFourGbSettings();
    NIBBLER_COMPARE(s.promptChunk, 4096);
    NIBBLER_VERIFY(s.imageCacheMib == std::optional<int>(32));
    NIBBLER_COMPARE(s.promptChunk, recipe.promptChunk);
    NIBBLER_VERIFY(s.imageCacheMib == recipe.imageCacheMib);
    NIBBLER_COMPARE(form.promptChunk, 4096);
    NIBBLER_VERIFY(!form.largePromptChunks);
    NIBBLER_COMPARE(form.imageCacheMib, std::string("32"));
    // Pictures off, the leaner choice, still counts as the recipe, its
    // picture cache then no matter.
    SettingsForm lean = form;
    lean.images = false;
    NIBBLER_VERIFY(lean.has64GbSettings());
    lean.imageCacheMib = "256";
    NIBBLER_VERIFY(lean.has64GbSettings());

    // Nothing else moved: the recipe's fields put back, the form is what it was.
    SettingsForm back = form;
    back.ctx = before.ctx;
    back.slots = before.slots;
    back.kvAuto = before.kvAuto;
    back.kvGib = before.kvGib;
    back.images = before.images;
    back.kv8 = before.kv8;
    back.tablesGpu = before.tablesGpu;
    back.snapshots = before.snapshots;
    back.largePromptChunks = before.largePromptChunks;
    back.promptChunk = before.promptChunk;
    back.imageCacheMib = before.imageCacheMib;
    NIBBLER_VERIFY(back == before);

    // Any of them changed after, and it is no longer the recipe.
    form.slots = "2";
    NIBBLER_VERIFY(!form.has64GbSettings());
    form.apply64GbSettings();
    form.snapshots = "16";
    NIBBLER_VERIFY(!form.has64GbSettings());
    // The chunk and the picture cache count as well.
    form.apply64GbSettings();
    form.largePromptChunks = true;
    NIBBLER_VERIFY(!form.has64GbSettings());
    form.apply64GbSettings();
    form.imageCacheMib = "64";
    NIBBLER_VERIFY(!form.has64GbSettings());
    // The defaults are not it.
    NIBBLER_VERIFY(!SettingsForm::defaults().has64GbSettings());
}

NIBBLER_TEST_CASE(eachFieldNamesTheOptionItIsPassedAs)
{
    struct Row {
        SettingsField field;
        const char* option;
    };
    const Row rows[] = {
        { SettingsField::Port, "" },
        { SettingsField::Lan, "" },
        { SettingsField::ApiKey, "" },
        { SettingsField::AllowedHosts, "--allowed-host" },
        { SettingsField::TrustedOrigins, "--trusted-origin" },
        { SettingsField::Ctx, "" },
        { SettingsField::Slots, "" },
        { SettingsField::KvGib, "" },
        { SettingsField::Snapshots, "--snapshots" },
        { SettingsField::TablesGpu, "--tables-gpu" },
        { SettingsField::NgramSsd, "--ngram-ssd" },
        { SettingsField::NgramCacheMib, "--ngram-cache-mib" },
        // Off is what a server has to be told, and what an older one
        // cannot be.
        { SettingsField::W4, "--no-w4" },
        { SettingsField::W4File, "" },
        // An environment variable, not an option.
        { SettingsField::PromptK8, "" },
        // At the end of Model and memory.
        { SettingsField::PromptChunk, "--prompt-chunk" },
        { SettingsField::Kv8, "--kv8" },
        { SettingsField::PromptK8Min, "--prompt-k8-min" },
        { SettingsField::CopyWide, "--copy-wide" },
        { SettingsField::SnapStride, "--snap-stride" },
        { SettingsField::HostCacheGib, "--host-cache-gib" },
        { SettingsField::CopyCorpusMib, "--copy-corpus" },
        { SettingsField::QsaKey16, "--qsa-key16" },
        { SettingsField::PromptSliceMs, "--prompt-slice-ms" },
        { SettingsField::AgentSliceMs, "--agent-slice-ms" },
        // Ultra mode and its 16-bit state (what its switch is there to say:
        // off under Ultra mode), and its acceptances.
        { SettingsField::Ultra, "--ultra" },
        { SettingsField::Gdn16, "--no-gdn16" },
        { SettingsField::UltraAccept, "--ultra-accept" },
        { SettingsField::UltraAcceptSampled, "--ultra-accept-sampled" },
        // The kernel forms' ways back, the end of the Performance card:
        // what a server has to be told is off, as with the side file.
        { SettingsField::K8Tma, "--no-k8-tma" },
        { SettingsField::Qfuse, "--no-qfuse" },
        { SettingsField::PickParts, "--no-pick-parts" },
        { SettingsField::Images, "--no-vision" },
        { SettingsField::ImageFetch, "--no-image-fetch" },
        { SettingsField::ImageFetchPrivate, "--image-fetch-private" },
        { SettingsField::ImageMaxPixels, "--image-max-pixels" },
        { SettingsField::ImageCacheMib, "--image-cache-mib" },
        { SettingsField::ThinkingLoop, "--thinking-loop" },
        { SettingsField::AnswerRoom, "--answer-room" },
        { SettingsField::Alias, "--alias" },
        { SettingsField::UnknownCallsAsText, "--unknown-calls-as-text" },
    };
    NIBBLER_COMPARE(SettingsForm::allFields().size(), std::size(rows));
    std::set<SettingsField> seen;
    for (size_t i = 0; i < std::size(rows); ++i) {
        NIBBLER_DATA_ROW(std::to_string(i));
        // In the page's order, each once.
        NIBBLER_COMPARE(SettingsForm::allFields()[i], rows[i].field);
        NIBBLER_VERIFY(seen.insert(rows[i].field).second);
        NIBBLER_COMPARE(std::string(SettingsForm::optionOf(rows[i].field)),
                        std::string(rows[i].option));
    }
}

// The Performance card's presets: each sets the card's switches, and the
// form says which one its switches match, Custom for any other mix.
NIBBLER_TEST_CASE(thePresetsSetThePerformanceSwitches)
{
    SettingsForm form = SettingsForm::defaults();
    NIBBLER_COMPARE(static_cast<int>(form.performancePreset()), static_cast<int>(PerformancePreset::Default));
    // Every preset but Custom is what it sets, and its name.
    for (const PerformancePreset preset : SettingsForm::performancePresets()) {
        NIBBLER_DATA_ROW(SettingsForm::presetName(preset));
        if (preset == PerformancePreset::Custom)
            continue;
        SettingsForm f = SettingsForm::defaults();
        f.applyPerformancePreset(preset);
        NIBBLER_COMPARE(static_cast<int>(f.performancePreset()), static_cast<int>(preset));
    }
    // Faster writing: the 16-bit attention index alone; Faster editing:
    // wide copy rounds besides.
    form.applyPerformancePreset(PerformancePreset::Writing);
    NIBBLER_VERIFY(form.qsaKey16);
    NIBBLER_VERIFY(!form.copyWide);
    form.applyPerformancePreset(PerformancePreset::Editing);
    NIBBLER_VERIFY(form.qsaKey16);
    NIBBLER_VERIFY(form.copyWide);
    // Everything on, the 8-bit path for short prompts with it; back to the
    // defaults, the 8-bit prompt path's key left out (the server's own on).
    form.applyPerformancePreset(PerformancePreset::Everything);
    NIBBLER_VERIFY(form.shortPromptsK8 && form.largePromptChunks && form.snapStride);
    form.applyPerformancePreset(PerformancePreset::Default);
    NIBBLER_VERIFY(form.isDefault(SettingsField::PromptK8));
    NIBBLER_COMPARE(form.promptK8, std::string());
    NIBBLER_VERIFY(!form.copyWide && !form.qsaKey16 && !form.shortPromptsK8);
    // One switch off a preset: Custom, which changes nothing when applied.
    form.applyPerformancePreset(PerformancePreset::Editing);
    form.kv8 = true;
    NIBBLER_COMPARE(static_cast<int>(form.performancePreset()), static_cast<int>(PerformancePreset::Custom));
    form.applyPerformancePreset(PerformancePreset::Custom);
    NIBBLER_VERIFY(form.kv8 && form.copyWide && form.qsaKey16);
    // The RAM cache is no switch: any amount keeps the preset.
    form.kv8 = false;
    form.hostCacheGib = "8";
    NIBBLER_COMPARE(static_cast<int>(form.performancePreset()), static_cast<int>(PerformancePreset::Editing));
}

// For a server with the newer defaults: the four switches on by default
// (the wide rounds and the index copy off with the tables in the share),
// each back to that default on reset, the presets made from them, the
// form's settings for that server; the tables in and out take the wide
// rounds and the index copy along where they are at the default.
NIBBLER_TEST_CASE(theNewerDefaultsAreTheFormsDefaults)
{
    const SettingsForm older = SettingsForm::defaults();
    NIBBLER_VERIFY(!older.newDefaults && !older.kv8 && !older.copyWide && !older.qsaKey16);
    const SettingsForm newer = SettingsForm::defaults(true);
    NIBBLER_VERIFY(newer.newDefaults);
    NIBBLER_VERIFY(newer.kv8 && newer.copyWide && newer.snapStride && newer.qsaKey16);
    const SettingsForm tables = SettingsForm::defaults(true, true);
    NIBBLER_VERIFY(tables.tablesGpu && tables.kv8 && !tables.copyWide && !tables.qsaKey16);
    for (const SettingsField field : SettingsForm::allFields()) {
        NIBBLER_DATA_ROW(std::to_string(static_cast<int>(field)));
        NIBBLER_VERIFY(newer.isDefault(field));
        // With the tables in the share only the tables are off the default.
        NIBBLER_COMPARE(tables.isDefault(field), field != SettingsField::TablesGpu);
    }
    NIBBLER_COMPARE(static_cast<int>(newer.performancePreset()), static_cast<int>(PerformancePreset::Default));
    NIBBLER_VERIFY(newer.toSettings() == ServerSettings::defaultsFor(true));
    NIBBLER_VERIFY(SettingsForm::fromSettings(ServerSettings::defaultsFor(true)) == newer);

    // Off, and back with a reset.
    SettingsForm form = newer;
    form.kv8 = false;
    form.copyWide = false;
    NIBBLER_VERIFY(!form.isDefault(SettingsField::Kv8));
    NIBBLER_COMPARE(static_cast<int>(form.performancePreset()), static_cast<int>(PerformancePreset::Custom));
    form.resetField(SettingsField::Kv8);
    form.resetField(SettingsField::CopyWide);
    NIBBLER_VERIFY(form.kv8 && form.copyWide);
    NIBBLER_VERIFY(form.toSettings().newDefaults);

    // The tables in the share: the wide rounds and the index copy follow;
    // one turned on by hand stays on, and out of the share again all is
    // on, the default.
    form.setTablesGpu(true);
    NIBBLER_VERIFY(form.tablesGpu && !form.copyWide && !form.qsaKey16);
    NIBBLER_VERIFY(form.isDefault(SettingsField::CopyWide));
    NIBBLER_COMPARE(static_cast<int>(form.performancePreset()), static_cast<int>(PerformancePreset::Default));
    form.applyPerformancePreset(PerformancePreset::Editing);
    NIBBLER_VERIFY(form.copyWide && form.qsaKey16);
    form.qsaKey16 = false;
    form.setTablesGpu(false);
    NIBBLER_VERIFY(form.copyWide && form.qsaKey16);
    // Reset of the tables does the same.
    form.setTablesGpu(true);
    form.resetField(SettingsField::TablesGpu);
    NIBBLER_VERIFY(!form.tablesGpu && form.copyWide && form.qsaKey16);
    // For an older server the tables take nothing along.
    SettingsForm old = older;
    old.copyWide = true;
    old.setTablesGpu(true);
    NIBBLER_VERIFY(old.copyWide && !old.qsaKey16);

    // The settings for 64 GB machines put the tables in the share: the
    // wide rounds and the index copy go off with them there.
    SettingsForm small = newer;
    small.apply64GbSettings();
    NIBBLER_VERIFY(small.tablesGpu && small.kv8 && !small.copyWide && !small.qsaKey16);
    NIBBLER_VERIFY(small.has64GbSettings());
}
