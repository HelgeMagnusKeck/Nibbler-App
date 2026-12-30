#pragma once

#include "Gpus.h"
#include "Kernels.h"
#include "ServerMemory.h"

#include <functional>
#include <string>
#include <vector>

namespace nibbler {

class Object;

// One check of this PC, as the setup lists it.
struct PcCheckItem {
    // Unknown: what the check needs could not be read. Warning: something
    // to know, and what to do about it. Neither blocks the setup.
    enum class Status { Ok, Failed, Unknown, Warning };
    // "system", "gpu" (but where no model needs one), "driver" (NVIDIA's,
    // where a model is for it), "cudaLibrary" and "vulkan" (Linux, only
    // where they are missing and a model is for the GPU they go with),
    // "memory", "gpuMemory" (where the GPU has its own), "disk".
    std::string id;
    std::string name;
    Status status = Status::Unknown;
    // What was found, in words.
    std::string value;
    // What to do about it; empty unless it failed or warns.
    std::string fix;
};

// What the checks are made from, read from the system by gather() or made
// up by a test.
struct PcFacts {
    // The machine's own processor, not the one this process may be
    // emulating: "ARM64", "x64", "x86", "ARM"; on Linux uname's machine
    // ("aarch64", "x86_64"). Empty when unknown.
    std::string architecture;
    bool nvidiaSmiFound = false;
    // NVIDIA's first, then AMD's; other makers' are left out. One from
    // NVIDIA without an architecture: its driver does not answer.
    std::vector<GpuRow> gpus;
    // The CUDA version the driver supports, from nvidia-smi's own banner
    // ("13.0"); empty where it does not say.
    std::string cudaSupported;
    MemoryFacts memory;
    // Free space for this user on the installation's volume, -1 where it
    // could not be read; the volume as the system names it ("C:\").
    double freeDiskBytes = -1;
    std::string diskName;
#ifndef _WIN32
    // libcuda.so.1, the driver's library the kernels for NVIDIA's GPUs
    // load, among the system's: 1 found, 0 not, -1 not known.
    int libcudaFound = -1;
    // The same of Vulkan, with a driver for AMD's GPUs, which those for
    // AMD's load.
    int vulkanFound = -1;
#endif

    // The GPUs as the models' cards name them.
    std::vector<std::string> gpuTexts() const;
};

// What a server of any model needs of this PC, and what the installed
// kernels' models do. What one model needs beyond that stands on its card.
namespace PcCheck {

// The CUDA version the kernels are built with, which the driver has to
// support.
#ifdef _WIN32
inline constexpr const char* kCuda = "13.5";
#else
inline constexpr const char* kCuda = "13.0";
#endif

// Reads the facts from the system. Blocking -- nvidia-smi takes a moment
// -- so for a worker thread. nvidia-smi is run without a window, its
// output read, and ended after 15 s.
PcFacts gather(const ServerLayout& target);

// The checks, from the facts and the models on offer; none before a server
// is installed.
std::vector<PcCheckItem> evaluate(const PcFacts& facts, const std::vector<ModelCard>& cards = {});

// Why this PC is not the one for the model, or may not be, in words: its
// GPU, or its memory; empty where nothing speaks against it.
std::string objection(const ModelCard& card, const PcFacts& facts);

// This PC's memory with that of the GPU the model runs on: a PC may have
// several.
MemoryFacts memoryFor(const ModelCard& card, const PcFacts& facts);

// nvidia-smi's answer to --query-gpu=name,compute_cap,driver_version,
// memory.total --format=csv,noheader,nounits. A row without a compute
// capability is no GPU and is left out (an NPU is listed with [N/A]
// there). The name is everything before the last three commas, so a name
// with a comma in it stays whole.
std::vector<GpuRow> parseNvidiaSmi(const std::string& csv);

// The CUDA version in nvidia-smi's banner, "CUDA Version: 13.0" (newer
// drivers write "CUDA UMD Version"); empty where it has none.
std::string parseCudaVersion(const std::string& banner);

// Whether `have` is `need` or newer, both of numbers and dots ("621.47",
// "14.44.35211"). False when `have` is not such a version.
bool versionAtLeast(const std::string& have, const std::string& need);

#ifndef _WIN32
// Whether one of the folders has a description of a Vulkan driver for
// AMD's GPUs, "radeon_icd.json" among other names.
bool hasAmdVulkanDriver(const std::vector<std::string>& folders);
#endif

// No check failed. Unknown and Warning pass.
bool allPassed(const std::vector<PcCheckItem>& items);

// gather() on a worker thread, the facts handed to `done` on the main
// thread -- unless `context` is gone by then, when nothing is. A process
// that quits while it runs waits for it, nvidia-smi ended at once.
void runAsync(Object* context, const ServerLayout& target, std::function<void(PcFacts)> done);

} // namespace PcCheck
} // namespace nibbler
