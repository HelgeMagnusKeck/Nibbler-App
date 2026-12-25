// The application's own update from its GitHub releases (see the header).

#include "AppUpdater.h"

#include "core/Machine.h"
#include "core/logging/LogCategories.h"
#include "core/utils/Paths.h"
#include "core/utils/Sha256.h"
#include "core/utils/StringUtils.h"
#include "core/utils/WideString.h"
#include "net/GitHubRelease.h"
#include "net/HttpClient.h"
#include "net/VerifiedDownload.h"

#include <filesystem>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
#else
#include "platform/ShellOpen.h"

#include <cwctype>
#endif

namespace nibbler {

namespace {

namespace fs = std::filesystem;
using State = AppUpdateStatus::State;

// Inno Setup's exit codes for a setup that did not go ahead: it could not
// start -- as when Windows' prompt for an administrator is declined -- or
// it was cancelled before or during the installation, which it then rolls
// back. ERROR_CANCELLED is what Windows says for the prompt itself.
#ifdef _WIN32
constexpr unsigned long kCancelledCodes[] = { 1, 2, 5, ERROR_CANCELLED };

std::string systemMessage(DWORD code)
{
    const DWORD flags = FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM
                      | FORMAT_MESSAGE_IGNORE_INSERTS;
    wchar_t* text = nullptr;
    DWORD length = FormatMessageW(flags, nullptr, code, MAKELANGID(LANG_ENGLISH, SUBLANG_ENGLISH_US),
                                  reinterpret_cast<LPWSTR>(&text), 0, nullptr);
    if (length == 0)
        length = FormatMessageW(flags, nullptr, code, 0, reinterpret_cast<LPWSTR>(&text), 0, nullptr);
    std::string message = length ? trimmed(fromWide(std::wstring_view(text, length))) : std::string();
    LocalFree(text);
    while (!message.empty() && message.back() == '.')
        message.pop_back();
    return message.empty() ? format("system error %lu", static_cast<unsigned long>(code)) : message;
}

// The SHA-256 of what `file` holds, read through the handle from its start;
// empty where it could not be read.
std::string hashOf(HANDLE file)
{
    LARGE_INTEGER start = {};
    if (!SetFilePointerEx(file, start, nullptr, FILE_BEGIN))
        return {};
    Sha256 hash;
    std::vector<char> buffer(1 << 20);
    for (;;) {
        DWORD read = 0;
        if (!ReadFile(file, buffer.data(), static_cast<DWORD>(buffer.size()), &read, nullptr))
            return {};
        if (read == 0)
            break;
        hash.update(buffer.data(), read);
    }
    return hash.finishHex();
}

// The update runs the release's installer.
constexpr bool kNeedsInstaller = true;
#else
// No installer runs on Linux; the codes stay for installerEndedText().
constexpr unsigned long kCancelledCodes[] = { 1, 2, 5 };

// The update opens the release's page on Linux (update()): a release is
// one without an installer for Windows as well.
constexpr bool kNeedsInstaller = false;
#endif

} // namespace

// ---------------------------------------------------------------------
// The release
// ---------------------------------------------------------------------

namespace AppUpdate {

bool isInstallerName(const std::string& name)
{
    const std::string lower = toLower(name);
    const std::string prefix = "nibbler-";
    // This copy's own processor: a release has an installer for each.
    const std::string suffix = std::string("-") + Machine::kArchitecture + ".exe";
    return lower.size() > prefix.size() + suffix.size() && lower.starts_with(prefix)
           && lower.ends_with(suffix) && lower.find_first_of("\\/:*?\"<>|") == std::string::npos;
}

std::optional<AppReleaseInfo> fromRelease(const GitHubRelease::Release& release, std::string* error)
{
    AppReleaseInfo info;
    info.version = release.version;
    info.tag = release.tag;
    info.pageUrl = release.pageUrl;
    info.publishedAt = release.publishedAt;
    for (const GitHubRelease::Asset& asset : release.assets) {
        if (asset.url.empty())
            continue;
        if (info.installerName.empty() && isInstallerName(asset.name)) {
            info.installerName = asset.name;
            info.installerUrl = asset.url;
            info.installerSize = asset.size;
            info.installerSha256 = asset.sha256;
        } else if (toLower(asset.name) == "sha256sums") {
            info.sumsUrl = asset.url;
        }
    }
    if (info.installerName.empty() && kNeedsInstaller) {
        if (error)
            *error = format("Release %s has no installer for %s (Nibbler-%s-%s.exe).", info.tag.c_str(),
                            Machine::kSystem, info.version.c_str(), Machine::kArchitecture);
        return std::nullopt;
    }
    if (error)
        error->clear();
    return info;
}

std::optional<AppReleaseInfo> parse(const std::string& json, std::string* error)
{
    const std::optional<GitHubRelease::Release> release = GitHubRelease::parse(json, error);
    if (!release)
        return std::nullopt;
    return fromRelease(*release, error);
}

bool isNewer(const std::string& release, const std::string& current)
{
    return GitHubRelease::compareVersions(release, current) > 0;
}

std::string installerArguments(const std::string& logPath)
{
    return "/VERYSILENT /SUPPRESSMSGBOXES /NORESTART /CLOSEAPPLICATIONS /NORESTARTAPPLICATIONS "
           "/RESTARTAPP=1 /LOG=\"" + Paths::toNative(logPath) + "\"";
}

std::string installerEndedText(unsigned long code, const std::string& logPath)
{
    if (code == 0)
        return "The installer finished, and this copy of Nibbler went on running: start Nibbler "
               "again for the new version.";
    for (const unsigned long cancelled : kCancelledCodes)
        if (code == cancelled)
            return "The update was cancelled; Nibbler was not changed.";
    return format("The installer stopped with code %lu; its log is %s.", code,
                  Paths::toNative(logPath).c_str());
}

bool startedByUpdate(const std::wstring& commandLine)
{
#ifndef _WIN32
    // The words of the line after the first, the program, split at spaces:
    // nothing on Linux starts the application with an argument quoted.
    bool first = true;
    size_t at = 0;
    while (at < commandLine.size()) {
        while (at < commandLine.size() && std::iswspace(commandLine[at]))
            ++at;
        size_t end = at;
        while (end < commandLine.size() && !std::iswspace(commandLine[end]))
            ++end;
        if (end > at) {
            std::wstring word = commandLine.substr(at, end - at);
            for (wchar_t& c : word)
                c = static_cast<wchar_t>(std::towlower(c));
            if (!first && word == kUpdatedArgument)
                return true;
            first = false;
        }
        at = end;
    }
    return false;
#else
    if (commandLine.empty())
        return false;
    int count = 0;
    LPWSTR* arguments = CommandLineToArgvW(commandLine.c_str(), &count);
    if (!arguments)
        return false;
    bool found = false;
    // The first is the program.
    for (int i = 1; i < count && !found; ++i)
        found = _wcsicmp(arguments[i], kUpdatedArgument) == 0;
    LocalFree(arguments);
    return found;
#endif
}

} // namespace AppUpdate

// ---------------------------------------------------------------------
// The updater
// ---------------------------------------------------------------------

AppUpdater::AppUpdater()
    : AppUpdater(Config())
{
}

AppUpdater::AppUpdater(Config config)
    : m_config(std::move(config))
#ifdef _WIN32
    , m_stop(CreateEventW(nullptr, TRUE, FALSE, nullptr))
#endif
{
}

AppUpdater::~AppUpdater()
{
    m_abort = true;
#ifdef _WIN32
    if (m_stop)
        SetEvent(m_stop);
#endif
    if (m_worker.joinable())
        m_worker.join();
#ifdef _WIN32
    if (m_stop)
        CloseHandle(m_stop);
#endif
}

bool AppUpdater::busy() const
{
    return m_status.state == State::Checking || m_status.state == State::Downloading
           || m_status.state == State::Installing;
}

std::string AppUpdater::folder() const
{
    if (!m_config.folder.empty())
        return m_config.folder;
    std::error_code error;
    const fs::path temp = fs::temp_directory_path(error);
    return error ? std::string() : Paths::fromFsPath(temp / "nibbler-update");
}

std::string AppUpdater::logPath() const
{
    return folder() + "/setup.log";
}

void AppUpdater::check()
{
    if (busy())
        return;
    m_status.state = State::Checking;
    m_status.message.clear();
    changed.emit();
    startJob([this, url = m_config.latestUrl, current = m_config.currentVersion] {
        std::string error;
        std::optional<AppReleaseInfo> release;
        if (const std::optional<GitHubRelease::Release> latest =
                GitHubRelease::fetchLatest(url, "Nibbler", &error, &m_abort))
            release = AppUpdate::fromRelease(*latest, &error);
#ifdef _WIN32
        if (release)
            logInfo(lcApp) << "the latest release of Nibbler is" << release->tag << "with"
                           << release->installerName << "- this copy is" << current;
#else
        // Its Windows installer is nothing to this copy: its page is.
        if (release)
            logInfo(lcApp) << "the latest release of Nibbler is" << release->tag << "at"
                           << release->pageUrl << "- this copy is" << current;
#endif
        else
            logWarning(lcApp) << "Nibbler's latest release could not be read:" << error;
        post([release, error, current](AppUpdateStatus& s) {
            if (!release) {
                s.state = State::CheckFailed;
                s.release.reset();
                s.message = error;
                return;
            }
            s.release = release;
            s.message.clear();
            s.state = AppUpdate::isNewer(release->version, current) ? State::Available : State::UpToDate;
        });
    });
}

void AppUpdater::update()
{
    if (m_status.state != State::Available || !m_status.release)
        return;
#ifndef _WIN32
    // Nothing is installed on Linux: the new version's page, where it is
    // downloaded by hand (DisplayText::appUpdateState() says so).
    ShellOpen::openUrl(m_status.release->pageUrl.empty() ? std::string(AppUpdate::kReleasesUrl)
                                                         : m_status.release->pageUrl);
    return;
#endif
    m_status.state = State::Downloading;
    m_status.done = 0;
    m_status.total = m_status.release->installerSize;
    m_status.message.clear();
    changed.emit();
    startJob([this, release = *m_status.release] { runUpdate(release); });
}

void AppUpdater::cancel()
{
    if (m_status.state == State::Downloading)
        m_abort = true;
}

void AppUpdater::startJob(std::function<void()> job)
{
    // The last job's last act was to post its result: the join takes no
    // time.
    if (m_worker.joinable())
        m_worker.join();
    m_abort = false;
    m_worker = std::thread(std::move(job));
}

void AppUpdater::post(std::function<void(AppUpdateStatus&)> change)
{
    postSelf([this, change = std::move(change)] {
        change(m_status);
        changed.emit();
    });
}

#ifndef _WIN32
void AppUpdater::runUpdate(AppReleaseInfo release)
{
    // Never started on Linux (update() opens the release's page instead).
    (void)release;
}

AppUpdater::Launch AppUpdater::launchInstaller(const std::string& installer, const std::string& arguments)
{
    (void)installer;
    (void)arguments;
    Launch out;
    out.error = "Nibbler does not update itself on Linux";
    return out;
}
#else
void AppUpdater::runUpdate(AppReleaseInfo release)
{
    const auto fail = [this](const std::string& why) {
        logWarning(lcApp) << "the update was not installed:" << loggablePath(why);
        post([why](AppUpdateStatus& s) {
            s.state = State::Available;
            s.message = why;
            s.done = s.total = 0;
        });
    };
    const auto cancelled = [&fail] { fail("The download was cancelled; Nibbler was not changed."); };

    // A folder of the update's own, emptied of an earlier one's installer.
    const std::string where = folder();
    std::error_code error;
    if (!where.empty())
        fs::remove_all(Paths::toFsPath(where), error);
    if (where.empty() || !Paths::makePath(where))
        return fail("No folder could be made for the download.");

    // Nothing runs that the release does not name a SHA-256 for.
    std::string sha256 = release.installerSha256;
    if (sha256.empty() && !release.sumsUrl.empty()) {
        Http::Options options;
        options.abort = &m_abort;
        options.maxBodyBytes = 1u << 20;
        const Http::Response sums = Http::get(release.sumsUrl, options);
        if (sums.cancelled || m_abort)
            return cancelled();
        if (sums.ok())
            sha256 = GitHubRelease::sha256FromSums(sums.body, release.installerName);
    }
    if (sha256.empty())
        return fail(format("Release %s gives no SHA-256 for %s, so it was not downloaded.",
                           release.tag.c_str(), release.installerName.c_str()));
    if (release.installerSize <= 0)
        return fail(format("Release %s does not give the size of %s, so it was not downloaded.",
                           release.tag.c_str(), release.installerName.c_str()));

    const std::string path = where + "/" + release.installerName;
    logInfo(lcApp) << "downloading" << release.installerName << "of" << release.tag
                   << format("(%lld bytes)", static_cast<long long>(release.installerSize));
    int shownPercent = -1;
    const VerifiedDownload::Result download = VerifiedDownload::run(
        release.installerUrl, path, release.installerSize, sha256, "The update",
        [this, &shownPercent](const VerifiedDownload::Progress& p) {
            const int percent = p.total > 0 ? static_cast<int>(p.done * 100 / p.total) : 0;
            if (p.checking || percent == shownPercent)
                return;
            shownPercent = percent;
            post([p](AppUpdateStatus& s) {
                s.done = p.done;
                s.total = p.total;
            });
        },
        {}, &m_abort);
    // A file that failed its check is not left about to be run by hand.
    if (download.cancelled || !download.ok)
        fs::remove(Paths::toFsPath(path), error);
    if (download.cancelled)
        return cancelled();
    if (!download.ok)
        return fail(download.error);

    // What was checked is what runs: the file is held against changes
    // until the installer has started from it, and read once more through
    // that hold.
    HANDLE file = CreateFileW(Paths::toFsPath(path).wstring().c_str(), GENERIC_READ, FILE_SHARE_READ,
                              nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return fail("The downloaded installer could not be opened: " + systemMessage(GetLastError()) + ".");
    if (hashOf(file) != toLower(sha256)) {
        CloseHandle(file);
        fs::remove(Paths::toFsPath(path), error);
        return fail("The downloaded installer changed after it was checked, and was not started.");
    }
    logInfo(lcApp) << "starting the installer of" << release.tag;
    const Launch launch = m_config.launch ? m_config.launch(path, AppUpdate::installerArguments(logPath()))
                                          : launchInstaller(path, AppUpdate::installerArguments(logPath()));
    CloseHandle(file);
    if (launch.cancelled)
        return fail("The update was cancelled; Nibbler was not changed.");
    if (!launch.process)
        return fail("The installer could not be started: " + launch.error + ".");

    post([](AppUpdateStatus& s) { s.state = State::Installing; });
    // The installer closes this copy as it goes on; while it does not, it
    // has ended without -- declined, cancelled, failed -- or the
    // application is ending.
    const HANDLE waits[] = { static_cast<HANDLE>(launch.process), m_stop };
    const DWORD which = WaitForMultipleObjects(2, waits, FALSE, INFINITE);
    if (which == WAIT_OBJECT_0) {
        DWORD code = 0;
        GetExitCodeProcess(static_cast<HANDLE>(launch.process), &code);
        logWarning(lcApp) << "the installer ended with" << static_cast<unsigned long>(code)
                          << "while Nibbler still ran";
        const std::string text = AppUpdate::installerEndedText(code, logPath());
        post([text](AppUpdateStatus& s) {
            s.state = State::Available;
            s.message = text;
            s.done = s.total = 0;
        });
    }
    CloseHandle(static_cast<HANDLE>(launch.process));
}

AppUpdater::Launch AppUpdater::launchInstaller(const std::string& installer, const std::string& arguments)
{
    Launch out;
    const std::wstring exe = toWide(Paths::toNative(installer));
    std::wstring line = L"\"" + exe + L"\" " + toWide(arguments);
    STARTUPINFOW startup = {};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION info = {};
    // Out of the application's job, where it has one and lets go: the
    // installer closes this copy, and a job that ends its processes with
    // it would take the installer along.
    BOOL started = CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, FALSE,
                                  CREATE_BREAKAWAY_FROM_JOB, nullptr, nullptr, &startup, &info);
    if (!started && GetLastError() == ERROR_ACCESS_DENIED)
        started = CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr,
                                 &startup, &info);
    if (started) {
        CloseHandle(info.hThread);
        out.process = info.hProcess;
        return out;
    }
    DWORD error = GetLastError();
    if (error == ERROR_ELEVATION_REQUIRED) {
        // An installer whose manifest asks for an administrator: through
        // the shell, which shows Windows' prompt.
        const std::wstring parameters = toWide(arguments);
        SHELLEXECUTEINFOW shell = {};
        shell.cbSize = sizeof(shell);
        shell.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
        shell.lpFile = exe.c_str();
        shell.lpParameters = parameters.c_str();
        shell.nShow = SW_SHOWNORMAL;
        if (ShellExecuteExW(&shell) && shell.hProcess) {
            out.process = shell.hProcess;
            return out;
        }
        error = GetLastError();
        if (error == ERROR_CANCELLED) {
            out.cancelled = true;
            return out;
        }
    }
    out.error = systemMessage(error);
    return out;
}

#endif

} // namespace nibbler
