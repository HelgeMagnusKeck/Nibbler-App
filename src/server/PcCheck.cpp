#include "PcCheck.h"

#include "ConsoleProgram.h"
#include "ServerInstallation.h"
#include "ServerMemory.h"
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

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <dxgi.h>
#include <wrl/client.h>

namespace nibbler::PcCheck {

namespace {

// PowerShell's 1GB and 1MB, which the server installer's limits are in.
constexpr double kGiB = 1024.0 * 1024.0 * 1024.0;
constexpr double kMiB = 1024.0 * 1024.0;
// DXGI reports a few megabytes less than the share set in the NVIDIA
// app; the server's installer allows this much for it.
constexpr double kShareSlack = 256 * kMiB;
// The PCI vendor id of NVIDIA's adapters.
constexpr UINT kNvidiaVendor = 0x10de;
constexpr int kNvidiaSmiTimeoutMs = 15000;

constexpr const char* kDriverPage = "NVIDIA app > Drivers, or https://www.nvidia.com/drivers";
constexpr const char* kVcRedistUrl = "https://aka.ms/vc14/vc_redist.arm64.exe";

// Set when the process ends with a check still running: nvidia-smi is
// then ended rather than waited for (CheckThreads).
std::atomic<bool> g_quitting { false };

std::string gb(double bytes)
{
    return format("%.1f GB", bytes / kGiB);
}

// A limit as written: 120, 32, 0.5.
std::string number(double value)
{
    return format("%g", value);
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

// The largest dedicated video memory of an NVIDIA adapter, in bytes; 0
// where there is none. On the N1X that is the share of the memory set
// aside for the GPU.
double nvidiaDedicatedMemory()
{
    Microsoft::WRL::ComPtr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))))
        return 0;
    double best = 0;
    for (UINT i = 0;; ++i) {
        Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
        if (FAILED(factory->EnumAdapters1(i, &adapter)))
            break;
        DXGI_ADAPTER_DESC1 desc = {};
        if (SUCCEEDED(adapter->GetDesc1(&desc)) && desc.VendorId == kNvidiaVendor)
            best = std::max(best, static_cast<double>(desc.DedicatedVideoMemory));
    }
    return best;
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

// The Visual C++ runtime for ARM64 as its installer registers it; empty
// when it is not installed.
std::string installedVcRuntime()
{
    const wchar_t* key = L"SOFTWARE\\Microsoft\\VisualStudio\\14.0\\VC\\Runtimes\\ARM64";
    const auto value = [key](const wchar_t* name, DWORD* out) {
        DWORD size = sizeof(DWORD);
        return RegGetValueW(HKEY_LOCAL_MACHINE, key, name, RRF_RT_REG_DWORD | RRF_SUBKEY_WOW6464KEY,
                            nullptr, out, &size)
               == ERROR_SUCCESS;
    };
    DWORD installed = 0;
    DWORD major = 0;
    DWORD minor = 0;
    DWORD build = 0;
    if (!value(L"Installed", &installed) || installed != 1 || !value(L"Major", &major)
        || !value(L"Minor", &minor) || !value(L"Bld", &build))
        return {};
    return format("%lu.%lu.%lu", static_cast<unsigned long>(major),
                  static_cast<unsigned long>(minor), static_cast<unsigned long>(build));
}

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

// ---------------------------------------------------------------------
// Reading the system
// ---------------------------------------------------------------------

PcFacts gather(const ServerLayout& target, int64_t modelBytesPresent,
               const std::string& vcRuntimeNeeded)
{
    PcFacts facts;
    facts.architecture = nativeArchitecture();
    facts.modelBytesPresent = modelBytesPresent;
    facts.vcRuntimeNeeded = trimmed(vcRuntimeNeeded);

    const std::string smi = findNvidiaSmi();
    facts.nvidiaSmiFound = !smi.empty();
    if (facts.nvidiaSmiFound) {
        ConsoleProgram::Options options;
        options.timeoutMs = kNvidiaSmiTimeoutMs;
        options.cancelled = [] { return g_quitting.load(); };
        const ConsoleProgram::Result result = ConsoleProgram::run(
            smi,
            { "--query-gpu=name,compute_cap,driver_version,memory.total",
              "--format=csv,noheader,nounits" },
            options);
        if (result.ok())
            facts.gpus = parseNvidiaSmi(result.output);
        else
            logWarning(lcServer) << "nvidia-smi gave no answer:"
                                 << (result.started && result.error.empty()
                                         ? format("exit code %lu", result.exitCode)
                                         : result.error);
    }

    ULONGLONG kilobytes = 0;
    if (GetPhysicallyInstalledSystemMemory(&kilobytes) && kilobytes > 0)
        facts.installedMemoryBytes = static_cast<double>(kilobytes) * 1024.0;

    facts.gpuShareBytes = nvidiaDedicatedMemory();
    if (facts.gpuShareBytes > 0) {
        facts.gpuShareSource = "DXGI";
    } else {
        for (const GpuRow& gpu : facts.gpus) {
            if (gpu.memoryMiB > 0) {
                facts.gpuShareBytes = gpu.memoryMiB * kMiB;
                facts.gpuShareSource = "nvidia-smi";
                break;
            }
        }
    }

    // What Windows has, which the server's pinned tables have to fit.
    const MemoryFacts memory = ServerMemory::read();
    facts.windowsMemoryBytes = memory.windowsBytes;
    facts.windowsFreeBytes = memory.windowsFreeBytes;
    facts.sharedGpuMemoryBytes = memory.sharedGpuBytes;
    // Without the modules' size: what Windows sees, and the share the GPU
    // has of them, which Windows does not.
    if (facts.installedMemoryBytes <= 0 && facts.windowsMemoryBytes > 0)
        facts.installedMemoryBytes = facts.windowsMemoryBytes + facts.gpuShareBytes;

    readDisk(target.root, &facts);
    facts.vcRuntimeInstalled = installedVcRuntime();

    std::string gpus;
    for (const GpuRow& gpu : facts.gpus)
        gpus += (gpus.empty() ? "" : "; ")
                + format("%s (%s, driver %s, %.0f MiB)", gpu.name.c_str(), gpu.computeCap.c_str(),
                         gpu.driver.c_str(), gpu.memoryMiB);
    logInfo(lcServer) << "this PC:" << (facts.architecture.empty() ? "?" : facts.architecture)
                      << "| GPUs:" << (facts.nvidiaSmiFound ? (gpus.empty() ? "none" : gpus) : "no nvidia-smi")
                      << "| memory" << gb(facts.installedMemoryBytes) << "| GPU share"
                      << gb(facts.gpuShareBytes) << "from"
                      << (facts.gpuShareSource.empty() ? "nowhere" : facts.gpuShareSource) << "| Windows"
                      << gb(facts.windowsMemoryBytes) << "," << gb(facts.windowsFreeBytes) << "free, the GPU maps"
                      << gb(facts.sharedGpuMemoryBytes) << "of it |"
                      << gb(std::max(0.0, facts.freeDiskBytes)) << "free on" << facts.diskName
                      << "| Visual C++ runtime"
                      << (facts.vcRuntimeInstalled.empty() ? "none" : facts.vcRuntimeInstalled);
    return facts;
}

// ---------------------------------------------------------------------
// The checks
// ---------------------------------------------------------------------

std::vector<PcCheckItem> evaluate(const PcFacts& facts, const PcCheckLimits& limits)
{
    using Status = PcCheckItem::Status;
    std::vector<PcCheckItem> items;
    const auto passIf = [](bool ok) { return ok ? Status::Ok : Status::Failed; };

    // Windows on Arm: the machine's own processor, whatever this process
    // may be running as.
    if (facts.architecture.empty())
        items.push_back(item("arm64", "Windows on Arm", Status::Unknown, "could not be read"));
    else
        items.push_back(item("arm64", "Windows on Arm", passIf(facts.architecture == "ARM64"),
                             facts.architecture,
                             "The Nibbler server runs only on Windows 11 on Arm laptops with the "
                             "NVIDIA N1X GPU."));

    // The GPU: the first nvidia-smi lists with the compute capability.
    const GpuRow* gpu = nullptr;
    for (const GpuRow& row : facts.gpus) {
        if (trimmed(row.computeCap) == limits.computeCap) {
            gpu = &row;
            break;
        }
    }
    const std::string installDriver = format("Install the NVIDIA graphics driver %s or newer: %s",
                                             limits.minDriver.c_str(), kDriverPage);
    if (!facts.nvidiaSmiFound) {
        items.push_back(item("gpu", "NVIDIA GPU", Status::Failed, "nvidia-smi not found", installDriver));
    } else if (!gpu) {
        std::string seen;
        for (const GpuRow& row : facts.gpus)
            seen += (seen.empty() ? "" : "; ") + row.name + " (" + row.computeCap + ")";
        items.push_back(item("gpu", "NVIDIA GPU", Status::Failed,
                             seen.empty() ? "nvidia-smi lists no GPU" : "found: " + seen,
                             format("The Nibbler server needs the NVIDIA N1X GPU (compute "
                                    "capability %s).",
                                    limits.computeCap.c_str())));
    } else {
        items.push_back(item("gpu", "NVIDIA GPU", Status::Ok,
                             gpu->name + ", compute capability " + gpu->computeCap));
    }

    // Its driver. The server's installer checks it only once it has the
    // GPU; without one there is no driver to read, and the GPU's own
    // check already says what to do.
    if (!gpu) {
        items.push_back(item("driver", "NVIDIA driver", Status::Unknown,
                             "not read: no NVIDIA N1X GPU was found"));
    } else {
        items.push_back(item("driver", "NVIDIA driver",
                             passIf(versionAtLeast(gpu->driver, limits.minDriver)),
                             format("%s (needs %s or newer)",
                                    gpu->driver.empty() ? "unknown" : gpu->driver.c_str(),
                                    limits.minDriver.c_str()),
                             format("Update the NVIDIA driver to %s or newer: %s",
                                    limits.minDriver.c_str(), kDriverPage)));
    }

    // The memory installed.
    if (facts.installedMemoryBytes <= 0) {
        items.push_back(item("memory", "Memory", Status::Unknown, "could not be read"));
    } else {
        items.push_back(item(
            "memory", "Memory", passIf(facts.installedMemoryBytes >= limits.minMemoryGB * kGiB),
            format("%s installed (needs %s GB)", gb(facts.installedMemoryBytes).c_str(),
                   number(limits.minMemoryGB).c_str()),
            format("The Nibbler server needs at least %s GB of memory (the 128 GB model of the "
                   "laptop); this PC has %s.",
                   number(limits.minMemoryGB).c_str(), gb(facts.installedMemoryBytes).c_str())));
    }

    // The GPU's share of it: DXGI's figure, or nvidia-smi's where DXGI
    // had none.
    double share = facts.gpuShareBytes;
    std::string source = facts.gpuShareSource;
    if (share <= 0 && gpu && gpu->memoryMiB > 0) {
        share = gpu->memoryMiB * kMiB;
        source = "nvidia-smi";
    }
    items.push_back(item("gpuShare", "GPU memory share",
                         passIf(share + kShareSlack >= limits.minShareGB * kGiB),
                         format("%s (needs %s GB; from %s)", gb(std::max(0.0, share)).c_str(),
                                number(limits.minShareGB).c_str(),
                                source.empty() ? "nowhere" : source.c_str()),
                         format("Give the GPU at least %s GB: NVIDIA app > System > Advanced > "
                                "GPU memory, then restart Windows if it asks.",
                                number(limits.minShareGB).c_str())));

    // What the share leaves Windows: the server's pinned tables have to
    // fit it, and the part of it the GPU can map. Too large a share passes
    // the check above and warns here. Where the memory or the share failed,
    // that row says what to do already.
    const auto failed = [&items](const char* id) {
        return std::any_of(items.begin(), items.end(), [id](const PcCheckItem& item) {
            return item.id == id && item.status == Status::Failed;
        });
    };
    if (!failed("memory") && !failed("gpuShare"))
        items.push_back(ServerMemory::check(ServerMemory::fromPc(facts)));

    // The Visual C++ runtime, where this build of the server needs it.
    if (!facts.vcRuntimeNeeded.empty()) {
        const bool ok = !facts.vcRuntimeInstalled.empty()
                        && versionAtLeast(facts.vcRuntimeInstalled, facts.vcRuntimeNeeded);
        items.push_back(item("vcRuntime", "Visual C++ runtime (ARM64)", passIf(ok),
                             format("%s (needs %s or newer)",
                                    facts.vcRuntimeInstalled.empty()
                                        ? "not installed"
                                        : facts.vcRuntimeInstalled.c_str(),
                                    facts.vcRuntimeNeeded.c_str()),
                             format("Install the Microsoft Visual C++ Redistributable for ARM64: %s",
                                    kVcRedistUrl)));
    }

    // Free disk space, less what the model files already there take.
    if (facts.freeDiskBytes < 0) {
        items.push_back(item("disk", "Free disk space", Status::Unknown,
                             facts.diskName.empty() ? "could not be read"
                                                    : "could not be read on " + facts.diskName));
    } else {
        const double present = static_cast<double>(std::max<int64_t>(0, facts.modelBytesPresent));
        const double need = std::max(0.0, limits.minDiskGB * kGiB - present);
        const std::string disk = facts.diskName.empty() ? "the drive" : facts.diskName;
        // The model files there are named only when there are some.
        const std::string needs = present >= 0.05 * kGiB
            ? format("needs %s; %s of model files already there", gb(need).c_str(),
                     gb(present).c_str())
            : format("needs %s", gb(need).c_str());
        items.push_back(item("disk", "Free disk space", passIf(facts.freeDiskBytes >= need),
                             format("%s free on %s (%s)", gb(facts.freeDiskBytes).c_str(),
                                    disk.c_str(), needs.c_str()),
                             format("Free %s on %s, or install to another drive.",
                                    gb(need - facts.freeDiskBytes).c_str(), disk.c_str())));
    }
    return items;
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
        row.name = trimmed(std::string_view(line).substr(0, cuts[0]));
        row.computeCap = trimmed(std::string_view(line).substr(cuts[0] + 1, cuts[1] - cuts[0] - 1));
        row.driver = trimmed(std::string_view(line).substr(cuts[1] + 1, cuts[2] - cuts[1] - 1));
        if (!versionParts(row.computeCap))
            continue;
        const std::string memory = trimmed(std::string_view(line).substr(cuts[2] + 1));
        char* parsedEnd = nullptr;
        const double mib = std::strtod(memory.c_str(), &parsedEnd);
        row.memoryMiB = !memory.empty() && parsedEnd && *parsedEnd == '\0' && mib > 0 ? mib : 0;
        rows.push_back(std::move(row));
    }
    return rows;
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

bool allPassed(const std::vector<PcCheckItem>& items)
{
    return std::none_of(items.begin(), items.end(), [](const PcCheckItem& check) {
        return check.status == PcCheckItem::Status::Failed;
    });
}

void runAsync(Object* context, const ServerLayout& target, int64_t modelBytesPresent,
              std::function<void(std::vector<PcCheckItem>)> done)
{
    std::shared_ptr<const bool> alive = context ? context->lifetime() : nullptr;
    checkThreads().start([alive, target, modelBytesPresent, done = std::move(done)] {
        const std::string vcRuntime = ServerInstallation::inspect(target).vcRuntime;
        std::vector<PcCheckItem> items = evaluate(gather(target, modelBytesPresent, vcRuntime));
        MainThread::post([alive, done, items = std::move(items)]() mutable {
            if (alive && !*alive)
                return;
            if (done)
                done(std::move(items));
        });
    });
}

} // namespace nibbler::PcCheck
