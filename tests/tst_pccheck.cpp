#define NIBBLER_TEST_SUITE "TestPcCheck"
#include "NibblerTest.h"
#include "TempDir.h"

#include "core/Machine.h"
#include "core/MainThread.h"
#include "core/Object.h"
#include "core/utils/Paths.h"
#include "server/PcCheck.h"
#include "server/ServerMemory.h"

#include <chrono>
#include <filesystem>
#include <iostream>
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

#ifdef _WIN32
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
#else
// nvidia-smi's answer on the laptop this is made for, as on Windows; the
// DGX Spark's rows have the same form, without a memory size.
const char* kN1xOutput =
    "NVIDIA RTX Spark N1X (6144-core Blackwell RTX GPU), 12.1, 621.47, 65536\r\n"
    "NVIDIA NPU, [N/A], 621.47, [N/A]\r\n";
const char* kSparkOutput = "NVIDIA GB10, 12.1, 580.95.05, [N/A]\n";

// A DGX Spark that passes every check: its 128 GB less what the firmware
// keeps, most of it free, a driver that knows the server's CUDA.
PcFacts passingFacts()
{
    PcFacts facts;
    facts.architecture = "aarch64";
    facts.nvidiaSmiFound = true;
    facts.gpus = PcCheck::parseNvidiaSmi(kSparkOutput);
    facts.cudaSupported = "13.0";
    facts.cudaNeeded = "13.0";
    facts.libcudaFound = 1;
    facts.glibcVersion = "2.39";
    facts.glibcNeeded = "2.39";
    facts.installedMemoryBytes = 119.7 * kGiB;
    facts.windowsMemoryBytes = 119.7 * kGiB;
    facts.windowsFreeBytes = 110 * kGiB;
    facts.freeDiskBytes = 3000 * kGiB;
    facts.diskName = "/";
    return facts;
}
#endif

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
// parseCudaVersion()
// ---------------------------------------------------------------------

// The banner's CUDA version, as drivers before and after 580 write it.
NIBBLER_TEST_CASE(parsesTheCudaVersion)
{
    NIBBLER_COMPARE(PcCheck::parseCudaVersion(
                        "| NVIDIA-SMI 580.95.05    Driver Version: 580.95.05      CUDA Version: 13.0     |\n"),
                    std::string("13.0"));
    NIBBLER_COMPARE(PcCheck::parseCudaVersion("| NVIDIA-SMI 595.01   Driver Version: 595.01   CUDA UMD Version: 13.5 |"),
                    std::string("13.5"));
    NIBBLER_COMPARE(PcCheck::parseCudaVersion("CUDA Version:13.1."), std::string("13.1"));
    NIBBLER_COMPARE(PcCheck::parseCudaVersion("CUDA Version: N/A"), std::string());
    NIBBLER_COMPARE(PcCheck::parseCudaVersion("No devices were found"), std::string());
    NIBBLER_COMPARE(PcCheck::parseCudaVersion(""), std::string());
}

// ---------------------------------------------------------------------
// evaluate()
// ---------------------------------------------------------------------

#ifdef _WIN32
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
    facts.installedMemoryBytes = 32 * kGiB;
    checkOnlyFailure("32 GB", facts, "memory", "32.0 GB installed", "at least 120 GB");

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
    // and the memory for Windows is not checked besides. (64 GB only
    // warns, and is checked with its settings: sixtyFourGbIsAnExperiment.)
    PcFacts small = passingFacts();
    small.installedMemoryBytes = 32 * kGiB;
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

// A PC with 64 GB: a warning that lets the setup go on, with what to do --
// the 48 GB share and the settings for it, a large pagefile -- and the
// caveat of older servers. The memory for Windows is judged with those
// settings, which keep the tables out of it.
NIBBLER_TEST_CASE(sixtyFourGbIsAnExperiment)
{
    PcFacts facts = passingFacts();
    facts.installedMemoryBytes = 64 * kGiB;
    facts.gpuShareBytes = 48 * kGiB - 3 * kMiB;
    facts.windowsMemoryBytes = 14.7 * kGiB;
    facts.windowsFreeBytes = 8 * kGiB;
    facts.sharedGpuMemoryBytes = 7.4 * kGiB;
    // The pagefile of 64 GB initial the reporter of issue #4 set.
    facts.commitLimitBytes = 78.7 * kGiB;
    const std::vector<PcCheckItem> items = PcCheck::evaluate(facts);
    NIBBLER_VERIFY(PcCheck::allPassed(items));
    NIBBLER_VERIFY(PcCheck::sixtyFourGb(items));
    NIBBLER_VERIFY(!PcCheck::sixtyFourGb(PcCheck::evaluate(passingFacts())));
    NIBBLER_COMPARE(idsOf(items), (std::vector<std::string>{ "arm64", "gpu", "driver", "memory", "gpuShare",
                                                              "windowsMemory", "pagefile", "disk" }));
    const PcCheckItem* memory = find(items, "memory");
    NIBBLER_COMPARE(static_cast<int>(memory->status), static_cast<int>(Status::Warning));
    NIBBLER_COMPARE(memory->value, std::string("64.0 GB installed (needs 120 GB; 64 GB is experimental)"));
    std::cout << "   64 GB: " << memory->fix << '\n';
    NIBBLER_VERIFY(memory->fix.find("the setup uses the server's settings for 64 GB machines") != std::string::npos);
    NIBBLER_VERIFY(memory->fix.find("changed under Settings") != std::string::npos);
    NIBBLER_VERIFY(memory->fix.find("Memory for Windows below") != std::string::npos);
    NIBBLER_VERIFY(memory->fix.find("docs/memory.md") != std::string::npos);
    NIBBLER_VERIFY(memory->fix.find("48 GB GPU share") != std::string::npos);
    NIBBLER_VERIFY(memory->fix.find("a large pagefile is advised") != std::string::npos);
    NIBBLER_VERIFY(memory->fix.find("Servers up to 0.4.6 may fail while they build their CUDA graphs")
                   != std::string::npos);
    NIBBLER_VERIFY(memory->fix.find("being fixed") == std::string::npos);
    for (const PcCheckItem& item : items) {
        NIBBLER_DATA_ROW(item.id);
        if (item.id != "memory")
            NIBBLER_COMPARE(static_cast<int>(item.status), static_cast<int>(Status::Ok));
    }
    // The memory for Windows judged with the settings for 64 GB: the
    // tables in the 48 GB share, little kept in Windows' memory.
    const PcCheckItem* windows = find(items, "windowsMemory");
    std::cout << "   48 GB share: " << windows->value << '\n';
    NIBBLER_VERIFY(windows->value.find("the model keeps about 0.7 GB there, its lookup tables in the GPU share")
                   != std::string::npos);

    // The share as it was (32 GB): too small for the tables, which the
    // row says, with the share they need; the check still passes.
    facts.gpuShareBytes = 32 * kGiB - 3 * kMiB;
    facts.windowsMemoryBytes = 30.7 * kGiB;
    facts.windowsFreeBytes = 24 * kGiB;
    facts.sharedGpuMemoryBytes = 15.4 * kGiB;
    const std::vector<PcCheckItem> small = PcCheck::evaluate(facts);
    NIBBLER_VERIFY(PcCheck::allPassed(small));
    const PcCheckItem* tooSmall = find(small, "windowsMemory");
    NIBBLER_VERIFY(tooSmall != nullptr);
    std::cout << "   32 GB share: " << tooSmall->fix << '\n';
    NIBBLER_COMPARE(static_cast<int>(tooSmall->status), static_cast<int>(Status::Warning));
    NIBBLER_VERIFY(tooSmall->fix.find("will not load with this share") != std::string::npos);
    NIBBLER_VERIFY(tooSmall->fix.find("larger memory share") != std::string::npos);
    NIBBLER_VERIFY(tooSmall->fix.find("at least 48 GB") != std::string::npos);
    facts.gpuShareBytes = 48 * kGiB - 3 * kMiB;
    facts.windowsMemoryBytes = 14.7 * kGiB;
    facts.windowsFreeBytes = 8 * kGiB;
    facts.sharedGpuMemoryBytes = 7.4 * kGiB;
    // From 60 GB; below, it fails as before.
    facts.installedMemoryBytes = 60 * kGiB;
    NIBBLER_COMPARE(static_cast<int>(find(PcCheck::evaluate(facts), "memory")->status),
                    static_cast<int>(Status::Warning));
    facts.installedMemoryBytes = 59 * kGiB;
    const std::vector<PcCheckItem> less = PcCheck::evaluate(facts);
    NIBBLER_COMPARE(static_cast<int>(find(less, "memory")->status), static_cast<int>(Status::Failed));
    NIBBLER_VERIFY(find(less, "memory")->fix.find("64 GB only as an experiment") != std::string::npos);
}

// A PC with 64 GB: Windows' commit limit, its memory and its pagefile. The
// reporter of issue #4 crashed once with 59 of 60.7 GB committed, and not
// again with a pagefile of 64 GB initial, 96 GB at most: below 72 GB the
// row warns, with that pagefile; it never blocks. Only on such a PC.
NIBBLER_TEST_CASE(aPcWith64GbIsAdvisedALargePagefile)
{
    PcFacts facts = passingFacts();
    facts.installedMemoryBytes = 64 * kGiB;
    facts.gpuShareBytes = 48 * kGiB - 3 * kMiB;
    facts.windowsMemoryBytes = 14.7 * kGiB;
    facts.windowsFreeBytes = 8 * kGiB;
    facts.sharedGpuMemoryBytes = 7.4 * kGiB;

    // The reporter's first pagefile, Windows' own choice.
    facts.commitLimitBytes = 60.7 * kGiB;
    std::vector<PcCheckItem> items = PcCheck::evaluate(facts);
    const PcCheckItem* pagefile = find(items, "pagefile");
    NIBBLER_VERIFY(pagefile != nullptr);
    std::cout << "   60.7 GB: " << pagefile->value << " -- " << pagefile->fix << '\n';
    NIBBLER_COMPARE(pagefile->name, std::string("Pagefile"));
    NIBBLER_COMPARE(static_cast<int>(pagefile->status), static_cast<int>(Status::Warning));
    NIBBLER_COMPARE(pagefile->value,
                    std::string("Windows can commit 60.7 GB (its memory and the pagefile; 72 GB advised)"));
    NIBBLER_VERIFY(pagefile->fix.find("large pagefile") != std::string::npos);
    NIBBLER_VERIFY(pagefile->fix.find("65536 MB initial and 98304 MB maximum") != std::string::npos);
    NIBBLER_VERIFY(pagefile->fix.find("Virtual memory") != std::string::npos);
    NIBBLER_VERIFY(PcCheck::allPassed(items));

    // At the line and above: Ok, nothing to do.
    for (const double gbLimit : { 72.0, 78.7, 110.0 }) {
        NIBBLER_DATA_ROW(std::to_string(gbLimit));
        facts.commitLimitBytes = gbLimit * kGiB;
        items = PcCheck::evaluate(facts);
        pagefile = find(items, "pagefile");
        NIBBLER_VERIFY(pagefile != nullptr);
        NIBBLER_COMPARE(static_cast<int>(pagefile->status), static_cast<int>(Status::Ok));
        NIBBLER_COMPARE(pagefile->fix, std::string());
    }
    facts.commitLimitBytes = 71.9 * kGiB;
    NIBBLER_COMPARE(static_cast<int>(find(PcCheck::evaluate(facts), "pagefile")->status),
                    static_cast<int>(Status::Warning));

    // Not read: unknown, still with the advice in words.
    facts.commitLimitBytes = 0;
    items = PcCheck::evaluate(facts);
    pagefile = find(items, "pagefile");
    NIBBLER_VERIFY(pagefile != nullptr);
    NIBBLER_COMPARE(static_cast<int>(pagefile->status), static_cast<int>(Status::Unknown));
    NIBBLER_VERIFY(pagefile->value.find("a large pagefile is advised") != std::string::npos);
    NIBBLER_VERIFY(PcCheck::allPassed(items));

    // A PC with 128 GB: no such row, whatever the limit.
    PcFacts large = passingFacts();
    large.commitLimitBytes = 40 * kGiB;
    NIBBLER_VERIFY(find(PcCheck::evaluate(large), "pagefile") == nullptr);
    large.commitLimitBytes = 0;
    NIBBLER_VERIFY(find(PcCheck::evaluate(large), "pagefile") == nullptr);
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
    // No band below it that only warns.
    limits.experimentalMemoryGB = 200;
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

// Nemotron Cascade-3 alone: a PC with 64 GB and a 24 GB share does, and
// the rows of the Qwen server's pinned tables are left out.
NIBBLER_TEST_CASE(cascadeAloneNeedsFarLess)
{
    // An x64 build has the laptop's checks for it, below.
    NIBBLER_COMPARE(PcCheck::cascadeLimits().laptop, Machine::kX64);
    if (PcCheck::cascadeLimits().laptop)
        return;
    PcFacts facts = passingFacts();
#ifdef _WIN32
    facts.installedMemoryBytes = 64 * kGiB;
    facts.gpuShareBytes = 24 * kGiB;
    // Too little beside the share for the Qwen server's tables.
    facts.windowsMemoryBytes = 39 * kGiB;
    facts.windowsFreeBytes = 20 * kGiB;
    facts.sharedGpuMemoryBytes = 23 * kGiB;
#endif
    const std::vector<PcCheckItem> items = PcCheck::evaluate(facts, PcCheck::cascadeLimits());
    for (const PcCheckItem& item : items) {
        NIBBLER_DATA_ROW(item.id);
        NIBBLER_COMPARE(static_cast<int>(item.status), static_cast<int>(Status::Ok));
    }
    NIBBLER_VERIFY(PcCheck::allPassed(items));
    NIBBLER_VERIFY(!PcCheck::sixtyFourGb(items));
    for (const char* tables : { "windowsMemory", "pagefile", "memoryFree" })
        NIBBLER_VERIFY(!find(items, tables));
#ifdef _WIN32
    NIBBLER_VERIFY(!PcCheck::allPassed(PcCheck::evaluate(facts)));
    facts.gpuShareBytes = 16 * kGiB;
    NIBBLER_COMPARE(static_cast<int>(find(PcCheck::evaluate(facts, PcCheck::cascadeLimits()), "gpuShare")->status),
                    static_cast<int>(Status::Failed));
#endif
}

// ---------------------------------------------------------------------
// The x64 laptop (laptopLimits())
// ---------------------------------------------------------------------

namespace {

// The laptop the x64 server was made for: every check passes. The GPU's
// memory is its own; of the PC's, Windows lets it map half.
PcFacts laptopFacts()
{
    PcFacts facts;
    facts.architecture = "x64";
    facts.cpuName = "Intel(R) Core(TM) i9-14900HX";
    facts.cpuAvx2 = 1;
    facts.cpuAvxVnni = 1;
    facts.nvidiaSmiFound = true;
    facts.gpus = PcCheck::parseNvidiaSmi("NVIDIA GeForce RTX 4070 Laptop GPU, 8.9, 621.40, 8188\r\n");
    facts.cudaSupported = "13.5";
    facts.installedMemoryBytes = 64 * kGiB;
    facts.gpuShareBytes = 7.8 * kGiB;
    facts.gpuShareSource = "DXGI";
    facts.windowsMemoryBytes = 63.7 * kGiB;
    facts.windowsFreeBytes = 48 * kGiB;
    facts.sharedGpuMemoryBytes = 31.8 * kGiB;
    facts.freeDiskBytes = 300 * kGiB;
    facts.diskName = "C:\\";
    return facts;
}

// Only `id` is not Ok: `status`, with these words.
void checkLaptop(const char* row, const PcFacts& facts, const std::string& id, Status status,
                 const std::string& inValue, const std::string& inFix)
{
    NIBBLER_DATA_ROW(row);
    const std::vector<PcCheckItem> items = PcCheck::evaluate(facts, PcCheck::laptopLimits());
    NIBBLER_COMPARE(PcCheck::allPassed(items), status != Status::Failed);
    // Never the Qwen server's settings for 64 GB.
    NIBBLER_VERIFY(!PcCheck::sixtyFourGb(items));
    NIBBLER_VERIFY(find(items, id) != nullptr);
    for (const PcCheckItem& item : items) {
        NIBBLER_DATA_ROW(std::string(row) + ": " + item.id);
        if (item.id == id) {
            NIBBLER_COMPARE(static_cast<int>(item.status), static_cast<int>(status));
            NIBBLER_VERIFY(item.value.find(inValue) != std::string::npos);
            NIBBLER_VERIFY(item.fix.find(inFix) != std::string::npos);
        } else {
            NIBBLER_VERIFY(item.status == Status::Ok || (item.id == "driver" && item.status == Status::Unknown));
        }
    }
}

} // namespace

NIBBLER_TEST_CASE(theLaptopPasses)
{
    const std::vector<PcCheckItem> items = PcCheck::evaluate(laptopFacts(), PcCheck::laptopLimits());
    // No share to set, no rows of the Qwen server's tables, and no runtime:
    // the package asks for none.
    NIBBLER_COMPARE(idsOf(items),
                    (std::vector<std::string>{ "x64", "cpu", "gpu", "driver", "memory", "memoryFree", "disk" }));
    for (const PcCheckItem& item : items) {
        NIBBLER_DATA_ROW(item.id);
        std::cout << "   " << item.name << ": " << item.value << '\n';
        NIBBLER_COMPARE(static_cast<int>(item.status), static_cast<int>(Status::Ok));
        NIBBLER_COMPARE(item.fix, std::string());
        NIBBLER_VERIFY(item.name.find("Arm") == std::string::npos);
        NIBBLER_VERIFY(item.value.find("N1X") == std::string::npos && item.value.find("share") == std::string::npos);
    }
    NIBBLER_COMPARE(find(items, "x64")->name, std::string("Windows on x64"));
    NIBBLER_COMPARE(find(items, "cpu")->value,
                    std::string("Intel(R) Core(TM) i9-14900HX, with AVX2 and AVX-VNNI"));
    NIBBLER_COMPARE(find(items, "gpu")->value, std::string("NVIDIA GeForce RTX 4070 Laptop GPU, 8.0 GB"));
    NIBBLER_COMPARE(find(items, "driver")->value,
                    std::string("621.40, for CUDA 13.5 (needs CUDA 13.5 or newer)"));
    NIBBLER_COMPARE(find(items, "memory")->value, std::string("64.0 GB installed (needs 32 GB; tried with 64 GB)"));
    NIBBLER_COMPARE(find(items, "memoryFree")->value, std::string("48.0 GB (needs about 13 GB)"));
    NIBBLER_COMPARE(find(items, "disk")->value, std::string("300.0 GB free on C:\\ (needs 24.0 GB)"));
}

NIBBLER_TEST_CASE(eachLaptopCheck)
{
    PcFacts facts = laptopFacts();
    facts.architecture = "ARM64";
    checkLaptop("Windows on Arm", facts, "x64", Status::Failed, "ARM64", "the one for Windows on Arm");

    // The server refuses such a processor itself.
    facts = laptopFacts();
    facts.cpuAvxVnni = 0;
    checkLaptop("no AVX-VNNI", facts, "cpu", Status::Failed, "without AVX-VNNI", "12th generation");
    facts.cpuAvx2 = 0;
    checkLaptop("no AVX2", facts, "cpu", Status::Failed, "without AVX2", "AMD Zen 5");
    facts.cpuAvx2 = facts.cpuAvxVnni = -1;
    checkLaptop("processor not read", facts, "cpu", Status::Unknown, "could not be read", "");

    facts = laptopFacts();
    facts.gpus = PcCheck::parseNvidiaSmi("NVIDIA GeForce RTX 3080 Laptop GPU, 8.6, 621.40, 16384\r\n");
    checkLaptop("another generation", facts, "gpu", Status::Failed, "NVIDIA GeForce RTX 3080 Laptop GPU (8.6)",
                "compute capability 8.9, 8 GB");
    facts.gpus = PcCheck::parseNvidiaSmi("NVIDIA GeForce RTX 4050 Laptop GPU, 8.9, 621.40, 6141\r\n");
    checkLaptop("6 GB", facts, "gpu", Status::Failed, "6.0 GB (needs 8 GB)", "at least 8 GB");
    // Of the same generation with the memory: not tried, no reason to stop.
    facts.gpus = PcCheck::parseNvidiaSmi("NVIDIA GeForce RTX 4080 Laptop GPU, 8.9, 621.40, 12282\r\n");
    checkLaptop("an RTX 4080", facts, "gpu", Status::Warning, "NVIDIA GeForce RTX 4080 Laptop GPU, 12.0 GB",
                "RTX 4070 Laptop GPU only");
    facts.gpus.clear();
    facts.nvidiaSmiFound = false;
    checkLaptop("no nvidia-smi", facts, "gpu", Status::Failed, "nvidia-smi not found", "graphics driver");

    // The driver by its CUDA, as the server judges it.
    facts = laptopFacts();
    facts.cudaSupported = "13.0";
    checkLaptop("an older driver", facts, "driver", Status::Failed, "for CUDA 13.0 (needs CUDA 13.5 or newer)",
                "for CUDA 13.5 or newer");
    facts.cudaNeeded = "13.0";
    NIBBLER_VERIFY(PcCheck::allPassed(PcCheck::evaluate(facts, PcCheck::laptopLimits())));
    facts = laptopFacts();
    facts.cudaSupported.clear();
    checkLaptop("CUDA not read", facts, "driver", Status::Unknown, "could not be read (needs CUDA 13.5", "");

    facts = laptopFacts();
    facts.installedMemoryBytes = 16 * kGiB;
    checkLaptop("16 GB", facts, "memory", Status::Failed, "16.0 GB installed (needs 32 GB", "at least 32 GB");
    NIBBLER_VERIFY(!find(PcCheck::evaluate(facts, PcCheck::laptopLimits()), "memoryFree"));
    facts.installedMemoryBytes = 32 * kGiB;
    facts.windowsFreeBytes = 20 * kGiB;
    facts.sharedGpuMemoryBytes = 15.8 * kGiB;
    NIBBLER_VERIFY(PcCheck::allPassed(PcCheck::evaluate(facts, PcCheck::laptopLimits())));
    facts.windowsFreeBytes = 9 * kGiB;
    checkLaptop("little free", facts, "memoryFree", Status::Warning, "9.0 GB (needs about 13 GB)", "Close programs");
    facts.windowsFreeBytes = 20 * kGiB;
    facts.sharedGpuMemoryBytes = 8 * kGiB;
    checkLaptop("little mapped", facts, "memoryFree", Status::Warning, "the GPU may use only 8.0 GB",
                "half of the PC's memory");

    facts = laptopFacts();
    facts.vcRuntimeNeeded = "14.44";
    checkLaptop("no runtime", facts, "vcRuntime", Status::Failed, "not installed (needs 14.44 or newer)",
                "https://aka.ms/vc14/vc_redist.x64.exe");
    const std::vector<PcCheckItem> withRuntime = PcCheck::evaluate(facts, PcCheck::laptopLimits());
    NIBBLER_COMPARE(find(withRuntime, "vcRuntime")->name, std::string("Visual C++ runtime (x64)"));
    facts = laptopFacts();
    facts.freeDiskBytes = 4 * kGiB;
    checkLaptop("full disk", facts, "disk", Status::Failed, "4.0 GB free on C:\\", "Free 20.0 GB on C:\\");
}

// ---------------------------------------------------------------------
// This PC
// ---------------------------------------------------------------------

namespace {

// As Windows names the processor these tests are built for, and the checks
// an application built for it makes.
constexpr const char* kThisPc = Machine::kX64 ? "x64" : "ARM64";
PcCheckLimits thisPcsLimits()
{
    return Machine::kX64 ? PcCheck::laptopLimits() : PcCheckLimits();
}

} // namespace

// What this PC is, read for real. The tests run on the processor they are
// built for; the rest depends on the machine, and is printed.
NIBBLER_TEST_CASE(gathersThisPc)
{
    TempDir dir("nibbler-pccheck");
    NIBBLER_VERIFY(dir.isValid());
    // A folder that is not there yet: its volume is read all the same.
    const ServerLayout target(Paths::fromFsPath(std::filesystem::path(dir.path())) + "/not/yet/there");
    const PcFacts facts = PcCheck::gather(target, 1234, "14.44");
    NIBBLER_COMPARE(facts.architecture, std::string(kThisPc));
    // The processor is looked at on x64 only.
    NIBBLER_COMPARE(!facts.cpuName.empty(), Machine::kX64);
    NIBBLER_COMPARE(facts.cpuAvx2 >= 0 && facts.cpuAvxVnni >= 0, Machine::kX64);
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
    for (const PcCheckItem& item : PcCheck::evaluate(facts, thisPcsLimits()))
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
    }, thisPcsLimits());
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    while (!called && std::chrono::steady_clock::now() < deadline) {
        MainThread::drain();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    NIBBLER_VERIFY(called);
    NIBBLER_VERIFY(onMainThread);
    NIBBLER_COMPARE(find(received, Machine::kArchitecture)->value, std::string(kThisPc));
}

#else
// /proc/meminfo: MemTotal is the memory, MemAvailable what is free, in kB;
// other lines and broken ones are passed over.
NIBBLER_TEST_CASE(readsMeminfo)
{
    const MemoryFacts facts = ServerMemory::fromMeminfo("MemTotal:       125516096 kB\n"
                                                        "MemFree:         3106112 kB\n"
                                                        "MemAvailable:   115343360 kB\n"
                                                        "Buffers:           12345 kB\n"
                                                        "Broken line\n"
                                                        "SwapTotal:             0 kB\n");
    NIBBLER_COMPARE(facts.installedBytes, 125516096.0 * 1024);
    NIBBLER_COMPARE(facts.windowsBytes, 125516096.0 * 1024);
    NIBBLER_COMPARE(facts.windowsFreeBytes, 115343360.0 * 1024);
    NIBBLER_COMPARE(facts.gpuShareBytes, 0.0);
    NIBBLER_COMPARE(facts.sharedGpuBytes, 0.0);

    const MemoryFacts none = ServerMemory::fromMeminfo("");
    NIBBLER_COMPARE(none.installedBytes, 0.0);
    NIBBLER_COMPARE(none.windowsFreeBytes, 0.0);

    // This machine's, read for real.
    const MemoryFacts here = ServerMemory::read();
    NIBBLER_VERIFY(here.installedBytes > 0);
    NIBBLER_VERIFY(here.windowsFreeBytes > 0);
    NIBBLER_VERIFY(here.windowsFreeBytes <= here.installedBytes);
}

// The DGX Spark's row: no memory size, which is the system's.
NIBBLER_TEST_CASE(parsesTheSparkOutput)
{
    const std::vector<GpuRow> rows = PcCheck::parseNvidiaSmi(kSparkOutput);
    NIBBLER_COMPARE(rows.size(), size_t(1));
    NIBBLER_COMPARE(rows[0].name, std::string("NVIDIA GB10"));
    NIBBLER_COMPARE(rows[0].computeCap, std::string("12.1"));
    NIBBLER_COMPARE(rows[0].driver, std::string("580.95.05"));
    NIBBLER_COMPARE(rows[0].memoryMiB, 0.0);
}

// ---------------------------------------------------------------------
// evaluate() on Linux
// ---------------------------------------------------------------------

// The DGX Spark as it should be: every check passes, in install.sh's
// order, and none needs fixing.
NIBBLER_TEST_CASE(aGoodSparkPasses)
{
    const std::vector<PcCheckItem> items = PcCheck::evaluate(passingFacts());
    NIBBLER_COMPARE(idsOf(items), (std::vector<std::string>{ "arm64", "gpu", "driver", "glibc", "memory",
                                                              "memoryFree", "disk" }));
    for (const PcCheckItem& item : items) {
        NIBBLER_DATA_ROW(item.id);
        NIBBLER_COMPARE(static_cast<int>(item.status), static_cast<int>(Status::Ok));
        NIBBLER_COMPARE(item.fix, std::string());
        NIBBLER_VERIFY(!item.name.empty());
        NIBBLER_VERIFY(!item.value.empty());
    }
    NIBBLER_VERIFY(PcCheck::allPassed(items));

    NIBBLER_COMPARE(find(items, "arm64")->name, std::string("Arm Linux"));
    NIBBLER_COMPARE(find(items, "arm64")->value, std::string("aarch64"));
    NIBBLER_COMPARE(find(items, "gpu")->value, std::string("NVIDIA GB10, compute capability 12.1"));
    NIBBLER_COMPARE(find(items, "driver")->value,
                    std::string("580.95.05, CUDA 13.0 (the server is built with CUDA 13.0)"));
    NIBBLER_COMPARE(find(items, "glibc")->value, std::string("glibc 2.39 (needs 2.39 or newer)"));
    NIBBLER_COMPARE(find(items, "memory")->value,
                    std::string("119.7 GB (needs 100 GB); Linux and the GPU share it: there is no GPU memory "
                                "share to set"));
    NIBBLER_COMPARE(find(items, "memoryFree")->name, std::string("Memory free now"));
    NIBBLER_VERIFY(find(items, "memoryFree")->value.find("110.0 GB available of 119.7 GB") != std::string::npos);
    NIBBLER_COMPARE(find(items, "disk")->value, std::string("3000.0 GB free on / (needs 50.0 GB)"));
}

NIBBLER_TEST_CASE(eachLinuxCheckFails)
{
    PcFacts facts = passingFacts();
    facts.architecture = "x86_64";
    checkOnlyFailure("x86_64", facts, "arm64", "x86_64", "DGX Spark");

    facts = passingFacts();
    facts.gpus = PcCheck::parseNvidiaSmi("NVIDIA GeForce RTX 4090, 8.9, 580.95.05, 24564\n");
    checkOnlyFailure("another GPU", facts, "gpu", "NVIDIA GeForce RTX 4090 (8.9)", "compute capability 12.1");
    NIBBLER_COMPARE(static_cast<int>(find(PcCheck::evaluate(facts), "driver")->status),
                    static_cast<int>(Status::Unknown));

    facts = passingFacts();
    facts.nvidiaSmiFound = false;
    facts.gpus.clear();
    checkOnlyFailure("no nvidia-smi", facts, "gpu", "nvidia-smi not found", "sudo apt full-upgrade");

    // A driver for an older CUDA than the server's cannot run it.
    facts = passingFacts();
    facts.cudaSupported = "12.8";
    checkOnlyFailure("CUDA 12", facts, "driver",
                     "580.95.05, CUDA 12.8; the server is built with CUDA 13.0 and needs the NVIDIA driver 580 or "
                     "newer (CUDA 13.0)",
                     "Install an NVIDIA driver for CUDA 13.0 or newer (driver 580 or newer) and restart; DGX OS 7 "
                     "already ships driver 580.");

    facts = passingFacts();
    facts.libcudaFound = 0;
    checkOnlyFailure("no libcuda", facts, "cudaLibrary", "libcuda.so.1", "NVIDIA's driver packages");

    facts = passingFacts();
    facts.glibcVersion = "2.35";
    checkOnlyFailure("old glibc", facts, "glibc", "glibc 2.35 (needs 2.39 or newer)", "Ubuntu 24.04");

    facts = passingFacts();
    facts.installedMemoryBytes = 30 * kGiB;
    facts.windowsMemoryBytes = 30 * kGiB;
    facts.windowsFreeBytes = 25 * kGiB;
    checkOnlyFailure("32 GB", facts, "memory", "30.0 GB (needs 100 GB)", "128 GB of memory");
    // Where the memory fails, what is free is not judged besides.
    NIBBLER_VERIFY(find(PcCheck::evaluate(facts), "memoryFree") == nullptr);

    facts = passingFacts();
    facts.freeDiskBytes = 20 * kGiB;
    checkOnlyFailure("full disk", facts, "disk", "20.0 GB free on /", "Free 30.0 GB on /");
}

// The driver by the CUDA version the server was built with, as the
// server's install.sh judges it: an older one fails (the server refuses to
// start on it), one that says none warns. Before a server is installed the
// needed CUDA is 13.0, which DGX OS 7's stock driver 580 runs.
NIBBLER_TEST_CASE(theDriverFollowsTheServersCuda)
{
    // DGX OS 7 as it ships: driver 580, CUDA 13.0, before and after the
    // server is installed.
    PcFacts facts = passingFacts();
    facts.cudaNeeded.clear();
    // In a local: a member reached through the temporary list would dangle.
    const std::vector<PcCheckItem> stock = PcCheck::evaluate(facts);
    NIBBLER_COMPARE(static_cast<int>(find(stock, "driver")->status), static_cast<int>(Status::Ok));
    NIBBLER_COMPARE(find(stock, "driver")->value,
                    std::string("580.95.05, CUDA 13.0 (the server is built with CUDA 13.0)"));
    // A newer driver than needed passes.
    facts.cudaSupported = "13.5";
    NIBBLER_COMPARE(static_cast<int>(find(PcCheck::evaluate(facts), "driver")->status),
                    static_cast<int>(Status::Ok));
    // An older minor version fails now, as the server will not start.
    facts.cudaSupported = "12.9";
    std::vector<PcCheckItem> items = PcCheck::evaluate(facts);
    NIBBLER_COMPARE(static_cast<int>(find(items, "driver")->status), static_cast<int>(Status::Failed));
    NIBBLER_VERIFY(find(items, "driver")->fix.find("DGX OS 7 already ships driver 580") != std::string::npos);

    // A package built with CUDA 13.5 on driver 580: fails, with R620 named.
    facts = passingFacts();
    facts.cudaNeeded = "13.5";
    items = PcCheck::evaluate(facts);
    const PcCheckItem* driver = find(items, "driver");
    NIBBLER_COMPARE(static_cast<int>(driver->status), static_cast<int>(Status::Failed));
    NIBBLER_COMPARE(driver->value, std::string("580.95.05, CUDA 13.0; the server is built with CUDA 13.5 and needs "
                                               "the NVIDIA driver R620 or newer (CUDA 13.5)"));
    NIBBLER_VERIFY(driver->fix.find("nvidia-driver-620-open") != std::string::npos);
    NIBBLER_VERIFY(!PcCheck::allPassed(items));

    // Another version the package names: said in its own words.
    facts.cudaNeeded = "13.2";
    items = PcCheck::evaluate(facts);
    driver = find(items, "driver");
    NIBBLER_COMPARE(static_cast<int>(driver->status), static_cast<int>(Status::Failed));
    NIBBLER_VERIFY(driver->value.find("needs the NVIDIA driver for CUDA 13.2 or newer") != std::string::npos);
    NIBBLER_VERIFY(driver->fix.find("Install an NVIDIA driver for CUDA 13.2 or newer") != std::string::npos);

    // nvidia-smi without a CUDA version: a warning, which lets the setup go
    // on, with what to do if the server does not start.
    facts = passingFacts();
    facts.cudaSupported.clear();
    items = PcCheck::evaluate(facts);
    NIBBLER_COMPARE(static_cast<int>(find(items, "driver")->status), static_cast<int>(Status::Warning));
    NIBBLER_VERIFY(find(items, "driver")->value.find("does not say which CUDA version") != std::string::npos);
    NIBBLER_VERIFY(find(items, "driver")->fix.find("If the server does not start: Install an NVIDIA driver for "
                                                    "CUDA 13.0")
                   != std::string::npos);
    NIBBLER_VERIFY(PcCheck::allPassed(items));
}

// A machine with 64 GB: a warning that lets the setup go on, with what to
// do and the known open issue; what is free now is not judged besides (it
// would be judged against the defaults' needs).
NIBBLER_TEST_CASE(sixtyFourGbIsAnExperiment)
{
    PcFacts facts = passingFacts();
    facts.installedMemoryBytes = 60 * kGiB;
    facts.windowsMemoryBytes = 60 * kGiB;
    facts.windowsFreeBytes = 50 * kGiB;
    const std::vector<PcCheckItem> items = PcCheck::evaluate(facts);
    NIBBLER_VERIFY(PcCheck::allPassed(items));
    const PcCheckItem* memory = find(items, "memory");
    NIBBLER_COMPARE(static_cast<int>(memory->status), static_cast<int>(Status::Warning));
    NIBBLER_VERIFY(memory->value.find("60.0 GB (needs 100 GB; 64 GB is experimental)") != std::string::npos);
    NIBBLER_VERIFY(memory->fix.find("the setup uses the server's settings for 64 GB machines") != std::string::npos);
    NIBBLER_VERIFY(memory->fix.find("Memory free now below") != std::string::npos);
    NIBBLER_VERIFY(memory->fix.find("Servers up to 0.4.6 may fail while they build their CUDA graphs")
                   != std::string::npos);
    NIBBLER_VERIFY(memory->fix.find("pagefile") == std::string::npos);
    NIBBLER_VERIFY(PcCheck::sixtyFourGb(items));
    NIBBLER_VERIFY(!PcCheck::sixtyFourGb(PcCheck::evaluate(passingFacts())));
    // What is free now, judged with the settings for 64 GB: the model and
    // the tables on the GPU, little pinned.
    const PcCheckItem* free = find(items, "memoryFree");
    NIBBLER_VERIFY(free != nullptr);
    std::cout << "   64 GB: " << free->value << '\n';
    NIBBLER_COMPARE(static_cast<int>(free->status), static_cast<int>(Status::Ok));
    NIBBLER_VERIFY(free->value.find("a start takes about 46.7 GB") != std::string::npos);
    facts.windowsFreeBytes = 40 * kGiB;
    const std::vector<PcCheckItem> busy = PcCheck::evaluate(facts);
    NIBBLER_COMPARE(static_cast<int>(find(busy, "memoryFree")->status), static_cast<int>(Status::Warning));
    NIBBLER_VERIFY(PcCheck::allPassed(busy));
    // Below 56 GB it fails as before.
    facts.installedMemoryBytes = facts.windowsMemoryBytes = 50 * kGiB;
    NIBBLER_COMPARE(static_cast<int>(find(PcCheck::evaluate(facts), "memory")->status),
                    static_cast<int>(Status::Failed));
}

// The C library and libcuda are rows only where there is something to say:
// no glibc the server names, libcuda found or not known.
NIBBLER_TEST_CASE(optionalRowsOnlyWhenTheyCount)
{
    PcFacts facts = passingFacts();
    facts.glibcNeeded.clear();
    facts.libcudaFound = -1;
    const std::vector<PcCheckItem> items = PcCheck::evaluate(facts);
    NIBBLER_VERIFY(find(items, "glibc") == nullptr);
    NIBBLER_VERIFY(find(items, "cudaLibrary") == nullptr);
    NIBBLER_VERIFY(PcCheck::allPassed(items));
}

// Under WSL the memory is Windows' gift to Linux, and its row says where the
// share is set.
NIBBLER_TEST_CASE(wslSaysWhereTheShareIs)
{
    PcFacts facts = passingFacts();
    facts.wsl = true;
    const PcCheckItem* memory = find(PcCheck::evaluate(facts), "memory");
    NIBBLER_VERIFY(memory->value.find("WSL: this is what Windows gives Linux") != std::string::npos);
}

// Too little free now warns; a running server, which holds that memory
// itself, is not judged; figures that could not be read are unknown.
NIBBLER_TEST_CASE(memoryFreeNow)
{
    PcFacts facts = passingFacts();
    facts.windowsFreeBytes = 20 * kGiB;
    std::vector<PcCheckItem> items = PcCheck::evaluate(facts);
    const PcCheckItem* free = find(items, "memoryFree");
    NIBBLER_COMPARE(static_cast<int>(free->status), static_cast<int>(Status::Warning));
    NIBBLER_VERIFY(free->fix.find("other model servers above all") != std::string::npos);
    NIBBLER_VERIFY(PcCheck::allPassed(items));

    facts.serverPid = 4321;
    items = PcCheck::evaluate(facts);
    NIBBLER_COMPARE(static_cast<int>(find(items, "memoryFree")->status), static_cast<int>(Status::Ok));
    NIBBLER_VERIFY(find(items, "memoryFree")->value.find("process 4321") != std::string::npos);

    facts = passingFacts();
    facts.windowsFreeBytes = 0;
    NIBBLER_COMPARE(static_cast<int>(find(PcCheck::evaluate(facts), "memoryFree")->status),
                    static_cast<int>(Status::Unknown));
}

NIBBLER_TEST_CASE(diskCountsTheModelFilesThere)
{
    PcFacts facts = passingFacts();
    facts.freeDiskBytes = 10 * kGiB;
    facts.modelBytesPresent = static_cast<int64_t>(45 * kGiB);
    const PcCheckItem* disk = find(PcCheck::evaluate(facts), "disk");
    NIBBLER_COMPARE(static_cast<int>(disk->status), static_cast<int>(Status::Ok));
    NIBBLER_COMPARE(disk->value, std::string("10.0 GB free on / (needs 5.0 GB; 45.0 GB of model files already there)"));
}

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
    NIBBLER_VERIFY(PcCheck::allPassed(items));
}

// What this machine is, read for real; the rest depends on the machine, and
// is printed.
NIBBLER_TEST_CASE(gathersThisMachine)
{
    TempDir dir("nibbler-pccheck");
    NIBBLER_VERIFY(dir.isValid());
    const ServerLayout target(Paths::fromFsPath(std::filesystem::path(dir.path())) + "/not/yet/there");
    const PcFacts facts = PcCheck::gather(target, 1234, {});
    NIBBLER_COMPARE(facts.architecture, std::string("aarch64"));
    NIBBLER_VERIFY(facts.installedMemoryBytes > 0);
    NIBBLER_VERIFY(facts.windowsFreeBytes > 0);
    NIBBLER_VERIFY(facts.freeDiskBytes >= 0);
    NIBBLER_VERIFY(!facts.diskName.empty() && facts.diskName.front() == '/');
    NIBBLER_VERIFY(!facts.glibcVersion.empty());
    NIBBLER_COMPARE(facts.modelBytesPresent, int64_t(1234));
    std::cout << "   this machine: " << facts.architecture << (facts.wsl ? " (WSL)" : "") << ", nvidia-smi "
              << (facts.nvidiaSmiFound ? "found" : "not found") << ", CUDA '" << facts.cudaSupported
              << "', libcuda " << facts.libcudaFound << ", glibc " << facts.glibcVersion << '\n';
    for (const GpuRow& gpu : facts.gpus)
        std::cout << "   GPU: " << gpu.name << ", " << gpu.computeCap << ", driver " << gpu.driver << '\n';
    for (const PcCheckItem& item : PcCheck::evaluate(facts))
        std::cout << "   [" << (item.status == Status::Ok       ? "ok"
                                : item.status == Status::Failed ? "FAIL"
                                : item.status == Status::Warning ? "WARN"
                                                                 : "?")
                  << "] " << item.name << ": " << item.value << (item.fix.empty() ? "" : " -- " + item.fix)
                  << '\n';
}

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
    NIBBLER_VERIFY(find(received, "arm64") != nullptr);
    NIBBLER_COMPARE(find(received, "arm64")->value, std::string("aarch64"));
}
#endif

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
