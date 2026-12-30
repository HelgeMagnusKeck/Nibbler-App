#include "ServerMemory.h"

#include "ConsoleProgram.h"
#include "core/Machine.h"
#include "core/utils/Paths.h"
#include "core/utils/StringUtils.h"

#include <nlohmann/json.hpp>

#include <atomic>
#include <filesystem>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <dxgi.h>
#include <wrl/client.h>
#else
#include <cstdlib>
#include <unistd.h>
#endif

namespace nibbler::ServerMemory {

namespace {

using Json = nlohmann::json;

double numberOf(const Json& object, const char* key)
{
    const auto it = object.find(key);
    return it != object.end() && it->is_number() ? it->get<double>() : 0.0;
}

std::string textOf(const Json& object, const char* key)
{
    const auto it = object.find(key);
    return it != object.end() && it->is_string() ? it->get<std::string>() : std::string();
}

// A settings file for one plan, gone with the object.
class PlanFile
{
public:
    explicit PlanFile(const ServerSettings& settings)
    {
        static std::atomic<unsigned> count { 0 };
#ifdef _WIN32
        const unsigned long pid = GetCurrentProcessId();
#else
        const unsigned long pid = static_cast<unsigned long>(getpid());
#endif
        std::error_code error;
        const std::filesystem::path folder = std::filesystem::temp_directory_path(error);
        if (error)
            return;
        m_path = Paths::fromFsPath(folder / format("nibbler-plan-%lu-%u.json", pid, ++count));
        if (!settings.save(m_path))
            m_path.clear();
    }
    ~PlanFile()
    {
        std::error_code error;
        if (!m_path.empty())
            std::filesystem::remove(Paths::toFsPath(m_path), error);
    }
    PlanFile(const PlanFile&) = delete;
    PlanFile& operator=(const PlanFile&) = delete;

    const std::string& path() const { return m_path; }

private:
    std::string m_path;
};

} // namespace

#ifdef _WIN32
MemoryFacts read()
{
    MemoryFacts facts;
    ULONGLONG kilobytes = 0;
    if (GetPhysicallyInstalledSystemMemory(&kilobytes) && kilobytes > 0)
        facts.installedBytes = static_cast<double>(kilobytes) * 1024.0;
    MEMORYSTATUSEX status = {};
    status.dwLength = sizeof(status);
    if (GlobalMemoryStatusEx(&status)) {
        facts.ramBytes = static_cast<double>(status.ullTotalPhys);
        facts.ramFreeBytes = static_cast<double>(status.ullAvailPhys);
    }
    // NVIDIA's adapter with the most memory of its own; without one, AMD's.
    constexpr UINT kVendors[] = { 0x10de, 0x1002 };
    Microsoft::WRL::ComPtr<IDXGIFactory1> factory;
    if (SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) {
        for (const UINT vendor : kVendors) {
            for (UINT i = 0;; ++i) {
                Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
                if (FAILED(factory->EnumAdapters1(i, &adapter)))
                    break;
                DXGI_ADAPTER_DESC1 desc = {};
                if (SUCCEEDED(adapter->GetDesc1(&desc)) && desc.VendorId == vendor
                    && static_cast<double>(desc.DedicatedVideoMemory) > facts.gpuBytes) {
                    facts.gpuBytes = static_cast<double>(desc.DedicatedVideoMemory);
                    facts.mappableBytes = static_cast<double>(desc.SharedSystemMemory);
                }
            }
            if (facts.gpuBytes > 0)
                break;
        }
    }
    return facts;
}
#else
MemoryFacts fromMeminfo(std::string_view meminfo)
{
    MemoryFacts facts;
    facts.unified = !Machine::kX64;
    for (const std::string& line : split(meminfo, '\n')) {
        // "MemTotal:       130766584 kB"
        const size_t colon = line.find(':');
        if (colon == std::string::npos)
            continue;
        const double bytes = std::strtod(line.c_str() + colon + 1, nullptr) * 1024.0;
        const std::string key = line.substr(0, colon);
        if (key == "MemTotal")
            facts.installedBytes = facts.ramBytes = bytes;
        else if (key == "MemAvailable")
            facts.ramFreeBytes = bytes;
    }
    return facts;
}

MemoryFacts read()
{
    std::string meminfo;
    Paths::readFile("/proc/meminfo", &meminfo);
    return fromMeminfo(meminfo);
}
#endif

std::optional<std::vector<ModelPlan>> parsePlan(std::string_view json, std::string* error)
{
    const Json root = Json::parse(json, nullptr, false);
    if (!root.is_array()) {
        if (error)
            *error = "the server's answer is no plan";
        return std::nullopt;
    }
    std::vector<ModelPlan> plans;
    for (const Json& m : root) {
        if (!m.is_object())
            continue;
        ModelPlan p;
        p.model = textOf(m, "model");
        p.kernel = textOf(m, "kernel");
        p.error = asSentence(textOf(m, "error"));
        p.context = static_cast<int64_t>(numberOf(m, "context"));
        p.slots = static_cast<int>(numberOf(m, "slots"));
        p.deviceFixed = numberOf(m, "device_fixed");
        p.poolMin = numberOf(m, "pool_min");
        p.poolWant = numberOf(m, "pool_want");
        p.poolPerToken = numberOf(m, "pool_per_token");
        p.pinned = numberOf(m, "pinned");
        p.loadSeconds = numberOf(m, "load_seconds");
        const auto detail = m.find("detail");
        if (detail != m.end() && detail->is_object()) {
            const auto chosen = detail->find("options");
            if (chosen != detail->end() && chosen->is_object())
                for (const auto& [key, value] : chosen->items())
                    if (value.is_string())
                        p.options[key] = value.get<std::string>();
        }
        plans.push_back(std::move(p));
    }
    if (error)
        error->clear();
    return plans;
}

std::optional<std::vector<ModelPlan>> plan(const ServerLayout& layout, const ServerSettings& settings,
                                           std::string* error, std::function<bool()> cancelled)
{
    const auto fail = [error](std::string why) -> std::optional<std::vector<ModelPlan>> {
        if (error)
            *error = std::move(why);
        return std::nullopt;
    };
    if (settings.models.empty())
        return std::vector<ModelPlan>();
    if (!Paths::isFile(layout.exe()))
        return fail("the server is not installed");
    const PlanFile file(settings);
    if (file.path().empty())
        return fail("no temporary file could be written");
    ConsoleProgram::Options run;
    run.workingDir = layout.binDir();
    // It reads the headers of the models' files.
    run.timeoutMs = 60000;
    run.cancelled = std::move(cancelled);
    const ConsoleProgram::Result result =
        ConsoleProgram::run(layout.exe(), { "--settings", file.path(), "--plan" }, run);
    if (!result.started || result.timedOut || result.cancelled)
        return fail(result.error.empty() ? "the server did not run" : result.error);
    // The answer stands whatever the exit code: 1 says a model has an error.
    std::string why;
    std::optional<std::vector<ModelPlan>> plans = parsePlan(result.output, &why);
    if (!plans)
        return fail(format("%s (exit code %lu)", why.c_str(), result.exitCode));
    return plans;
}

} // namespace nibbler::ServerMemory
