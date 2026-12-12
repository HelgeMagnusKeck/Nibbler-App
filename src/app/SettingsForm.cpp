#include "SettingsForm.h"

#include "server/ServerCommand.h"

#include <cctype>
#include <charconv>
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
    const auto separator = [](char c) { return c == '\\' || c == '/'; };
    // D:\... and \\server\share\...
    if (path.size() >= 3 && std::isalpha(static_cast<unsigned char>(path[0])) && path[1] == ':'
        && separator(path[2]))
        return true;
    return path.size() >= 3 && separator(path[0]) && separator(path[1]);
}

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

std::string tooLong()
{
    return "At most " + std::to_string(L::kTextMaxLength) + " characters.";
}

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
    form.w4File = s.w4File;
    form.promptK8 = s.promptK8;
    form.images = s.images;
    form.imageFetch = s.imageFetch;
    form.imageMaxPixels = optionalText(s.imageMaxPixels);
    form.imageCacheMib = optionalText(s.imageCacheMib);
    form.thinkingLoop = optionalText(s.thinkingLoop);
    form.answerRoom = optionalText(s.answerRoom);
    form.alias = s.alias;
    form.buildInfo = s.buildInfo;
    form.lateSystemAsUser = s.lateSystemAsUser;
    return form;
}

SettingsForm SettingsForm::defaults()
{
    return fromSettings(ServerSettings());
}

bool SettingsForm::isDefault(SettingsField field) const
{
    const SettingsForm d = defaults();
    switch (field) {
    case SettingsField::Port: return trimmed(port) == d.port;
    case SettingsField::Lan: return lan == d.lan;
    case SettingsField::ApiKey: return apiKey.empty();
    case SettingsField::AllowedHosts: return splitList(allowedHosts).empty();
    case SettingsField::TrustedOrigins: return splitList(trustedOrigins).empty();
    case SettingsField::Ctx: return trimmed(ctx) == d.ctx;
    case SettingsField::Slots: return trimmed(slots) == d.slots;
    case SettingsField::KvGib: return kvAuto;
    case SettingsField::W4File: return unquoted(w4File).empty();
    case SettingsField::PromptK8: return promptK8.empty();
    case SettingsField::Images: return images == d.images;
    case SettingsField::ImageFetch: return imageFetch == d.imageFetch;
    case SettingsField::ImageMaxPixels: return trimmed(imageMaxPixels).empty();
    case SettingsField::ImageCacheMib: return trimmed(imageCacheMib).empty();
    case SettingsField::ThinkingLoop: return trimmed(thinkingLoop).empty();
    case SettingsField::AnswerRoom: return trimmed(answerRoom).empty();
    case SettingsField::Alias: return trimmed(alias).empty();
    case SettingsField::BuildInfo: return trimmed(buildInfo).empty();
    case SettingsField::LateSystemAsUser: return lateSystemAsUser == d.lateSystemAsUser;
    }
    return true;
}

void SettingsForm::resetField(SettingsField field)
{
    const SettingsForm d = defaults();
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
    case SettingsField::W4File: w4File.clear(); break;
    case SettingsField::PromptK8: promptK8.clear(); break;
    case SettingsField::Images: images = d.images; break;
    case SettingsField::ImageFetch: imageFetch = d.imageFetch; break;
    case SettingsField::ImageMaxPixels: imageMaxPixels.clear(); break;
    case SettingsField::ImageCacheMib: imageCacheMib.clear(); break;
    case SettingsField::ThinkingLoop: thinkingLoop.clear(); break;
    case SettingsField::AnswerRoom: answerRoom.clear(); break;
    case SettingsField::Alias: alias.clear(); break;
    case SettingsField::BuildInfo: buildInfo.clear(); break;
    case SettingsField::LateSystemAsUser: lateSystemAsUser = d.lateSystemAsUser; break;
    }
}

std::string SettingsForm::problem(SettingsField field,
                                  const std::function<bool(const std::string&)>& fileExists) const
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
    case SettingsField::W4File: {
        const std::string path = unquoted(w4File);
        if (path.empty())
            return {};
        if (!isFullPath(path) || hasControl(path))
            return "Enter the file's full path, such as D:\\Models\\dense-nvfp4.safetensors.";
        if (fileExists && !fileExists(path))
            return "There is no file at this path.";
        return {};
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
    case SettingsField::BuildInfo: {
        const std::string info = trimmed(buildInfo);
        if (hasControl(info))
            return "Enter one line of text.";
        if (static_cast<int>(info.size()) > L::kTextMaxLength)
            return tooLong();
        return {};
    }
    case SettingsField::Lan:
    case SettingsField::PromptK8:
    case SettingsField::Images:
    case SettingsField::ImageFetch:
    case SettingsField::LateSystemAsUser:
        return {};
    }
    return {};
}

std::string SettingsForm::caution(SettingsField field) const
{
    if (field == SettingsField::ApiKey && lan && apiKey.empty())
        return "Without a key, anyone on your network can use the server.";
    return {};
}

bool SettingsForm::valid(const std::function<bool(const std::string&)>& fileExists) const
{
    for (const SettingsField field : allFields())
        if (!problem(field, fileExists).empty())
            return false;
    return true;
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
    if (ok(SettingsField::W4File))
        s.w4File = unquoted(w4File);
    s.promptK8 = promptK8 == "on" || promptK8 == "off" ? promptK8 : std::string();
    s.images = images;
    s.imageFetch = imageFetch;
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
    if (ok(SettingsField::BuildInfo))
        s.buildInfo = trimmed(buildInfo);
    s.lateSystemAsUser = lateSystemAsUser;
    return s;
}

const char* SettingsForm::optionOf(SettingsField field)
{
    switch (field) {
    case SettingsField::AllowedHosts: return "--allowed-host";
    case SettingsField::TrustedOrigins: return "--trusted-origin";
    case SettingsField::Images: return "--no-vision";
    case SettingsField::ImageFetch: return "--no-image-fetch";
    case SettingsField::ImageMaxPixels: return "--image-max-pixels";
    case SettingsField::ImageCacheMib: return "--image-cache-mib";
    case SettingsField::ThinkingLoop: return "--thinking-loop";
    case SettingsField::AnswerRoom: return "--answer-room";
    case SettingsField::Alias: return "--alias";
    case SettingsField::BuildInfo: return "--build-info";
    case SettingsField::LateSystemAsUser: return "--late-system-as-user";
    default: return "";
    }
}

const std::vector<SettingsField>& SettingsForm::allFields()
{
    static const std::vector<SettingsField> fields = {
        SettingsField::Port,           SettingsField::Lan,          SettingsField::ApiKey,
        SettingsField::AllowedHosts,   SettingsField::TrustedOrigins, SettingsField::Ctx,
        SettingsField::Slots,          SettingsField::KvGib,        SettingsField::W4File,
        SettingsField::PromptK8,       SettingsField::Images,       SettingsField::ImageFetch,
        SettingsField::ImageMaxPixels, SettingsField::ImageCacheMib, SettingsField::ThinkingLoop,
        SettingsField::AnswerRoom,     SettingsField::Alias,        SettingsField::BuildInfo,
        SettingsField::LateSystemAsUser,
    };
    return fields;
}

} // namespace nibbler
