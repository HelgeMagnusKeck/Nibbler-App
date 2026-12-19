#define NIBBLER_TEST_SUITE "TestPcCheck"
#include "NibblerTest.h"
#include "TempDir.h"

#include "core/MainThread.h"
#include "core/Object.h"
#include "core/utils/Paths.h"
#include "server/PcCheck.h"

#include <chrono>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using namespace nibbler;
using nibbler::test::TempDir;
using Status = PcCheckItem::Status;

namespace {

constexpr double kGiB = 1024.0 * 1024.0 * 1024.0;
constexpr double kMiB = 1024.0 * 1024.0;

// nvidia-smi's answer on the laptop this is made for: the GPU, and its NPU
// without a compute capability or memory of its own.
const char* kN1xOutput =
    "NVIDIA RTX Spark N1X (6144-core Blackwell RTX GPU), 12.1, 621.47, 65536\r\n"
    "NVIDIA NPU, [N/A], 621.47, [N/A]\r\n";

// A PC that passes every check, as the laptop with 128 GB and a 64 GB
// share of it for the GPU.
PcFacts passingFacts()
{
    PcFacts facts;
    facts.architecture = "ARM64";
    facts.nvidiaSmiFound = true;
    facts.gpus = PcCheck::parseNvidiaSmi(kN1xOutput);
    facts.installedMemoryBytes = 128 * kGiB;
    facts.gpuShareBytes = 64 * kGiB - 3 * kMiB;
    facts.gpuShareSource = "DXGI";
    // What the share leaves Windows, and the part the GPU can map.
    facts.windowsMemoryBytes = 62.48 * kGiB;
    facts.windowsFreeBytes = 50 * kGiB;
    facts.sharedGpuMemoryBytes = 46.48 * kGiB;
    facts.freeDiskBytes = 300 * kGiB;
    facts.diskName = "C:\\";
    return facts;
}

const PcCheckItem* find(const std::vector<PcCheckItem>& items, const std::string& id)
{
    for (const PcCheckItem& item : items)
        if (item.id == id)
            return &item;
    return nullptr;
}

std::vector<std::string> idsOf(const std::vector<PcCheckItem>& items)
{
    std::vector<std::string> ids;
    for (const PcCheckItem& item : items)
        ids.push_back(item.id);
    return ids;
}

// Only `id` fails, and it says what to do.
void checkOnlyFailure(const char* row, const PcFacts& facts, const std::string& id,
                      const std::string& inValue, const std::string& inFix)
{
    NIBBLER_DATA_ROW(row);
    const std::vector<PcCheckItem> items = PcCheck::evaluate(facts);
    NIBBLER_VERIFY(!PcCheck::allPassed(items));
    for (const PcCheckItem& item : items) {
        NIBBLER_DATA_ROW(std::string(row) + ": " + item.id);
        if (item.id == id) {
            NIBBLER_COMPARE(static_cast<int>(item.status), static_cast<int>(Status::Failed));
            NIBBLER_VERIFY(item.value.find(inValue) != std::string::npos);
            NIBBLER_VERIFY(item.fix.find(inFix) != std::string::npos);
        } else {
            NIBBLER_VERIFY(item.status != Status::Failed);
        }
    }
}

void checkVersion(const char* have, const char* need, bool expected)
{
    NIBBLER_DATA_ROW(std::string(have) + " >= " + need);
    NIBBLER_COMPARE(PcCheck::versionAtLeast(have, need), expected);
}

} // namespace

NIBBLER_INIT_TEST_CASE()
{
    MainThread::adopt();
}

// ---------------------------------------------------------------------
// parseNvidiaSmi()
// ---------------------------------------------------------------------

// The N1X's GPU row is read; its NPU row, without a compute capability,
// is no GPU.
NIBBLER_TEST_CASE(parsesTheN1xOutput)
{
    const std::vector<GpuRow> rows = PcCheck::parseNvidiaSmi(kN1xOutput);
    NIBBLER_COMPARE(rows.size(), size_t(1));
    NIBBLER_COMPARE(rows[0].name, std::string("NVIDIA RTX Spark N1X (6144-core Blackwell RTX GPU)"));
    NIBBLER_COMPARE(rows[0].computeCap, std::string("12.1"));
    NIBBLER_COMPARE(rows[0].driver, std::string("621.47"));
    NIBBLER_COMPARE(rows[0].memoryMiB, 65536.0);
}

// A name with a comma in it stays whole; Unix line ends, blank lines, a
// GPU whose memory is [N/A] and lines that are no rows are all taken in
// their stride.
NIBBLER_TEST_CASE(parsesOtherShapes)
{
    const std::vector<GpuRow> rows = PcCheck::parseNvidiaSmi(
        "\nGPU, with comma, 8.9, 560.10, 24564\n"
        "NVIDIA Something, 12.1, 616.41, [N/A]\n"
        "NVIDIA-SMI has failed because it couldn't communicate with the NVIDIA driver.\n"
        "  \n");
    NIBBLER_COMPARE(rows.size(), size_t(2));
    NIBBLER_COMPARE(rows[0].name, std::string("GPU, with comma"));
    NIBBLER_COMPARE(rows[0].computeCap, std::string("8.9"));
    NIBBLER_COMPARE(rows[0].memoryMiB, 24564.0);
    NIBBLER_COMPARE(rows[1].computeCap, std::string("12.1"));
    NIBBLER_COMPARE(rows[1].memoryMiB, 0.0);

    NIBBLER_VERIFY(PcCheck::parseNvidiaSmi("").empty());
    NIBBLER_VERIFY(PcCheck::parseNvidiaSmi("No devices were found\r\n").empty());
}

// ---------------------------------------------------------------------
// versionAtLeast()
// ---------------------------------------------------------------------

NIBBLER_TEST_CASE(comparesVersions)
{
    checkVersion("621.47", "616.41", true);
    checkVersion("616.41", "616.41", true);
    checkVersion("616.40", "616.41", false);
    checkVersion("616.5", "616.41", false);
    checkVersion("700", "616.41", true);
    checkVersion("14.52.37029", "14.44", true);
    checkVersion("14.44", "14.44.0", true);
    checkVersion("14.40.33810", "14.44", false);
    checkVersion("", "616.41", false);
    checkVersion("[N/A]", "616.41", false);
    checkVersion("616.41 beta", "616.41", false);
    checkVersion(" 621.47 ", "616.41", true);
}

// ---------------------------------------------------------------------
// evaluate()
// ---------------------------------------------------------------------

// The laptop as it should be: every check passes, in the server
// installer's order, and none needs fixing.
NIBBLER_TEST_CASE(aGoodPcPasses)
{
    const std::vector<PcCheckItem> items = PcCheck::evaluate(passingFacts());
    NIBBLER_COMPARE(idsOf(items), (std::vector<std::string>{ "arm64", "gpu", "driver", "memory",
                                                              "gpuShare", "windowsMemory", "disk" }));
    for (const PcCheckItem& item : items) {
        NIBBLER_DATA_ROW(item.id);
        NIBBLER_COMPARE(static_cast<int>(item.status), static_cast<int>(Status::Ok));
        NIBBLER_COMPARE(item.fix, std::string());
        NIBBLER_VERIFY(!item.name.empty());
        NIBBLER_VERIFY(!item.value.empty());
    }
    NIBBLER_VERIFY(PcCheck::allPassed(items));

    NIBBLER_COMPARE(find(items, "arm64")->name, std::string("Windows on Arm"));
    NIBBLER_COMPARE(find(items, "gpu")->name, std::string("NVIDIA GPU"));
    NIBBLER_COMPARE(find(items, "gpu")->value,
                    std::string("NVIDIA RTX Spark N1X (6144-core Blackwell RTX GPU), compute capability 12.1"));
    NIBBLER_COMPARE(find(items, "driver")->value, std::string("621.47 (needs 616.41 or newer)"));
    NIBBLER_COMPARE(find(items, "memory")->value, std::string("128.0 GB installed (needs 120 GB)"));
    NIBBLER_COMPARE(find(items, "gpuShare")->value, std::string("64.0 GB (needs 32 GB; from DXGI)"));
    NIBBLER_COMPARE(find(items, "windowsMemory")->name, std::string("Memory for Windows"));
    NIBBLER_VERIFY(find(items, "windowsMemory")->value.find("62.5 GB for Windows, 50.0 GB free")
                   != std::string::npos);
    NIBBLER_COMPARE(find(items, "disk")->value,
                    std::string("300.0 GB free on C:\\ (needs 50.0 GB)"));
}

NIBBLER_TEST_CASE(eachCheckFails)
{
    PcFacts facts = passingFacts();
    facts.architecture = "x64";
    checkOnlyFailure("x64", facts, "arm64", "x64", "Windows 11 on Arm");

    facts = passingFacts();
    facts.gpus = PcCheck::parseNvidiaSmi("NVIDIA GeForce RTX 4090, 8.9, 621.47, 24564\r\n");
    // The driver cannot be told without the GPU: unknown, not failed.
    checkOnlyFailure("another GPU", facts, "gpu", "NVIDIA GeForce RTX 4090 (8.9)", "compute capability 12.1");
    NIBBLER_COMPARE(static_cast<int>(find(PcCheck::evaluate(facts), "driver")->status),
                    static_cast<int>(Status::Unknown));

    facts = passingFacts();
    facts.gpus.clear();
    checkOnlyFailure("no GPU listed", facts, "gpu", "lists no GPU", "N1X");

    facts = passingFacts();
    facts.gpus = PcCheck::parseNvidiaSmi("NVIDIA RTX Spark N1X, 12.1, 610.10, 65536\r\n");
    checkOnlyFailure("old driver", facts, "driver", "610.10 (needs 616.41 or newer)", "Update the NVIDIA driver to 616.41");

    facts = passingFacts();
    facts.gpus = PcCheck::parseNvidiaSmi("NVIDIA RTX Spark N1X, 12.1, [N/A], 65536\r\n");
    checkOnlyFailure("unreadable driver", facts, "driver", "[N/A]", "616.41");

    facts = passingFacts();
    facts.installedMemoryBytes = 64 * kGiB;
    checkOnlyFailure("64 GB", facts, "memory", "64.0 GB installed", "at least 120 GB");

    facts = passingFacts();
    facts.gpuShareBytes = 16 * kGiB;
    checkOnlyFailure("16 GB share", facts, "gpuShare", "16.0 GB (needs 32 GB; from DXGI)",
                     "NVIDIA app > System > Advanced > GPU memory");

    facts = passingFacts();
    facts.freeDiskBytes = 20 * kGiB;
    checkOnlyFailure("full disk", facts, "disk", "20.0 GB free on C:\\", "Free 30.0 GB on C:\\");

    facts = passingFacts();
    facts.vcRuntimeNeeded = "14.44";
    checkOnlyFailure("no runtime", facts, "vcRuntime", "not installed (needs 14.44 or newer)",
                     "https://aka.ms/vc14/vc_redist.arm64.exe");

    facts.vcRuntimeInstalled = "14.40.33810";
    checkOnlyFailure("old runtime", facts, "vcRuntime", "14.40.33810 (needs 14.44 or newer)",
                     "Visual C++ Redistributable");
}

// Without nvidia-smi the GPU fails, and the fix is the driver, which
// brings it.
NIBBLER_TEST_CASE(withoutNvidiaSmi)
{
    PcFacts facts = passingFacts();
    facts.nvidiaSmiFound = false;
    facts.gpus.clear();
    const std::vector<PcCheckItem> items = PcCheck::evaluate(facts);
    const PcCheckItem* gpu = find(items, "gpu");
    NIBBLER_COMPARE(static_cast<int>(gpu->status), static_cast<int>(Status::Failed));
    NIBBLER_COMPARE(gpu->value, std::string("nvidia-smi not found"));
    NIBBLER_VERIFY(gpu->fix.find("Install the NVIDIA graphics driver 616.41 or newer") != std::string::npos);
    NIBBLER_COMPARE(static_cast<int>(find(items, "driver")->status), static_cast<int>(Status::Unknown));
    // The share DXGI reports still counts.
    NIBBLER_COMPARE(static_cast<int>(find(items, "gpuShare")->status), static_cast<int>(Status::Ok));
}

// DXGI reports a few megabytes less than the share that was set; up to
// 256 MB short still passes, more does not.
NIBBLER_TEST_CASE(gpuShareAllowsDxgisShortfall)
{
    PcFacts facts = passingFacts();
    facts.gpuShareBytes = 32 * kGiB - 200 * kMiB;
    NIBBLER_COMPARE(static_cast<int>(find(PcCheck::evaluate(facts), "gpuShare")->status),
                    static_cast<int>(Status::Ok));
    facts.gpuShareBytes = 32 * kGiB - 300 * kMiB;
    NIBBLER_COMPARE(static_cast<int>(find(PcCheck::evaluate(facts), "gpuShare")->status),
                    static_cast<int>(Status::Failed));
}

// Without DXGI's figure, nvidia-smi's memory of the GPU is the share; with
// neither, it fails.
NIBBLER_TEST_CASE(gpuShareFromNvidiaSmi)
{
    PcFacts facts = passingFacts();
    facts.gpuShareBytes = 0;
    facts.gpuShareSource.clear();
    const PcCheckItem* share = nullptr;
    const std::vector<PcCheckItem> items = PcCheck::evaluate(facts);
    share = find(items, "gpuShare");
    NIBBLER_COMPARE(static_cast<int>(share->status), static_cast<int>(Status::Ok));
    NIBBLER_COMPARE(share->value, std::string("64.0 GB (needs 32 GB; from nvidia-smi)"));

    facts.gpus = PcCheck::parseNvidiaSmi("NVIDIA RTX Spark N1X, 12.1, 621.47, [N/A]\r\n");
    const std::vector<PcCheckItem> none = PcCheck::evaluate(facts);
    NIBBLER_COMPARE(static_cast<int>(find(none, "gpuShare")->status), static_cast<int>(Status::Failed));
    NIBBLER_VERIFY(find(none, "gpuShare")->value.find("from nowhere") != std::string::npos);
}

// Too large a share for the memory installed: the share passes its own
// check, and the memory for Windows warns, with the NVIDIA app's setting
// and its numbers -- the 128 GB laptop with a 96 GB share whose server
// found 17.5 of 30.5 GB free. A warning lets the setup go on.
NIBBLER_TEST_CASE(tooLargeAShareWarns)
{
    PcFacts facts = passingFacts();
    facts.gpuShareBytes = 95.99 * kGiB;
    facts.windowsMemoryBytes = 30.5 * kGiB;
    facts.windowsFreeBytes = 17.5 * kGiB;
    facts.sharedGpuMemoryBytes = 15.25 * kGiB;
    const std::vector<PcCheckItem> items = PcCheck::evaluate(facts);
    NIBBLER_COMPARE(static_cast<int>(find(items, "gpuShare")->status), static_cast<int>(Status::Ok));
    const PcCheckItem* windows = find(items, "windowsMemory");
    NIBBLER_COMPARE(static_cast<int>(windows->status), static_cast<int>(Status::Warning));
    NIBBLER_VERIFY(windows->value.find("30.5 GB for Windows, 17.5 GB free") != std::string::npos);
    NIBBLER_VERIFY(windows->fix.find("at most 80 GB") != std::string::npos);
    NIBBLER_VERIFY(windows->fix.find("NVIDIA app > System > Advanced > GPU memory") != std::string::npos);
    NIBBLER_VERIFY(PcCheck::allPassed(items));

    // Lowered to 79.99 GB: Windows 46.5 GB, and nothing to say.
    facts.gpuShareBytes = 79.99 * kGiB;
    facts.windowsMemoryBytes = 46.5 * kGiB;
    facts.windowsFreeBytes = 38 * kGiB;
    facts.sharedGpuMemoryBytes = 23.25 * kGiB;
    NIBBLER_COMPARE(static_cast<int>(find(PcCheck::evaluate(facts), "windowsMemory")->status),
                    static_cast<int>(Status::Ok));

    // Windows' figures unknown: unknown, no fix.
    facts.windowsMemoryBytes = 0;
    NIBBLER_COMPARE(static_cast<int>(find(PcCheck::evaluate(facts), "windowsMemory")->status),
                    static_cast<int>(Status::Unknown));

    // Too little memory, or too small a share: that row says what to do,
    // and the memory for Windows is not checked besides.
    PcFacts small = passingFacts();
    small.installedMemoryBytes = 64 * kGiB;
    const std::vector<PcCheckItem> lessMemory = PcCheck::evaluate(small);
    NIBBLER_VERIFY(find(lessMemory, "windowsMemory") == nullptr);
    small = passingFacts();
    small.gpuShareBytes = 16 * kGiB;
    const std::vector<PcCheckItem> smallShare = PcCheck::evaluate(small);
    NIBBLER_VERIFY(find(smallShare, "windowsMemory") == nullptr);
}

// The model files already there need no space of their own any more.
NIBBLER_TEST_CASE(diskCountsTheModelFilesThere)
{
    PcFacts facts = passingFacts();
    facts.freeDiskBytes = 10 * kGiB;
    facts.modelBytesPresent = static_cast<int64_t>(45 * kGiB);
    const std::vector<PcCheckItem> items = PcCheck::evaluate(facts);
    const PcCheckItem* disk = find(items, "disk");
    NIBBLER_COMPARE(static_cast<int>(disk->status), static_cast<int>(Status::Ok));
    NIBBLER_COMPARE(disk->value,
                    std::string("10.0 GB free on C:\\ (needs 5.0 GB; 45.0 GB of model files already there)"));

    // All of them there: nothing more is needed.
    facts.freeDiskBytes = 0;
    facts.modelBytesPresent = static_cast<int64_t>(60 * kGiB);
    NIBBLER_COMPARE(static_cast<int>(find(PcCheck::evaluate(facts), "disk")->status),
                    static_cast<int>(Status::Ok));
}

// What could not be read is unknown, and does not block.
NIBBLER_TEST_CASE(unknownDoesNotBlock)
{
    PcFacts facts = passingFacts();
    facts.freeDiskBytes = -1;
    facts.installedMemoryBytes = 0;
    facts.architecture.clear();
    const std::vector<PcCheckItem> items = PcCheck::evaluate(facts);
    NIBBLER_COMPARE(static_cast<int>(find(items, "disk")->status), static_cast<int>(Status::Unknown));
    NIBBLER_COMPARE(static_cast<int>(find(items, "memory")->status), static_cast<int>(Status::Unknown));
    NIBBLER_COMPARE(static_cast<int>(find(items, "arm64")->status), static_cast<int>(Status::Unknown));
    NIBBLER_COMPARE(find(items, "disk")->fix, std::string());
    NIBBLER_VERIFY(PcCheck::allPassed(items));
}

// The runtime is checked only where the server needs one, and passes when
// the one installed is as new.
NIBBLER_TEST_CASE(vcRuntimeOnlyWhenNeeded)
{
    PcFacts facts = passingFacts();
    facts.vcRuntimeInstalled = "14.52.37029";
    NIBBLER_VERIFY(find(PcCheck::evaluate(facts), "vcRuntime") == nullptr);

    facts.vcRuntimeNeeded = "14.44";
    const std::vector<PcCheckItem> items = PcCheck::evaluate(facts);
    NIBBLER_COMPARE(idsOf(items), (std::vector<std::string>{ "arm64", "gpu", "driver", "memory",
                                                              "gpuShare", "windowsMemory", "vcRuntime",
                                                              "disk" }));
    NIBBLER_COMPARE(static_cast<int>(find(items, "vcRuntime")->status), static_cast<int>(Status::Ok));
    NIBBLER_COMPARE(find(items, "vcRuntime")->value, std::string("14.52.37029 (needs 14.44 or newer)"));
}

// Other limits, as the server installer's options set them.
NIBBLER_TEST_CASE(limitsCanBeChanged)
{
    PcCheckLimits limits;
    limits.minMemoryGB = 200;
    limits.minDriver = "630.00";
    limits.computeCap = "12.1";
    const std::vector<PcCheckItem> items = PcCheck::evaluate(passingFacts(), limits);
    NIBBLER_COMPARE(static_cast<int>(find(items, "memory")->status), static_cast<int>(Status::Failed));
    NIBBLER_VERIFY(find(items, "memory")->value.find("needs 200 GB") != std::string::npos);
    NIBBLER_COMPARE(static_cast<int>(find(items, "driver")->status), static_cast<int>(Status::Failed));

    limits = PcCheckLimits();
    limits.minShareGB = 0.5;
    limits.minDiskGB = 0.5;
    const std::vector<PcCheckItem> small = PcCheck::evaluate(passingFacts(), limits);
    NIBBLER_VERIFY(find(small, "gpuShare")->value.find("needs 0.5 GB") != std::string::npos);
    NIBBLER_VERIFY(PcCheck::allPassed(small));
}

// ---------------------------------------------------------------------
// This PC
// ---------------------------------------------------------------------

// What this PC is, read for real. The tests build and run only on Windows
// on Arm; the rest depends on the machine, and is printed.
NIBBLER_TEST_CASE(gathersThisPc)
{
    TempDir dir("nibbler-pccheck");
    NIBBLER_VERIFY(dir.isValid());
    // A folder that is not there yet: its volume is read all the same.
    const ServerLayout target(Paths::fromFsPath(std::filesystem::path(dir.path())) + "/not/yet/there");
    const PcFacts facts = PcCheck::gather(target, 1234, "14.44");
    NIBBLER_COMPARE(facts.architecture, std::string("ARM64"));
    NIBBLER_VERIFY(facts.installedMemoryBytes > 0);
    NIBBLER_VERIFY(facts.freeDiskBytes >= 0);
    NIBBLER_VERIFY(!facts.diskName.empty());
    NIBBLER_COMPARE(facts.modelBytesPresent, int64_t(1234));
    NIBBLER_COMPARE(facts.vcRuntimeNeeded, std::string("14.44"));

    std::cout << "   this PC: " << facts.architecture << ", nvidia-smi "
              << (facts.nvidiaSmiFound ? "found" : "not found") << '\n';
    for (const GpuRow& gpu : facts.gpus)
        std::cout << "   GPU: " << gpu.name << ", " << gpu.computeCap << ", driver " << gpu.driver
                  << ", " << gpu.memoryMiB << " MiB\n";
    NIBBLER_VERIFY(facts.windowsMemoryBytes > 0);
    NIBBLER_VERIFY(facts.windowsFreeBytes > 0);
    std::cout << "   memory " << facts.installedMemoryBytes / kGiB << " GB, GPU share "
              << facts.gpuShareBytes / kGiB << " GB from " << facts.gpuShareSource << ", Windows "
              << facts.windowsMemoryBytes / kGiB << " GB (" << facts.windowsFreeBytes / kGiB
              << " free, the GPU maps " << facts.sharedGpuMemoryBytes / kGiB << "), "
              << facts.freeDiskBytes / kGiB << " GB free on " << facts.diskName
              << ", Visual C++ runtime '" << facts.vcRuntimeInstalled << "'\n";
    for (const PcCheckItem& item : PcCheck::evaluate(facts))
        std::cout << "   [" << (item.status == Status::Ok       ? "ok"
                                : item.status == Status::Failed ? "FAIL"
                                : item.status == Status::Warning ? "WARN"
                                                                 : "?")
                  << "] " << item.name << ": " << item.value << (item.fix.empty() ? "" : " -- " + item.fix)
                  << '\n';
}

// The check on a worker; the items on the main thread.
NIBBLER_TEST_CASE(runsAsync)
{
    TempDir dir("nibbler-pccheck");
    NIBBLER_VERIFY(dir.isValid());
    const ServerLayout target(Paths::fromFsPath(std::filesystem::path(dir.path())));
    Object context;
    std::vector<PcCheckItem> received;
    bool called = false;
    bool onMainThread = false;
    PcCheck::runAsync(&context, target, 0, [&](std::vector<PcCheckItem> items) {
        called = true;
        onMainThread = MainThread::isMainThread();
        received = std::move(items);
    });
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    while (!called && std::chrono::steady_clock::now() < deadline) {
        MainThread::drain();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    NIBBLER_VERIFY(called);
    NIBBLER_VERIFY(onMainThread);
    NIBBLER_COMPARE(find(received, "arm64")->value, std::string("ARM64"));
}

// A context gone before the result arrives hears nothing.
NIBBLER_TEST_CASE(runsAsyncNotForAContextGone)
{
    TempDir dir("nibbler-pccheck");
    NIBBLER_VERIFY(dir.isValid());
    const ServerLayout target(Paths::fromFsPath(std::filesystem::path(dir.path())));
    bool called = false;
    {
        auto context = std::make_unique<Object>();
        PcCheck::runAsync(context.get(), target, 0, [&called](std::vector<PcCheckItem>) { called = true; });
    }
    // A second check, started after the first and doing the same, marks
    // when the first will have posted too; a second more covers the two
    // finishing in the other order.
    Object witness;
    bool witnessed = false;
    PcCheck::runAsync(&witness, target, 0, [&witnessed](std::vector<PcCheckItem>) { witnessed = true; });
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    while (!witnessed && std::chrono::steady_clock::now() < deadline) {
        MainThread::drain();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    NIBBLER_VERIFY(witnessed);
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(1);
    while (std::chrono::steady_clock::now() < until) {
        MainThread::drain();
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    NIBBLER_VERIFY(!called);
}
