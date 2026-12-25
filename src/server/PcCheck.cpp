#include "PcCheck.h"

#include "ConsoleProgram.h"
#include "ServerInstallation.h"
#include "ServerMemory.h"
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
#include <dxgi.h>
#include <wrl/client.h>
#ifdef _M_X64
#include <intrin.h>
#endif
#else
#include <gnu/libc-version.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/utsname.h>
#include <unistd.h>
#endif

namespace nibbler::PcCheck {

namespace {

// PowerShell's 1GB and 1MB, which the server installer's limits are in.
constexpr double kGiB = 1024.0 * 1024.0 * 1024.0;
constexpr double kMiB = 1024.0 * 1024.0;
constexpr int kNvidiaSmiTimeoutMs = 15000;
#ifdef _WIN32
// DXGI reports a few megabytes less than the share set in the NVIDIA
// app; the server's installer allows this much for it.
constexpr double kShareSlack = 256 * kMiB;
// The PCI vendor id of NVIDIA's adapters.
constexpr UINT kNvidiaVendor = 0x10de;

constexpr const char* kDriverPage = "NVIDIA app > Drivers, or https://www.nvidia.com/drivers";
constexpr const char* kVcRedistUrl = "https://aka.ms/vc14/vc_redist.arm64.exe";

// The Cascade server on x64. The GPU it was made for and tried on, by the
// name in nvidia-smi's list.
constexpr const char* kLaptopGpu = "RTX 4070 Laptop";
// The part of the model the GPU does not hold and the load's buffers, in
// the PC's own memory, which Windows keeps for the server.
constexpr double kLaptopPinnedGB = 13;
// Memory modules as Windows counts them can be a little short.
constexpr double kLaptopMemorySlackGB = 2;
constexpr const char* kX64VcRedistUrl = "https://aka.ms/vc14/vc_redist.x64.exe";
#else
constexpr const char* kDriverFix =
    "nvidia-smi must work: DGX OS ships the NVIDIA driver, so update the system (sudo apt update && "
    "sudo apt full-upgrade) and restart. Under WSL the driver is the Windows one.";

// The driver a server built with `cuda` needs, as install.sh names it:
// the branch, after "needs the NVIDIA driver", and what to do where the
// one installed is older.
struct DriverNeed {
    std::string branch;
    std::string fix;
};

DriverNeed driverNeed(const std::string& cuda)
{
    if (cuda == "13.0")
        return { "580 or newer (CUDA 13.0)",
                 "Install an NVIDIA driver for CUDA 13.0 or newer (driver 580 or newer) and restart; DGX OS 7 "
                 "already ships driver 580. Under WSL the driver is the Windows one." };
    if (cuda == "13.5")
        return { "R620 or newer (CUDA 13.5)",
                 "Install the NVIDIA driver R620 or newer (CUDA 13.5) and restart: this server was built with "
                 "CUDA 13.5. DGX OS 7 ships driver 580 (CUDA 13.0); R620 comes from NVIDIA's CUDA apt repository "
                 "(nvidia-driver-620-open). Under WSL the driver is the Windows one." };
    return { "for CUDA " + cuda + " or newer",
             "Install an NVIDIA driver for CUDA " + cuda
                 + " or newer and restart; nvidia-smi shows the driver's CUDA version. Under WSL the driver is "
                   "the Windows one." };
}
#endif

// What a PC with 64 GB is told: the server runs there only with smaller
// settings (the server's docs/memory.md, "64 GB machines"), which the
// setup applies itself; measured on one such PC (issue #4). Short: it is a
// row of the setup's PC check, whose window does not scroll.
#ifdef _WIN32
constexpr const char* k64GbNote =
    "Experimental, run on one such PC: the setup uses the server's settings for 64 GB machines (its "
    "docs/memory.md; changed under Settings), with the lookup tables in a 48 GB GPU share, which Memory for "
    "Windows below checks, and a large pagefile is advised. Servers up to 0.4.6 may fail while they build "
    "their CUDA graphs.";
#else
constexpr const char* k64GbNote =
    "Experimental, run on one such Windows PC: the setup uses the server's settings for 64 GB machines (its "
    "docs/memory.md; changed under Settings), which Memory free now below checks. Servers up to 0.4.6 may "
    "fail while they build their CUDA graphs.";
#endif

#ifdef _WIN32
// Windows' commit limit a PC with 64 GB is advised to have. The reporter
// of issue #4 crashed once with 59 of 60.7 GB committed, and ran without a
// crash with a pagefile of 64 GB initial, 96 GB at most (committed up to
// 63.2 GB). Windows sees about 15 GB of memory beside a 48 GB share, so
// that pagefile makes the limit about 79 GB as Windows starts; the limit
// grows with the pagefile, so the figure read is the initial one.
constexpr double kCommitAdvisedGB = 72;
constexpr const char* kPagefileFix =
    "Give Windows a large pagefile: Settings > System > About > Advanced system settings > Performance "
    "Settings > Advanced > Virtual memory > Change, 65536 MB initial and 98304 MB maximum, then restart. "
    "With a 48 GB GPU share Windows keeps only about 15 GB of memory.";
#endif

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

// The Visual C++ runtime for this architecture as its installer registers
// it; empty when it is not installed.
std::string installedVcRuntime()
{
    const wchar_t* key = Machine::kX64 ? L"SOFTWARE\\Microsoft\\VisualStudio\\14.0\\VC\\Runtimes\\X64"
                                       : L"SOFTWARE\\Microsoft\\VisualStudio\\14.0\\VC\\Runtimes\\ARM64";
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

// The processor's name and the two instruction sets the Cascade server
// needs, by the same bits as its own check. Nothing on Arm.
void readProcessor([[maybe_unused]] PcFacts* facts)
{
#ifdef _M_X64
    wchar_t name[128] = {};
    DWORD size = sizeof(name);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", L"ProcessorNameString",
                     RRF_RT_REG_SZ, nullptr, name, &size)
        == ERROR_SUCCESS)
        facts->cpuName = trimmed(fromWide(name));
    int registers[4] = {};
    __cpuid(registers, 0);
    facts->cpuAvx2 = 0;
    facts->cpuAvxVnni = 0;
    if (registers[0] >= 7) {
        __cpuidex(registers, 7, 0);
        facts->cpuAvx2 = registers[1] >> 5 & 1;
        // eax: the last subleaf.
        if (registers[0] >= 1) {
            __cpuidex(registers, 7, 1);
            facts->cpuAvxVnni = registers[0] >> 4 & 1;
        }
    }
#endif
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

bool runningUnderWsl()
{
    if (access("/proc/sys/fs/binfmt_misc/WSLInterop", F_OK) == 0)
        return true;
    std::string version;
    return Paths::readFile("/proc/version", &version) && toLower(version).find("microsoft") != std::string::npos;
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

// libcuda.so.1 among the libraries ldconfig knows: 1, 0, or -1 without
// ldconfig.
int findLibcuda()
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
    return result.output.find("libcuda.so.1") != std::string::npos ? 1 : 0;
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

#ifdef _WIN32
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
        // Its banner names the CUDA version the driver supports, by which
        // the x64 server judges it.
        if constexpr (Machine::kX64) {
            const ConsoleProgram::Result banner = ConsoleProgram::run(smi, {}, options);
            if (banner.ok())
                facts.cudaSupported = parseCudaVersion(banner.output);
        }
    }
    readProcessor(&facts);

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
    facts.commitLimitBytes = memory.commitLimitBytes;
    // Without the modules' size: what Windows sees, and the share the GPU
    // has of them, which Windows does not. On x64 the GPU's memory is its
    // own.
    if (facts.installedMemoryBytes <= 0 && facts.windowsMemoryBytes > 0)
        facts.installedMemoryBytes = facts.windowsMemoryBytes + (Machine::kX64 ? 0.0 : facts.gpuShareBytes);

    readDisk(target.root, &facts);
    facts.vcRuntimeInstalled = installedVcRuntime();

    std::string gpus;
    for (const GpuRow& gpu : facts.gpus)
        gpus += (gpus.empty() ? "" : "; ")
                + format("%s (%s, driver %s, %.0f MiB)", gpu.name.c_str(), gpu.computeCap.c_str(),
                         gpu.driver.c_str(), gpu.memoryMiB);
    if constexpr (Machine::kX64)
        logInfo(lcServer) << "this PC's processor:" << (facts.cpuName.empty() ? "?" : facts.cpuName)
                          << (facts.cpuAvx2 == 1 ? "| AVX2" : "| no AVX2")
                          << (facts.cpuAvxVnni == 1 ? "| AVX-VNNI" : "| no AVX-VNNI") << "| CUDA"
                          << (facts.cudaSupported.empty() ? "?" : facts.cudaSupported);
    logInfo(lcServer) << "this PC:" << (facts.architecture.empty() ? "?" : facts.architecture)
                      << "| GPUs:" << (facts.nvidiaSmiFound ? (gpus.empty() ? "none" : gpus) : "no nvidia-smi")
                      << "| memory" << gb(facts.installedMemoryBytes) << "| GPU share"
                      << gb(facts.gpuShareBytes) << "from"
                      << (facts.gpuShareSource.empty() ? "nowhere" : facts.gpuShareSource) << "| Windows"
                      << gb(facts.windowsMemoryBytes) << "," << gb(facts.windowsFreeBytes) << "free, the GPU maps"
                      << gb(facts.sharedGpuMemoryBytes) << "of it, commit limit"
                      << gb(facts.commitLimitBytes) << "|"
                      << gb(std::max(0.0, facts.freeDiskBytes)) << "free on" << facts.diskName
                      << "| Visual C++ runtime"
                      << (facts.vcRuntimeInstalled.empty() ? "none" : facts.vcRuntimeInstalled);
    return facts;
}
#else
PcFacts gather(const ServerLayout& target, int64_t modelBytesPresent,
               const std::string& vcRuntimeNeeded)
{
    // vcRuntimeNeeded is Windows': no such runtime here.
    (void)vcRuntimeNeeded;
    PcFacts facts;
    facts.architecture = nativeArchitecture();
    facts.modelBytesPresent = modelBytesPresent;
    facts.wsl = runningUnderWsl();
    facts.glibcVersion = gnu_get_libc_version();

    const std::string smi = findProgram("nvidia-smi", { "/usr/lib/wsl/lib" });
    facts.nvidiaSmiFound = !smi.empty();
    if (facts.nvidiaSmiFound) {
        ConsoleProgram::Options options;
        options.timeoutMs = kNvidiaSmiTimeoutMs;
        options.cancelled = [] { return g_quitting.load(); };
        // The DGX Spark reports no memory size ("[N/A]"): the memory is
        // the system's. The column is read anyway, so the rows have the
        // form parseNvidiaSmi() knows.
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
        // Its banner names the CUDA version the driver supports.
        const ConsoleProgram::Result banner = ConsoleProgram::run(smi, {}, options);
        if (banner.ok())
            facts.cudaSupported = parseCudaVersion(banner.output);
        facts.libcudaFound = findLibcuda();
    }

    const MemoryFacts memory = ServerMemory::read();
    facts.installedMemoryBytes = memory.installedBytes;
    facts.windowsMemoryBytes = memory.windowsBytes;
    facts.windowsFreeBytes = memory.windowsFreeBytes;
    facts.serverPid = memory.serverPid;

    readDisk(target.root, &facts);

    std::string gpus;
    for (const GpuRow& gpu : facts.gpus)
        gpus += (gpus.empty() ? "" : "; ")
                + format("%s (%s, driver %s)", gpu.name.c_str(), gpu.computeCap.c_str(), gpu.driver.c_str());
    logInfo(lcServer) << "this machine:" << (facts.architecture.empty() ? "?" : facts.architecture)
                      << (facts.wsl ? "(WSL)" : "")
                      << "| GPUs:" << (facts.nvidiaSmiFound ? (gpus.empty() ? "none" : gpus) : "no nvidia-smi")
                      << "| CUDA" << (facts.cudaSupported.empty() ? "?" : facts.cudaSupported)
                      << "| libcuda.so.1"
                      << (facts.libcudaFound == 1 ? "found" : facts.libcudaFound == 0 ? "missing" : "?")
                      << "| glibc" << facts.glibcVersion << "| memory" << gb(facts.installedMemoryBytes) + ","
                      << gb(facts.windowsFreeBytes) << "available |"
                      << gb(std::max(0.0, facts.freeDiskBytes)) << "free on" << facts.diskName;
    return facts;
}
#endif

// ---------------------------------------------------------------------
// The checks
// ---------------------------------------------------------------------

#ifdef _WIN32
namespace {

// The Visual C++ runtime, where this build of the server needs it.
void addVcRuntime(std::vector<PcCheckItem>& items, const PcFacts& facts, const char* architecture, const char* url)
{
    if (facts.vcRuntimeNeeded.empty())
        return;
    const bool ok = !facts.vcRuntimeInstalled.empty() && versionAtLeast(facts.vcRuntimeInstalled, facts.vcRuntimeNeeded);
    items.push_back(item("vcRuntime", "Visual C++ runtime",
                         ok ? PcCheckItem::Status::Ok : PcCheckItem::Status::Failed,
                         format("%s (needs %s or newer)",
                                facts.vcRuntimeInstalled.empty() ? "not installed" : facts.vcRuntimeInstalled.c_str(),
                                facts.vcRuntimeNeeded.c_str()),
                         format("Install the Microsoft Visual C++ Redistributable for %s: %s", architecture, url)));
    items.back().name += std::string(" (") + architecture + ")";
}

// Free disk space, less what the model files already there take.
void addDisk(std::vector<PcCheckItem>& items, const PcFacts& facts, const PcCheckLimits& limits)
{
    using Status = PcCheckItem::Status;
    if (facts.freeDiskBytes < 0) {
        items.push_back(item("disk", "Free disk space", Status::Unknown,
                             facts.diskName.empty() ? "could not be read"
                                                    : "could not be read on " + facts.diskName));
        return;
    }
    const double present = static_cast<double>(std::max<int64_t>(0, facts.modelBytesPresent));
    const double need = std::max(0.0, limits.minDiskGB * kGiB - present);
    const std::string disk = facts.diskName.empty() ? "the drive" : facts.diskName;
    // The model files there are named only when there are some.
    const std::string needs = present >= 0.05 * kGiB
        ? format("needs %s; %s of model files already there", gb(need).c_str(), gb(present).c_str())
        : format("needs %s", gb(need).c_str());
    items.push_back(item("disk", "Free disk space", facts.freeDiskBytes >= need ? Status::Ok : Status::Failed,
                         format("%s free on %s (%s)", gb(facts.freeDiskBytes).c_str(), disk.c_str(), needs.c_str()),
                         format("Free %s on %s, or install to another drive.",
                                gb(need - facts.freeDiskBytes).c_str(), disk.c_str())));
}

// The x64 laptop, by what the Cascade server there asks of it: it refuses
// another GPU or processor itself, and an older driver.
std::vector<PcCheckItem> evaluateLaptop(const PcFacts& facts, const PcCheckLimits& limits)
{
    using Status = PcCheckItem::Status;
    std::vector<PcCheckItem> items;
    const auto passIf = [](bool ok) { return ok ? Status::Ok : Status::Failed; };

    if (facts.architecture.empty())
        items.push_back(item("x64", "Windows on x64", Status::Unknown, "could not be read"));
    else
        items.push_back(item("x64", "Windows on x64", passIf(facts.architecture == "x64"), facts.architecture,
                             facts.architecture == "ARM64"
                                 ? "This is the Nibbler for x64 PCs. Install the one for Windows on Arm, from its "
                                   "releases on GitHub."
                                 : "This Nibbler runs only on 64-bit x64 PCs with Windows 11."));

    // The cores compute a part of the model.
    const std::string cpu = facts.cpuName.empty() ? "unknown processor" : facts.cpuName;
    if (facts.cpuAvx2 < 0 || facts.cpuAvxVnni < 0)
        items.push_back(item("cpu", "Processor", Status::Unknown, "could not be read"));
    else
        items.push_back(item("cpu", "Processor", passIf(facts.cpuAvx2 == 1 && facts.cpuAvxVnni == 1),
                             cpu + (facts.cpuAvx2 != 1        ? ", without AVX2"
                                    : facts.cpuAvxVnni != 1 ? ", without AVX-VNNI"
                                                             : ", with AVX2 and AVX-VNNI"),
                             "The processor computes a part of the model and needs AVX2 and AVX-VNNI: Intel Core of "
                             "the 12th generation or newer, AMD Zen 5 or newer."));

    // The GPU: the largest of the compute capability, by its own memory.
    const GpuRow* gpu = nullptr;
    for (const GpuRow& row : facts.gpus)
        if (trimmed(row.computeCap) == limits.computeCap && (!gpu || row.memoryMiB > gpu->memoryMiB))
            gpu = &row;
    if (!facts.nvidiaSmiFound) {
        items.push_back(item("gpu", "NVIDIA GPU", Status::Failed, "nvidia-smi not found",
                             std::string("Install the NVIDIA graphics driver: ") + kDriverPage));
    } else if (!gpu) {
        std::string seen;
        for (const GpuRow& row : facts.gpus)
            seen += (seen.empty() ? "" : "; ") + row.name + " (" + row.computeCap + ")";
        items.push_back(item("gpu", "NVIDIA GPU", Status::Failed,
                             seen.empty() ? "nvidia-smi lists no GPU" : "found: " + seen,
                             format("On x64 Nibbler runs only on the GeForce RTX 4070 Laptop GPU and its kind (compute "
                                    "capability %s, 8 GB).",
                                    limits.computeCap.c_str())));
    } else {
        // Its memory by nvidia-smi, or by DXGI where that has none.
        const double memory = gpu->memoryMiB > 0 ? gpu->memoryMiB * kMiB : facts.gpuShareBytes;
        const std::string found = gpu->name + (memory > 0 ? ", " + gb(memory) : std::string());
        if (memory > 0 && memory < limits.minShareGB * kGiB)
            items.push_back(item("gpu", "NVIDIA GPU", Status::Failed, found + " (needs 8 GB)",
                                 "The model needs a GPU with at least 8 GB of its own memory."));
        else if (gpu->name.find(kLaptopGpu) == std::string::npos)
            items.push_back(item("gpu", "NVIDIA GPU", Status::Warning, found,
                                 "Nibbler was tried on the GeForce RTX 4070 Laptop GPU only. This one is of the same "
                                 "kind and may work."));
        else
            items.push_back(item("gpu", "NVIDIA GPU", Status::Ok, found));
    }

    // Its driver, by the CUDA version it supports against the server's.
    const std::string wantCuda = trimmed(facts.cudaNeeded).empty() ? limits.defaultCuda : trimmed(facts.cudaNeeded);
    const std::string update = format("Update the NVIDIA driver to one for CUDA %s or newer: %s", wantCuda.c_str(),
                                      kDriverPage);
    if (!gpu) {
        items.push_back(item("driver", "NVIDIA driver", Status::Unknown, "not read: no GPU for it was found"));
    } else {
        const std::string driver = gpu->driver.empty() ? "unknown" : gpu->driver;
        if (facts.cudaSupported.empty())
            items.push_back(item("driver", "NVIDIA driver", Status::Unknown,
                                 format("%s; which CUDA version it is for could not be read (needs CUDA %s or newer)",
                                        driver.c_str(), wantCuda.c_str())));
        else
            items.push_back(item("driver", "NVIDIA driver", passIf(versionAtLeast(facts.cudaSupported, wantCuda)),
                                 format("%s, for CUDA %s (needs CUDA %s or newer)", driver.c_str(),
                                        facts.cudaSupported.c_str(), wantCuda.c_str()),
                                 update));
    }

    // The memory: the part of the model the GPU does not hold lies in it.
    const bool enough = facts.installedMemoryBytes >= (limits.minMemoryGB - kLaptopMemorySlackGB) * kGiB;
    if (facts.installedMemoryBytes <= 0)
        items.push_back(item("memory", "Memory", Status::Unknown, "could not be read"));
    else
        items.push_back(item("memory", "Memory", passIf(enough),
                             format("%s installed (needs %s GB; tried with 64 GB)",
                                    gb(facts.installedMemoryBytes).c_str(), number(limits.minMemoryGB).c_str()),
                             format("About %s GB of the model stay in the PC's memory, so it needs at least %s GB.",
                                    number(kLaptopPinnedGB).c_str(), number(limits.minMemoryGB).c_str())));
    // And what of it is free now, and may be kept for the GPU. Where the
    // memory failed, that row says what to do.
    if (facts.installedMemoryBytes <= 0 || enough) {
        const double need = kLaptopPinnedGB * kGiB;
        const bool mapped = facts.sharedGpuMemoryBytes <= 0 || facts.sharedGpuMemoryBytes >= need;
        if (facts.windowsFreeBytes <= 0)
            items.push_back(item("memoryFree", "Memory free now", Status::Unknown, "could not be read"));
        else if (!mapped)
            items.push_back(item("memoryFree", "Memory free now", Status::Warning,
                                 format("%s, but the GPU may use only %s of it (needs about %s GB)",
                                        gb(facts.windowsFreeBytes).c_str(), gb(facts.sharedGpuMemoryBytes).c_str(),
                                        number(kLaptopPinnedGB).c_str()),
                                 "Windows gives the GPU half of the PC's memory: with more memory the model loads."));
        else
            items.push_back(item("memoryFree", "Memory free now",
                                 facts.windowsFreeBytes >= need ? Status::Ok : Status::Warning,
                                 format("%s (needs about %s GB)", gb(facts.windowsFreeBytes).c_str(),
                                        number(kLaptopPinnedGB).c_str()),
                                 "Close programs that use much memory before the model loads."));
    }

    addVcRuntime(items, facts, "x64", kX64VcRedistUrl);
    addDisk(items, facts, limits);
    return items;
}

} // namespace

std::vector<PcCheckItem> evaluate(const PcFacts& facts, const PcCheckLimits& limits)
{
    if (limits.laptop)
        return evaluateLaptop(facts, limits);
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

    // The memory installed. 64 GB warns: the server runs there only with
    // the settings for it, as an experiment.
    if (facts.installedMemoryBytes <= 0) {
        items.push_back(item("memory", "Memory", Status::Unknown, "could not be read"));
    } else if (facts.installedMemoryBytes < limits.minMemoryGB * kGiB
               && facts.installedMemoryBytes >= limits.experimentalMemoryGB * kGiB) {
        items.push_back(item("memory", "Memory", Status::Warning,
                             format("%s installed (needs %s GB; 64 GB is experimental)",
                                    gb(facts.installedMemoryBytes).c_str(), number(limits.minMemoryGB).c_str()),
                             k64GbNote));
    } else {
        items.push_back(item(
            "memory", "Memory", passIf(facts.installedMemoryBytes >= limits.minMemoryGB * kGiB),
            format("%s installed (needs %s GB)", gb(facts.installedMemoryBytes).c_str(),
                   number(limits.minMemoryGB).c_str()),
            format("The Nibbler server needs at least %s GB of memory (the 128 GB model of the "
                   "laptop; 64 GB only as an experiment); this PC has %s.",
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
    // that row says what to do already. A PC with 64 GB is judged with its
    // settings, the tables in the share: the share they need.
    const auto failed = [&items](const char* id) {
        return std::any_of(items.begin(), items.end(), [id](const PcCheckItem& item) {
            return item.id == id && item.status == Status::Failed;
        });
    };
    if (limits.pinnedTables && !failed("memory") && !failed("gpuShare"))
        items.push_back(ServerMemory::check(ServerMemory::fromPc(facts), sixtyFourGb(items)
                                                                              ? ServerMemory::sixtyFourGbSettings()
                                                                              : ServerSettings()));

    // A PC with 64 GB: Windows' commit limit, which its little memory
    // beside the share and a small pagefile leave close to what it commits.
    if (sixtyFourGb(items)) {
        if (facts.commitLimitBytes <= 0)
            items.push_back(item("pagefile", "Pagefile", Status::Unknown,
                                 "the commit limit could not be read; a large pagefile is advised"));
        else
            items.push_back(item("pagefile", "Pagefile",
                                 facts.commitLimitBytes >= kCommitAdvisedGB * kGiB ? Status::Ok : Status::Warning,
                                 format("Windows can commit %s (its memory and the pagefile; %s GB advised)",
                                        gb(facts.commitLimitBytes).c_str(), number(kCommitAdvisedGB).c_str()),
                                 kPagefileFix));
    }

    addVcRuntime(items, facts, "ARM64", kVcRedistUrl);
    addDisk(items, facts, limits);
    return items;
}
#else
std::vector<PcCheckItem> evaluate(const PcFacts& facts, const PcCheckLimits& limits)
{
    using Status = PcCheckItem::Status;
    std::vector<PcCheckItem> items;
    const auto passIf = [](bool ok) { return ok ? Status::Ok : Status::Failed; };

    if (facts.architecture.empty())
        items.push_back(item("arm64", "Arm Linux", Status::Unknown, "could not be read"));
    else
        items.push_back(item("arm64", "Arm Linux", passIf(facts.architecture == "aarch64"), facts.architecture,
                             "The Nibbler server for Linux runs on the NVIDIA DGX Spark (aarch64, the GB10 "
                             "chip). There is no build for other processors."));

    const GpuRow* gpu = nullptr;
    for (const GpuRow& row : facts.gpus) {
        if (trimmed(row.computeCap) == limits.computeCap) {
            gpu = &row;
            break;
        }
    }
    if (!facts.nvidiaSmiFound) {
        items.push_back(item("gpu", "NVIDIA GPU", Status::Failed, "nvidia-smi not found", kDriverFix));
    } else if (!gpu) {
        std::string seen;
        for (const GpuRow& row : facts.gpus)
            seen += (seen.empty() ? "" : "; ") + row.name + " (" + row.computeCap + ")";
        items.push_back(item("gpu", "NVIDIA GPU", Status::Failed,
                             seen.empty() ? "nvidia-smi lists no GPU" : "found: " + seen,
                             format("The Nibbler server needs the GB10 or N1X GPU (compute capability %s): "
                                    "the NVIDIA DGX Spark.",
                                    limits.computeCap.c_str())));
    } else {
        items.push_back(item("gpu", "NVIDIA GPU", Status::Ok,
                             gpu->name + ", compute capability " + gpu->computeCap));
    }

    // The driver, by the CUDA version it supports, as install.sh judges
    // it: the server refuses to start on a driver for an older CUDA than
    // the one it was built with, so that fails. CUDA 13.0 comes with driver
    // 580, what DGX OS 7 ships; a build with CUDA 13.5 needs R620.
    const std::string wantCuda = trimmed(facts.cudaNeeded).empty() ? limits.defaultCuda : trimmed(facts.cudaNeeded);
    if (!gpu) {
        items.push_back(item("driver", "NVIDIA driver", Status::Unknown, "not read: no GB10 or N1X GPU was found"));
    } else {
        const std::string driver = (gpu->driver.empty() ? std::string("unknown") : gpu->driver)
                                   + (facts.cudaSupported.empty() ? "" : ", CUDA " + facts.cudaSupported);
        const DriverNeed need = driverNeed(wantCuda);
        if (!limits.minDriver.empty() && !versionAtLeast(gpu->driver, limits.minDriver))
            items.push_back(item("driver", "NVIDIA driver", Status::Failed,
                                 format("%s (needs %s or newer)", driver.c_str(), limits.minDriver.c_str()),
                                 need.fix));
        else if (facts.cudaSupported.empty())
            items.push_back(item("driver", "NVIDIA driver", Status::Warning,
                                 format("%s; nvidia-smi does not say which CUDA version it supports (the server "
                                        "is built with CUDA %s)",
                                        driver.c_str(), wantCuda.c_str()),
                                 "If the server does not start: " + need.fix));
        else if (!versionAtLeast(facts.cudaSupported, wantCuda))
            items.push_back(item("driver", "NVIDIA driver", Status::Failed,
                                 format("%s; the server is built with CUDA %s and needs the NVIDIA driver %s",
                                        driver.c_str(), wantCuda.c_str(), need.branch.c_str()),
                                 need.fix));
        else
            items.push_back(item("driver", "NVIDIA driver", Status::Ok,
                                 format("%s (the server is built with CUDA %s)", driver.c_str(), wantCuda.c_str())));

        // The driver's library the server loads at start; a row only when
        // it is missing, as the server's installer does.
        if (facts.libcudaFound == 0)
            items.push_back(item("cudaLibrary", "CUDA driver library", Status::Failed,
                                 "libcuda.so.1 is not among the system's libraries",
                                 std::string("It is part of NVIDIA's driver packages. ") + kDriverFix));
    }

    // The C library, where the server says which it needs.
    if (!trimmed(facts.glibcNeeded).empty()) {
        const bool ok = !facts.glibcVersion.empty() && versionAtLeast(facts.glibcVersion, facts.glibcNeeded);
        items.push_back(item("glibc", "C library", passIf(ok),
                             format("glibc %s (needs %s or newer)",
                                    facts.glibcVersion.empty() ? "not found" : facts.glibcVersion.c_str(),
                                    trimmed(facts.glibcNeeded).c_str()),
                             "This server was built for DGX OS 7 / Ubuntu 24.04 or newer. Update the system, or "
                             "build the server from source on this machine."));
    }

    // The memory: one pool for Linux and the GPU.
    const std::string note = facts.wsl
        ? "WSL: this is what Windows gives Linux; the GPU share is set in Windows (NVIDIA app)"
        : "Linux and the GPU share it: there is no GPU memory share to set";
    if (facts.installedMemoryBytes <= 0) {
        items.push_back(item("memory", "Memory", Status::Unknown, "could not be read"));
    } else if (facts.installedMemoryBytes < limits.minMemoryGB * kGiB
               && facts.installedMemoryBytes >= limits.experimentalMemoryGB * kGiB) {
        // 64 GB: only with the settings for it, as an experiment.
        items.push_back(item("memory", "Memory", Status::Warning,
                             format("%s (needs %s GB; 64 GB is experimental); %s",
                                    gb(facts.installedMemoryBytes).c_str(), number(limits.minMemoryGB).c_str(),
                                    note.c_str()),
                             k64GbNote));
    } else {
        items.push_back(item("memory", "Memory", passIf(facts.installedMemoryBytes >= limits.minMemoryGB * kGiB),
                             format("%s (needs %s GB); %s", gb(facts.installedMemoryBytes).c_str(),
                                    number(limits.minMemoryGB).c_str(), note.c_str()),
                             format("The Nibbler server needs a machine with 128 GB of memory (the DGX Spark; "
                                    "64 GB only as an experiment); this one has %s.",
                                    gb(facts.installedMemoryBytes).c_str())));
    }
    // What of it is free now; where the memory failed, that row says what
    // to do already. A machine with 64 GB is judged with its settings.
    const bool memoryFailed = std::any_of(items.begin(), items.end(), [](const PcCheckItem& check) {
        return check.id == "memory" && check.status == Status::Failed;
    });
    if (limits.pinnedTables && !memoryFailed)
        items.push_back(ServerMemory::check(ServerMemory::fromPc(facts), sixtyFourGb(items)
                                                                              ? ServerMemory::sixtyFourGbSettings()
                                                                              : ServerSettings()));

    // Free disk space, less what the model files already there take.
    if (facts.freeDiskBytes < 0) {
        items.push_back(item("disk", "Free disk space", Status::Unknown,
                             facts.diskName.empty() ? "could not be read"
                                                    : "could not be read on " + facts.diskName));
    } else {
        const double present = static_cast<double>(std::max<int64_t>(0, facts.modelBytesPresent));
        const double need = std::max(0.0, limits.minDiskGB * kGiB - present);
        const std::string disk = facts.diskName.empty() ? "the file system" : facts.diskName;
        const std::string needs = present >= 0.05 * kGiB
            ? format("needs %s; %s of model files already there", gb(need).c_str(), gb(present).c_str())
            : format("needs %s", gb(need).c_str());
        items.push_back(item("disk", "Free disk space", passIf(facts.freeDiskBytes >= need),
                             format("%s free on %s (%s)", gb(facts.freeDiskBytes).c_str(), disk.c_str(),
                                    needs.c_str()),
                             format("Free %s on %s, or install to another disk.",
                                    gb(need - facts.freeDiskBytes).c_str(), disk.c_str())));
    }
    return items;
}
#endif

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

bool allPassed(const std::vector<PcCheckItem>& items)
{
    return std::none_of(items.begin(), items.end(), [](const PcCheckItem& check) {
        return check.status == PcCheckItem::Status::Failed;
    });
}

bool sixtyFourGb(const std::vector<PcCheckItem>& items)
{
    // The memory's row warns only for the experimental range.
    return std::any_of(items.begin(), items.end(), [](const PcCheckItem& check) {
        return check.id == "memory" && check.status == PcCheckItem::Status::Warning;
    });
}

#ifdef _WIN32
PcCheckLimits laptopLimits()
{
    PcCheckLimits limits;
    limits.laptop = true;
    limits.computeCap = "8.9";
    limits.defaultCuda = "13.5";
    limits.minDriver.clear();
    // The GPU's own memory: 8 GB, which Windows reports a little short.
    limits.minShareGB = 7.5;
    limits.minMemoryGB = 32;
    limits.experimentalMemoryGB = 32;
    limits.minDiskGB = 24;
    limits.pinnedTables = false;
    return limits;
}
#endif

PcCheckLimits cascadeLimits()
{
    PcCheckLimits limits;
    limits.minMemoryGB = limits.experimentalMemoryGB;
    // About 20 GB of the GPU's memory, and its model's files.
    limits.minShareGB = limits.minShareGB > 0 ? 24 : 0;
    limits.minDiskGB = 24;
    limits.pinnedTables = false;
#ifdef _WIN32
    if constexpr (Machine::kX64)
        limits = laptopLimits();
#endif
    return limits;
}

void runAsync(Object* context, const ServerLayout& target, int64_t modelBytesPresent,
              std::function<void(std::vector<PcCheckItem>)> done, const PcCheckLimits& limits)
{
    std::shared_ptr<const bool> alive = context ? context->lifetime() : nullptr;
    checkThreads().start([alive, target, modelBytesPresent, limits, done = std::move(done)] {
#ifdef _WIN32
        const InstalledServer installed = ServerInstallation::inspect(target);
        PcFacts facts = gather(target, modelBytesPresent, installed.vcRuntime);
        facts.cudaNeeded = installed.cuda;
        std::vector<PcCheckItem> items = evaluate(facts, limits);
#else
        // What the installed server needs; the installer's defaults
        // before one is installed.
        const InstalledServer installed = ServerInstallation::inspect(target);
        PcFacts facts = gather(target, modelBytesPresent, {});
        facts.cudaNeeded = installed.cuda;
        facts.glibcNeeded = installed.glibc;
        std::vector<PcCheckItem> items = evaluate(facts, limits);
#endif
        MainThread::post([alive, done, items = std::move(items)]() mutable {
            if (alive && !*alive)
                return;
            if (done)
                done(std::move(items));
        });
    });
}

} // namespace nibbler::PcCheck
