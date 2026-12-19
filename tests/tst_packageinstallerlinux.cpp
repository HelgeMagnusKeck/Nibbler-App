// Linux only: the server package installed from its tarball, as install.sh's
// "Program" step installs it -- the files, their modes, what is refused, and
// the download -- with small packages made here and served from 127.0.0.1.
#define NIBBLER_TEST_SUITE "TestPackageInstallerLinux"
#include "LoopbackHttpServer.h"

#include "NibblerTest.h"
#include "TempDir.h"

#include "core/MainThread.h"
#include "core/utils/Paths.h"
#include "core/utils/Sha256.h"
#include "server/ConsoleProgram.h"
#include "server/ServerInstallation.h"
#include "server/ServerPackageInstaller.h"

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include <csignal>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;

using namespace nibbler;
using nibbler::test::LoopbackHttpServer;
using nibbler::test::TempDir;
using Phase = PackageProgress::Phase;
namespace fs = std::filesystem;

namespace {

// install.sh's lists: what a package must have, and what it may.
const char* kRequired[] = {
    "start-nibbler.sh", "stop-nibbler.sh", "uninstall.sh", "models.json", "LICENSE", "THIRD-PARTY-NOTICES.md",
};
// In a package, and not copied: the installer itself and the checksums.
const char* kNotCopied[] = { "install.sh", "SHA256SUMS" };

std::unique_ptr<TempDir>& tempRoot()
{
    static std::unique_ptr<TempDir> dir;
    return dir;
}

std::string pathOf(const TempDir& dir)
{
    return Paths::fromFsPath(fs::path(dir.path()));
}

int workFoldersLeft()
{
    int count = 0;
    std::error_code error;
    for (fs::directory_iterator it(fs::path(tempRoot()->path()), error); !error && it != fs::directory_iterator();
         it.increment(error))
        if (it->path().filename().string().rfind("nibbler-package-", 0) == 0)
            ++count;
    return count;
}

std::string fileText(const std::string& path)
{
    std::string out;
    Paths::readFile(path, &out);
    return out;
}

bool writeText(const std::string& path, const std::string& text)
{
    return Paths::makePath(Paths::parentDir(path)) && Paths::writeFileAtomically(path, text);
}

// The permission bits of a file; -1 where it is not there.
int modeOf(const std::string& path)
{
    struct stat info = {};
    return ::stat(path.c_str(), &info) == 0 ? static_cast<int>(info.st_mode & 07777) : -1;
}

std::string contentOf(const std::string& name, const std::string& version)
{
    return name + " of " + version + "\n";
}

struct PackageSpec {
    std::string version = "0.4.4";
    std::vector<std::string> leaveOut;
    std::vector<std::string> libraries = { "libhelper.so" };
    std::string modelsJson = "{\n  \"format\": 1,\n  \"files\": []\n}\n";
};

// A package as tools/release/package.sh lays it out, in a tarball with one
// top folder, made by the system's tar. Its path; empty when tar failed.
std::string makePackage(const TempDir& dir, const PackageSpec& spec)
{
    static int made = 0;
    const std::string base = pathOf(dir) + "/src-" + std::to_string(++made);
    const std::string topName = "Nibbler-" + spec.version + "-linux-arm64";
    const std::string top = base + "/" + topName;
    const auto put = [&](const std::string& name, const std::string& content) {
        for (const std::string& out : spec.leaveOut)
            if (out == name)
                return true;
        return writeText(top + "/" + name, content);
    };
    bool ok = true;
    for (const char* name : kRequired)
        ok = ok && put(name, std::string(name) == "models.json" ? spec.modelsJson : contentOf(name, spec.version));
    for (const char* name : kNotCopied)
        ok = ok && put(name, contentOf(name, spec.version));
    ok = ok && put("INSTALL.txt", contentOf("INSTALL.txt", spec.version));
    std::string bin;
    for (const std::string& name : spec.libraries)
        bin += "\"" + name + "\", ";
    ok = ok && put("package.json", "{\n  \"name\": \"Nibbler\",\n  \"version\": \"" + spec.version
                                       + "\",\n  \"commit\": \"abc1234\",\n  \"glibc\": \"2.39\",\n  \"cuda\": \"13.5\","
                                         "\n  \"bin\": [" + bin + "\"nibbler\"]\n}\n");
    ok = ok && put("bin/nibbler", "\x7f" "ELF" + spec.version);
    for (const std::string& name : spec.libraries)
        ok = ok && put("bin/" + name, contentOf(name, spec.version));
    if (!ok)
        return {};
    // The tarball's own modes are not what counts: install.sh sets them.
    ::chmod((top + "/start-nibbler.sh").c_str(), 0600);

    const std::string tarball = pathOf(dir) + "/" + topName + "-" + std::to_string(made) + ".tar.gz";
    ConsoleProgram::Options options;
    options.captureErrors = true;
    options.workingDir = base;
    const ConsoleProgram::Result tar =
        ConsoleProgram::run(ConsoleProgram::systemProgram("tar"), { "-czf", tarball, topName }, options);
    if (!tar.ok()) {
        std::cout << "tar failed: " << tar.error << tar.output << '\n';
        return {};
    }
    return tarball;
}

const auto kNoProgress = std::function<void(const PackageProgress&)>();
const auto kNeverCancelled = std::function<bool()>();

// A program running from a path of the test's choosing: sleep, copied there
// under the server's name. Ended with the object.
class RunningProgram
{
public:
    bool start(const std::string& exe)
    {
        std::error_code error;
        fs::copy_file(ConsoleProgram::systemProgram("sleep"), exe, fs::copy_options::overwrite_existing, error);
        if (error)
            return false;
        std::string program = exe;
        std::string seconds = "30";
        char* argv[] = { program.data(), seconds.data(), nullptr };
        return ::posix_spawn(&m_pid, exe.c_str(), nullptr, nullptr, argv, environ) == 0;
    }
    ~RunningProgram()
    {
        if (m_pid <= 0)
            return;
        ::kill(m_pid, SIGKILL);
        int status = 0;
        ::waitpid(m_pid, &status, 0);
    }
    int id() const { return m_pid; }

private:
    pid_t m_pid = 0;
};

} // namespace

NIBBLER_INIT_TEST_CASE()
{
    MainThread::adopt();
    tempRoot() = std::make_unique<TempDir>("nibbler-pkgtest-tmp");
    NIBBLER_VERIFY(tempRoot()->isValid());
    NIBBLER_VERIFY(::setenv("TMPDIR", fs::path(tempRoot()->path()).c_str(), 1) == 0);
    std::error_code error;
    NIBBLER_VERIFY(fs::equivalent(fs::temp_directory_path(error), fs::path(tempRoot()->path()), error));
}

NIBBLER_CLEANUP()
{
    NIBBLER_COMPARE(workFoldersLeft(), 0);
}

// The whole package installed as install.sh installs it: the program in
// bin/, the scripts and the files it copies (and not those it does not),
// each with install.sh's mode, no .new left behind, the folders, the
// default settings with Linux line ends, package.json.
NIBBLER_TEST_CASE(installsATarball)
{
    TempDir dir("nibbler-pkgtest");
    NIBBLER_VERIFY(dir.isValid());
    const PackageSpec spec;
    const std::string tarball = makePackage(dir, spec);
    NIBBLER_VERIFY(!tarball.empty());
    const ServerLayout layout(pathOf(dir) + "/Nibbler J\xc3\xb6rg");

    std::vector<PackageProgress> seen;
    const PackageResult result = ServerPackageInstaller::installZip(
        tarball, layout, [&](const PackageProgress& p) { seen.push_back(p); }, kNeverCancelled);
    NIBBLER_COMPARE(result.error, std::string());
    NIBBLER_VERIFY(result.ok);
    NIBBLER_COMPARE(result.version, std::string("0.4.4"));

    for (const char* name : kRequired) {
        NIBBLER_DATA_ROW(name);
        if (std::string(name) != "models.json")
            NIBBLER_COMPARE(fileText(layout.root + "/" + name), contentOf(name, "0.4.4"));
        const bool script = std::string(name).ends_with(".sh");
        NIBBLER_COMPARE(modeOf(layout.root + "/" + name), script ? 0755 : 0644);
    }
    NIBBLER_COMPARE(fileText(layout.manifestFile()), spec.modelsJson);
    for (const char* name : kNotCopied) {
        NIBBLER_DATA_ROW(name);
        NIBBLER_VERIFY(!Paths::isFile(layout.root + "/" + name));
    }
    NIBBLER_COMPARE(fileText(layout.root + "/INSTALL.txt"), contentOf("INSTALL.txt", "0.4.4"));
    NIBBLER_COMPARE(modeOf(layout.root + "/INSTALL.txt"), 0644);
    NIBBLER_COMPARE(fileText(layout.exe()), std::string("\x7f" "ELF0.4.4"));
    NIBBLER_COMPARE(modeOf(layout.exe()), 0755);
    NIBBLER_COMPARE(modeOf(layout.binDir() + "/libhelper.so"), 0755);
    NIBBLER_COMPARE(modeOf(layout.packageFile()), 0644);
    NIBBLER_VERIFY(fs::is_directory(layout.logsDir()));
    NIBBLER_VERIFY(fs::is_directory(layout.modelsDir()));
    for (const fs::directory_entry& entry : fs::recursive_directory_iterator(layout.root))
        NIBBLER_VERIFY(entry.path().extension() != ".new");

    const InstalledServer installed = ServerInstallation::inspect(layout);
    NIBBLER_VERIFY(installed.present);
    NIBBLER_COMPARE(installed.version, std::string("0.4.4"));
    NIBBLER_COMPARE(installed.glibc, std::string("2.39"));
    NIBBLER_COMPARE(installed.cuda, std::string("13.5"));
    const std::string settings = fileText(layout.settingsFile());
    NIBBLER_VERIFY(!settings.empty());
    NIBBLER_VERIFY(settings.find('\r') == std::string::npos);

    NIBBLER_VERIFY(!seen.empty());
    NIBBLER_COMPARE(static_cast<int>(seen.back().phase), static_cast<int>(Phase::Done));
    NIBBLER_COMPARE(seen.back().done, seen.back().total);
}

// What install.sh would refuse: a file it requires missing, no bin/nibbler,
// a library package.json lists missing; each named, nothing written.
NIBBLER_TEST_CASE(refusesAnIncompletePackage)
{
    TempDir dir("nibbler-pkgtest");
    NIBBLER_VERIFY(dir.isValid());
    PackageSpec spec;
    spec.leaveOut = { "stop-nibbler.sh", "bin/nibbler", "bin/libhelper.so" };
    const std::string tarball = makePackage(dir, spec);
    NIBBLER_VERIFY(!tarball.empty());
    const ServerLayout layout(pathOf(dir) + "/root");
    const PackageResult result = ServerPackageInstaller::installZip(tarball, layout, kNoProgress, kNeverCancelled);
    NIBBLER_VERIFY(!result.ok);
    NIBBLER_VERIFY(result.error.find("stop-nibbler.sh") != std::string::npos);
    NIBBLER_VERIFY(result.error.find("bin/nibbler") != std::string::npos);
    NIBBLER_VERIFY(result.error.find("bin/libhelper.so") != std::string::npos);
    NIBBLER_VERIFY(result.error.find("Nothing was changed") != std::string::npos);
    NIBBLER_VERIFY(!fs::exists(layout.root));
}

// Not a tarball at all, or a damaged one: refused, nothing written.
NIBBLER_TEST_CASE(refusesWhatIsNoTarball)
{
    TempDir dir("nibbler-pkgtest");
    NIBBLER_VERIFY(dir.isValid());
    const std::string junk = pathOf(dir) + "/junk.tar.gz";
    NIBBLER_VERIFY(writeText(junk, "this is no tarball"));
    const ServerLayout layout(pathOf(dir) + "/root");
    const PackageResult result = ServerPackageInstaller::installZip(junk, layout, kNoProgress, kNeverCancelled);
    NIBBLER_VERIFY(!result.ok);
    NIBBLER_VERIFY(result.error.find("could not be unpacked") != std::string::npos);
    NIBBLER_VERIFY(!fs::exists(layout.root));

    const PackageResult missing =
        ServerPackageInstaller::installZip(pathOf(dir) + "/none.tar.gz", layout, kNoProgress, kNeverCancelled);
    NIBBLER_VERIFY(!missing.ok);
    NIBBLER_VERIFY(missing.error.find("There is no package") != std::string::npos);
}

// An update: the settings kept, the new files in place, and a library the
// new version does not have gone from bin/.
NIBBLER_TEST_CASE(anUpdateKeepsTheSettingsAndTidiesBin)
{
    TempDir dir("nibbler-pkgtest");
    NIBBLER_VERIFY(dir.isValid());
    const ServerLayout layout(pathOf(dir) + "/root");
    PackageSpec first;
    first.version = "0.4.3";
    first.libraries = { "libhelper.so", "libold.so" };
    const std::string old = makePackage(dir, first);
    NIBBLER_VERIFY(ServerPackageInstaller::installZip(old, layout, kNoProgress, kNeverCancelled).ok);
    ServerSettings settings = ServerInstallation::readSettings(layout);
    settings.port = 8099;
    NIBBLER_VERIFY(ServerInstallation::writeSettings(layout, settings));

    const std::string update = makePackage(dir, PackageSpec());
    const PackageResult result = ServerPackageInstaller::installZip(update, layout, kNoProgress, kNeverCancelled);
    NIBBLER_COMPARE(result.error, std::string());
    NIBBLER_VERIFY(result.ok);
    NIBBLER_COMPARE(ServerInstallation::readSettings(layout).port, 8099);
    NIBBLER_COMPARE(fileText(layout.exe()), std::string("\x7f" "ELF0.4.4"));
    NIBBLER_COMPARE(fileText(layout.binDir() + "/libhelper.so"), contentOf("libhelper.so", "0.4.4"));
    NIBBLER_VERIFY(!Paths::isFile(layout.binDir() + "/libold.so"));
    NIBBLER_COMPARE(ServerInstallation::inspect(layout).version, std::string("0.4.4"));
}

// Not over a server running from the installation: refused, with its
// process, and nothing changed.
NIBBLER_TEST_CASE(refusesWhileTheServerRuns)
{
    TempDir dir("nibbler-pkgtest");
    NIBBLER_VERIFY(dir.isValid());
    const ServerLayout layout(pathOf(dir) + "/root");
    NIBBLER_VERIFY(Paths::makePath(layout.binDir()));
    RunningProgram server;
    NIBBLER_VERIFY(server.start(layout.exe()));
    // Until it runs as its own program, not yet the copy's parent.
    std::this_thread::sleep_for(std::chrono::milliseconds(200));

    const std::string tarball = makePackage(dir, PackageSpec());
    const PackageResult result = ServerPackageInstaller::installZip(tarball, layout, kNoProgress, kNeverCancelled);
    NIBBLER_VERIFY(!result.ok);
    NIBBLER_VERIFY(result.error.find("is running from") != std::string::npos);
    NIBBLER_VERIFY(result.error.find("process " + std::to_string(server.id())) != std::string::npos);
    NIBBLER_VERIFY(!Paths::isFile(layout.packageFile()));
}

// Downloaded behind a redirect, as GitHub serves an asset, checked against
// its size and SHA-256, then installed; a digest that does not match
// installs nothing.
NIBBLER_TEST_CASE(downloadsChecksAndInstalls)
{
    TempDir dir("nibbler-pkgtest");
    NIBBLER_VERIFY(dir.isValid());
    const std::string tarball = makePackage(dir, PackageSpec());
    auto bytes = std::make_shared<std::string>();
    NIBBLER_VERIFY(Paths::readFile(tarball, bytes.get()));
    LoopbackHttpServer server([bytes](const LoopbackHttpServer::Request& request) {
        LoopbackHttpServer::Reply reply;
        if (request.path.rfind("/download/", 0) == 0) {
            reply.status = 302;
            reply.redirectTo = "/objects" + request.path.substr(9);
            return reply;
        }
        reply.contentType = "application/gzip";
        reply.body = *bytes;
        return reply;
    });
    NIBBLER_VERIFY(server.isListening());

    ServerReleaseInfo release;
    release.version = "0.4.4";
    release.tag = "v0.4.4";
    release.zipName = "Nibbler-0.4.4-linux-arm64.tar.gz";
    release.zipUrl = server.url("/download/" + release.zipName);
    release.zipSize = static_cast<int64_t>(bytes->size());
    release.zipSha256 = Sha256::hex(bytes->data(), bytes->size());

    const ServerLayout layout(pathOf(dir) + "/root");
    std::vector<PackageProgress> seen;
    const PackageResult result = ServerPackageInstaller::run(
        release, layout, [&](const PackageProgress& p) { seen.push_back(p); }, kNeverCancelled);
    NIBBLER_COMPARE(result.error, std::string());
    NIBBLER_VERIFY(result.ok);
    NIBBLER_COMPARE(fileText(layout.exe()), std::string("\x7f" "ELF0.4.4"));
    NIBBLER_VERIFY(!seen.empty() && seen.front().phase == Phase::Downloading);

    const ServerLayout other(pathOf(dir) + "/other");
    release.zipSha256 = std::string(64, '0');
    const PackageResult mismatch = ServerPackageInstaller::run(release, other, kNoProgress, kNeverCancelled);
    NIBBLER_VERIFY(!mismatch.ok);
    NIBBLER_VERIFY(!fs::exists(other.root));
}

// Cancelled before the unpacking: nothing changed, and said so.
NIBBLER_TEST_CASE(cancelledChangesNothing)
{
    TempDir dir("nibbler-pkgtest");
    NIBBLER_VERIFY(dir.isValid());
    const std::string tarball = makePackage(dir, PackageSpec());
    const ServerLayout layout(pathOf(dir) + "/root");
    const PackageResult result =
        ServerPackageInstaller::installZip(tarball, layout, kNoProgress, [] { return true; });
    NIBBLER_VERIFY(!result.ok);
    NIBBLER_VERIFY(result.cancelled);
    NIBBLER_VERIFY(!fs::exists(layout.root));
}
