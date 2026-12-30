#include "Paths.h"

#include "StringUtils.h"

#include <climits>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string_view>
#include <system_error>

#ifdef _WIN32
#include <windows.h>
#include <io.h>
#include <share.h>
#include <shlobj.h>
#else
#include <cstdlib>
#include <pwd.h>
#include <unistd.h>
#endif

namespace nibbler::Paths {

namespace fs = std::filesystem;

namespace {

#ifdef _WIN32
// The system's ANSI code page: what narrow strings are in on a Windows
// that ignores the manifest. Asked of the system's locale, since under
// the manifest GetACP() answers UTF-8 instead.
UINT systemCodePage()
{
    static const UINT codePage = [] {
        DWORD value = 0;
        const int read = GetLocaleInfoEx(LOCALE_NAME_SYSTEM_DEFAULT,
                                         LOCALE_IDEFAULTANSICODEPAGE | LOCALE_RETURN_NUMBER,
                                         reinterpret_cast<LPWSTR>(&value),
                                         sizeof(value) / sizeof(WCHAR));
        return read > 0 && value != 0 ? static_cast<UINT>(value) : static_cast<UINT>(CP_ACP);
    }();
    return codePage;
}

// `text`, read in `codePage`, as UTF-16. False when it is not valid there.
bool widen(const std::string& text, UINT codePage, std::wstring* out)
{
    out->clear();
    if (text.empty())
        return true;
    if (text.size() > static_cast<size_t>(INT_MAX))
        return false;
    const int size = static_cast<int>(text.size());
    const int length =
        MultiByteToWideChar(codePage, MB_ERR_INVALID_CHARS, text.data(), size, nullptr, 0);
    if (length <= 0)
        return false;
    out->resize(static_cast<size_t>(length));
    if (MultiByteToWideChar(codePage, MB_ERR_INVALID_CHARS, text.data(), size, out->data(),
                            length) == length)
        return true;
    out->clear();
    return false;
}

// UTF-16 as text in `codePage`. False for a character the code page has no
// bytes for: UTF-8 has them for all but an unpaired surrogate, and any
// other would put its default character in instead -- a '?', which names
// some other file or none.
bool narrow(const std::wstring& text, UINT codePage, std::string* out)
{
    out->clear();
    if (text.empty())
        return true;
    if (text.size() > static_cast<size_t>(INT_MAX))
        return false;
    const int size = static_cast<int>(text.size());
    const bool utf8 = codePage == CP_UTF8;
    const DWORD flags = utf8 ? WC_ERR_INVALID_CHARS : WC_NO_BEST_FIT_CHARS;
    BOOL usedDefault = FALSE;
    BOOL* const reportDefault = utf8 ? nullptr : &usedDefault;
    const int length = WideCharToMultiByte(codePage, flags, text.data(), size, nullptr, 0,
                                           nullptr, reportDefault);
    if (length <= 0 || usedDefault)
        return false;
    out->resize(static_cast<size_t>(length));
    if (WideCharToMultiByte(codePage, flags, text.data(), size, out->data(), length, nullptr,
                            reportDefault) == length
        && !usedDefault)
        return true;
    out->clear();
    return false;
}
#endif

// `text` with U+FFFD for each byte that is not part of a UTF-8 sequence.
std::string replacingNonUtf8(std::string_view text)
{
    std::string out;
    out.reserve(text.size());
    for (size_t i = 0; i < text.size();) {
        const size_t length = utf8SequenceLength(text, i);
        if (length == 0) {
            out += "\xEF\xBF\xBD";
            ++i;
            continue;
        }
        out.append(text.substr(i, length));
        i += length;
    }
    return out;
}

#ifdef _WIN32
// Whether this process may write `path`: not where the file is marked
// read-only.
bool isWritable(const std::string& path)
{
    return _waccess(toFsPath(path).c_str(), 2) == 0;
}

std::string knownFolder(REFKNOWNFOLDERID id)
{
    PWSTR wide = nullptr;
    // Freed whether it succeeded or not, as the call asks.
    const bool found = SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &wide));
    const std::string path = found ? fromFsPath(fs::path(wide)) : std::string();
    CoTaskMemFree(wide);
    return path;
}

// The folder the environment variable `name` names in place of one of the
// user's own -- see appData() -- or empty where it names none. Only an
// absolute path is taken: everything here hands out absolute ones.
std::string folderFromEnvironment(const char* name)
{
    // Read wide and made narrow as the known folders are, so a folder with
    // a name outside ASCII comes out as theirs do.
    const std::wstring wideName(name, name + std::char_traits<char>::length(name));
    const DWORD length = GetEnvironmentVariableW(wideName.c_str(), nullptr, 0);
    if (length <= 1)
        return {};
    std::wstring value(length, L'\0');
    const DWORD written = GetEnvironmentVariableW(wideName.c_str(), value.data(), length);
    if (written == 0 || written >= length)
        return {};
    value.resize(written);
    const fs::path folder(value);
    return folder.is_absolute() ? fromFsPath(folder) : std::string();
}
#else
// Whether this process may write `path`: the file's mode and owner allow
// it.
bool isWritable(const std::string& path)
{
    return ::access(path.c_str(), W_OK) == 0;
}

// The folder the environment variable `name` names, or empty where it is
// unset or not an absolute path: the XDG rules ignore a relative one, and
// everything here hands out absolute paths.
std::string folderFromEnvironment(const char* name)
{
    const char* value = std::getenv(name);
    if (!value || !*value)
        return {};
    const fs::path folder(value);
    if (!folder.is_absolute())
        return {};
    std::string out = fromFsPath(folder.lexically_normal());
    while (out.size() > 1 && out.back() == '/')
        out.pop_back();
    return out;
}
#endif

} // namespace

#ifdef _WIN32
std::string home()
{
    return knownFolder(FOLDERID_Profile);
}

std::string appData()
{
    if (std::string folder = folderFromEnvironment("NIBBLER_APP_DATA"); !folder.empty())
        return folder;
    const std::string base = knownFolder(FOLDERID_RoamingAppData);
    return base + "/Nibbler";
}

std::string executableDir()
{
    std::wstring path(32768, L'\0');
    const DWORD length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (length == 0 || length >= path.size())
        return {};
    path.resize(length);
    return fromFsPath(fs::path(path).parent_path());
}
#else
std::string home()
{
    // $HOME as the shell has it, else the account's own entry.
    if (std::string folder = folderFromEnvironment("HOME"); !folder.empty())
        return folder;
    if (const passwd* entry = ::getpwuid(::getuid()); entry && entry->pw_dir && entry->pw_dir[0] == '/')
        return entry->pw_dir;
    return {};
}

std::string configHome()
{
    if (std::string folder = folderFromEnvironment("XDG_CONFIG_HOME"); !folder.empty())
        return folder;
    return home() + "/.config";
}

std::string dataHome()
{
    if (std::string folder = folderFromEnvironment("XDG_DATA_HOME"); !folder.empty())
        return folder;
    return home() + "/.local/share";
}

std::string appData()
{
    if (std::string folder = folderFromEnvironment("NIBBLER_APP_DATA"); !folder.empty())
        return folder;
    return configHome() + "/nibbler";
}

std::string executableDir()
{
    std::error_code error;
    const fs::path self = fs::read_symlink("/proc/self/exe", error);
    return error ? std::string() : fromFsPath(self.parent_path());
}
#endif

bool isFile(const std::string& path)
{
    std::error_code ec;
    return fs::is_regular_file(toFsPath(path), ec);
}

bool isDir(const std::string& path)
{
    std::error_code ec;
    return fs::is_directory(toFsPath(path), ec);
}

bool makePath(const std::string& path)
{
    const fs::path native = toFsPath(path);
    std::error_code ec;
    fs::create_directories(native, ec);
    return fs::is_directory(native, ec);
}

std::string fileName(const std::string& path)
{
    return fromFsPath(toFsPath(path).filename());
}

std::string parentDir(const std::string& path)
{
    return fromFsPath(toFsPath(path).parent_path());
}

#ifdef _WIN32
std::string toNative(const std::string& path)
{
    return replaceAll(path, "/", "\\");
}

fs::path toFsPath(const std::string& path)
{
    std::wstring wide;
    if (widen(path, CP_UTF8, &wide) || widen(path, systemCodePage(), &wide))
        return fs::path(std::move(wide));
    return {};
}

std::string fromFsPath(const fs::path& path)
{
    std::string utf8;
    return narrow(path.generic_wstring(), CP_UTF8, &utf8) ? utf8 : std::string();
}

std::FILE* openFile(const std::string& path, const char* mode)
{
    const fs::path native = toFsPath(path);
    if (native.empty())
        return nullptr;
    // _wfsopen with no share restriction is what fopen() is.
    const std::wstring wideMode(mode, mode + std::strlen(mode));
    return _wfsopen(native.c_str(), wideMode.c_str(), _SH_DENYNO);
}
#else
std::string toNative(const std::string& path)
{
    return path;
}

// A narrow path is the bytes the system takes; nothing to convert.
fs::path toFsPath(const std::string& path)
{
    return fs::path(path);
}

std::string fromFsPath(const fs::path& path)
{
    return path.generic_string();
}

std::FILE* openFile(const std::string& path, const char* mode)
{
    return path.empty() ? nullptr : std::fopen(path.c_str(), mode);
}
#endif

bool readFile(const std::string& path, std::string* out)
{
    std::ifstream in(toFsPath(path), std::ios::binary);
    if (!in)
        return false;
    std::ostringstream buffer;
    buffer << in.rdbuf();
    *out = buffer.str();
    return true;
}

bool writeFileAtomically(const std::string& path, const std::string& data, std::string* error)
{
    const fs::path target = toFsPath(path);
    const fs::path staging = toFsPath(path + ".tmp");
    if (target.empty() || staging.empty()) {
        if (error)
            *error = "not a file name";
        return false;
    }

    // A write-protected file has to be refused here, before anything is
    // staged. Whether the rename below would refuse to replace it is the
    // file system's affair, not this function's: where it went through,
    // the save would report success having overwritten a file the user
    // had deliberately locked.
    std::error_code existing;
    if (fs::exists(target, existing) && !isWritable(path)) {
        if (error)
            *error = "the existing file is not writable";
        return false;
    }

    {
        std::ofstream out(staging, std::ios::binary | std::ios::trunc);
        if (!out) {
            if (error)
                *error = "cannot open it for writing";
            return false;
        }
        out.write(data.data(), static_cast<std::streamsize>(data.size()));
        out.flush();
        if (!out) {
            if (error)
                *error = "the write failed";
            std::error_code ec;
            fs::remove(staging, ec);
            return false;
        }
    }
    std::error_code ec;
    fs::rename(staging, target, ec);
#ifdef _WIN32
    // A file someone reads at this moment -- a page showing the state it
    // holds, a virus scanner -- cannot be replaced: over in milliseconds.
    // Many tries after each sleep: a sleep ends on the timer's tick, and so
    // does that of a reader which waits between its reads, so a single try
    // meets it reading every time.
    for (int again = 0; again < 400 && (ec.value() == ERROR_ACCESS_DENIED || ec.value() == ERROR_SHARING_VIOLATION);
         ++again) {
        if (again % 20 == 0)
            Sleep(5);
        else
            SwitchToThread();
        fs::rename(staging, target, ec);
    }
#endif
    if (ec) {
        if (error)
            *error = ec.message();
        fs::remove(staging, ec);
        return false;
    }
    return true;
}

std::string asUtf8(std::string text)
{
    if (isValidUtf8(text))
        return text;
#ifdef _WIN32
    std::wstring wide;
    std::string utf8;
    if (widen(text, systemCodePage(), &wide) && narrow(wide, CP_UTF8, &utf8))
        return utf8;
    return replacingNonUtf8(text);
#else
    // No other code page to try: a Linux system's narrow strings are UTF-8.
    return replacingNonUtf8(text);
#endif
}

} // namespace nibbler::Paths
