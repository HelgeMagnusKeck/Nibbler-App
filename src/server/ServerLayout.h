#pragma once

#include <string>

namespace nibbler {

// The server's folders and files, as its installation lays them out:
//
//   <root>/bin/nibbler(.exe)              the server
//   <root>/bin/kernels/<name>/            a kernel, with its model.json
//   <root>/settings.json                  the server's settings (ServerSettings)
//   <root>/package.json                   what is installed
//   <root>/kernels.json                   the kernels there are (KernelList)
//   <root>/models/<folder>/               the model files downloaded
//   <root>/store/                         saved conversations
//   <root>/logs/server.log                the server's output
//
// Paths are UTF-8 with forward slashes, no trailing one.
struct ServerLayout {
    ServerLayout() = default;
    explicit ServerLayout(std::string folder);

    std::string root;

    std::string binDir() const { return root + "/bin"; }
    std::string exe() const;
    std::string kernelsDir() const { return binDir() + "/kernels"; }
    std::string settingsFile() const { return root + "/settings.json"; }
    std::string packageFile() const { return root + "/package.json"; }
    std::string kernelListFile() const { return root + "/kernels.json"; }
    std::string modelsDir() const { return root + "/models"; }
    std::string storeDir() const { return root + "/store"; }
    std::string logsDir() const { return root + "/logs"; }
    std::string logFile() const { return logsDir() + "/server.log"; }
    // What the downloader has checked (VerifiedCache).
    std::string verifiedCacheFile() const { return modelsDir() + "/.verified.json"; }

    bool operator==(const ServerLayout&) const = default;

    // Where the server is installed unless the user chose another folder:
    // %LOCALAPPDATA%\Nibbler, on Linux ~/.local/share/nibbler;
    // NIBBLER_SERVER_ROOT in its place where that is set (the tests).
    static std::string defaultRoot();
    // `folder` as the paths here are written.
    static std::string normalized(std::string folder);
    // Whether two paths name one folder, as the system compares names.
    static bool same(const std::string& a, const std::string& b);
};

#ifdef _WIN32
inline constexpr const char* kServerExeName = "nibbler.exe";
inline constexpr const char* kKernelFileName = "kernel.dll";
#else
inline constexpr const char* kServerExeName = "nibbler";
inline constexpr const char* kKernelFileName = "kernel.so";
#endif

} // namespace nibbler
