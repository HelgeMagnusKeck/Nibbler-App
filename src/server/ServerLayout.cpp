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

std::string ServerLayout::defaultKvDiskDir()
{
    return defaultRoot() + "/kv-disk";
}

std::string ServerLayout::defaultMistralKvDiskDir()
{
    return defaultRoot() + "/kv-disk-mistral";
}

ServerSettings ServerSettings::defaultsFor(bool newDefaults, bool tablesGpu)
{
    ServerSettings s;
    s.newDefaults = newDefaults;
    s.tablesGpu = tablesGpu;
    if (newDefaults) {
        s.kv8 = s.snapStride = true;
        // The wide rounds' 0.6 GB and the index copy's 5 % are what a PC
        // that needs the tables in the share lacks: the server leaves them
        // off there unless asked.
        s.copyWide = s.qsaKey16 = !tablesGpu;
    }
    return s;
}

void ServerSettings::setTablesGpu(bool on)
{
    const ServerSettings before = defaultsFor(newDefaults, tablesGpu);
    const ServerSettings after = defaultsFor(newDefaults, on);
    if (copyWide == before.copyWide)
        copyWide = after.copyWide;
    if (qsaKey16 == before.qsaKey16)
        qsaKey16 = after.qsaKey16;
    tablesGpu = on;
}

} // namespace nibbler
