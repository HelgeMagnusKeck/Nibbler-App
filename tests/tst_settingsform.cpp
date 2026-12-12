#define NIBBLER_TEST_SUITE "TestSettingsForm"
#include "NibblerTest.h"

#include "app/SettingsForm.h"

#include <iterator>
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
    case SettingsField::W4File: return form.w4File;
    case SettingsField::ImageMaxPixels: return form.imageMaxPixels;
    case SettingsField::ImageCacheMib: return form.imageCacheMib;
    case SettingsField::ThinkingLoop: return form.thinkingLoop;
    case SettingsField::AnswerRoom: return form.answerRoom;
    case SettingsField::Alias: return form.alias;
    case SettingsField::BuildInfo: return form.buildInfo;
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
    s.w4File = "D:\\Models\\dense-nvfp4.safetensors";
    s.alias = "my-model";
    s.images = false;
    s.imageFetch = false;
    s.imageMaxPixels = 1048576;
    s.imageCacheMib = 256;
    s.thinkingLoop = 0;
    s.answerRoom = -1;
    s.lateSystemAsUser = true;
    s.allowedHosts = { "nibbler.local", "my-pc" };
    s.trustedOrigins = { "https://example.com" };
    s.buildInfo = "Nibbler 0.2.1 (test)";
    s.promptK8 = "off";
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
    NIBBLER_VERIFY(!form.lateSystemAsUser);
    for (const std::string* text :
         { &form.apiKey, &form.allowedHosts, &form.trustedOrigins, &form.w4File, &form.promptK8,
           &form.imageMaxPixels, &form.imageCacheMib, &form.thinkingLoop, &form.answerRoom,
           &form.alias, &form.buildInfo })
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
        // A build line may have spaces, but is one line.
        { SettingsField::BuildInfo, "Nibbler 0.2.1 (test)", "" },
        { SettingsField::BuildInfo, "one\ntwo", "Enter one line of text." },
        { SettingsField::BuildInfo, tooLong.c_str(), atMost },
    });
    SettingsForm form = SettingsForm::defaults();
    form.alias = "  my-model ";
    form.buildInfo = " Nibbler test ";
    const ServerSettings s = form.toSettings();
    NIBBLER_COMPARE(s.alias, std::string("my-model"));
    NIBBLER_COMPARE(s.buildInfo, std::string("Nibbler test"));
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
    const char* const full =
        "Enter the file's full path, such as D:\\Models\\dense-nvfp4.safetensors.";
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

    // Whether the file is there is asked where the page can say.
    SettingsForm form = SettingsForm::defaults();
    int asked = 0;
    std::string askedFor;
    const auto missing = [&](const std::string& path) {
        ++asked;
        askedFor = path;
        return false;
    };
    const auto there = [](const std::string&) { return true; };
    form.w4File = "\"D:\\My Models\\w4.safetensors\"";
    NIBBLER_COMPARE(form.problem(SettingsField::W4File, missing),
                    std::string("There is no file at this path."));
    NIBBLER_COMPARE(askedFor, std::string("D:\\My Models\\w4.safetensors"));
    NIBBLER_VERIFY(!form.valid(missing));
    NIBBLER_VERIFY(form.valid(there));
    // Saved without its quotes.
    NIBBLER_COMPARE(form.toSettings().w4File, std::string("D:\\My Models\\w4.safetensors"));
    // Empty is the models folder's, and nothing is looked for.
    asked = 0;
    form.w4File = "  ";
    NIBBLER_COMPARE(form.problem(SettingsField::W4File, missing), std::string());
    NIBBLER_COMPARE(asked, 0);
    NIBBLER_VERIFY(form.isDefault(SettingsField::W4File));
    // Nor where the path is no path.
    form.w4File = "w4.safetensors";
    NIBBLER_COMPARE(form.problem(SettingsField::W4File, missing), std::string(full));
    NIBBLER_COMPARE(asked, 0);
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
    NIBBLER_VERIFY(form.lateSystemAsUser);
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
        { SettingsField::W4File, "" },
        // An environment variable, not an option.
        { SettingsField::PromptK8, "" },
        { SettingsField::Images, "--no-vision" },
        { SettingsField::ImageFetch, "--no-image-fetch" },
        { SettingsField::ImageMaxPixels, "--image-max-pixels" },
        { SettingsField::ImageCacheMib, "--image-cache-mib" },
        { SettingsField::ThinkingLoop, "--thinking-loop" },
        { SettingsField::AnswerRoom, "--answer-room" },
        { SettingsField::Alias, "--alias" },
        { SettingsField::BuildInfo, "--build-info" },
        { SettingsField::LateSystemAsUser, "--late-system-as-user" },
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
