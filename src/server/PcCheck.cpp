#include "PcCheck.h"

#include "ConsoleProgram.h"
#include "core/Machine.h"
#include "core/MainThread.h"
#include "core/Object.h"
#include "core/logging/LogCategories.h"
#include "core/utils/Paths.h"
#include "core/utils/StringUtils.h"
#include "core/utils/WideString.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/utsname.h>
#include <unistd.h>
#endif

namespace nibbler {

std::vector<std::string> PcFacts::gpuTexts() const
{
    std::vector<std::string> texts;
    for (const GpuRow& gpu : gpus)
        texts.push_back(gpu.text());
    return texts;
}

namespace PcCheck {

namespace {

constexpr double kGiB = ServerMemory::kGiB;
constexpr double kMiB = 1024.0 * 1024.0;
constexpr int kNvidiaSmiTimeoutMs = 15000;
#ifdef _WIN32
constexpr const char* kDriverFix = "Install the current NVIDIA driver: NVIDIA app > Drivers, or "
                                   "https://www.nvidia.com/drivers";
#else
constexpr const char* kDriverFix = "Update the system and its NVIDIA driver, then restart. Under WSL the driver is the "
                                   "Windows one.";
constexpr const char* kVulkanFix = "Install Vulkan's driver, on Ubuntu: sudo apt install libvulkan1 mesa-vulkan-drivers";
#endif

// Set when the process ends with a check still running: nvidia-smi is
// then ended rather than waited for (CheckThreads).
std::atomic<bool> g_quitting { false };

std::string gb(double bytes)
{
    return format("%.1f GB", bytes / kGiB);
}

// "621.47" -> 621, 47. Nothing for anything but numbers between dots.
std::optional<std::vector<long long>> versionParts(const std::string& text)
{
    const std::string version = trimmed(text);
    if (version.empty())
        return std::nullopt;
    std::vector<long long> parts;
    for (const std::string& part : split(version, '.')) {
        if (part.empty() || part.size() > 12)
            return std::nullopt;
        for (const char c : part)
            if (!std::isdigit(static_cast<unsigned char>(c)))
                return std::nullopt;
        parts.push_back(std::atoll(part.c_str()));
    }
    return parts;
}

#ifdef _WIN32
std::string nativeArchitecture()
{
    // IsWow64Process2 tells the machine itself even to a process the
    // machine emulates, which GetNativeSystemInfo does not.
    USHORT processMachine = 0;
    USHORT nativeMachine = 0;
    if (IsWow64Process2(GetCurrentProcess(), &processMachine, &nativeMachine)) {
        switch (nativeMachine) {
        case IMAGE_FILE_MACHINE_ARM64: return "ARM64";
        case IMAGE_FILE_MACHINE_AMD64: return "x64";
        case IMAGE_FILE_MACHINE_I386: return "x86";
        case IMAGE_FILE_MACHINE_ARMNT: return "ARM";
        default: break;
        }
    }
    SYSTEM_INFO info = {};
    GetNativeSystemInfo(&info);
    switch (info.wProcessorArchitecture) {
    case PROCESSOR_ARCHITECTURE_ARM64: return "ARM64";
    case PROCESSOR_ARCHITECTURE_AMD64: return "x64";
    case PROCESSOR_ARCHITECTURE_INTEL: return "x86";
    case PROCESSOR_ARCHITECTURE_ARM: return "ARM";
    default: return {};
    }
}

// System32, where the driver puts it, then the folders on PATH -- and not
// the current folder, where SearchPathW's own order looks first.
std::string findNvidiaSmi()
{
    const std::string system = ConsoleProgram::systemProgram("nvidia-smi.exe");
    if (Paths::isFile(system))
        return system;
    const DWORD length = GetEnvironmentVariableW(L"PATH", nullptr, 0);
    if (length == 0)
        return {};
    std::wstring path(length, L'\0');
    path.resize(GetEnvironmentVariableW(L"PATH", path.data(), length));
    std::wstring found(32768, L'\0');
    const DWORD foundLength = SearchPathW(path.c_str(), L"nvidia-smi.exe", nullptr,
                                          static_cast<DWORD>(found.size()), found.data(), nullptr);
    if (foundLength == 0 || foundLength >= found.size())
        return {};
    found.resize(foundLength);
    return replaceAll(fromWide(found), "\\", "/");
}

void readDisk(const std::string& root, PcFacts* facts)
{
    // The installation's folder may not be there yet; its nearest parent
    // that is lies on the same volume.
    namespace fs = std::filesystem;
    fs::path folder = Paths::toFsPath(Paths::toNative(root));
    std::error_code error;
    while (!folder.empty() && !fs::is_directory(folder, error)) {
        const fs::path parent = folder.parent_path();
        if (parent == folder)
            break;
        folder = parent;
    }
    if (folder.empty())
        return;
    ULARGE_INTEGER available = {};
    if (GetDiskFreeSpaceExW(folder.c_str(), &available, nullptr, nullptr))
        facts->freeDiskBytes = static_cast<double>(available.QuadPart);
    wchar_t volume[MAX_PATH] = {};
    if (GetVolumePathNameW(folder.c_str(), volume, MAX_PATH))
        facts->diskName = fromWide(volume);
}
#else
std::string nativeArchitecture()
{
    utsname name = {};
    return uname(&name) == 0 ? std::string(name.machine) : std::string();
}

bool executable(const std::string& path)
{
    struct stat info = {};
    return stat(path.c_str(), &info) == 0 && S_ISREG(info.st_mode) && access(path.c_str(), X_OK) == 0;
}

// The system's folders, then those on PATH, then where WSL keeps the
// Windows driver's tools (not always on PATH).
std::string findProgram(const char* name, std::initializer_list<const char*> extra = {})
{
    const std::string system = ConsoleProgram::systemProgram(name);
    if (executable(system))
        return system;
    if (const char* path = std::getenv("PATH")) {
        for (const std::string& folder : split(path, ':')) {
            // An empty or relative entry would be the current folder.
            if (folder.empty() || folder.front() != '/')
                continue;
            const std::string candidate = folder + "/" + name;
            if (executable(candidate))
                return candidate;
        }
    }
    for (const char* folder : extra) {
        const std::string candidate = std::string(folder) + "/" + name;
        if (executable(candidate))
            return candidate;
    }
    return {};
}

std::string findNvidiaSmi()
{
    return findProgram("nvidia-smi", { "/usr/lib/wsl/lib" });
}

void readDisk(const std::string& root, PcFacts* facts)
{
    // The installation's folder may not be there yet; its nearest parent
    // that is lies on the same file system.
    std::string folder = root;
    struct stat info = {};
    while (!folder.empty() && (stat(folder.c_str(), &info) != 0 || !S_ISDIR(info.st_mode))) {
        const size_t slash = folder.find_last_of('/');
        if (slash == std::string::npos)
            return;
        folder = slash == 0 ? (folder == "/" ? std::string() : std::string("/")) : folder.substr(0, slash);
    }
    if (folder.empty())
        return;
    struct statvfs volume = {};
    if (statvfs(folder.c_str(), &volume) == 0)
        facts->freeDiskBytes = static_cast<double>(volume.f_bavail) * static_cast<double>(volume.f_frsize);
    // Named by its mount point: the topmost folder on the same device.
    const dev_t device = info.st_dev;
    std::string mount = folder;
    while (mount != "/") {
        const size_t slash = mount.find_last_of('/');
        const std::string parent = slash == 0 ? std::string("/") : mount.substr(0, slash);
        struct stat parentInfo = {};
        if (stat(parent.c_str(), &parentInfo) != 0 || parentInfo.st_dev != device)
            break;
        mount = parent;
    }
    facts->diskName = mount;
}

// A library among those ldconfig knows: 1, 0, or -1 without ldconfig.
int findLibrary(const char* name)
{
    const std::string ldconfig = findProgram("ldconfig");
    if (ldconfig.empty())
        return -1;
    ConsoleProgram::Options options;
    options.timeoutMs = kNvidiaSmiTimeoutMs;
    options.cancelled = [] { return g_quitting.load(); };
    const ConsoleProgram::Result result = ConsoleProgram::run(ldconfig, { "-p" }, options);
    if (!result.ok())
        return -1;
    return result.output.find(name) != std::string::npos ? 1 : 0;
}
#endif

PcCheckItem item(const char* id, const char* name, PcCheckItem::Status status, std::string value,
                 std::string fix = {})
{
    PcCheckItem check;
    check.id = id;
    check.name = name;
    check.status = status;
    check.value = std::move(value);
    if (status == PcCheckItem::Status::Failed || status == PcCheckItem::Status::Warning)
        check.fix = std::move(fix);
    return check;
}

// NVIDIA's GPU whose driver does not answer.
bool silent(const GpuRow& gpu)
{
    return gpu.maker == Gpus::kNvidia && gpu.architecture.empty();
}

// The memory of one of the PC's GPUs (null: none is known), in bytes; 0
// where it is not told. The system's own figure is that of the first with a
// driver (ServerMemory::read()).
double gpuBytesOf(const PcFacts& facts, const GpuRow* gpu)
{
    if (!gpu)
        return facts.memory.gpuBytes;
    const auto first = std::find_if_not(facts.gpus.begin(), facts.gpus.end(), &silent);
    if (first != facts.gpus.end() && gpu == &*first && (gpu->maker == Gpus::kNvidia || gpu->memoryMiB <= 0))
        return facts.memory.gpuBytes;
    return gpu->memoryMiB * kMiB;
}

const GpuRow* gpuNamed(const PcFacts& facts, const std::string& text)
{
    const auto it = std::find_if(facts.gpus.begin(), facts.gpus.end(), [&](const GpuRow& gpu) { return gpu.text() == text; });
    return it == facts.gpus.end() ? nullptr : &*it;
}

// The threads of runAsync(). Joined when the process ends, before the
// main thread's queue goes: a thread still running then would post into a
// queue that static destruction has torn down. This object is made by the
// first check, long after that queue, and so is destroyed before it.
class CheckThreads
{
public:
    CheckThreads() = default;
    CheckThreads(const CheckThreads&) = delete;
    CheckThreads& operator=(const CheckThreads&) = delete;

    ~CheckThreads()
    {
        g_quitting = true;
        std::vector<Entry> threads;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            threads.swap(m_threads);
        }
        for (Entry& entry : threads)
            if (entry.thread.joinable())
                entry.thread.join();
    }

    void start(std::function<void()> job)
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        // Those that have finished are joined here, so the list does not
        // grow with every check.
        for (auto it = m_threads.begin(); it != m_threads.end();) {
            if (it->finished->load()) {
                it->thread.join();
                it = m_threads.erase(it);
            } else {
                ++it;
            }
        }
        auto finished = std::make_shared<std::atomic<bool>>(false);
        std::thread thread([job = std::move(job), finished] {
            job();
            finished->store(true);
        });
        m_threads.push_back({ std::move(thread), std::move(finished) });
    }

private:
    struct Entry {
        std::thread thread;
        std::shared_ptr<std::atomic<bool>> finished;
    };
    std::mutex m_mutex;
    std::vector<Entry> m_threads;
};

CheckThreads& checkThreads()
{
    static CheckThreads threads;
    return threads;
}

} // namespace

PcFacts gather(const ServerLayout& target)
{
    PcFacts facts;
    facts.architecture = nativeArchitecture();
    const std::string smi = findNvidiaSmi();
    facts.nvidiaSmiFound = !smi.empty();
    if (facts.nvidiaSmiFound) {
        ConsoleProgram::Options options;
        options.timeoutMs = kNvidiaSmiTimeoutMs;
        options.cancelled = [] { return g_quitting.load(); };
        const ConsoleProgram::Result list = ConsoleProgram::run(
            smi, { "--query-gpu=name,compute_cap,driver_version,memory.total", "--format=csv,noheader,nounits" }, options);
        if (list.ok())
            facts.gpus = parseNvidiaSmi(list.output);
        else
            logWarning(lcServer) << "nvidia-smi gave no answer:"
                                 << (list.started && list.error.empty() ? format("exit code %lu", list.exitCode)
                                                                        : list.error);
        const ConsoleProgram::Result banner = ConsoleProgram::run(smi, {}, options);
        if (banner.ok())
            facts.cudaSupported = parseCudaVersion(banner.output);
#ifndef _WIN32
        facts.libcudaFound = findLibrary("libcuda.so.1");
#endif
    }
    for (GpuRow& gpu : Gpus::read(facts.gpus.empty()))
        facts.gpus.push_back(std::move(gpu));
#ifndef _WIN32
    if (std::any_of(facts.gpus.begin(), facts.gpus.end(), [](const GpuRow& gpu) { return gpu.maker == Gpus::kAmd; })) {
        facts.vulkanFound = findLibrary("libvulkan.so.1");
        if (facts.vulkanFound == 1 && !hasAmdVulkanDriver({ "/usr/share/vulkan/icd.d", "/etc/vulkan/icd.d", "/usr/local/share/vulkan/icd.d" }))
            facts.vulkanFound = 0;
    }
#endif
    facts.memory = ServerMemory::read();
    // The GPU's memory as its maker has it, where the system does not say.
    if (facts.memory.gpuBytes <= 0 && !facts.memory.unified && !facts.gpus.empty())
        facts.memory.gpuBytes = facts.gpus.front().memoryMiB * kMiB;
    readDisk(target.root, &facts);

    std::string gpus;
    for (const GpuRow& gpu : facts.gpus)
        gpus += (gpus.empty() ? "" : "; ") + gpu.name + " (" + (gpu.architecture.empty() ? "unknown" : gpu.architecture)
                + (gpu.driver.empty() ? "" : ", driver " + gpu.driver) + format(", %.0f MiB)", gpu.memoryMiB);
    logInfo(lcServer) << "this PC:" << (facts.architecture.empty() ? "?" : facts.architecture)
                      << "| GPUs:" << (gpus.empty() ? "none" : gpus) + (facts.nvidiaSmiFound ? "" : " (no nvidia-smi)")
                      << "| CUDA" << (facts.cudaSupported.empty() ? "?" : facts.cudaSupported) << "| memory"
                      << gb(facts.memory.installedBytes) << "| the GPU's" << gb(facts.memory.gpuBytes)
                      << "| the system's" << gb(facts.memory.ramBytes) << "|"
                      << gb(std::max(0.0, facts.freeDiskBytes)) << "free on" << facts.diskName;
    return facts;
}

std::vector<PcCheckItem> evaluate(const PcFacts& facts, const std::vector<ModelCard>& cards)
{
    using Status = PcCheckItem::Status;
    std::vector<PcCheckItem> items;
    const auto passIf = [](bool ok) { return ok ? Status::Ok : Status::Failed; };

#ifdef _WIN32
    const char* const systemName = "Windows";
    const char* const wanted = Machine::kX64 ? "x64" : "ARM64";
#else
    const char* const systemName = "Linux";
    const char* const wanted = Machine::kX64 ? "x86_64" : "aarch64";
#endif
    if (facts.architecture.empty())
        items.push_back(item("system", systemName, Status::Unknown, "could not be read"));
    else
        items.push_back(item("system", systemName, passIf(facts.architecture == wanted), facts.architecture,
                             format("This Nibbler is for PCs with %s; its releases on GitHub have the other ones.", wanted)));

    // Whether a model is for NVIDIA's GPUs here, and whether one runs
    // without them. Before any is known they are what is asked for.
    const std::vector<std::string> pcGpus = facts.gpuTexts();
    bool forNvidia = cards.empty();
    bool withoutNvidia = false;
    std::vector<std::string> named;
    std::vector<std::string> used;
    std::vector<std::string> unsure;
    bool fits = cards.empty();
    for (const ModelCard& card : cards) {
        const std::string its = card.gpuOf(pcGpus);
        const std::string perhaps = card.unsureOf(pcGpus);
        fits = fits || card.gpus.empty() || !its.empty();
        const std::vector<std::string> asked = its.empty() ? card.gpus : std::vector<std::string> { its };
        if (std::any_of(asked.begin(), asked.end(), [](const std::string& one) { return Gpus::makerOf(one) == Gpus::kNvidia; }))
            forNvidia = true;
        else if (card.gpus.empty() || !its.empty() || !perhaps.empty())
            withoutNvidia = true;
        named.insert(named.end(), card.gpus.begin(), card.gpus.end());
        if (!its.empty())
            used.push_back(its);
        if (!perhaps.empty())
            unsure.push_back(perhaps);
    }
    // What only stops NVIDIA's models does not stop the others.
    const Status nvidiaFails = withoutNvidia ? Status::Warning : Status::Failed;

    // The first GPU a model runs on, or may run on, else the first.
    const GpuRow* const nvidia = !facts.gpus.empty() && facts.gpus.front().maker == Gpus::kNvidia ? &facts.gpus.front() : nullptr;
    const GpuRow* gpu = facts.gpus.empty() ? nullptr : &facts.gpus.front();
    for (const std::vector<std::string>* texts : { &unsure, &used }) {
        const auto it = std::find_if(facts.gpus.begin(), facts.gpus.end(), [texts](const GpuRow& one) {
            return std::find(texts->begin(), texts->end(), one.text()) != texts->end();
        });
        if (it != facts.gpus.end())
            gpu = &*it;
    }
    if (gpu) {
        // Of one whose driver does not answer, the driver's row says it.
        const Status status = fits             ? Status::Ok
                            : unsure.empty()   ? Status::Failed
                            : silent(*gpu)     ? Status::Unknown
                                               : Status::Warning;
        std::string words;
        for (const GpuRow& one : facts.gpus)
            words += (words.empty() ? "" : " and ") + one.words();
        items.push_back(item("gpu", (Gpus::makerName(gpu->maker) + " GPU").c_str(), status,
                             gpu->name + (cards.empty() && (!nvidia || silent(*nvidia)) ? " was found" : ""),
                             status == Status::Warning
                                 ? format("It is not known whether the server's models run on %s.", gpu->name.c_str())
                                 : format("The server's models need a GPU of this kind: %s. This PC has: %s.",
                                          Gpus::wordsOf(named).c_str(), words.c_str())));
    } else if (cards.empty()) {
        items.push_back(item("gpu", "GPU", Status::Failed, "none from NVIDIA or AMD was found",
                             "The models need one. If this PC has it, install its current driver."));
    } else if (forNvidia) {
        items.push_back(item("gpu", "NVIDIA GPU", nvidiaFails,
                             facts.nvidiaSmiFound ? "nvidia-smi lists no GPU" : "nvidia-smi was not found", kDriverFix));
    } else if (!withoutNvidia) {
        items.push_back(item("gpu", "GPU", Status::Failed, "none was found",
                             format("The server's models need a GPU of this kind: %s.", Gpus::wordsOf(named).c_str())));
    }
    if (nvidia && forNvidia) {
        const std::string driver = (nvidia->driver.empty() ? std::string("unknown") : nvidia->driver)
                                   + (facts.cudaSupported.empty() ? "" : ", CUDA " + facts.cudaSupported);
        if (silent(*nvidia))
            items.push_back(item("driver", "NVIDIA driver", nvidiaFails, "does not answer", kDriverFix));
        else if (facts.cudaSupported.empty())
            items.push_back(item("driver", "NVIDIA driver", Status::Unknown, driver));
        else
            items.push_back(item("driver", "NVIDIA driver",
                                 versionAtLeast(facts.cudaSupported, kCuda) ? Status::Ok : nvidiaFails,
                                 driver + format(" (needs CUDA %s)", kCuda), kDriverFix));
    }
#ifndef _WIN32
    if (facts.libcudaFound == 0 && forNvidia && (nvidia || !gpu))
        items.push_back(item("cudaLibrary", "CUDA driver library", nvidiaFails, "libcuda.so.1 was not found", kDriverFix));
    // A warning: it may be in a place this does not look at.
    if (facts.vulkanFound == 0 && gpu && gpu->maker == Gpus::kAmd && fits)
        items.push_back(item("vulkan", "Vulkan", Status::Warning, "no driver for this GPU was found", kVulkanFix));
#endif

    // The memory, and of it the GPU's own: warnings only, as smaller
    // settings may still fit.
    double leastGpu = 0;
    double leastRam = 0;
    double leastBoth = 0;
    int64_t leastFiles = 0;
    for (const ModelCard& card : cards) {
        if (!card.runsOn(pcGpus))
            continue;
        const auto least = [](auto& value, auto other) {
            if (other > 0 && (value <= 0 || other < value))
                value = other;
        };
        const ModelCard::Memory& takes = card.memoryFor(pcGpus);
        // The GPU's memory below is this one's.
        if (const std::string its = card.gpuOf(pcGpus); its.empty() || (gpu && its == gpu->text()))
            least(leastGpu, takes.gpuGib);
        least(leastRam, takes.ramGib);
        least(leastBoth, takes.gpuGib + takes.ramGib);
        int64_t files = 0;
        for (const ModelPart& part : card.partsFor(pcGpus))
            files += part.required ? part.bytes() : 0;
        least(leastFiles, files);
    }
    const MemoryFacts& memory = facts.memory;
    if (memory.installedBytes <= 0 && memory.ramBytes <= 0) {
        items.push_back(item("memory", "Memory", Status::Unknown, "could not be read"));
    } else if (memory.unified) {
        items.push_back(item("memory", "Memory",
                             memory.ramBytes >= leastBoth * kGiB ? Status::Ok : Status::Warning,
                             gb(memory.ramBytes) + ", shared by the system and the GPU",
                             format("The smallest model takes about %.0f GB.", leastBoth)));
    } else {
        items.push_back(item("memory", "Memory", memory.ramBytes >= leastRam * kGiB ? Status::Ok : Status::Warning,
                             memory.installedBytes > memory.ramBytes
                                 ? format("%s installed, %s of it the system's", gb(memory.installedBytes).c_str(),
                                          gb(memory.ramBytes).c_str())
                                 : gb(memory.ramBytes),
                             format("The smallest model takes about %.0f GB of the system's part.", leastRam)));
        // A few MB less are reported than were set.
        constexpr double kSlack = 256 * kMiB;
        if (const double gpuBytes = gpuBytesOf(facts, gpu); gpuBytes > 0)
            items.push_back(item("gpuMemory", "GPU memory",
                                 gpuBytes + kSlack >= leastGpu * kGiB ? Status::Ok : Status::Warning, gb(gpuBytes),
                                 Machine::kX64 || (gpu && gpu->maker != Gpus::kNvidia)
                                     ? format("The smallest model takes about %.0f GB.", leastGpu)
                                     : format("The smallest model takes about %.0f GB. The GPU's share is set in "
                                              "the NVIDIA app: System > Advanced > GPU memory.",
                                              leastGpu)));
    }

    if (facts.freeDiskBytes < 0)
        items.push_back(item("disk", "Free disk space", Status::Unknown, "could not be read"));
    else
        items.push_back(item("disk", "Free disk space",
                             facts.freeDiskBytes >= static_cast<double>(leastFiles) ? Status::Ok : Status::Warning,
                             gb(facts.freeDiskBytes) + (facts.diskName.empty() ? "" : " on " + facts.diskName),
                             format("The smallest model's files take %s.", gb(static_cast<double>(leastFiles)).c_str())));
    return items;
}

std::string objection(const ModelCard& card, const PcFacts& facts)
{
    if (!card.platforms.empty()
        && std::find(card.platforms.begin(), card.platforms.end(), Kernels::platform()) == card.platforms.end())
        return "Not available for this kind of PC.";
    const std::vector<std::string> pcGpus = facts.gpuTexts();
    if (!card.runsOn(pcGpus))
        return format("Needs a GPU of this kind: %s.", Gpus::wordsOf(card.gpus).c_str());
    if (const GpuRow* perhaps = gpuNamed(facts, card.unsureOf(pcGpus)))
        return silent(*perhaps) ? std::string("The NVIDIA driver does not answer. Install or update it.")
                                : format("It is not known whether this model runs on %s.", perhaps->name.c_str());
#ifndef _WIN32
    if (facts.vulkanFound == 0 && Gpus::makerOf(card.gpuOf(pcGpus)) == Gpus::kAmd)
        return std::string(kVulkanFix) + ".";
#endif
    const MemoryFacts memory = memoryFor(card, facts);
    const auto [gpuGib, ramGib] = card.memoryFor(pcGpus);
    // The figures of the card are rough ones.
    constexpr double kEnough = 0.95;
    if (memory.unified)
        return memory.ramBytes > 0 && memory.ramBytes < kEnough * (gpuGib + ramGib) * kGiB
            ? format("Needs about %.0f GB of memory.", gpuGib + ramGib)
            : std::string();
    if (memory.gpuBytes > 0 && memory.gpuBytes < kEnough * gpuGib * kGiB)
        return format("Needs about %.0f GB of GPU memory; this PC has %s.", gpuGib, gb(memory.gpuBytes).c_str());
    if (memory.ramBytes > 0 && memory.ramBytes < kEnough * ramGib * kGiB)
        return format("Needs about %.0f GB of the system's memory; this PC has %s.", ramGib,
                      gb(memory.ramBytes).c_str());
    return {};
}

MemoryFacts memoryFor(const ModelCard& card, const PcFacts& facts)
{
    MemoryFacts memory = facts.memory;
    const std::vector<std::string> pcGpus = facts.gpuTexts();
    const std::string its = card.gpuOf(pcGpus);
    if (const GpuRow* gpu = gpuNamed(facts, its.empty() ? card.unsureOf(pcGpus) : its); gpu && !memory.unified)
        memory.gpuBytes = gpuBytesOf(facts, gpu);
    return memory;
}

std::vector<GpuRow> parseNvidiaSmi(const std::string& csv)
{
    std::vector<GpuRow> rows;
    for (const std::string& raw : split(csv, '\n')) {
        const std::string line = trimmed(raw);
        if (line.empty())
            continue;
        // The last three commas, from the end.
        size_t cuts[3] = {};
        size_t end = line.size();
        bool complete = true;
        for (int i = 2; i >= 0; --i) {
            const size_t comma = end == 0 ? std::string::npos : line.rfind(',', end - 1);
            if (comma == std::string::npos) {
                complete = false;
                break;
            }
            cuts[i] = end = comma;
        }
        if (!complete)
            continue;

        GpuRow row;
        row.maker = Gpus::kNvidia;
        row.name = trimmed(std::string_view(line).substr(0, cuts[0]));
        row.architecture = trimmed(std::string_view(line).substr(cuts[0] + 1, cuts[1] - cuts[0] - 1));
        row.driver = trimmed(std::string_view(line).substr(cuts[1] + 1, cuts[2] - cuts[1] - 1));
        if (!versionParts(row.architecture))
            continue;
        const std::string memory = trimmed(std::string_view(line).substr(cuts[2] + 1));
        char* parsedEnd = nullptr;
        const double mib = std::strtod(memory.c_str(), &parsedEnd);
        row.memoryMiB = !memory.empty() && parsedEnd && *parsedEnd == '\0' && mib > 0 ? mib : 0;
        rows.push_back(std::move(row));
    }
    return rows;
}

std::string parseCudaVersion(const std::string& banner)
{
    for (const char* label : { "CUDA Version:", "CUDA UMD Version:" }) {
        const size_t at = banner.find(label);
        if (at == std::string::npos)
            continue;
        size_t i = at + std::char_traits<char>::length(label);
        while (i < banner.size() && banner[i] == ' ')
            ++i;
        const size_t start = i;
        while (i < banner.size() && (std::isdigit(static_cast<unsigned char>(banner[i])) || banner[i] == '.'))
            ++i;
        std::string version = banner.substr(start, i - start);
        while (!version.empty() && version.back() == '.')
            version.pop_back();
        if (!version.empty() && std::isdigit(static_cast<unsigned char>(version.front())))
            return version;
    }
    return {};
}

bool versionAtLeast(const std::string& have, const std::string& need)
{
    const std::optional<std::vector<long long>> a = versionParts(have);
    const std::optional<std::vector<long long>> b = versionParts(need);
    if (!a || !b)
        return false;
    for (size_t i = 0; i < std::max(a->size(), b->size()); ++i) {
        const long long x = i < a->size() ? (*a)[i] : 0;
        const long long y = i < b->size() ? (*b)[i] : 0;
        if (x != y)
            return x > y;
    }
    return true;
}

#ifndef _WIN32
bool hasAmdVulkanDriver(const std::vector<std::string>& folders)
{
    namespace fs = std::filesystem;
    for (const std::string& folder : folders) {
        std::error_code error;
        for (fs::directory_iterator it(Paths::toFsPath(folder), error), end; !error && it != end; it.increment(error)) {
            const std::string name = toLower(Paths::fromFsPath(it->path().filename()));
            if (name.ends_with(".json") && (startsWith(name, "radeon") || startsWith(name, "amd")))
                return true;
        }
    }
    return false;
}
#endif

bool allPassed(const std::vector<PcCheckItem>& items)
{
    return std::none_of(items.begin(), items.end(), [](const PcCheckItem& check) {
        return check.status == PcCheckItem::Status::Failed;
    });
}

void runAsync(Object* context, const ServerLayout& target, std::function<void(PcFacts)> done)
{
    std::shared_ptr<const bool> alive = context ? context->lifetime() : nullptr;
    checkThreads().start([alive, target, done = std::move(done)] {
        MainThread::post([alive, done, facts = gather(target)]() mutable {
            if ((!alive || *alive) && done)
                done(std::move(facts));
        });
    });
}

} // namespace PcCheck
} // namespace nibbler
