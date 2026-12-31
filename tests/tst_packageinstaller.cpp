#define NIBBLER_TEST_SUITE "TestPackageInstaller"
// Before anything that brings in windows.h: winsock2 has to come first.
#include "FakeInstallation.h"

#include "NibblerTest.h"

#include "server/InstalledServer.h"
#include "server/ServerPackageInstaller.h"

#include <atomic>
#include <map>
#include <memory>
#include <random>

using namespace nibbler;
using namespace nibbler::test;
using Phase = PackageProgress::Phase;
namespace fs = std::filesystem;

namespace {

// The run's temporary folder, so the folders the installer makes for its
// work land where a case can look for them.
std::unique_ptr<TempDir>& tempRoot()
{
    static std::unique_ptr<TempDir> dir;
    return dir;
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

std::string textOf(const std::string& path)
{
    std::string out;
    Paths::readFile(path, &out);
    return out;
}

// Bytes that do not compress, so a package of them is as large as asked.
std::string noise(size_t size)
{
    std::mt19937 generator(7);
    std::string bytes(size, '\0');
    for (char& c : bytes)
        c = static_cast<char>(generator() & 0xff);
    return bytes;
}

const std::string kExe = std::string("bin/") + kServerExeName;
const std::string kFile = kKernelFileName;

PackedFiles packageFiles(const std::string& version = "1.0.2", const std::string& platform = Kernels::platform())
{
    PackedFiles files;
    files[kExe] = "the server " + version;
    files["bin/kernels/alpha/" + kFile] = "alpha " + version;
    files["bin/kernels/alpha/model.json"] = "{}";
    files["bin/kernels/beta_two/" + kFile] = "beta " + version;
    files["start-nibbler.sh"] = "a script " + version;
    files["install.sh"] = "the package's own";
    files["Install Nibbler.cmd"] = "the package's own";
    files["LICENSE"] = "MIT";
    files["package.json"] = "{\"name\": \"nibbler\", \"interface\": 1, \"version\": \"" + version + "\", \"platform\": \"" + platform
                          + "\", \"kernels\": [{\"name\": \"alpha\", \"version\": \"1\"}, "
                            "{\"name\": \"beta-two\", \"version\": \"1\"}]}";
    return files;
}

PackageResult install(const std::string& file, const ServerLayout& layout, std::vector<PackageProgress>* seen = nullptr)
{
    return ServerPackageInstaller::installFile(
        file, layout, [seen](const PackageProgress& p) { if (seen) seen->push_back(p); }, {});
}

// A release served by `server`, behind a redirect as GitHub's downloads
// are.
ServerReleaseInfo releaseFor(const LoopbackHttpServer& server, const std::string& package)
{
    const std::string bytes = textOf(package);
    ServerReleaseInfo release;
    release.version = "1.0.2";
    release.packageName = "Nibbler-1.0.2-" + std::string(Kernels::platform()) + kPackageEnding;
    release.packageUrl = server.url("/download/" + release.packageName);
    release.packageSize = static_cast<int64_t>(bytes.size());
    release.packageSha256 = Sha256::hex(bytes.data(), bytes.size());
    return release;
}

LoopbackHttpServer::Handler serving(const std::string& package, bool slow = false)
{
    return [bytes = textOf(package), slow](const LoopbackHttpServer::Request& request) {
        LoopbackHttpServer::Reply reply;
        if (request.path.rfind("/download/", 0) == 0) {
            reply.status = 302;
            reply.redirectTo = "/objects/" + request.path.substr(10);
            return reply;
        }
        reply.body = bytes;
        if (slow) {
            reply.chunkSize = 64 * 1024;
            reply.delayMs = 20;
        }
        return reply;
    };
}

} // namespace

NIBBLER_INIT_TEST_CASE()
{
    MainThread::adopt();
    endChildrenWithThisRun();
    tempRoot() = std::make_unique<TempDir>("nibbler-pkgtest");
    const std::string folder = Paths::fromFsPath(fs::path(tempRoot()->path()));
    setSwitch("TMP", folder);
    setSwitch("TEMP", folder);
    setSwitch("TMPDIR", folder);
    std::error_code error;
    NIBBLER_VERIFY(fs::equivalent(fs::temp_directory_path(error), fs::path(tempRoot()->path()), error));
}

NIBBLER_CLEANUP()
{
    // Whatever a case did, it left no work folder behind.
    NIBBLER_COMPARE(workFoldersLeft(), 0);
}

// Everything of the package but what belongs to installing it, the
// folders of the installation, and the version it says it is.
NIBBLER_TEST_CASE(installsAPackage)
{
    TempDir dir("nibbler-package");
    const ServerLayout layout(dir.path() + "/Program J\xc3\xb6rg/server");
    const PackedFiles files = packageFiles();
    std::vector<PackageProgress> seen;
    const PackageResult result = install(packServer(dir, files), layout, &seen);
    NIBBLER_COMPARE(result.error, std::string());
    NIBBLER_VERIFY(result.ok);
    NIBBLER_COMPARE(result.version, std::string("1.0.2"));
    for (const auto& [path, text] : files) {
        NIBBLER_DATA_ROW(path);
        const bool installed = path != "install.sh" && path != "Install Nibbler.cmd";
        NIBBLER_COMPARE(textOf(layout.root + "/" + path), installed ? text : std::string());
    }
    NIBBLER_VERIFY(!Paths::isFile(layout.root + "/SHA256SUMS"));
    NIBBLER_VERIFY(!Paths::isFile(layout.settingsFile()));
    for (const std::string& folder : { layout.modelsDir(), layout.storeDir(), layout.logsDir() })
        NIBBLER_VERIFY(Paths::isDir(folder));

    const InstalledServer installed = InstalledServer::inspect(layout);
    NIBBLER_VERIFY(installed.present);
    NIBBLER_COMPARE(installed.version, std::string("1.0.2"));
    NIBBLER_COMPARE(installed.kernels.size(), size_t(2));

    NIBBLER_COMPARE(seen.front().phase, Phase::Unpacking);
    NIBBLER_COMPARE(seen.back().phase, Phase::Done);
    NIBBLER_COMPARE(seen.back().done, seen.back().total);
#ifndef _WIN32
    NIBBLER_VERIFY((fs::status(Paths::toFsPath(layout.exe())).permissions() & fs::perms::owner_exec) != fs::perms::none);
#endif
}

// An update replaces the program and its kernels, and leaves the user's: the
// settings, the models, the conversations and every other kernel.
NIBBLER_TEST_CASE(anUpdateKeepsWhatIsTheUsers)
{
    TempDir dir("nibbler-package");
    const ServerLayout layout(dir.path() + "/server");
    NIBBLER_VERIFY(install(packServer(dir, packageFiles("1.0.0")), layout).ok);
    const std::vector<std::string> kept = { layout.settingsFile(), layout.modelsDir() + "/m/weights.bin",
                                            layout.storeDir() + "/one", layout.logFile(),
                                            layout.kernelsDir() + "/mine/" + kFile,
                                            layout.kernelsDir() + "/beta_two/" + kFile };
    for (const std::string& path : kept)
        FakeInstallation::write(path, "the user's");
    FakeInstallation::write(layout.kernelsDir() + "/alpha/leftover.txt", "of the old one");

    PackedFiles files = packageFiles("1.1.0");
    files.erase("bin/kernels/beta_two/" + kFile);
    files["settings.json"] = "never the package's";
    const PackageResult result = install(packServer(dir, files), layout);
    NIBBLER_COMPARE(result.error, std::string());
    NIBBLER_COMPARE(textOf(layout.exe()), std::string("the server 1.1.0"));
    NIBBLER_COMPARE(textOf(layout.kernelsDir() + "/alpha/" + kFile), std::string("alpha 1.1.0"));
    NIBBLER_VERIFY(!Paths::isFile(layout.kernelsDir() + "/alpha/leftover.txt"));
    NIBBLER_COMPARE(InstalledServer::inspect(layout).version, std::string("1.1.0"));
    for (const std::string& path : kept) {
        NIBBLER_DATA_ROW(path);
        NIBBLER_COMPARE(textOf(path), std::string("the user's"));
    }
}

// A server for one model in the same folder: this one takes its place, its
// settings are kept under another name, and what the user has stays.
NIBBLER_TEST_CASE(takesThePlaceOfAnEarlierServer)
{
    enum class Kind { Described, VeryOld, OnlySettings };
    for (const Kind kind : { Kind::Described, Kind::VeryOld, Kind::OnlySettings }) {
        NIBBLER_DATA_ROW(kind == Kind::Described ? "with a package.json" : kind == Kind::VeryOld ? "a very old one" : "known by its settings");
        const bool described = kind == Kind::Described;
        const bool settings = kind != Kind::VeryOld;
        TempDir dir("nibbler-package");
        const ServerLayout layout(dir.path() + "/Program J\xc3\xb6rg/Nibbler");
        const std::string kept = layout.root + "/settings.earlier.json";
        if (described)
            FakeInstallation::write(layout.packageFile(), "{\"name\": \"Nibbler\", \"version\": \"0.4.16\", \"bin\": [\"x\"]}");
        for (const char* name : { "/models.json", "/old script", "/bin/old.dll", "/models/m/weights.bin", "/kv-disk/one" })
            FakeInstallation::write(layout.root + name, "of before");
        if (kind == Kind::OnlySettings)
            fs::remove(Paths::toFsPath(layout.root + "/models.json"));
        FakeInstallation::write(layout.exe(), "the server of before");
        if (settings)
            FakeInstallation::write(layout.settingsFile(), "{\"ctx\": 1}");
        InstalledServer there = InstalledServer::inspect(layout);
        NIBBLER_VERIFY(there.earlier);
        NIBBLER_VERIFY(!there.present);

        // A package without the rules changes nothing.
        PackedFiles files = packageFiles();
        NIBBLER_VERIFY(!install(packServer(dir, files), layout).ok);
        NIBBLER_COMPARE(textOf(layout.exe()), std::string("the server of before"));

        files["installer/earlier-settings.json"] =
            R"({"inPlace": {"settings": "settings.earlier.json", "windows": ["models.json", "old script"], "linux": ["models.json", "old script"]}})";
        const PackageResult result = install(packServer(dir, files), layout);
        NIBBLER_COMPARE(result.error, std::string());
        there = InstalledServer::inspect(layout);
        NIBBLER_VERIFY(there.present);
        NIBBLER_VERIFY(!there.earlier);
        NIBBLER_COMPARE(textOf(kept), std::string(settings ? "{\"ctx\": 1}" : "{}\n"));
        NIBBLER_VERIFY(!Paths::isFile(layout.settingsFile()));
        for (const char* name : { "/models.json", "/old script", "/bin/old.dll" })
            NIBBLER_VERIFY(!Paths::isFile(layout.root + name));
        for (const char* name : { "/models/m/weights.bin", "/kv-disk/one" })
            NIBBLER_COMPARE(textOf(layout.root + name), std::string("of before"));
    }
}

// What is no package, one for another kind of PC and a damaged one are
// refused with the reason, and nothing is installed.
NIBBLER_TEST_CASE(refusesWhatIsNotRight)
{
    TempDir dir("nibbler-package");
    const std::string notes = dir.path() + "/notes.txt";
    FakeInstallation::write(notes, "no archive at all");
    PackedFiles another = packageFiles();
    another.erase("package.json");
    PackedFiles before = packageFiles();
    before["package.json"] = "{\"name\": \"Nibbler\", \"version\": \"0.4.16\", \"bin\": [\"x\"]}";
    PackedFiles half = packageFiles();
    half.erase(kExe);
    const struct {
        const char* what;
        std::string package;
        const char* says;
    } rows[] = {
        { "no archive", notes, "could not be unpacked" },
        { "another program's", packServer(dir, another), "not a package of the Nibbler server" },
        { "an earlier server's", packServer(dir, before), "of an earlier Nibbler" },
        { "without the program", packServer(dir, half), "not a package of the Nibbler server" },
        { "another PC's", packServer(dir, packageFiles("1.0.2", "plan9-mips")), "for plan9-mips" },
        { "damaged", packServer(dir, packageFiles(), [](PackedFiles& files) { files["LICENSE"] = "MIT?"; }), "LICENSE" },
        { "a file short", packServer(dir, packageFiles(), [](PackedFiles& files) { files.erase("LICENSE"); }), "LICENSE" },
    };
    const ServerLayout layout(dir.path() + "/server");
    for (const auto& row : rows) {
        NIBBLER_DATA_ROW(row.what);
        const PackageResult result = install(row.package, layout);
        NIBBLER_VERIFY(!result.ok && !result.cancelled);
        NIBBLER_VERIFY(contains(result.error, row.says));
        NIBBLER_VERIFY(!Paths::isFile(layout.exe()));
    }
    NIBBLER_VERIFY(!install(dir.path() + "/nowhere.zip", layout).ok);
}

NIBBLER_TEST_CASE(refusesWhileTheServerRuns)
{
    FakeInstallation fake;
    const ServerSettings settings = fake.twoModels();
    const int pid = fake.launchElsewhere();
    NIBBLER_VERIFY(answersHealth(settings.port));
    TempDir dir("nibbler-package");
    const std::string package = packServer(dir, packageFiles());
    const PackageResult refused = install(package, fake.layout);
    NIBBLER_VERIFY(!refused.ok);
    NIBBLER_VERIFY(contains(refused.error, "Stop it first"));
    NIBBLER_VERIFY(isAlive(pid));

    endFakesUnder(fake.dir.path());
    NIBBLER_VERIFY(install(package, fake.layout).ok);
    NIBBLER_COMPARE(textOf(fake.layout.exe()), std::string("the server 1.0.2"));
}

#ifdef _WIN32
// A file another program holds open for a moment, as a virus scanner does,
// is waited for.
NIBBLER_TEST_CASE(anUpdateWaitsForAFileHeldOpen)
{
    TempDir dir("nibbler-package");
    const ServerLayout layout(dir.path() + "/server");
    NIBBLER_VERIFY(install(packServer(dir, packageFiles("1.0.0")), layout).ok);
    const HANDLE held = CreateFileW(toWide(Paths::toNative(layout.root + "/LICENSE")).c_str(), GENERIC_READ,
                                    FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    NIBBLER_VERIFY(held != INVALID_HANDLE_VALUE);
    std::thread later([held] {
        std::this_thread::sleep_for(std::chrono::milliseconds(700));
        CloseHandle(held);
    });
    const PackageResult result = install(packServer(dir, packageFiles("1.1.0")), layout);
    later.join();
    NIBBLER_COMPARE(result.error, std::string());
}
#endif

// A release: downloaded through GitHub's redirect, checked, installed. One
// whose bytes are not those the release names is refused.
NIBBLER_TEST_CASE(downloadsChecksAndInstalls)
{
    TempDir dir("nibbler-package");
    const std::string package = packServer(dir, packageFiles());
    LoopbackHttpServer server(serving(package));
    const ServerLayout layout(dir.path() + "/server");
    std::vector<PackageProgress> seen;
    const auto record = [&seen](const PackageProgress& p) { seen.push_back(p); };

    ServerReleaseInfo release = releaseFor(server, package);
    release.packageSha256 = std::string(64, 'a');
    PackageResult result = ServerPackageInstaller::run(release, layout, record, {});
    NIBBLER_VERIFY(!result.ok);
    NIBBLER_VERIFY(!result.error.empty());
    NIBBLER_VERIFY(!Paths::isFile(layout.exe()));

    release = releaseFor(server, package);
    release.packageUrl = "http://127.0.0.1:" + std::to_string(freePort()) + "/gone";
    result = ServerPackageInstaller::run(release, layout, record, {});
    NIBBLER_VERIFY(!result.ok);
    NIBBLER_VERIFY(!result.error.empty());

    seen.clear();
    result = ServerPackageInstaller::run(releaseFor(server, package), layout, record, {});
    NIBBLER_COMPARE(result.error, std::string());
    NIBBLER_COMPARE(textOf(layout.exe()), std::string("the server 1.0.2"));
    NIBBLER_COMPARE(seen.front().phase, Phase::Downloading);
    for (size_t i = 1; i < seen.size(); ++i)
        NIBBLER_VERIFY(seen[i].phase >= seen[i - 1].phase);
}

// The object: progress and the result on the main thread, once; a cancel
// part-way through the download, and its destructor, change nothing.
NIBBLER_TEST_CASE(theInstallerRunsAndCancels)
{
    TempDir dir("nibbler-package");
    const std::string quick = packServer(dir, packageFiles());
    const ServerLayout layout(dir.path() + "/server");
    {
        ServerPackageInstaller installer(quick, layout);
        int finished = 0;
        PackageResult got;
        installer.finished.connect(&installer, [&](const PackageResult& r) { ++finished; got = r; });
        installer.start();
        NIBBLER_VERIFY(installer.isRunning());
        NIBBLER_VERIFY(waitFor([&] { return finished > 0; }));
        NIBBLER_VERIFY(got.ok);
        NIBBLER_VERIFY(!installer.isRunning());
        NIBBLER_COMPARE(finished, 1);
    }

    PackedFiles large = packageFiles("2.0.0");
    large["bin/large.bin"] = noise(4u << 20);
    const std::string package = packServer(dir, large);
    LoopbackHttpServer server(serving(package, true));
    {
        ServerPackageInstaller installer(releaseFor(server, package), layout);
        PackageResult got;
        bool finished = false;
        installer.progress.connect(&installer, [&](const PackageProgress& p) { if (p.done > 0) installer.cancel(); });
        installer.finished.connect(&installer, [&](const PackageResult& r) { finished = true; got = r; });
        installer.start();
        NIBBLER_VERIFY(waitFor([&] { return finished; }));
        NIBBLER_VERIFY(got.cancelled);
    }
    {
        ServerPackageInstaller installer(releaseFor(server, package), layout);
        installer.start();
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    MainThread::drain();
    NIBBLER_COMPARE(InstalledServer::inspect(layout).version, std::string("1.0.2"));
}
