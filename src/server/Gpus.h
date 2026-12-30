#pragma once

// The GPUs of a PC, of any maker. One is named by one text, its maker and
// its architecture in lower case, as a kernel's model.json names those the
// kernel runs on: "nvidia:12.1" (the compute capability), "amd:gfx1151".
// NVIDIA's are read by PcCheck, from nvidia-smi; here, from the system, are
// AMD's, and NVIDIA's whose driver does not answer.

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace nibbler {

struct GpuRow {
    std::string maker;        // Gpus::kNvidia, Gpus::kAmd
    std::string architecture; // "12.1", "gfx1151"; empty where it is not known
    std::string name;
    std::string driver;       // "621.47"; NVIDIA's only
    double memoryMiB = 0;     // 0 where it is not told

    // "nvidia:12.1"; "amd:" where the architecture is not known, and with
    // it whether a model for that maker's GPUs runs there.
    std::string text() const { return maker + ":" + architecture; }
    // Gpus::wordsOf() its text; the name where the architecture is not
    // known.
    std::string words() const;
};

namespace Gpus {

inline constexpr const char* kNvidia = "nvidia";
inline constexpr const char* kAmd = "amd";

// Of a text: "nvidia".
std::string makerOf(std::string_view text);
// "NVIDIA", of a maker.
std::string makerName(const std::string& maker);
// For people: "NVIDIA, compute capability 12.1", of a text; "... or AMD,
// gfx1151" of several, each once.
std::string wordsOf(const std::string& text);
std::string wordsOf(const std::vector<std::string>& texts);

// The PC's GPUs from AMD, and before them those from NVIDIA where
// `nvidiaToo`: nvidia-smi named none. A moment's work, on any thread.
std::vector<GpuRow> read(bool nvidiaToo);
#ifndef _WIN32
// The two halves of it: from the kernel driver's list of nodes, and from
// the devices on the PCI bus.
std::vector<GpuRow> readAmd(const std::string& root = "/sys/class/kfd/kfd/topology/nodes");
std::vector<GpuRow> readNvidia(const std::string& root = "/sys/bus/pci/devices");
#endif

// An entry of Windows' display class.
struct DisplayDriver {
    // The device it was installed for: "PCI\VEN_1002&DEV_744C&REV_C8".
    std::string deviceId;
    std::string name;
    uint64_t memoryBytes = 0;
};
// Nothing where the device is neither AMD's nor NVIDIA's.
std::optional<GpuRow> ofDisplayDriver(const DisplayDriver& driver);
// Those of all entries, in read()'s order; a device listed twice is one.
std::vector<GpuRow> ofDisplayDrivers(const std::vector<DisplayDriver>& drivers, bool nvidiaToo);

// A node of Linux's kfd: its properties, and those of its memory banks, as
// lines of a name and a number. Nothing where it is a processor, or not
// AMD's.
std::optional<GpuRow> ofKfdNode(std::string_view properties, const std::vector<std::string>& banks);

} // namespace Gpus
} // namespace nibbler
