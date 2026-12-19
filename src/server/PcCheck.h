#pragma once

#include "ServerLayout.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace nibbler {

class Object;

// One check of this PC, as the first-start wizard lists it.
struct PcCheckItem {
    // Unknown: what the check needs could not be read. It does not block
    // the installation, as the server's installer lets a free space it
    // cannot read pass. Warning: it passes, but the model will not load
    // until what the fix says is done -- a setting, not the hardware, so
    // the installation goes on.
    enum class Status { Ok, Failed, Unknown, Warning };
    // "arm64", "gpu", "driver", "memory", "gpuShare", "windowsMemory",
    // "vcRuntime", "disk".
    std::string id;
    // "Windows on Arm", "NVIDIA GPU", ...
    std::string name;
    Status status = Status::Unknown;
    // What was found, in words.
    std::string value;
    // What to do about it, in words; empty unless it failed or warns.
    std::string fix;
};

// One row of nvidia-smi's list.
struct GpuRow {
    std::string name;
    std::string computeCap;   // "12.1"
    std::string driver;       // "621.47"
    double memoryMiB = 0;     // 0 where nvidia-smi says [N/A]
};

// What the checks are made from, read from the system by gather() or made
// up by a test.
struct PcFacts {
    // The machine's own processor, not the one this process may be
    // emulating: "ARM64", "x64", "x86", "ARM"; empty when unknown.
    std::string architecture;
    bool nvidiaSmiFound = false;
    std::vector<GpuRow> gpus;
    // The memory modules (GetPhysicallyInstalledSystemMemory), not what
    // Windows sees: Windows sees what the GPU's share leaves of them.
    double installedMemoryBytes = 0;
    // The memory set aside for the GPU: DXGI's dedicated video memory of
    // the NVIDIA adapter (PCI vendor 0x10de), else nvidia-smi's
    // memory.total. `gpuShareSource` says which ("DXGI", "nvidia-smi"),
    // empty when neither said.
    double gpuShareBytes = 0;
    std::string gpuShareSource;
    // What Windows has of the memory (GlobalMemoryStatusEx) and of it free
    // now, and how much of it the GPU can map (DXGI's shared system memory
    // of the NVIDIA adapter): the server keeps its tables in pinned memory
    // that has to fit both. 0 where unknown.
    double windowsMemoryBytes = 0;
    double windowsFreeBytes = 0;
    double sharedGpuMemoryBytes = 0;
    // Free space for this user on the installation's volume, -1 where it
    // could not be read; the volume as Windows names it ("C:\").
    double freeDiskBytes = -1;
    std::string diskName;
    // Bytes of the model files already in place, which need no space of
    // their own any more.
    int64_t modelBytesPresent = 0;
    // The Visual C++ runtime (ARM64) the server needs and the one
    // installed, as versions; empty when none is needed, and when none is
    // installed.
    std::string vcRuntimeNeeded;
    std::string vcRuntimeInstalled;
};

// The server installer's limits, which its options can change there.
struct PcCheckLimits {
    double minMemoryGB = 120;
    double minShareGB = 32;
    double minDiskGB = 50;
    std::string minDriver = "616.41";
    std::string computeCap = "12.1";
};

// The checks of this PC the server's own installer (install.ps1) makes
// before it installs anything, with its limits and in its order: Windows
// on Arm, the NVIDIA N1X GPU, its driver, the memory, the GPU's share of
// it, the Visual C++ runtime where the server needs one, and the free
// disk space; and after the share, the memory it leaves Windows for the
// server's pinned tables (ServerMemory::check()). GB here is 2^30 bytes,
// as PowerShell's 1GB is.
namespace PcCheck {

// Reads the facts from the system. Blocking -- nvidia-smi takes a moment
// -- so for a worker thread. nvidia-smi is run without a window, its
// output read, and ended after 15 s.
PcFacts gather(const ServerLayout& target, int64_t modelBytesPresent,
               const std::string& vcRuntimeNeeded = {});

// The checks, from the facts alone.
std::vector<PcCheckItem> evaluate(const PcFacts& facts, const PcCheckLimits& limits = {});

// nvidia-smi's answer to --query-gpu=name,compute_cap,driver_version,
// memory.total --format=csv,noheader,nounits. A row without a compute
// capability is no GPU and is left out: the N1X lists its NPU as well,
// with [N/A] there. The name is everything before the last three commas,
// so a name with a comma in it stays whole.
std::vector<GpuRow> parseNvidiaSmi(const std::string& csv);

// Whether `have` is `need` or newer, both of numbers and dots ("621.47",
// "14.44.35211"). False when `have` is not such a version.
bool versionAtLeast(const std::string& have, const std::string& need);

// No check failed. Unknown and Warning pass.
bool allPassed(const std::vector<PcCheckItem>& items);

// gather() and evaluate() on a worker thread, the items handed to `done`
// on the main thread -- unless `context` is gone by then, when nothing
// is. The Visual C++ runtime is checked when the installation's
// package.json asks for one. A process that quits while a check runs
// waits for it, nvidia-smi ended at once, rather than leave a thread
// posting into a main loop that is being torn down.
void runAsync(Object* context, const ServerLayout& target, int64_t modelBytesPresent,
              std::function<void(std::vector<PcCheckItem>)> done);

} // namespace PcCheck
} // namespace nibbler
