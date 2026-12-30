#pragma once

// The memory this PC has, and what the server says its models need of it
// (`nibbler --settings <file> --plan`, which touches no GPU).

#include "ServerLayout.h"
#include "ServerSettings.h"

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace nibbler {

struct MemoryFacts {
    // The memory modules.
    double installedBytes = 0;
    // The GPU's: its share of the PC's memory, or a graphics card's own;
    // NVIDIA's, where there is one, else AMD's. 0 where the GPU and the
    // system share all of it (`unified`), and from read() on Linux, whose
    // GPUs tell theirs themselves (PcCheck::gather()).
    double gpuBytes = 0;
    // What the system has of it, and of that free now.
    double ramBytes = 0;
    double ramFreeBytes = 0;
    // How much of the system's memory the GPU can map.
    double mappableBytes = 0;
    bool unified = false;

    bool operator==(const MemoryFacts&) const = default;
};

// What one model needs, as its kernel says.
struct ModelPlan {
    std::string model;
    std::string kernel;
    // Why it could not be loaded, in the server's words; empty where it
    // can.
    std::string error;
    int64_t context = 0;
    int slots = 0;
    // GPU memory: whatever happens, and for conversations -- the least
    // that works and what it would take.
    double deviceFixed = 0;
    double poolMin = 0;
    double poolWant = 0;
    double poolPerToken = 0;
    // The system's memory the GPU maps.
    double pinned = 0;
    double loadSeconds = 0;
    // What the kernel has chosen for the options it decides about, by
    // their keys, as text; without those it does not tell.
    std::map<std::string, std::string> options;

    double device() const { return deviceFixed + poolWant; }
};

namespace ServerMemory {

// 2^30 bytes: the GB the application speaks of, as Windows does.
inline constexpr double kGiB = 1024.0 * 1024.0 * 1024.0;

// Reads the PC's memory. A moment's work, on any thread.
MemoryFacts read();
#ifndef _WIN32
// The same of /proc/meminfo's text. On Arm the GPU shares all of it.
MemoryFacts fromMeminfo(std::string_view meminfo);
#endif

// The models of a --plan output. Nothing, and why, where it is none.
std::optional<std::vector<ModelPlan>> parsePlan(std::string_view json, std::string* error = nullptr);

// Asks the installed server what `settings` would need, from a file of its
// own in the temporary folder. Blocking, for a worker thread.
std::optional<std::vector<ModelPlan>> plan(const ServerLayout& layout, const ServerSettings& settings,
                                           std::string* error = nullptr, std::function<bool()> cancelled = {});

} // namespace ServerMemory
} // namespace nibbler
