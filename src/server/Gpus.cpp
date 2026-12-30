#include "Gpus.h"

#include "core/utils/Paths.h"
#include "core/utils/StringUtils.h"
#include "core/utils/WideString.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <filesystem>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace nibbler {

std::string GpuRow::words() const
{
    return architecture.empty() ? name : Gpus::wordsOf(text());
}

namespace Gpus {

namespace {

constexpr double kMiB = 1024.0 * 1024.0;
constexpr long kAmdVendor = 0x1002;
constexpr long kNvidiaVendor = 0x10DE;

struct Architecture {
    const char* name;
    std::vector<unsigned> devices;
};

// By the device's id on the PCI bus.
const std::vector<Architecture>& amdArchitectures()
{
    static const std::vector<Architecture> kAll = {
        { "gfx1030", { 0x73A0, 0x73A1, 0x73A2, 0x73A3, 0x73A5, 0x73A8, 0x73A9, 0x73AB, 0x73AC, 0x73AD, 0x73AE, 0x73AF, 0x73BF } },
        { "gfx1031", { 0x73C0, 0x73C1, 0x73C3, 0x73DA, 0x73DB, 0x73DC, 0x73DD, 0x73DE, 0x73DF } },
        { "gfx1032", { 0x73E0, 0x73E1, 0x73E2, 0x73E3, 0x73E8, 0x73E9, 0x73EA, 0x73EB, 0x73EC, 0x73ED, 0x73EF, 0x73FF } },
        { "gfx1033", { 0x163F } },
        { "gfx1034", { 0x7420, 0x7421, 0x7422, 0x7423, 0x7424, 0x743F } },
        { "gfx1035", { 0x164D, 0x1681 } },
        { "gfx1100", { 0x7448, 0x7449, 0x744A, 0x744B, 0x744C, 0x745E } },
        { "gfx1101", { 0x7460, 0x7461, 0x7470, 0x747E } },
        { "gfx1102", { 0x73F0, 0x7480, 0x7481, 0x7483, 0x7487, 0x7489, 0x748B, 0x7499, 0x749F } },
        { "gfx1150", { 0x150E } },
        { "gfx1151", { 0x1586 } },
        { "gfx1152", { 0x1114 } },
        { "gfx1200", { 0x7590 } },
        { "gfx1201", { 0x7550, 0x7551 } },
    };
    return kAll;
}

// The four hexadecimal digits after `key` ("ven_"); -1 without them.
long idAfter(const std::string& text, const char* key)
{
    const size_t at = text.find(key);
    if (at == std::string::npos)
        return -1;
    const std::string digits = text.substr(at + std::strlen(key), 4);
    if (digits.size() != 4 || digits.find_first_not_of("0123456789abcdef") != std::string::npos)
        return -1;
    return std::strtol(digits.c_str(), nullptr, 16);
}

// The number of the line "name 123"; 0 where there is none.
double valueOf(std::string_view lines, std::string_view name)
{
    for (const std::string& raw : split(lines, '\n')) {
        const std::string line = trimmed(raw);
        if (line.size() > name.size() && startsWith(line, name) && line[name.size()] == ' ')
            return std::max(0.0, std::strtod(line.c_str() + name.size(), nullptr));
    }
    return 0;
}

} // namespace

std::string makerOf(std::string_view text)
{
    return std::string(text.substr(0, text.find(':')));
}

std::string makerName(const std::string& maker)
{
    return maker == kNvidia ? "NVIDIA" : maker == kAmd ? "AMD" : maker;
}

std::string wordsOf(const std::string& text)
{
    const std::string maker = makerOf(text);
    const std::string architecture = text.size() > maker.size() ? text.substr(maker.size() + 1) : std::string();
    return makerName(maker) + (maker == kNvidia ? ", compute capability " : ", ") + architecture;
}

std::string wordsOf(const std::vector<std::string>& texts)
{
    std::string out;
    for (auto it = texts.begin(); it != texts.end(); ++it)
        if (std::find(texts.begin(), it, *it) == it)
            out += (out.empty() ? "" : " or ") + wordsOf(*it);
    return out;
}

std::optional<GpuRow> ofDisplayDriver(const DisplayDriver& driver)
{
    const std::string id = toLower(driver.deviceId);
    const long vendor = idAfter(id, "ven_");
    if (vendor != kAmdVendor && vendor != kNvidiaVendor)
        return std::nullopt;
    GpuRow row;
    row.maker = vendor == kAmdVendor ? kAmd : kNvidia;
    row.name = driver.name.empty() ? makerName(row.maker) + " GPU" : driver.name;
    row.memoryMiB = static_cast<double>(driver.memoryBytes) / kMiB;
    if (const long device = idAfter(id, "dev_"); device >= 0 && vendor == kAmdVendor)
        for (const Architecture& its : amdArchitectures())
            if (std::find(its.devices.begin(), its.devices.end(), static_cast<unsigned>(device)) != its.devices.end())
                row.architecture = its.name;
    return row;
}

std::vector<GpuRow> ofDisplayDrivers(const std::vector<DisplayDriver>& drivers, bool nvidiaToo)
{
    std::vector<GpuRow> rows;
    std::vector<std::string> seen;
    for (const DisplayDriver& driver : drivers) {
        std::optional<GpuRow> row = ofDisplayDriver(driver);
        if (!row || (row->maker == kNvidia && !nvidiaToo))
            continue;
        const std::string id = toLower(driver.deviceId);
        const std::string device = row->maker + format("%ld", idAfter(id, "dev_"));
        if (std::find(seen.begin(), seen.end(), device) != seen.end())
            continue;
        seen.push_back(device);
        rows.push_back(std::move(*row));
    }
    std::stable_partition(rows.begin(), rows.end(), [](const GpuRow& row) { return row.maker == kNvidia; });
    return rows;
}

std::optional<GpuRow> ofKfdNode(std::string_view properties, const std::vector<std::string>& banks)
{
    // 110501: major 11, minor 5, stepping 1; the name has the last two in
    // hexadecimal.
    const double target = valueOf(properties, "gfx_target_version");
    if (target < 1 || target >= 1e9 || valueOf(properties, "vendor_id") != kAmdVendor)
        return std::nullopt;
    const auto version = static_cast<unsigned>(target);
    GpuRow row;
    row.maker = kAmd;
    row.architecture = format("gfx%u%x%x", version / 10000, version / 100 % 100, version % 100);
    row.name = "AMD Radeon " + row.architecture;
    // Its own memory, that the processor can reach or not.
    for (const std::string& bank : banks)
        if (const double type = valueOf(bank, "heap_type"); type == 1 || type == 2)
            row.memoryMiB += valueOf(bank, "size_in_bytes") / kMiB;
    return row;
}

#ifdef _WIN32
std::vector<GpuRow> read(bool nvidiaToo)
{
    std::vector<DisplayDriver> drivers;
    HKEY displays = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE,
                      L"SYSTEM\\CurrentControlSet\\Control\\Class\\{4d36e968-e325-11ce-bfc1-08002be10318}", 0,
                      KEY_READ, &displays) != ERROR_SUCCESS)
        return {};
    const auto textOf = [displays](const wchar_t* key, const wchar_t* value) {
        wchar_t text[512] = {};
        DWORD size = sizeof(text);
        return RegGetValueW(displays, key, value, RRF_RT_REG_SZ, nullptr, text, &size) == ERROR_SUCCESS ? fromWide(text)
                                                                                                       : std::string();
    };
    // 0000, 0001, ...; other keys beside them may be closed to us.
    for (DWORD i = 0;; ++i) {
        wchar_t key[256] = {};
        DWORD length = 256;
        const LSTATUS status = RegEnumKeyExW(displays, i, key, &length, nullptr, nullptr, nullptr, nullptr);
        if (status == ERROR_NO_MORE_ITEMS)
            break;
        if (status != ERROR_SUCCESS || length != 4)
            continue;
        // A number, or the same eight bytes.
        uint64_t memory = 0;
        DWORD size = sizeof(memory);
        if (RegGetValueW(displays, key, L"HardwareInformation.qwMemorySize", RRF_RT_REG_QWORD | RRF_RT_REG_BINARY, nullptr,
                         &memory, &size) != ERROR_SUCCESS)
            memory = 0;
        drivers.push_back({ textOf(key, L"MatchingDeviceId"), textOf(key, L"DriverDesc"), memory });
    }
    RegCloseKey(displays);
    return ofDisplayDrivers(drivers, nvidiaToo);
}
#else
std::vector<GpuRow> read(bool nvidiaToo)
{
    std::vector<GpuRow> rows = nvidiaToo ? readNvidia() : std::vector<GpuRow>();
    for (GpuRow& row : readAmd())
        rows.push_back(std::move(row));
    return rows;
}

std::vector<GpuRow> readNvidia(const std::string& root)
{
    namespace fs = std::filesystem;
    std::vector<GpuRow> rows;
    std::vector<std::string> seen;
    std::error_code error;
    for (fs::directory_iterator it(Paths::toFsPath(root), error), end; !error && it != end; it.increment(error)) {
        const std::string folder = Paths::fromFsPath(it->path());
        const auto valueIn = [&folder](const char* file) {
            std::string text;
            Paths::readFile(folder + "/" + file, &text);
            return toLower(trimmed(text));
        };
        // A display controller; the card's sound is a device of its own.
        if (valueIn("vendor") != "0x10de" || !startsWith(valueIn("class"), "0x03"))
            continue;
        std::string device = valueIn("device");
        if (std::find(seen.begin(), seen.end(), device) != seen.end())
            continue;
        seen.push_back(std::move(device));
        GpuRow row;
        row.maker = kNvidia;
        row.name = "NVIDIA GPU";
        rows.push_back(std::move(row));
    }
    return rows;
}

std::vector<GpuRow> readAmd(const std::string& root)
{
    namespace fs = std::filesystem;
    // The folders are numbers, in their order.
    const auto numbered = [](const std::string& folder) {
        std::vector<int> found;
        std::error_code error;
        for (fs::directory_iterator it(Paths::toFsPath(folder), error), end; !error && it != end; it.increment(error)) {
            const std::string name = Paths::fromFsPath(it->path().filename());
            if (!name.empty() && name.size() < 9 && name.find_first_not_of("0123456789") == std::string::npos)
                found.push_back(std::atoi(name.c_str()));
        }
        std::sort(found.begin(), found.end());
        return found;
    };
    std::vector<GpuRow> rows;
    for (const int node : numbered(root)) {
        const std::string folder = root + "/" + std::to_string(node);
        std::string properties;
        if (!Paths::readFile(folder + "/properties", &properties))
            continue;
        std::vector<std::string> banks;
        for (const int bank : numbered(folder + "/mem_banks"))
            if (std::string text; Paths::readFile(folder + "/mem_banks/" + std::to_string(bank) + "/properties", &text))
                banks.push_back(std::move(text));
        if (std::optional<GpuRow> row = ofKfdNode(properties, banks))
            rows.push_back(std::move(*row));
    }
    return rows;
}
#endif

} // namespace Gpus
} // namespace nibbler
