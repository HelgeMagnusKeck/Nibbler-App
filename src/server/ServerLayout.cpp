#include "ServerLayout.h"

#include "core/utils/Paths.h"
#include "core/utils/StringUtils.h"
#include "core/utils/WideString.h"

#include <utility>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shlobj.h>
#else
#include <cstdlib>
#endif

namespace nibbler {

namespace {

#ifdef _WIN32
std::string normalized(std::string folder)
{
    folder = replaceAll(std::move(folder), "\\", "/");
    while (folder.size() > 3 && folder.back() == '/')
        folder.pop_back();
    return folder;
}
#else
// No trailing slash but the root's own; a backslash is a character of a
// Linux name, not a separator.
std::string normalized(std::string folder)
{
    while (folder.size() > 1 && folder.back() == '/')
        folder.pop_back();
    return folder;
}
#endif

#ifdef _WIN32
std::string environment(const wchar_t* name)
{
    const DWORD length = GetEnvironmentVariableW(name, nullptr, 0);
    if (length == 0)
        return {};
    std::wstring value(length, L'\0');
    const DWORD written = GetEnvironmentVariableW(name, value.data(), length);
    value.resize(written);
    return fromWide(value);
}
#endif

} // namespace

ServerLayout::ServerLayout(std::string folder)
    : root(normalized(std::move(folder)))
{
}

std::string ServerLayout::logFile(int port) const
{
    return logsDir() + format("/nibbler-%d.log", port);
}

#ifdef _WIN32
std::string ServerLayout::defaultRoot()
{
    const std::string overridden = environment(L"NIBBLER_SERVER_ROOT");
    if (!overridden.empty())
        return normalized(overridden);

    PWSTR wide = nullptr;
    std::string base;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &wide)))
        base = fromWide(wide);
    CoTaskMemFree(wide);
    if (base.empty())
        base = Paths::home() + "/AppData/Local";
    return normalized(base) + "/Nibbler";
}
#else
std::string ServerLayout::defaultRoot()
{
    // Absolute only, as the XDG folders are taken.
    const char* overridden = std::getenv("NIBBLER_SERVER_ROOT");
    if (overridden && overridden[0] == '/')
        return normalized(overridden);
    return normalized(Paths::dataHome()) + "/nibbler";
}
#endif

} // namespace nibbler
