#define NIBBLER_TEST_SUITE "TestKernelInstaller"
// Before anything that brings in windows.h: winsock2 has to come first.
#include "FakeKernelList.h"

#include "NibblerTest.h"

#include "core/utils/StringUtils.h"
#include "server/InstalledServer.h"
#include "server/KernelInstaller.h"
#include "server/ServerPackageInstaller.h"

using namespace nibbler;
using namespace nibbler::test;
using Json = FakeInstallation::Json;
using Phase = KernelProgress::Phase;

// A kernel of the list: downloaded, checked, tried by the server and put in
// place, alone and along with an update of the server.

namespace {

Json version(const std::string& number, int api = 1)
{
    return { { "version", number }, { "interface", api } };
}

Json cardOf(const std::string& name)
{
    return FakeInstallation::card(name, "Model " + name);
}

KernelDownload downloadOf(const FakeKernelList& online, const std::string& name, int api = 1)
{
    const KernelList list = online.list();
    return KernelDownload::of(*list.kernel(name), *list.kernel(name)->releaseFor(api));
}

KernelResult install(const FakeInstallation& fake, const KernelDownload& download,
                     std::vector<KernelProgress>* seen = nullptr)
{
    return KernelInstaller::run({ download }, fake.layout,
                                [seen](const KernelProgress& p) { if (seen) seen->push_back(p); }, {});
}

PackageResult update(const FakeInstallation& fake, const std::string& package, const KernelList::Source& source)
{
    return ServerPackageInstaller::installFile(package, fake.layout, {}, {}, source);
}

// What a job leaves beside the kernels.
bool clean(const FakeInstallation& fake)
{
    std::error_code error;
    for (std::filesystem::directory_iterator it(Paths::toFsPath(fake.layout.binDir()), error), end; !error && it != end;
         it.increment(error))
        if (it->path().filename() != "kernels" && it->path().filename() != kServerExeName)
            return false;
    return true;
}

} // namespace

NIBBLER_INIT_TEST_CASE()
{
    MainThread::adopt();
    endChildrenWithThisRun();
    clearSwitches();
}

NIBBLER_CLEANUP()
{
    Kernels::setPlatform({});
}

NIBBLER_TEST_CASE(aKernelIsInstalledAndReplaced)
{
    FakeInstallation fake;
    fake.addKernel("first");
    FakeKernelList online;
    online.add("extra", version("1.0.0"), cardOf("extra"), [](PackedFiles& files) { files["LICENSE"] = "MIT"; });
    std::vector<KernelProgress> seen;
    KernelResult result = install(fake, downloadOf(online, "extra"), &seen);
    NIBBLER_COMPARE(result.error, std::string());
    NIBBLER_VERIFY(result.ok);
    NIBBLER_COMPARE(fake.kernelText("extra"), std::string("a stand-in's kernel 1.0.0"));
    NIBBLER_COMPARE(fake.kernelText("extra", "LICENSE"), std::string("MIT"));
    NIBBLER_COMPARE(fake.kernelText("first"), std::string("a stand-in's kernel 1.0.0"));
    NIBBLER_COMPARE(Kernels::describe(fake.layout).size(), 2u);
    NIBBLER_COMPARE(seen.front().phase, Phase::Downloading);
    NIBBLER_COMPARE(seen.back().phase, Phase::Done);
    for (size_t i = 1; i < seen.size(); ++i)
        NIBBLER_VERIFY(seen[i].phase >= seen[i - 1].phase);

    // The next version takes the whole folder.
    online.add("extra", version("1.1.0"), cardOf("extra"));
    NIBBLER_VERIFY(install(fake, downloadOf(online, "extra")).ok);
    NIBBLER_COMPARE(fake.kernelText("extra"), std::string("a stand-in's kernel 1.1.0"));
    NIBBLER_COMPARE(fake.kernelText("extra", "LICENSE"), std::string());
    NIBBLER_VERIFY(clean(fake));
}

// The real list, where NIBBLER_TEST_KERNEL_LIST names it (an address or a
// file): each archive for this system is downloaded from where the list
// says, checked and unpacked as an installation does it. Nothing of it is
// run: the server asked to load it is the stand-in, and that this is what
// fails says that all before it was right.
NIBBLER_TEST_CASE(theRealListsArchivesAreRight)
{
    const char* const list = std::getenv("NIBBLER_TEST_KERNEL_LIST");
    if (!list || !*list)
        NIBBLER_SKIP("NIBBLER_TEST_KERNEL_LIST names no list");
    FakeInstallation fake;
    std::string error;
    const KernelList online = KernelList::read({ .address = list, .useCopy = false }, "", &error);
    NIBBLER_COMPARE(error, std::string());
    NIBBLER_VERIFY(!online.kernels.empty());
#ifdef _WIN32
    const char* const platforms[] = { "win-arm64", "win-x64" };
#else
    const char* const platforms[] = { "linux-arm64", "linux-x64" };
#endif
    for (const char* const platform : platforms) {
        Kernels::setPlatform(platform);
        for (const ListedKernel& kernel : online.kernels) {
            for (const KernelRelease& release : kernel.releases) {
                if (!release.package())
                    continue;
                NIBBLER_DATA_ROW(kernel.name + " " + release.version + " " + platform);
                const std::string failed = install(fake, KernelDownload::of(kernel, release)).error;
                NIBBLER_COMPARE(failed.substr(0, 36), std::string("The server could not load the kernel"));
                std::cout << "   " << kernel.name << ' ' << release.version << ' ' << platform << ", "
                          << release.package()->size << " bytes from " << release.package()->url << '\n';
            }
        }
    }
}

NIBBLER_TEST_CASE(whatIsNotTheListsIsRefused)
{
    FakeInstallation fake;
    fake.addKernel("extra", version("0.9.0"));
    const std::pair<const char*, std::function<void(PackedFiles&)>> damaged[] = {
        { "no kernel", [](PackedFiles& f) { f.erase(kKernelFileName); } },
        { "no package.json", [](PackedFiles& f) { f.erase("package.json"); } },
        { "no model.json", [](PackedFiles& f) { f.erase("model.json"); } },
        { "another version", [](PackedFiles& f) { f["package.json"] = replaceAll(f["package.json"], "1.0.0", "1.0.1"); } },
        { "another kernel", [](PackedFiles& f) { f["package.json"] = replaceAll(f["package.json"], "\"extra\"", "\"other\""); } },
        { "another platform", [](PackedFiles& f) { f["package.json"] = replaceAll(f["package.json"], Kernels::platform(), "amiga"); } },
        { "one the server cannot load", [](PackedFiles& f) { f.erase("fake.json"); } },
    };
    for (const auto& [what, tamper] : damaged) {
        NIBBLER_DATA_ROW(what);
        FakeKernelList online;
        online.add("extra", version("1.0.0"), cardOf("extra"), tamper);
        const KernelResult result = install(fake, downloadOf(online, "extra"));
        NIBBLER_VERIFY(!result.ok && !result.cancelled && !result.error.empty());
        NIBBLER_COMPARE(fake.kernelText("extra"), std::string("a stand-in's kernel 0.9.0"));
    }

    // The bytes are others than the list says, or are not to be had.
    FakeKernelList online;
    online.add("extra", version("1.0.0"), cardOf("extra"));
    KernelDownload download = downloadOf(online, "extra");
    download.package.sha256 = std::string(64, 'b');
    NIBBLER_VERIFY(!install(fake, download).ok);
    download = downloadOf(online, "extra");
    download.package.size += 1;
    NIBBLER_VERIFY(!install(fake, download).ok);
    download.package.url += "x";
    NIBBLER_VERIFY(!install(fake, download).ok);

    // Another folder beside the kernel's.
    TempDir dir;
    PackedFiles two;
    for (const auto& [file, text] : FakeInstallation::kernelFiles("extra", version("1.0.0"), cardOf("extra")))
        two[file] = text;
    FakeKernelList other;
    other.addArchive("extra", version("1.0.0"), cardOf("extra"), pack(dir, "elsewhere", two));
    const KernelResult result = install(fake, downloadOf(other, "extra"));
    NIBBLER_VERIFY(contains(result.error, "outside the kernel's folder"));
    NIBBLER_COMPARE(fake.kernelText("extra"), std::string("a stand-in's kernel 0.9.0"));
    NIBBLER_VERIFY(clean(fake));
}

NIBBLER_TEST_CASE(namesThatLeaveTheFolderAreRefused)
{
    // Packed by hand: tar itself would not write such a name.
    FakeInstallation fake;
    TempDir dir;
    const std::string work = Paths::fromFsPath(std::filesystem::path(dir.path()));
    PackedFiles files = FakeInstallation::kernelFiles("extra", version("1.0.0"), cardOf("extra"));
    for (const auto& [file, text] : files)
        FakeInstallation::write(work + "/in/extra/" + file, text);
    FakeInstallation::write(work + "/evil.txt", "out");
    ConsoleProgram::Options options;
    options.workingDir = work + "/in";
#ifdef _WIN32
    const std::string tar = ConsoleProgram::systemProgram("tar.exe");
    const std::vector<std::string> arguments { "-a", "-P", "-cf", "../out.zip", "extra", "extra/../../evil.txt" };
    const std::string archive = work + "/out.zip";
#else
    const std::string tar = ConsoleProgram::systemProgram("tar");
    const std::vector<std::string> arguments { "-P", "-czf", "../out.tar.gz", "extra", "extra/../../evil.txt" };
    const std::string archive = work + "/out.tar.gz";
#endif
    NIBBLER_VERIFY(ConsoleProgram::run(tar, arguments, options).ok());
    FakeKernelList online;
    online.addArchive("extra", version("1.0.0"), cardOf("extra"), archive);
    NIBBLER_VERIFY(contains(install(fake, downloadOf(online, "extra")).error, "outside the kernel's folder"));
    NIBBLER_COMPARE(fake.kernelText("extra"), std::string());
}

NIBBLER_TEST_CASE(itWaitsForTheServerAndCancels)
{
    FakeInstallation fake;
    fake.addKernel("extra", version("0.9.0"));
    FakeKernelList online;
    online.add("extra", version("1.0.0"), cardOf("extra"));
    KernelInstaller installer({ downloadOf(online, "extra") }, fake.layout);
    int ready = 0;
    int finished = 0;
    KernelResult got;
    installer.ready.connect(&installer, [&] { ++ready; });
    installer.finished.connect(&installer, [&](const KernelResult& r) { ++finished; got = r; });
    installer.start();
    NIBBLER_VERIFY(waitFor([&] { return ready > 0; }));
    waitFor([] { return false; }, 100);
    NIBBLER_COMPARE(finished, 0);
    NIBBLER_COMPARE(fake.kernelText("extra"), std::string("a stand-in's kernel 0.9.0"));
    installer.cancel();
    NIBBLER_VERIFY(waitFor([&] { return finished > 0; }));
    NIBBLER_VERIFY(got.cancelled);
    NIBBLER_COMPARE(fake.kernelText("extra"), std::string("a stand-in's kernel 0.9.0"));

    installer.start();
    NIBBLER_VERIFY(waitFor([&] { return ready > 1; }));
    installer.proceed();
    NIBBLER_VERIFY(waitFor([&] { return finished > 1; }));
    NIBBLER_VERIFY(got.ok);
    NIBBLER_COMPARE(fake.kernelText("extra"), std::string("a stand-in's kernel 1.0.0"));

    // Not over a running server, however it was started.
    const ServerSettings settings = fake.twoModels();
    NIBBLER_VERIFY(fake.launchElsewhere() > 0);
    NIBBLER_VERIFY(answersHealth(settings.port));
    NIBBLER_VERIFY(contains(install(fake, downloadOf(online, "extra")).error, "Stop it first"));
}

NIBBLER_TEST_CASE(theServersUpdateBringsTheListedKernels)
{
    FakeInstallation fake;
    fake.addKernel("first", version("1.0.0"), cardOf("first"));
    fake.addKernel("extra", version("1.0.0"), cardOf("extra"), false);
    fake.addKernel("behind", version("1.0.0"), cardOf("behind"), false);
    fake.addKernel("ahead", version("3.0.0", 2), cardOf("ahead"), false);
    fake.addKernel("broken", version("1.0.0"), cardOf("broken"), false);
    fake.addKernel("mine", version("0.1.0"), cardOf("mine"), false);
    FakeKernelList online;
    online.add("first", version("1.0.0", 1), cardOf("first"));
    online.add("extra", version("1.1.0", 1), cardOf("extra"));
    online.add("extra", version("1.2.0", 2), cardOf("extra"));
    // None for the new server; an older one; one that cannot be loaded.
    online.add("behind", version("1.5.0", 1), cardOf("behind"));
    online.add("ahead", version("2.0.0", 2), cardOf("ahead"));
    online.add("broken", version("2.0.0", 2), cardOf("broken"), [](PackedFiles& files) { files.erase("fake.json"); });
    // Not installed, and so it stays.
    online.add("unwanted", version("1.0.0", 2), cardOf("unwanted"));

    PackageResult result = update(fake, fake.package("2.0.0", 2), online.source());
    NIBBLER_COMPARE(result.error, std::string());
    NIBBLER_COMPARE(InstalledServer::inspect(fake.layout).api, 2);
    const std::pair<const char*, const char*> now[] = { { "first", "1.0.0" },  { "extra", "1.2.0" }, { "behind", "1.0.0" },
                                                        { "ahead", "3.0.0" },  { "broken", "1.0.0" }, { "mine", "0.1.0" } };
    for (const auto& [name, number] : now) {
        NIBBLER_DATA_ROW(name);
        NIBBLER_COMPARE(fake.kernelText(name), "a stand-in's kernel " + std::string(number));
    }
    NIBBLER_VERIFY(!Paths::isDir(fake.layout.kernelsDir() + "/unwanted"));
    NIBBLER_VERIFY(clean(fake));
}

NIBBLER_TEST_CASE(thePackagesKernelIsNotPutOverANewerOne)
{
    FakeInstallation source;
    source.addKernel("first", version("1.1.0"), cardOf("first"));
    const std::string package = source.package("1.5.0");
    FakeInstallation fake;
    fake.addKernel("first", version("1.2.0"), cardOf("first"));
    FakeKernelList online;
    online.setGone(true);
    NIBBLER_VERIFY(update(fake, package, online.source()).ok);
    NIBBLER_COMPARE(fake.kernelText("first"), std::string("a stand-in's kernel 1.2.0"));

    // Without the list online, the package's own copy of it counts.
    FakeKernelList list;
    list.add("first", version("1.3.0"), cardOf("first"));
    TempDir dir;
    PackedFiles files;
    Paths::readFile(FAKE_NIBBLER_EXE, &files[std::string("bin/") + kServerExeName]);
    files["package.json"] = Json { { "name", "nibbler" }, { "version", "1.6.0" }, { "interface", 1 },
                                   { "platform", Kernels::platform() }, { "kernels", Json::array() } }.dump();
    files["kernels.json"] = list.text();
    NIBBLER_VERIFY(update(fake, packServer(dir, files), online.source()).ok);
    NIBBLER_COMPARE(fake.kernelText("first"), std::string("a stand-in's kernel 1.3.0"));
    std::string copied;
    NIBBLER_VERIFY(Paths::readFile(fake.layout.kernelListFile(), &copied) && copied == list.text());
}
