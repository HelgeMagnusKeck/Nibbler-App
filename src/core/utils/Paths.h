#pragma once

#include <cstdio>
#include <filesystem>
#include <string>

namespace nibbler {

// The locations the application reads and writes, and the file system
// calls it makes on them. Every path is absolute and uses forward slashes.
//
// Every path is UTF-8: the encoding ImGui, SQLite and nlohmann/json all
// take. That is not what a narrow string means to std::filesystem or the
// C runtime -- they read it in the ANSI code page -- so the conversions
// are made here, explicitly, rather than left to the manifest's UTF-8
// code page alone (packaging/windows/Nibbler.manifest): Windows before
// 10 1903 ignores it.
// None of these functions throws for a name it cannot convert; that is a
// path that does not exist, an empty string or false.
namespace Paths {

// The user's home folder.
std::string home();

// Where the settings database and the logs live: %APPDATA%\Nibbler, the
// roaming per-user application data folder for this application. Made by
// whatever first writes there.
//
// NIBBLER_APP_DATA, an absolute path where the environment sets one, is the
// folder itself instead. The tests set it to a folder of their run's own
// (tests/NibblerTest.h), so the settings database and the log they write
// are not the user's.
//
// On Linux the folder is ${XDG_CONFIG_HOME:-~/.config}/nibbler: the
// settings are the user's configuration, and the server's own folder,
// ${XDG_DATA_HOME:-~/.local/share}/nibbler, is another (ServerLayout).
std::string appData();

#ifndef _WIN32
// The XDG base folders: $XDG_CONFIG_HOME and $XDG_DATA_HOME where the
// environment sets them to absolute paths, else ~/.config and
// ~/.local/share.
std::string configHome();
std::string dataHome();
#endif

// The folder the running program is in: where the installer put
// Nibbler.exe, or the build's folder.
std::string executableDir();

// True when `path` is an existing regular file.
bool isFile(const std::string& path);

// True when `path` is an existing folder.
bool isDir(const std::string& path);

// Creates `path` and every missing parent. True when it is a folder after.
bool makePath(const std::string& path);

std::string fileName(const std::string& path);
std::string parentDir(const std::string& path);

// Path separators as Windows writes them: backslashes. On Linux the path
// as it is.
std::string toNative(const std::string& path);

// A path as std::filesystem takes it, and back with forward slashes: the
// one way a path crosses into the standard library, so code that walks a
// folder or copies a file with it converts as these functions do. Text
// that is not UTF-8 is read in the system's ANSI code page, which is what
// a narrow string from a Windows without the manifest is; text that is
// neither gives an empty path, and a path with no UTF-8 form an empty
// string.
std::filesystem::path toFsPath(const std::string& path);
std::string fromFsPath(const std::filesystem::path& path);

// std::fopen, for a path as these functions take it.
std::FILE* openFile(const std::string& path, const char* mode);

// Reads a whole file. False when it cannot be opened.
bool readFile(const std::string& path, std::string* out);
// Writes `data` to a temporary beside `path` and renames it into place,
// so a failure cannot truncate the file that was there. `error` says why
// it failed, without the path: the caller has that, and logs it through
// loggablePath().
bool writeFileAtomically(const std::string& path, const std::string& data,
                         std::string* error = nullptr);

// `text` as UTF-8: unchanged when it already is, otherwise read in the
// system's ANSI code page -- the encoding of a narrow string where the
// manifest is not honoured -- and, where that does not read it either,
// with U+FFFD for each byte that is no UTF-8.
// What ImGui and nlohmann/json are handed has to be UTF-8; the one draws
// anything else as garbage and the other throws on it.
std::string asUtf8(std::string text);

} // namespace Paths
} // namespace nibbler
