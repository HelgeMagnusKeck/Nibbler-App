#include "ShellOpen.h"

#include "core/logging/LogCategories.h"
#include "core/logging/LogManager.h"
#include "core/utils/Paths.h"
#include "core/utils/WideString.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <system_error>

namespace nibbler::ShellOpen {

namespace {

bool startsWithNoCase(const std::string& text, const char* prefix)
{
    size_t i = 0;
    for (; prefix[i]; ++i) {
        if (i >= text.size())
            return false;
        if (std::tolower(static_cast<unsigned char>(text[i])) != prefix[i])
            return false;
    }
    return true;
}

bool shellOpen(const std::wstring& target)
{
    // ShellExecute's own documented failure: a value of 32 or less.
    const auto result = reinterpret_cast<INT_PTR>(
        ShellExecuteW(nullptr, L"open", target.c_str(), nullptr, nullptr, SW_SHOWNORMAL));
    return result > 32;
}

} // namespace

bool isWebUrl(const std::string& url)
{
    const bool http = startsWithNoCase(url, "http://");
    const bool https = startsWithNoCase(url, "https://");
    if (!http && !https)
        return false;
    const size_t hostStart = https ? 8 : 7;
    if (url.size() <= hostStart)
        return false;
    // No spaces, quotes or control characters: nothing the shell would
    // split or read as more than the one address.
    return std::none_of(url.begin(), url.end(), [](char c) {
        const auto u = static_cast<unsigned char>(c);
        return u <= 0x20 || u == 0x7f || c == '"' || c == '<' || c == '>' || c == '|'
            || c == '^' || c == '`';
    });
}

bool openUrl(const std::string& url)
{
    if (!isWebUrl(url))
        return false;
    if (!shellOpen(toWide(url))) {
        logWarning(lcApp) << "the browser could not be opened at" << url;
        return false;
    }
    return true;
}

bool openFolder(const std::string& folder)
{
    std::error_code error;
    const std::filesystem::path path = Paths::toFsPath(folder);
    if (folder.empty() || !std::filesystem::is_directory(path, error))
        return false;
    std::wstring native = path.wstring();
    std::replace(native.begin(), native.end(), L'/', L'\\');
    if (!shellOpen(native)) {
        logWarning(lcApp) << "Explorer could not be opened at" << loggablePath(folder);
        return false;
    }
    return true;
}

bool openTextFile(const std::string& path)
{
    std::error_code error;
    const std::filesystem::path file = Paths::toFsPath(path);
    if (path.empty() || !std::filesystem::is_regular_file(file, error))
        return false;
    std::wstring native = file.wstring();
    std::replace(native.begin(), native.end(), L'/', L'\\');
    const std::wstring parameters = L"\"" + native + L"\"";
    const auto result = reinterpret_cast<INT_PTR>(
        ShellExecuteW(nullptr, L"open", L"notepad.exe", parameters.c_str(), nullptr, SW_SHOWNORMAL));
    if (result <= 32) {
        logWarning(lcApp) << "Notepad could not be opened on" << loggablePath(path);
        return false;
    }
    return true;
}

} // namespace nibbler::ShellOpen
