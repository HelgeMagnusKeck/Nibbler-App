#define NIBBLER_TEST_SUITE "TestPcCheck"
#include "NibblerTest.h"
#include "TempDir.h"

#include "core/Machine.h"
#include "core/MainThread.h"
#include "core/Object.h"
#include "core/utils/Paths.h"
#include "server/PcCheck.h"

#include <chrono>
#include <filesystem>
#include <iostream>
#include <memory>
#include <thread>

using namespace nibbler;
using nibbler::test::TempDir;
using Status = PcCheckItem::Status;

namespace {

constexpr double kGiB = ServerMemory::kGiB;

// nvidia-smi's answer on the N1X: the GPU, and its NPU without a compute
// capability or memory of its own.
const char* kN1xOutput = "NVIDIA RTX Spark N1X (6144-core Blackwell RTX GPU), 12.1, 621.47, 65536\r\n"
                         "NVIDIA NPU, [N/A], 621.47, [N/A]\r\n";

#ifdef _WIN32
const char* const kThisPc = Machine::kX64 ? "x64" : "ARM64";
#else
const char* const kThisPc = Machine::kX64 ? "x86_64" : "aarch64";
#endif

// A PC that passes every check: 128 GB, and 64 GB of it the GPU's; on
// Arm's Linux all of it shared.
PcFacts passingFacts()
{
    PcFacts facts;
    facts.architecture = kThisPc;
    facts.nvidiaSmiFound = true;
    facts.gpus = PcCheck::parseNvidiaSmi(kN1xOutput);
    facts.cudaSupported = PcCheck::kCuda;
    facts.memory.installedBytes = 128 * kGiB;
    facts.memory.gpuBytes = 64 * kGiB - 3 * 1024 * 1024;
    facts.memory.ramBytes = 62.5 * kGiB;
#ifndef _WIN32
    if (!Machine::kX64) {
        facts.memory.gpuBytes = 0;
        facts.memory.ramBytes = 119.7 * kGiB;
        facts.memory.unified = true;
    }
    facts.libcudaFound = 1;
#endif
    facts.freeDiskBytes = 300 * kGiB;
    facts.diskName = "C:\\";
    return facts;
}

// A model that takes this much of the GPU's memory and of the system's,
// and 40 GB of the disk.
ModelCard card(double gpuGib, double ramGib, const std::vector<std::string>& gpus = { "nvidia:12.1" })
{
    ModelCard card;
    card.memory = { gpuGib, ramGib };
    card.gpus = gpus;
    ModelPart part;
    part.required = true;
    ModelFile file;
    file.size = static_cast<int64_t>(40 * kGiB);
    part.files = { file };
    card.parts = { part };
    return card;
}

// AMD's GPUs, as the system tells of them.
const GpuRow kStrix { Gpus::kAmd, "gfx1151", "AMD Radeon 8060S", "", 65536 };
const GpuRow kSmall { Gpus::kAmd, "gfx1103", "AMD Radeon 780M", "", 512 };
const GpuRow kUnknown { Gpus::kAmd, "", "AMD Radeon Next", "", 0 };
// NVIDIA's whose driver does not answer.
const GpuRow kSilent { Gpus::kNvidia, "", "NVIDIA GeForce RTX 4070", "", 0 };

// A PC with these GPUs, whose nvidia-smi is missing.
PcFacts factsWithoutSmi(const std::vector<GpuRow>& gpus)
{
    PcFacts facts = passingFacts();
    facts.nvidiaSmiFound = false;
    facts.cudaSupported.clear();
#ifndef _WIN32
    facts.libcudaFound = 0;
#endif
    facts.gpus = gpus;
    return facts;
}

const PcCheckItem* find(const std::vector<PcCheckItem>& items, const std::string& id)
{
    for (const PcCheckItem& item : items)
        if (item.id == id)
            return &item;
    return nullptr;
}

// Only `id` is not Ok, and it says what to do.
void checkOnly(const char* row, const PcFacts& facts, const std::vector<ModelCard>& cards, const std::string& id,
               Status status, const std::string& says)
{
    NIBBLER_DATA_ROW(row);
    const std::vector<PcCheckItem> items = PcCheck::evaluate(facts, cards);
    NIBBLER_COMPARE(PcCheck::allPassed(items), status != Status::Failed);
    NIBBLER_VERIFY(find(items, id) != nullptr);
    for (const PcCheckItem& item : items) {
        NIBBLER_DATA_ROW(std::string(row) + ": " + item.id);
        NIBBLER_COMPARE(static_cast<int>(item.status), static_cast<int>(item.id == id ? status : Status::Ok));
        if (item.id == id)
            NIBBLER_VERIFY((item.value + " " + item.fix).find(says) != std::string::npos);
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
    NIBBLER_COMPARE(rows[0].text(), std::string("nvidia:12.1"));
    NIBBLER_COMPARE(rows[0].words(), std::string("NVIDIA, compute capability 12.1"));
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
    NIBBLER_COMPARE(rows[0].text(), std::string("nvidia:8.9"));
    NIBBLER_COMPARE(rows[0].memoryMiB, 24564.0);
    NIBBLER_COMPARE(rows[1].text(), std::string("nvidia:12.1"));
    NIBBLER_COMPARE(rows[1].memoryMiB, 0.0);

    NIBBLER_VERIFY(PcCheck::parseNvidiaSmi("").empty());
    NIBBLER_VERIFY(PcCheck::parseNvidiaSmi("No devices were found\r\n").empty());
}

// ---------------------------------------------------------------------
// AMD's GPUs
// ---------------------------------------------------------------------

// An entry of Windows' display class; another maker's is left out.
NIBBLER_TEST_CASE(readsDisplayDrivers)
{
    const auto big = Gpus::ofDisplayDriver({ "PCI\\VEN_1002&DEV_744C&REV_C8", "AMD Radeon RX 7900 XTX", 24ull << 30 });
    NIBBLER_VERIFY(big.has_value());
    NIBBLER_COMPARE(big->text(), std::string("amd:gfx1100"));
    NIBBLER_COMPARE(big->words(), std::string("AMD, gfx1100"));
    NIBBLER_COMPARE(big->name, std::string("AMD Radeon RX 7900 XTX"));
    NIBBLER_COMPARE(big->memoryMiB, 24576.0);
    const auto architecture = [](const char* id) {
        const auto row = Gpus::ofDisplayDriver({ id, "A GPU", 0 });
        return row ? row->text() : std::string("none");
    };
    NIBBLER_COMPARE(architecture("pci\\ven_1002&dev_1586"), std::string("amd:gfx1151"));
    NIBBLER_COMPARE(architecture("PCI\\VEN_1002&DEV_73bf&SUBSYS_0E3A1002"), std::string("amd:gfx1030"));
    NIBBLER_COMPARE(architecture("PCI\\VEN_1002&DEV_7551"), std::string("amd:gfx1201"));
    for (const char* id : { "PCI\\VEN_1002&DEV_FFFF", "PCI\\VEN_1002&DEV_7", "PCI\\VEN_1002" })
        NIBBLER_COMPARE(architecture(id), std::string("amd:"));
    NIBBLER_COMPARE(architecture("PCI\\VEN_10DE&DEV_744C"), std::string("nvidia:"));
    for (const char* id : { "PCI\\VEN_8086&DEV_1002", "ROOT\\BasicDisplay", "" })
        NIBBLER_COMPARE(architecture(id), std::string("none"));
    // One of unknown architecture is shown by its name.
    NIBBLER_COMPARE(Gpus::ofDisplayDriver({ "PCI\\VEN_1002&DEV_FFFF", "AMD Radeon Next", 0 })->words(),
                    std::string("AMD Radeon Next"));
}

// All entries: a device listed twice is one, and NVIDIA's come first, where
// they are asked for.
NIBBLER_TEST_CASE(readsTheDisplayClass)
{
    const std::vector<Gpus::DisplayDriver> drivers = { { "PCI\\VEN_1002&DEV_1586&REV_C1", "AMD Radeon 8060S", 0 },
                                                       { "PCI\\VEN_10DE&DEV_2786", "NVIDIA GeForce RTX 4070", 0 },
                                                       { "pci\\ven_1002&dev_1586", "AMD Radeon 8060S", 0 },
                                                       { "PCI\\VEN_10DE&DEV_2786&SUBSYS_1", "", 0 },
                                                       { "PCI\\VEN_8086&DEV_7D55", "Intel Arc", 0 } };
    const auto texts = [&drivers](bool nvidiaToo) {
        PcFacts facts;
        facts.gpus = Gpus::ofDisplayDrivers(drivers, nvidiaToo);
        return facts.gpuTexts();
    };
    NIBBLER_VERIFY((texts(false) == std::vector<std::string> { "amd:gfx1151" }));
    NIBBLER_VERIFY((texts(true) == std::vector<std::string> { "nvidia:", "amd:gfx1151" }));
    NIBBLER_COMPARE(Gpus::ofDisplayDriver({ "PCI\\VEN_10DE", "", 0 })->words(), std::string("NVIDIA GPU"));
}

// A node of Linux's kfd.
NIBBLER_TEST_CASE(readsKfdNodes)
{
    const auto node = [](const char* version, const char* vendor = "4098") {
        return std::string("cpu_cores_count 0\nsimd_count 80\nvendor_id ") + vendor + "\ngfx_target_version " + version
             + "\ndevice_id 5510\n";
    };
    const auto row = Gpus::ofKfdNode(node("110501"), { "heap_type 1\nsize_in_bytes 1073741824\nflags 0\n",
                                                       "heap_type 2\nsize_in_bytes 536870912\n",
                                                       "heap_type 4\nsize_in_bytes 65536\n", "" });
    NIBBLER_VERIFY(row.has_value());
    NIBBLER_COMPARE(row->text(), std::string("amd:gfx1151"));
    NIBBLER_COMPARE(row->name, std::string("AMD Radeon gfx1151"));
    NIBBLER_COMPARE(row->memoryMiB, 1536.0);
    NIBBLER_COMPARE(Gpus::ofKfdNode(node("90010"), {})->text(), std::string("amd:gfx90a"));
    const auto bare = Gpus::ofKfdNode(node("100300"), {});
    NIBBLER_COMPARE(bare->text(), std::string("amd:gfx1030"));
    NIBBLER_COMPARE(bare->memoryMiB, 0.0);
    // A processor, another maker's, and what is no node.
    NIBBLER_VERIFY(!Gpus::ofKfdNode(node("0"), {}));
    NIBBLER_VERIFY(!Gpus::ofKfdNode(node("110501", "4318"), {}));
    NIBBLER_VERIFY(!Gpus::ofKfdNode("", {}) && !Gpus::ofKfdNode("gfx_target_version x\nvendor_id", {}));
}

#ifndef _WIN32
NIBBLER_TEST_CASE(readsTheKfdFolder)
{
    TempDir dir("nibbler-kfd");
    const std::string root = Paths::fromFsPath(std::filesystem::path(dir.path()));
    const auto write = [&root](const std::string& file, const std::string& text) {
        Paths::makePath(Paths::parentDir(root + "/" + file));
        NIBBLER_VERIFY(Paths::writeFileAtomically(root + "/" + file, text));
    };
    write("0/properties", "cpu_cores_count 16\ngfx_target_version 0\nvendor_id 4098\n");
    write("10/properties", "gfx_target_version 110501\nvendor_id 4098\n");
    write("2/properties", "gfx_target_version 110000\nvendor_id 4098\n");
    write("2/mem_banks/0/properties", "heap_type 1\nsize_in_bytes 25769803776\n");
    // Neither stops the others: a node without its file, and what is none.
    Paths::makePath(root + "/3/mem_banks");
    write("other/properties", "gfx_target_version 110000\nvendor_id 4098\n");
    const std::vector<GpuRow> rows = Gpus::readAmd(root);
    NIBBLER_COMPARE(rows.size(), size_t(2));
    NIBBLER_COMPARE(rows[0].text(), std::string("amd:gfx1100"));
    NIBBLER_COMPARE(rows[0].memoryMiB, 24576.0);
    NIBBLER_COMPARE(rows[1].text(), std::string("amd:gfx1151"));
    NIBBLER_VERIFY(Gpus::readAmd(root + "/nowhere").empty());
}

// NVIDIA's on the PCI bus: the display controller, and not its sound.
NIBBLER_TEST_CASE(readsThePciBus)
{
    TempDir dir("nibbler-pci");
    const std::string root = Paths::fromFsPath(std::filesystem::path(dir.path()));
    const auto add = [&root](const std::string& at, const char* vendor, const char* type, const char* device) {
        Paths::makePath(root + "/" + at);
        for (const auto& [file, text] : { std::pair("vendor", vendor), std::pair("class", type), std::pair("device", device) })
            NIBBLER_VERIFY(Paths::writeFileAtomically(root + "/" + at + "/" + file, std::string(text) + "\n"));
    };
    add("0000:01:00.1", "0x10de", "0x040300", "0x22bc");
    add("0000:02:00.0", "0x1002", "0x030000", "0x1586");
    Paths::makePath(root + "/0000:03:00.0");
    NIBBLER_VERIFY(Gpus::readNvidia(root).empty());
    add("0000:01:00.0", "0x10de", "0x030000", "0x2786");
    add("0000:04:00.0", "0x10de", "0x030200", "0x2786");
    const std::vector<GpuRow> rows = Gpus::readNvidia(root);
    NIBBLER_COMPARE(rows.size(), size_t(1));
    NIBBLER_COMPARE(rows[0].text(), std::string("nvidia:"));
    NIBBLER_COMPARE(rows[0].words(), std::string("NVIDIA GPU"));
    NIBBLER_VERIFY(Gpus::readNvidia(root + "/nowhere").empty());
}
#endif

NIBBLER_TEST_CASE(putsGpusInWords)
{
    const std::vector<std::string> gpus = { "nvidia:12.1", "amd:gfx1151", "nvidia:12.1" };
    NIBBLER_COMPARE(Gpus::wordsOf(gpus), std::string("NVIDIA, compute capability 12.1 or AMD, gfx1151"));
    NIBBLER_COMPARE(Gpus::wordsOf(std::vector<std::string>()), std::string());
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
// evaluate() and objection()
// ---------------------------------------------------------------------

// Every check passes and none needs fixing, with models that fit and
// before any is known.
NIBBLER_TEST_CASE(aGoodPcPasses)
{
    for (const std::vector<ModelCard>& cards : { std::vector<ModelCard>(), std::vector<ModelCard> { card(52, 30) } }) {
        const std::vector<PcCheckItem> items = PcCheck::evaluate(passingFacts(), cards);
        for (const PcCheckItem& item : items) {
            NIBBLER_DATA_ROW(item.id);
            NIBBLER_COMPARE(static_cast<int>(item.status), static_cast<int>(Status::Ok));
            NIBBLER_COMPARE(item.fix, std::string());
            NIBBLER_VERIFY(!item.name.empty() && !item.value.empty());
        }
        NIBBLER_VERIFY(PcCheck::allPassed(items));
        for (const char* id : { "system", "gpu", "driver", "memory", "disk" })
            NIBBLER_VERIFY(find(items, id) != nullptr);
        NIBBLER_COMPARE(find(items, "gpuMemory") != nullptr, !passingFacts().memory.unified);
    }
}

NIBBLER_TEST_CASE(eachCheckSpeaksForItself)
{
    const std::vector<ModelCard> cards = { card(52, 30), card(20, 10) };
    PcFacts facts = passingFacts();
    facts.architecture = "sparc";
    checkOnly("another processor", facts, cards, "system", Status::Failed, "This Nibbler is for PCs with");

    facts = passingFacts();
    facts.gpus = PcCheck::parseNvidiaSmi("A GPU, 7.5, 621.47, 65536\n");
    checkOnly("another GPU", facts, cards, "gpu", Status::Failed, "compute capability 7.5");

    facts = passingFacts();
    facts.cudaSupported = "12.8";
    checkOnly("an old driver", facts, cards, "driver", Status::Failed, std::string("needs CUDA ") + PcCheck::kCuda);
    facts.cudaSupported.clear();
    checkOnly("a driver that does not say", facts, cards, "driver", Status::Unknown, "621.47");

    facts = passingFacts();
    facts.freeDiskBytes = 20 * kGiB;
    checkOnly("a full disk", facts, cards, "disk", Status::Warning, "40.0 GB");

    facts = passingFacts();
    facts.memory.ramBytes = 8 * kGiB;
    checkOnly("little memory", facts, cards, "memory", Status::Warning, facts.memory.unified ? "30 GB" : "10 GB");
    if (!passingFacts().memory.unified) {
        facts = passingFacts();
        facts.memory.gpuBytes = 16 * kGiB;
        checkOnly("little of it the GPU's", facts, cards, "gpuMemory", Status::Warning, "20 GB");
        // What is reported a few megabytes short of what was set is enough.
        facts.memory.gpuBytes = 20 * kGiB - 200.0 * 1024 * 1024;
        NIBBLER_COMPARE(static_cast<int>(find(PcCheck::evaluate(facts, cards), "gpuMemory")->status),
                        static_cast<int>(Status::Ok));
    }
#ifndef _WIN32
    facts = passingFacts();
    facts.libcudaFound = 0;
    checkOnly("no libcuda", facts, cards, "cudaLibrary", Status::Failed, "libcuda.so.1");
#endif
}

// Without a GPU there is none to check further: of either maker before a
// model is known, and NVIDIA's where a model is for one.
NIBBLER_TEST_CASE(withoutAGpu)
{
    PcFacts facts = passingFacts();
    facts.gpus.clear();
    NIBBLER_VERIFY(find(PcCheck::evaluate(facts, { card(20, 10) }), "gpu")->value.find("lists no GPU") != std::string::npos);
    facts.nvidiaSmiFound = false;
    NIBBLER_VERIFY(find(PcCheck::evaluate(facts, { card(20, 10) }), "gpu")->value.find("was not found") != std::string::npos);
    const std::vector<PcCheckItem> items = PcCheck::evaluate(facts);
    NIBBLER_COMPARE(static_cast<int>(find(items, "gpu")->status), static_cast<int>(Status::Failed));
    NIBBLER_COMPARE(find(items, "gpu")->name, std::string("GPU"));
    NIBBLER_COMPARE(find(items, "gpu")->value, std::string("none from NVIDIA or AMD was found"));
    NIBBLER_VERIFY(!find(items, "driver"));
}

#ifndef _WIN32
// Vulkan, for a model that runs on AMD's GPU and only for it: a warning in
// the check, and said on the model's card.
NIBBLER_TEST_CASE(anAmdGpuNeedsVulkan)
{
    const ModelCard onAmd = card(20, 10, { "amd:gfx1151" });
    PcFacts facts = factsWithoutSmi({ kStrix });
    facts.memory.unified = false;
    facts.memory.gpuBytes = 0;
    for (const int found : { -1, 1 }) {
        facts.vulkanFound = found;
        NIBBLER_VERIFY(!find(PcCheck::evaluate(facts, { onAmd }), "vulkan"));
        NIBBLER_COMPARE(PcCheck::objection(onAmd, facts), std::string());
    }
    facts.vulkanFound = 0;
    checkOnly("no model known", facts, {}, "vulkan", Status::Warning, "libvulkan1 mesa-vulkan-drivers");
    checkOnly("one for it", facts, { onAmd }, "vulkan", Status::Warning, "libvulkan1 mesa-vulkan-drivers");
    NIBBLER_VERIFY(PcCheck::objection(onAmd, facts).find("mesa-vulkan-drivers.") != std::string::npos);
    NIBBLER_VERIFY(!find(PcCheck::evaluate(facts, { card(20, 10) }), "vulkan"));
    PcFacts both = passingFacts();
    both.gpus.push_back(kStrix);
    both.vulkanFound = 0;
    NIBBLER_VERIFY(!find(PcCheck::evaluate(both, { card(20, 10) }), "vulkan"));
    NIBBLER_COMPARE(PcCheck::objection(card(20, 10), both), std::string());
}

NIBBLER_TEST_CASE(readsVulkansDrivers)
{
    TempDir dir("nibbler-vulkan");
    const std::string root = Paths::fromFsPath(std::filesystem::path(dir.path()));
    Paths::makePath(root + "/icd.d");
    NIBBLER_VERIFY(!PcCheck::hasAmdVulkanDriver({}));
    for (const char* other : { "nvidia_icd.json", "lvp_icd.x86_64.json", "radeon_icd.txt" })
        NIBBLER_VERIFY(Paths::writeFileAtomically(root + "/icd.d/" + other, "{}"));
    NIBBLER_VERIFY(!PcCheck::hasAmdVulkanDriver({ root + "/nowhere", root + "/icd.d" }));
    NIBBLER_VERIFY(Paths::writeFileAtomically(root + "/icd.d/radeon_icd.x86_64.json", "{}"));
    NIBBLER_VERIFY(PcCheck::hasAmdVulkanDriver({ root + "/nowhere", root + "/icd.d" }));
}
#endif

// Models that need no GPU ask for none; beside them, NVIDIA's do not stop
// the setup.
NIBBLER_TEST_CASE(aModelWithoutAGpuNeedsNone)
{
    PcFacts facts = factsWithoutSmi({});
    std::vector<PcCheckItem> items = PcCheck::evaluate(facts, { card(0, 10, {}) });
    for (const char* id : { "gpu", "driver", "cudaLibrary" })
        NIBBLER_VERIFY(!find(items, id));
    NIBBLER_VERIFY(PcCheck::allPassed(items));
    items = PcCheck::evaluate(facts, { card(0, 10, {}), card(20, 10) });
    NIBBLER_COMPARE(static_cast<int>(find(items, "gpu")->status), static_cast<int>(Status::Warning));
    NIBBLER_VERIFY(PcCheck::allPassed(items));
    items = PcCheck::evaluate(facts, { card(20, 10, { "amd:gfx1151" }) });
    NIBBLER_COMPARE(find(items, "gpu")->fix, std::string("The server's models need a GPU of this kind: AMD, gfx1151."));
    NIBBLER_VERIFY(!PcCheck::allPassed(items));
}

// A PC whose only GPU is AMD's: it was found, no NVIDIA driver is asked
// for, and what runs on it follows from the cards.
NIBBLER_TEST_CASE(aPcWithAnAmdGpuAlone)
{
    const PcFacts facts = factsWithoutSmi({ kStrix });
    std::vector<PcCheckItem> items = PcCheck::evaluate(facts);
    NIBBLER_COMPARE(find(items, "gpu")->name, std::string("AMD GPU"));
    NIBBLER_COMPARE(find(items, "gpu")->value, std::string("AMD Radeon 8060S was found"));
    NIBBLER_VERIFY(PcCheck::allPassed(items));

    items = PcCheck::evaluate(facts, { card(20, 10) });
    NIBBLER_COMPARE(static_cast<int>(find(items, "gpu")->status), static_cast<int>(Status::Failed));
    NIBBLER_COMPARE(find(items, "gpu")->fix,
                    std::string("The server's models need a GPU of this kind: NVIDIA, compute capability 12.1. This PC has: AMD, gfx1151."));
    NIBBLER_COMPARE(PcCheck::objection(card(20, 10), facts), std::string("Needs a GPU of this kind: NVIDIA, compute capability 12.1."));

    items = PcCheck::evaluate(facts, { card(20, 10), card(30, 10, { "amd:gfx1151" }) });
    NIBBLER_COMPARE(static_cast<int>(find(items, "gpu")->status), static_cast<int>(Status::Ok));
    NIBBLER_COMPARE(PcCheck::objection(card(30, 10, { "nvidia:12.1", "amd:gfx1151" }), facts), std::string());

    for (const std::vector<ModelCard>& cards : { std::vector<ModelCard>(), std::vector<ModelCard> { card(20, 10) },
                                                 std::vector<ModelCard> { card(20, 10, { "amd:gfx1100" }) } }) {
        items = PcCheck::evaluate(facts, cards);
        NIBBLER_VERIFY(!find(items, "driver") && !find(items, "cudaLibrary"));
        for (const PcCheckItem& item : items)
            NIBBLER_VERIFY(item.fix.find("driver") == std::string::npos && item.fix.find("NVIDIA app") == std::string::npos);
    }
}

// One that is not in the table counts as AMD's all the same. Whether a
// model for AMD's runs on it is not known, and stops no one.
NIBBLER_TEST_CASE(anAmdGpuOfUnknownArchitecture)
{
    const PcFacts facts = factsWithoutSmi({ kUnknown });
    NIBBLER_VERIFY(PcCheck::allPassed(PcCheck::evaluate(facts)));
    const std::vector<PcCheckItem> items = PcCheck::evaluate(facts, { card(20, 10, { "nvidia:12.1", "amd:gfx1151" }) });
    NIBBLER_COMPARE(static_cast<int>(find(items, "gpu")->status), static_cast<int>(Status::Warning));
    NIBBLER_VERIFY(PcCheck::allPassed(items) && !find(items, "driver"));
    NIBBLER_COMPARE(find(items, "gpu")->fix,
                    std::string("It is not known whether the server's models run on AMD Radeon Next."));
    NIBBLER_COMPARE(PcCheck::objection(card(20, 10), facts), std::string("Needs a GPU of this kind: NVIDIA, compute capability 12.1."));
    NIBBLER_COMPARE(PcCheck::objection(card(20, 10, { "amd:gfx1151" }), facts),
                    std::string("It is not known whether this model runs on AMD Radeon Next."));
    NIBBLER_COMPARE(PcCheck::objection(card(1, 1, {}), facts), std::string());
    NIBBLER_COMPARE(static_cast<int>(find(PcCheck::evaluate(facts, { card(20, 10) }), "gpu")->status),
                    static_cast<int>(Status::Failed));
}

// NVIDIA's whose driver does not answer, alone and beside AMD's: the driver
// is what to see to, before any model is known and after.
NIBBLER_TEST_CASE(anNvidiaGpuWithoutItsDriver)
{
    const std::string sentence = "The NVIDIA driver does not answer. Install or update it.";
    for (const std::vector<GpuRow>& gpus : { std::vector<GpuRow> { kSilent }, { kSilent, kSmall }, { kSilent, kUnknown } }) {
        NIBBLER_DATA_ROW(std::to_string(gpus.size()) + " " + gpus.back().name);
        PcFacts facts = factsWithoutSmi(gpus);
        // The system tells of the GPU that has a driver.
        facts.memory.unified = false;
        facts.memory.gpuBytes = gpus.size() > 1 ? 0.5 * kGiB : 0;
        std::vector<PcCheckItem> items = PcCheck::evaluate(facts);
        NIBBLER_COMPARE(find(items, "gpu")->name, std::string("NVIDIA GPU"));
        NIBBLER_COMPARE(find(items, "gpu")->value, std::string("NVIDIA GeForce RTX 4070 was found"));
        for (const std::vector<ModelCard>& cards : { std::vector<ModelCard>(), std::vector<ModelCard> { card(20, 10) } }) {
            items = PcCheck::evaluate(facts, cards);
            NIBBLER_COMPARE(static_cast<int>(find(items, "driver")->status), static_cast<int>(Status::Failed));
            NIBBLER_COMPARE(find(items, "driver")->value, std::string("does not answer"));
            NIBBLER_VERIFY(find(items, "driver")->fix.find("NVIDIA driver") != std::string::npos);
            NIBBLER_VERIFY(find(items, "gpu")->status != Status::Failed && !find(items, "gpuMemory"));
        }
        NIBBLER_COMPARE(PcCheck::objection(card(20, 10), facts), sentence);
        NIBBLER_COMPARE(PcCheck::memoryFor(card(20, 10), facts).gpuBytes, 0.0);
    }
    // A model that runs on the other GPU goes on; NVIDIA's stay told.
    const PcFacts facts = factsWithoutSmi({ kSilent, kStrix });
    const ModelCard onAmd = card(20, 10, { "amd:gfx1151" });
    const std::vector<PcCheckItem> items = PcCheck::evaluate(facts, { card(20, 10), onAmd });
    NIBBLER_COMPARE(find(items, "gpu")->name, std::string("AMD GPU"));
    NIBBLER_COMPARE(static_cast<int>(find(items, "driver")->status), static_cast<int>(Status::Warning));
    NIBBLER_VERIFY(PcCheck::allPassed(items));
    NIBBLER_VERIFY(!find(PcCheck::evaluate(facts, { onAmd }), "driver"));
    NIBBLER_COMPARE(PcCheck::objection(onAmd, facts), std::string());
}

// With both, each model goes by the GPU it runs on.
NIBBLER_TEST_CASE(aPcWithGpusOfTwoMakers)
{
    PcFacts facts = passingFacts();
    facts.gpus.push_back(kSmall);
    facts.cudaSupported = "12.8";
    const ModelCard onNvidia = card(20, 10);
    const ModelCard onAmd = card(20, 10, { "amd:gfx1103" });
    // An old driver stops NVIDIA's models, and only those.
    checkOnly("NVIDIA's alone", facts, { onNvidia }, "driver", Status::Failed, "needs CUDA");
    checkOnly("one of each", facts, { onAmd, onNvidia }, "driver", Status::Warning, "needs CUDA");
    std::vector<PcCheckItem> items = PcCheck::evaluate(facts, { onAmd, onNvidia });
    NIBBLER_COMPARE(find(items, "gpu")->name, std::string("NVIDIA GPU"));
    items = PcCheck::evaluate(facts, { onAmd });
    NIBBLER_COMPARE(find(items, "gpu")->name, std::string("AMD GPU"));
    NIBBLER_VERIFY(!find(items, "driver"));

    items = PcCheck::evaluate(facts, { card(20, 10, { "nvidia:7.5" }) });
    NIBBLER_COMPARE(find(items, "gpu")->fix,
                    std::string("The server's models need a GPU of this kind: NVIDIA, compute capability 7.5. "
                                "This PC has: NVIDIA, compute capability 12.1 and AMD, gfx1103."));

    // The memory is that of the model's GPU.
    facts.memory.unified = false;
    facts.memory.gpuBytes = 64 * kGiB;
    facts.memory.ramBytes = 62 * kGiB;
    NIBBLER_COMPARE(PcCheck::objection(onNvidia, facts), std::string());
    NIBBLER_COMPARE(PcCheck::objection(onAmd, facts), std::string("Needs about 20 GB of GPU memory; this PC has 0.5 GB."));
    NIBBLER_COMPARE(PcCheck::memoryFor(onNvidia, facts).gpuBytes, 64 * kGiB);
    NIBBLER_COMPARE(PcCheck::memoryFor(onAmd, facts).gpuBytes, 0.5 * kGiB);
    items = PcCheck::evaluate(facts, { onAmd });
    NIBBLER_COMPARE(static_cast<int>(find(items, "gpuMemory")->status), static_cast<int>(Status::Warning));
    NIBBLER_COMPARE(find(items, "gpuMemory")->fix, std::string("The smallest model takes about 20 GB."));
    ModelCard both = card(20, 10, { "amd:gfx1103", "nvidia:12.1" });
    both.memoryOn["amd:gfx1103"] = { 90, 90 };
    NIBBLER_COMPARE(PcCheck::objection(both, facts), std::string());
}

// What could not be read does not stop anyone.
NIBBLER_TEST_CASE(unknownDoesNotBlock)
{
    PcFacts facts = passingFacts();
    facts.architecture.clear();
    facts.memory = {};
    facts.freeDiskBytes = -1;
    const std::vector<PcCheckItem> items = PcCheck::evaluate(facts, { card(52, 30) });
    for (const char* id : { "system", "memory", "disk" })
        NIBBLER_COMPARE(static_cast<int>(find(items, id)->status), static_cast<int>(Status::Unknown));
    NIBBLER_VERIFY(PcCheck::allPassed(items));
}

NIBBLER_TEST_CASE(aModelThisPcIsNotFor)
{
    const PcFacts facts = passingFacts();
    NIBBLER_COMPARE(PcCheck::objection(card(52, 30), facts), std::string());
    NIBBLER_VERIFY(!PcCheck::objection(card(52, 30, { "nvidia:8.9" }), facts).empty());
    NIBBLER_VERIFY(PcCheck::objection(card(90, 40), facts).find(facts.memory.unified ? "130 GB" : "90 GB of GPU memory")
                   != std::string::npos);
    ModelCard elsewhere = card(1, 1);
    elsewhere.platforms = { "plan9-mips" };
    NIBBLER_VERIFY(!PcCheck::objection(elsewhere, facts).empty());
    // Of a PC nothing is known of, nothing is said.
    NIBBLER_COMPARE(PcCheck::objection(card(90, 40), PcFacts()), std::string());
}

// ---------------------------------------------------------------------
// gather() and runAsync(), on this PC
// ---------------------------------------------------------------------

NIBBLER_TEST_CASE(gathersThisPc)
{
    TempDir dir("nibbler-pccheck");
    // A folder that is not there yet: its volume is read all the same.
    const ServerLayout target(Paths::fromFsPath(std::filesystem::path(dir.path())) + "/not/yet/there");
    const PcFacts facts = PcCheck::gather(target);
    NIBBLER_COMPARE(facts.architecture, std::string(kThisPc));
    NIBBLER_VERIFY(facts.memory.installedBytes > 0);
    NIBBLER_VERIFY(facts.memory.ramFreeBytes > 0 && facts.memory.ramFreeBytes <= facts.memory.ramBytes);
    NIBBLER_VERIFY(facts.freeDiskBytes >= 0);
    NIBBLER_VERIFY(!facts.diskName.empty());
    for (const PcCheckItem& item : PcCheck::evaluate(facts))
        std::cout << "   " << item.name << ": " << item.value << (item.fix.empty() ? "" : " -- " + item.fix) << '\n';
}

// The check on a worker, the facts on the main thread; a context gone
// before they arrive hears nothing.
NIBBLER_TEST_CASE(runsAsync)
{
    TempDir dir("nibbler-pccheck");
    const ServerLayout target(Paths::fromFsPath(std::filesystem::path(dir.path())));
    bool heardByTheGone = false;
    {
        auto context = std::make_unique<Object>();
        PcCheck::runAsync(context.get(), target, [&](PcFacts) { heardByTheGone = true; });
    }
    Object context;
    PcFacts received;
    bool called = false;
    bool onMainThread = false;
    PcCheck::runAsync(&context, target, [&](PcFacts facts) {
        called = true;
        onMainThread = MainThread::isMainThread();
        received = std::move(facts);
    });
    // A second more covers the two finishing in the other order.
    auto until = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    for (bool seen = false; std::chrono::steady_clock::now() < until;) {
        MainThread::drain();
        if (called && !seen) {
            seen = true;
            until = std::chrono::steady_clock::now() + std::chrono::seconds(1);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    NIBBLER_VERIFY(called);
    NIBBLER_VERIFY(onMainThread);
    NIBBLER_COMPARE(received.architecture, std::string(kThisPc));
    NIBBLER_VERIFY(!heardByTheGone);
}
