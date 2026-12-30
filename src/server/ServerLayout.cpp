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

ServerLayout::ServerLayout(std::string folder)
    : root(normalized(std::move(folder)))
{
}

std::string ServerLayout::exe() const
{
    return binDir() + "/" + kServerExeName;
}

#ifdef _WIN32
std::string ServerLayout::normalized(std::string folder)
{
    folder = replaceAll(trimmed(folder), "\\", "/");
    while (folder.size() > 3 && folder.back() == '/')
        folder.pop_back();
    return folder;
}

bool ServerLayout::same(const std::string& a, const std::string& b)
{
    return toLower(normalized(a)) == toLower(normalized(b));
}

std::string ServerLayout::defaultRoot()
{
    if (const DWORD length = GetEnvironmentVariableW(L"NIBBLER_SERVER_ROOT", nullptr, 0)) {
        std::wstring value(length, L'\0');
        value.resize(GetEnvironmentVariableW(L"NIBBLER_SERVER_ROOT", value.data(), length));
        if (!value.empty())
            return normalized(fromWide(value));
    }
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
// A backslash is a character of a Linux name, not a separator.
std::string ServerLayout::normalized(std::string folder)
{
    folder = trimmed(folder);
    while (folder.size() > 1 && folder.back() == '/')
        folder.pop_back();
    return folder;
}

bool ServerLayout::same(const std::string& a, const std::string& b)
{
    return normalized(a) == normalized(b);
}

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
