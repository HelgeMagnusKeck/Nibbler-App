#define NIBBLER_TEST_SUITE "TestVerifiedCache"
#include "NibblerTest.h"
#include "TempDir.h"

#include "core/utils/Paths.h"
#include "core/utils/WideString.h"
#include "server/VerifiedCache.h"

#include <nlohmann/json.hpp>

#include <string>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

using namespace nibbler;
using nibbler::test::TempDir;

namespace {

const std::string kSha = "62812584d0cb5a1824a8141d7996cd546a97df952fe785a8e6e0c07e96a0801f";
const std::string kOtherSha = "5c2bc46f42e4836af9ee2988d58f532e0ede9373112c968990c3d8aa89870417";

std::string pathIn(const TempDir& dir, const std::string& name)
{
    return Paths::fromFsPath(Paths::toFsPath(dir.filePath(name)));
}

#ifdef _WIN32
// Sets the file's last write time, in FILETIME units.
bool setWriteTime(const std::string& path, uint64_t fileTime)
{
    HANDLE h = CreateFileW(toWide(path).c_str(), FILE_WRITE_ATTRIBUTES,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE)
        return false;
    FILETIME ft;
    ft.dwLowDateTime = static_cast<DWORD>(fileTime & 0xffffffffu);
    ft.dwHighDateTime = static_cast<DWORD>(fileTime >> 32);
    const bool ok = SetFileTime(h, nullptr, nullptr, &ft) != 0;
    CloseHandle(h);
    return ok;
}

uint64_t fileTimeOf(int year, int month, int day, int hour, int minute, int second)
{
    SYSTEMTIME st = {};
    st.wYear = static_cast<WORD>(year);
    st.wMonth = static_cast<WORD>(month);
    st.wDay = static_cast<WORD>(day);
    st.wHour = static_cast<WORD>(hour);
    st.wMinute = static_cast<WORD>(minute);
    st.wSecond = static_cast<WORD>(second);
    FILETIME ft = {};
    SystemTimeToFileTime(&st, &ft);
    return (static_cast<uint64_t>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
}
#else
// 2024-01-01 00:00:00 UTC, in seconds since 1970 and as a FILETIME.
constexpr int64_t kNewYear2024 = 1704067200;
constexpr uint64_t kNewYear2024FileTime = 133485408000000000ull;

// Sets the file's modification time to the nanosecond.
bool setWriteTime(const std::string& path, int64_t seconds, long nanoseconds)
{
    const timespec times[2] = { { 0, UTIME_OMIT }, { static_cast<time_t>(seconds), nanoseconds } };
    return utimensat(AT_FDCWD, path.c_str(), times, 0) == 0;
}
#endif

} // namespace

// .NET ticks and FILETIMEs: the epoch of the one in the other, and a known
// date in both. DateTime(2024, 1, 1, 0, 0, 0, Utc).Ticks is
// 638396640000000000.
NIBBLER_TEST_CASE(ticksConvertBothWays)
{
    NIBBLER_COMPARE(VerifiedCache::ticksFromFileTime(0), int64_t(504911232000000000));
#ifdef _WIN32
    const uint64_t newYear = fileTimeOf(2024, 1, 1, 0, 0, 0);
#else
    const uint64_t newYear = kNewYear2024FileTime;
#endif
    NIBBLER_COMPARE(newYear, uint64_t(133485408000000000));
    NIBBLER_COMPARE(VerifiedCache::ticksFromFileTime(newYear), int64_t(638396640000000000));
    NIBBLER_COMPARE(VerifiedCache::fileTimeFromTicks(638396640000000000), newYear);
    // To the 100 ns.
    NIBBLER_COMPARE(VerifiedCache::ticksFromFileTime(newYear + 1234567),
                    int64_t(638396640001234567));
}

#ifdef _WIN32
// A file's stamp is its size and last write time, read as the installer
// reads them.
NIBBLER_TEST_CASE(stampReadsSizeAndWriteTime)
{
    TempDir dir("nibbler-cache");
    const std::string path = pathIn(dir, "a.bin");
    NIBBLER_VERIFY(Paths::writeFileAtomically(path, std::string(2072, 'x')));
    const uint64_t when = fileTimeOf(2024, 1, 1, 0, 0, 0) + 7;
    NIBBLER_VERIFY(setWriteTime(path, when));

    int64_t size = 0;
    int64_t ticks = 0;
    NIBBLER_VERIFY(VerifiedCache::stamp(path, &size, &ticks));
    NIBBLER_COMPARE(size, int64_t(2072));
    NIBBLER_COMPARE(ticks, int64_t(638396640000000007));

    NIBBLER_VERIFY(!VerifiedCache::stamp(path + ".missing", &size, &ticks));
    const std::string folder = Paths::fromFsPath(Paths::toFsPath(dir.path()));
    NIBBLER_VERIFY(!VerifiedCache::stamp(folder, &size, &ticks));
}
#else
// A file's stamp as install.sh records it: its size, and its modification
// time as `stat -L -c %.9Y` writes it, seconds and nine digits; ticks
// besides, as on Windows.
NIBBLER_TEST_CASE(stampReadsSizeAndWriteTime)
{
    TempDir dir("nibbler-cache");
    const std::string path = pathIn(dir, "a.bin");
    NIBBLER_VERIFY(Paths::writeFileAtomically(path, std::string(2072, 'x')));
    NIBBLER_VERIFY(setWriteTime(path, kNewYear2024, 700));

    int64_t size = 0;
    int64_t ticks = 0;
    NIBBLER_VERIFY(VerifiedCache::stamp(path, &size, &ticks));
    NIBBLER_COMPARE(size, int64_t(2072));
    NIBBLER_COMPARE(ticks, int64_t(638396640000000007));

    std::string sizeText;
    std::string mtime;
    NIBBLER_VERIFY(VerifiedCache::stampText(path, &sizeText, &mtime));
    NIBBLER_COMPARE(sizeText, std::string("2072"));
    NIBBLER_COMPARE(mtime, std::string("1704067200.000000700"));

    // Through a link, the file it points to.
    const std::string link = pathIn(dir, "link.bin");
    NIBBLER_VERIFY(symlink(path.c_str(), link.c_str()) == 0);
    NIBBLER_VERIFY(VerifiedCache::stampText(link, &sizeText, &mtime));
    NIBBLER_COMPARE(sizeText, std::string("2072"));
    NIBBLER_COMPARE(mtime, std::string("1704067200.000000700"));

    NIBBLER_VERIFY(!VerifiedCache::stamp(path + ".missing", &size, &ticks));
    NIBBLER_VERIFY(!VerifiedCache::stampText(path + ".missing", &sizeText, &mtime));
    const std::string folder = Paths::fromFsPath(Paths::toFsPath(dir.path()));
    NIBBLER_VERIFY(!VerifiedCache::stamp(folder, &size, &ticks));
    NIBBLER_VERIFY(!VerifiedCache::stampText(folder, &sizeText, &mtime));
}

// What install.sh's json.dump writes is read, and an entry it made vouches
// for the file it names.
NIBBLER_TEST_CASE(readsInstallShOutput)
{
    TempDir dir("nibbler-cache");
    const std::string path = pathIn(dir, "config.json");
    NIBBLER_VERIFY(Paths::writeFileAtomically(path, std::string(2072, 'c')));
    NIBBLER_VERIFY(setWriteTime(path, 1748779200, 123456789));
    VerifiedCache cache;
    NIBBLER_VERIFY(cache.parse("{\n  \"dflash2/config.json\": {\n    \"size\": \"2072\",\n"
                               "    \"mtime\": \"1748779200.123456789\",\n    \"sha256\": \"" + kSha + "\"\n  }\n}\n"));
    NIBBLER_VERIFY(cache.isVerified("dflash2/config.json", path, kSha));
    NIBBLER_VERIFY(setWriteTime(path, 1748779200, 123456788));
    NIBBLER_VERIFY(!cache.isVerified("dflash2/config.json", path, kSha));
}
#endif

// What Windows PowerShell 5.1's ConvertTo-Json writes, with a byte-order
// mark and CRLF; numbers where strings belong are read too, entries that
// are not objects skipped.
NIBBLER_TEST_CASE(readsPowerShellOutputLeniently)
{
    const std::string text =
        "\xEF\xBB\xBF{\r\n"
        "    \"dflash2/config.json\":  {\r\n"
        "                                \"size\":  \"2072\",\r\n"
        "                                \"mtime\":  \"638396640000000007\",\r\n"
        "                                \"sha256\":  \"" + kSha + "\"\r\n"
        "                            },\r\n"
        "    \"w4/dense.safetensors\":  {\r\n"
        "                                \"size\":  764667344,\r\n"
        "                                \"mtime\":  638396640000000000,\r\n"
        "                                \"sha256\":  \"" + kOtherSha + "\"\r\n"
        "                            },\r\n"
        "    \"broken\":  \"not an entry\"\r\n"
        "}\r\n";
    VerifiedCache cache;
    NIBBLER_VERIFY(cache.parse(text));
    NIBBLER_COMPARE(cache.size(), size_t(2));
    const VerifiedCache::Entry* draft = cache.entry("dflash2/config.json");
    NIBBLER_VERIFY(draft != nullptr);
    NIBBLER_COMPARE(draft->size, std::string("2072"));
    NIBBLER_COMPARE(draft->mtime, std::string("638396640000000007"));
    NIBBLER_COMPARE(draft->sha256, kSha);
    const VerifiedCache::Entry* dense = cache.entry("w4/dense.safetensors");
    NIBBLER_VERIFY(dense != nullptr);
    NIBBLER_COMPARE(dense->size, std::string("764667344"));
    NIBBLER_COMPARE(dense->mtime, std::string("638396640000000000"));
    NIBBLER_VERIFY(!cache.contains("broken"));

    // PowerShell 7's layout, and an empty object, read as well.
    NIBBLER_VERIFY(cache.parse("{\n  \"a/b\": {\n    \"size\": \"1\",\n    \"mtime\": \"2\",\n"
                               "    \"sha256\": \"" + kSha + "\"\n  }\n}\n"));
    NIBBLER_COMPARE(cache.size(), size_t(1));
    NIBBLER_VERIFY(cache.parse("{}"));
    NIBBLER_VERIFY(cache.isEmpty());

    // Not JSON: an empty cache, and the caller told.
    NIBBLER_VERIFY(!cache.parse("{ \"a/b\": "));
    NIBBLER_VERIFY(cache.isEmpty());
}

// An entry vouches for a file only while hash, size and write time are
// all exactly the recorded ones -- the installer's Test-Cached.
NIBBLER_TEST_CASE(onlyAnExactMatchIsVerified)
{
    TempDir dir("nibbler-cache");
    const std::string path = pathIn(dir, "config.json");
    NIBBLER_VERIFY(Paths::writeFileAtomically(path, std::string(2072, 'c')));
#ifdef _WIN32
    const uint64_t when = fileTimeOf(2025, 6, 1, 12, 0, 0);
    NIBBLER_VERIFY(setWriteTime(path, when));
#else
    // 2025-06-01 12:00:00 UTC.
    const int64_t when = 1748779200;
    NIBBLER_VERIFY(setWriteTime(path, when, 0));
#endif

    VerifiedCache cache;
    NIBBLER_VERIFY(!cache.isVerified("dflash2/config.json", path, kSha));
    NIBBLER_VERIFY(cache.markVerified("dflash2/config.json", path, kSha));
    NIBBLER_VERIFY(cache.isVerified("dflash2/config.json", path, kSha));
    NIBBLER_COMPARE(cache.entry("dflash2/config.json")->size, std::string("2072"));
#ifdef _WIN32
    NIBBLER_COMPARE(cache.entry("dflash2/config.json")->mtime,
                    std::to_string(VerifiedCache::ticksFromFileTime(when)));
#else
    NIBBLER_COMPARE(cache.entry("dflash2/config.json")->mtime, std::string("1748779200.000000000"));
#endif

    // Case aside, as PowerShell's hashtable and -eq have it.
    NIBBLER_VERIFY(cache.isVerified("DFlash2/Config.json", path, kSha));
    std::string upper = kSha;
    for (char& c : upper)
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    NIBBLER_VERIFY(cache.isVerified("dflash2/config.json", path, upper));

    // Another hash asked for.
    NIBBLER_VERIFY(!cache.isVerified("dflash2/config.json", path, kOtherSha));
    // Another key.
    NIBBLER_VERIFY(!cache.isVerified("qwen4-nvfp4/config.json", path, kSha));
#ifdef _WIN32
    // The write time one tick on.
    NIBBLER_VERIFY(setWriteTime(path, when + 1));
    NIBBLER_VERIFY(!cache.isVerified("dflash2/config.json", path, kSha));
    NIBBLER_VERIFY(setWriteTime(path, when));
    NIBBLER_VERIFY(cache.isVerified("dflash2/config.json", path, kSha));
    // The size changed, the time put back.
    NIBBLER_VERIFY(Paths::writeFileAtomically(path, std::string(2073, 'c')));
    NIBBLER_VERIFY(setWriteTime(path, when));
    NIBBLER_VERIFY(!cache.isVerified("dflash2/config.json", path, kSha));
    // Gone.
    NIBBLER_VERIFY(DeleteFileW(toWide(path).c_str()));
#else
    // The write time one nanosecond on.
    NIBBLER_VERIFY(setWriteTime(path, when, 1));
    NIBBLER_VERIFY(!cache.isVerified("dflash2/config.json", path, kSha));
    NIBBLER_VERIFY(setWriteTime(path, when, 0));
    NIBBLER_VERIFY(cache.isVerified("dflash2/config.json", path, kSha));
    // The size changed, the time put back.
    NIBBLER_VERIFY(Paths::writeFileAtomically(path, std::string(2073, 'c')));
    NIBBLER_VERIFY(setWriteTime(path, when, 0));
    NIBBLER_VERIFY(!cache.isVerified("dflash2/config.json", path, kSha));
    // Gone.
    NIBBLER_VERIFY(unlink(path.c_str()) == 0);
#endif
    NIBBLER_VERIFY(!cache.isVerified("dflash2/config.json", path, kSha));
    NIBBLER_VERIFY(!cache.markVerified("dflash2/config.json", path, kSha));
}

// A file that may be one of several versions (ModelFile::digests()): the
// entry vouches for it where the hash it records is any of them, with
// size and write time as exactly as for one; none of them, or a file
// changed since, and it does not.
NIBBLER_TEST_CASE(anyOfSeveralVersionsIsVerified)
{
    TempDir dir("nibbler-cache");
    const std::string path = pathIn(dir, "model.safetensors");
    NIBBLER_VERIFY(Paths::writeFileAtomically(path, std::string(4096, 'm')));
    const std::string third(64, 'e');

    VerifiedCache cache;
    NIBBLER_VERIFY(!cache.isVerified("m/model.safetensors", path, std::vector<std::string> { kSha, kOtherSha }));
    // Recorded as the second version.
    NIBBLER_VERIFY(cache.markVerified("m/model.safetensors", path, kOtherSha));
    NIBBLER_VERIFY(cache.isVerified("m/model.safetensors", path, std::vector<std::string> { kSha, kOtherSha }));
    NIBBLER_VERIFY(cache.isVerified("m/model.safetensors", path, std::vector<std::string> { kOtherSha }));
    // As one hash asked for: the one recorded only.
    NIBBLER_VERIFY(!cache.isVerified("m/model.safetensors", path, kSha));
    NIBBLER_VERIFY(cache.isVerified("m/model.safetensors", path, kOtherSha));
    // None of them; nothing; an empty hash among them matches nothing.
    NIBBLER_VERIFY(!cache.isVerified("m/model.safetensors", path, std::vector<std::string> { kSha, third }));
    NIBBLER_VERIFY(!cache.isVerified("m/model.safetensors", path, std::vector<std::string>()));
    NIBBLER_VERIFY(!cache.isVerified("m/model.safetensors", path, std::vector<std::string> { std::string() }));
    // Another key.
    NIBBLER_VERIFY(!cache.isVerified("m/other.safetensors", path, std::vector<std::string> { kSha, kOtherSha }));
    // The file changed: no longer, whatever the versions.
    NIBBLER_VERIFY(Paths::writeFileAtomically(path, std::string(4097, 'm')));
    NIBBLER_VERIFY(!cache.isVerified("m/model.safetensors", path, std::vector<std::string> { kSha, kOtherSha }));
}

// Written as the installer writes it: keys sorted, every value a string,
// the fields in its order, CRLF; and read back the same.
NIBBLER_TEST_CASE(savesSortedStringsAndReadsThemBack)
{
    TempDir dir("nibbler-cache");
    const std::string a = pathIn(dir, "a.bin");
    const std::string b = pathIn(dir, "b.bin");
    NIBBLER_VERIFY(Paths::writeFileAtomically(a, "aaaa"));
    NIBBLER_VERIFY(Paths::writeFileAtomically(b, "bbbbbbbb"));

    VerifiedCache cache;
    NIBBLER_VERIFY(cache.markVerified("w4/b.bin", b, kSha));
    NIBBLER_VERIFY(cache.markVerified("dflash2/a.bin", a, kSha));
    const std::string file = pathIn(dir, ".verified.json");
    NIBBLER_VERIFY(cache.save(file));

    std::string text;
    NIBBLER_VERIFY(Paths::readFile(file, &text));
#ifdef _WIN32
    NIBBLER_VERIFY(text.find("\r\n") != std::string::npos);
    NIBBLER_VERIFY(text.size() >= 2 && text.substr(text.size() - 2) == "\r\n");
#else
    // LF, as install.sh writes it.
    NIBBLER_VERIFY(text.find('\r') == std::string::npos);
    NIBBLER_VERIFY(!text.empty() && text.back() == '\n');
#endif
    const nlohmann::ordered_json json = nlohmann::ordered_json::parse(text);
    NIBBLER_VERIFY(json.is_object());
    NIBBLER_COMPARE(json.size(), size_t(2));
    auto it = json.begin();
    NIBBLER_COMPARE(it.key(), std::string("dflash2/a.bin"));
    NIBBLER_VERIFY(it.value()["size"].is_string());
    NIBBLER_VERIFY(it.value()["mtime"].is_string());
    NIBBLER_COMPARE(it.value()["size"].get<std::string>(), std::string("4"));
    auto field = it.value().begin();
    NIBBLER_COMPARE(field.key(), std::string("size"));
    ++field;
    NIBBLER_COMPARE(field.key(), std::string("mtime"));
    ++field;
    NIBBLER_COMPARE(field.key(), std::string("sha256"));
    ++it;
    NIBBLER_COMPARE(it.key(), std::string("w4/b.bin"));

    VerifiedCache read;
    NIBBLER_VERIFY(read.load(file));
    NIBBLER_COMPARE(read.keys(), cache.keys());
    NIBBLER_VERIFY(read.isVerified("w4/b.bin", b, kSha));
    NIBBLER_VERIFY(read.isVerified("dflash2/a.bin", a, kSha));

    // An empty cache is "{}", as the installer's is.
    VerifiedCache none;
#ifdef _WIN32
    NIBBLER_COMPARE(none.toJson(), std::string("{}\r\n"));
#else
    NIBBLER_COMPARE(none.toJson(), std::string("{}\n"));
#endif

    // No file is an empty cache; a file that is not JSON too, but says so.
    VerifiedCache missing;
    NIBBLER_VERIFY(missing.load(file + ".missing"));
    NIBBLER_VERIFY(missing.isEmpty());
    NIBBLER_VERIFY(Paths::writeFileAtomically(file, "not json"));
    NIBBLER_VERIFY(!missing.load(file));
    NIBBLER_VERIFY(missing.isEmpty());
}

// prune() keeps only the keys given, matched as the installer matches
// them: case aside, either separator.
NIBBLER_TEST_CASE(pruneKeepsOnlyKnownKeys)
{
    VerifiedCache cache;
    NIBBLER_VERIFY(cache.parse(R"({
        "m/a.safetensors": {"size": "1", "mtime": "2", "sha256": "x"},
        "M/B.safetensors": {"size": "1", "mtime": "2", "sha256": "x"},
        "m\\c.safetensors": {"size": "1", "mtime": "2", "sha256": "x"},
        "old/gone.safetensors": {"size": "1", "mtime": "2", "sha256": "x"}
    })"));
    NIBBLER_COMPARE(cache.size(), size_t(4));
    const int removed = cache.prune({ "m/a.safetensors", "m/b.safetensors", "m/c.safetensors" });
    NIBBLER_COMPARE(removed, 1);
    NIBBLER_COMPARE(cache.size(), size_t(3));
    NIBBLER_VERIFY(!cache.contains("old/gone.safetensors"));
    NIBBLER_VERIFY(cache.contains("m/b.safetensors"));

    cache.remove("m/A.safetensors");
    NIBBLER_VERIFY(!cache.contains("m/a.safetensors"));
}
