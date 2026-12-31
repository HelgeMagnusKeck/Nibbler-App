#include "InPlaceUpdate.h"

#include "PackageFiles.h"
#include "core/logging/LogCategories.h"
#include "core/utils/Paths.h"
#include "core/utils/StringUtils.h"

#include <nlohmann/json.hpp>

#include <chrono>
#include <filesystem>
#include <thread>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <objbase.h>
#include <shlobj.h>
#else
#include <csignal>
#endif

namespace nibbler::InPlaceUpdate {

namespace {

namespace fs = std::filesystem;
using Json = nlohmann::json;

// It finishes loading a model and saves conversations before it ends.
constexpr auto kStopTime = std::chrono::minutes(2);

Json rulesOf(const std::string& text)
{
    const Json rules = Json::parse(text, nullptr, false);
    const auto its = rules.is_object() ? rules.find("inPlace") : rules.end();
    return rules.is_object() && its != rules.end() && its->is_object() ? *its : Json::object();
}

void remove(const std::string& path)
{
    std::error_code error;
    fs::remove(Paths::toFsPath(path), error);
    if (error)
        logWarning(lcServer) << "could not be removed:" << loggablePath(path) << error.message();
}

#ifdef _WIN32
bool askToStop(unsigned long pid)
{
    const std::wstring name = L"Local\\nibbler-stop-" + std::to_wstring(pid);
    const HANDLE event = OpenEventW(EVENT_MODIFY_STATE, FALSE, name.c_str());
    const bool asked = event && SetEvent(event);
    if (event)
        CloseHandle(event);
    return asked;
}

// The folder of the shortcuts at `place`; NIBBLER_START_MENU has another
// place for all of them, for the tests.
fs::path shortcutFolder(const KNOWNFOLDERID& id, const wchar_t* place)
{
    std::wstring value(32768, L'\0');
    value.resize(GetEnvironmentVariableW(L"NIBBLER_START_MENU", value.data(), static_cast<DWORD>(value.size())));
    if (!value.empty())
        return fs::path(value) / place;
    PWSTR found = nullptr;
    fs::path folder;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &found)))
        folder = found;
    CoTaskMemFree(found);
    return folder;
}

// A shortcut that led to the folder's scripts leads to those of this server.
void repoint(const fs::path& file, const std::string& root)
{
    std::error_code ignored;
    if (!fs::is_regular_file(file, ignored))
        return;
    IShellLinkW* link = nullptr;
    IPersistFile* stored = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link)))
        && SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&stored)))
        && SUCCEEDED(stored->Load(file.c_str(), STGM_READWRITE))) {
        std::wstring folder(32768, L'\0');
        std::wstring target(MAX_PATH, L'\0');
        std::wstring arguments(32768, L'\0');
        link->GetWorkingDirectory(folder.data(), static_cast<int>(folder.size()));
        link->GetPath(target.data(), static_cast<int>(target.size()), nullptr, SLGP_RAWPATH);
        link->GetArguments(arguments.data(), static_cast<int>(arguments.size()));
        folder.resize(wcslen(folder.c_str()));
        target.resize(wcslen(target.c_str()));
        arguments.resize(wcslen(arguments.c_str()));
        if (ServerLayout::same(Paths::fromFsPath(fs::path(folder)), root)) {
            const std::wstring script = fs::path(target).filename().wstring();
            const wchar_t* now = _wcsicmp(script.c_str(), L"Start Nibbler.cmd") == 0     ? L"start-nibbler.cmd"
                               : _wcsicmp(script.c_str(), L"Stop Nibbler.cmd") == 0      ? L"stop-nibbler.cmd"
                               : _wcsicmp(script.c_str(), L"Uninstall Nibbler.cmd") == 0 ? L"uninstall.cmd"
                                                                                         : nullptr;
            if (now)
                link->SetPath((fs::path(folder) / now).c_str());
            // The one at sign-in runs the script itself, with an option it
            // has no more.
            if (const size_t at = arguments.find(L" -Minimized"); at != std::wstring::npos)
                link->SetArguments(arguments.erase(at, 11).c_str());
            link->SetIconLocation(L"", 0);
            stored->Save(file.c_str(), TRUE);
        }
    }
    if (stored)
        stored->Release();
    if (link)
        link->Release();
}

void repointShortcuts(const ServerLayout& layout)
{
    const HRESULT ready = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    for (const fs::path& folder : { shortcutFolder(FOLDERID_Programs, L"Programs") / "Nibbler",
                                    shortcutFolder(FOLDERID_Startup, L"Startup"),
                                    shortcutFolder(FOLDERID_Desktop, L"Desktop") })
        for (const wchar_t* name : { L"Start Nibbler.lnk", L"Stop Nibbler.lnk", L"Uninstall Nibbler.lnk" })
            repoint(folder / name, layout.root);
    if (SUCCEEDED(ready))
        CoUninitialize();
}
#else
bool askToStop(unsigned long pid)
{
    return kill(static_cast<pid_t>(pid), SIGTERM) == 0;
}

// The user's service starts a script that ends at once here, and with it the
// server: it goes.
void removeService(const ServerLayout& layout)
{
    const std::string units = Paths::configHome() + "/systemd/user/";
    std::string unit;
    if (Paths::readFile(units + "nibbler.service", &unit)
        && unit.find("ExecStart=\"" + layout.root + "/start-nibbler.sh\"") != std::string::npos) {
        remove(units + "default.target.wants/nibbler.service");
        remove(units + "nibbler.service");
    }
}
#endif

} // namespace

bool hasEarlierSettings(const ServerLayout& layout)
{
    std::string text;
    if (!Paths::readFile(layout.settingsFile(), &text))
        return false;
    if (text.starts_with("\xEF\xBB\xBF"))
        text.erase(0, 3);
    const Json settings = Json::parse(text, nullptr, false);
    if (!settings.is_object())
        return false;
    if (const auto models = settings.find("models"); models != settings.end() && !models->empty())
        return false;
    // The `signs` of earlier-settings.json, which an earlier server's folder
    // has not got.
    for (const char* sign : { "modelDir", "listen", "ctx", "slots", "w4" })
        if (settings.contains(sign))
            return true;
    return false;
}

std::string keptSettings(const ServerLayout& layout, const std::string& rules)
{
    if (hasEarlierSettings(layout))
        return layout.settingsFile();
    const std::string name = rulesOf(rules).value("settings", std::string());
    const std::string file = layout.root + "/" + name;
    return !name.empty() && Paths::isFile(file) ? file : std::string();
}

bool stop(const ServerLayout& layout, const std::function<bool()>& cancelled)
{
    const auto until = std::chrono::steady_clock::now() + kStopTime;
    unsigned long asked = 0;
    while (const unsigned long pid = PackageFiles::runningFrom(layout.exe())) {
        if (pid != asked && !askToStop(pid))
            return false;
        asked = pid;
        if (std::chrono::steady_clock::now() > until || (cancelled && cancelled()))
            return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    return true;
}

bool keepSettings(const ServerLayout& layout, const std::string& rules, std::string* error)
{
    const std::string kept = rulesOf(rules).value("settings", std::string());
    if (kept.empty()) {
        *error = "the package has no rules for it";
        return false;
    }
    std::error_code why;
    if (Paths::isFile(layout.settingsFile()))
        fs::rename(Paths::toFsPath(layout.settingsFile()), Paths::toFsPath(layout.root + "/" + kept), why);
    if (why)
        *error = why.message();
    return !why;
}

bool clear(const ServerLayout& layout, const std::string& rules, std::string* error)
{
    if (!keepSettings(layout, rules, error))
        return false;
    const Json its = rulesOf(rules);
    const std::string kept = its.value("settings", std::string());
    if (!Paths::isFile(layout.root + "/" + kept)) {
        // Never changed: every setting was its default.
        if (!Paths::writeFileAtomically(layout.root + "/" + kept, "{}\n", error))
            return false;
    }
#ifdef _WIN32
    const char* const files = "windows";
    repointShortcuts(layout);
#else
    const char* const files = "linux";
    removeService(layout);
#endif
    if (its.contains(files) && its[files].is_array())
        for (const Json& name : its[files])
            if (name.is_string() && Paths::isFile(layout.root + "/" + name.get<std::string>()))
                remove(layout.root + "/" + name.get<std::string>());
    // Only the files: the kernels are in folders.
    std::error_code ignored;
    for (const fs::directory_entry& entry : fs::directory_iterator(Paths::toFsPath(layout.binDir()), ignored))
        if (entry.is_regular_file(ignored))
            remove(Paths::fromFsPath(entry.path()));
    return true;
}

} // namespace nibbler::InPlaceUpdate
