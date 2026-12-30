#pragma once

// What installing the server's package and a kernel's have in common: a
// temporary folder, the unpacking, and copying what was unpacked over what
// is there. Everything here blocks: for worker threads.

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace nibbler::PackageFiles {

// How a package's file ends on this system.
#ifdef _WIN32
inline constexpr const char* kEnding = ".zip";
#else
inline constexpr const char* kEnding = ".tar.gz";
#endif

// A folder of a job's own, %TEMP%\nibbler-package-<random>, removed with
// the object whatever happened in it.
class WorkFolder
{
public:
    WorkFolder();
    ~WorkFolder();
    WorkFolder(const WorkFolder&) = delete;
    WorkFolder& operator=(const WorkFolder&) = delete;

    bool isValid() const { return !m_path.empty(); }
    std::string path() const;

private:
    std::filesystem::path m_path;
};

struct Unpacked {
    bool ok = false;
    bool cancelled = false;
    // Why not, a phrase.
    std::string error = {};
};

// Unpacks `archive` into `into` with the system's tar, both by their names
// in the work folder. tar runs there and is handed only these: a user's
// name in the temporary folder's path that tar could not spell in its own
// code page then never reaches it.
Unpacked unpack(const WorkFolder& work, const std::string& archive, const std::string& into,
                const std::function<bool()>& cancelled);
// The names in the archive as they stand there, a folder's with a slash
// behind it; none where it cannot be read.
std::vector<std::string> namesIn(const WorkFolder& work, const std::string& archive,
                                 const std::function<bool()>& cancelled);

// Copies `from` over `to`. False, `error` a phrase, where that fails.
bool copyFile(const std::string& from, const std::string& to, std::string* error);
// Removes a folder with everything in it; one that is not there is removed.
bool removeFolder(const std::string& folder, std::string* error);
// Puts the files of the folder `from` in the place of the folder `to`: all
// of them, or `to` stays as it was.
bool replaceFolder(const std::string& from, const std::string& to, std::string* error);

// The folders in `folder`, by name, sorted.
std::vector<std::string> folderNamesIn(const std::string& folder);
// Every regular file under `folder`, by its path relative to it with
// forward slashes, sorted.
std::vector<std::string> filesUnder(const std::string& folder);

// The id of a process running `exe`, 0 when none is.
unsigned long runningFrom(const std::string& exe);

} // namespace nibbler::PackageFiles
