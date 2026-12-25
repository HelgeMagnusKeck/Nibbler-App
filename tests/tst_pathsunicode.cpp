#define NIBBLER_TEST_SUITE "TestPathsUnicode"
#include "NibblerTest.h"
#include "TempDir.h"

#include "core/logging/LogCategories.h"
#include "core/logging/LogManager.h"
#include "core/settings/DatabaseManager.h"
#include "core/utils/Paths.h"
#include "core/utils/StringUtils.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

using namespace nibbler;
using nibbler::test::TempDir;

// Paths, the settings database and the log under folders named in other
// scripts than the Latin alphabet's: what a Windows account such as Jürgen,
// Łukasz or Влад puts into every path the application has.
//
// On Windows a narrow string means the ANSI code page to the C runtime and
// to std::filesystem, and UTF-8 to ImGui and SQLite. Left at that, a
// profile folder with an umlaut would never open the settings database,
// and one the code page has no bytes for would throw out of Paths before
// there was a window. The manifest makes the code page UTF-8
// (packaging/windows/Nibbler.manifest, which this executable has too), and
// Paths converts explicitly for a Windows that ignores it. The cases hold
// either way: with the manifest, and in a copy of this executable whose
// manifest asks for a legacy code page instead.
//
// The names are written as escapes: the compiler reads a source file in the
// ANSI code page of the machine it runs on.
//
// On Linux a name is its UTF-8 bytes all the way down, and there is no code
// page: the same names, the database and the log are checked there, the
// code page's cases are Windows' alone.

namespace {

struct Name {
    const char* label;   // the row, in ASCII
    std::string utf8;
};

const std::vector<Name>& names()
{
    static const std::vector<Name> list = {
        { "Juergen", "J\xC3\xBCrgen" },
        { "Lukasz", "\xC5\x81ukasz" },
        { "Vlad", "\xD0\x92\xD0\xBB\xD0\xB0\xD0\xB4" },
        // "UI プリセット": Japanese, with a space in it.
        { "Japanese", "UI \xE3\x83\x97\xE3\x83\xAA\xE3\x82\xBB\xE3\x83\x83\xE3\x83\x88" },
        // "UI 프리셋": Korean.
        { "Korean", "UI \xED\x94\x84\xEB\xA6\xAC\xEC\x85\x8B" },
        { "Muenchen", "M\xC3\xBCnchen" },
        // A character outside the Basic Multilingual Plane, which UTF-16
        // writes as a surrogate pair.
        { "emoji", "Probe \xF0\x9F\x98\x80" },
    };
    return list;
}

TempDir* g_dir = nullptr;
std::string g_base;

// `utf8` as the file system's name for it, converted here rather than by
// the code under test.
#ifdef _WIN32
std::filesystem::path nativePath(const std::string& utf8)
{
    const int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(),
                                           static_cast<int>(utf8.size()), nullptr, 0);
    std::wstring wide(static_cast<size_t>(length > 0 ? length : 0), L'\0');
    if (length > 0)
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(),
                            static_cast<int>(utf8.size()), wide.data(), length);
    return std::filesystem::path(wide);
}
#else
std::filesystem::path nativePath(const std::string& utf8)
{
    return std::filesystem::path(utf8);
}
#endif

// The names in `folder`, as the file system has them, in UTF-8.
std::vector<std::string> namesOnDisk(const std::string& folder)
{
    std::vector<std::string> found;
    std::error_code error;
    for (const auto& entry : std::filesystem::directory_iterator(nativePath(folder), error)) {
#ifndef _WIN32
        found.push_back(entry.path().filename().native());
#else
        const std::wstring wide = entry.path().filename().native();
        const int length = WideCharToMultiByte(CP_UTF8, 0, wide.data(),
                                               static_cast<int>(wide.size()), nullptr, 0,
                                               nullptr, nullptr);
        std::string name(static_cast<size_t>(length > 0 ? length : 0), '\0');
        if (length > 0)
            WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()),
                                name.data(), length, nullptr, nullptr);
        found.push_back(name);
#endif
    }
    return found;
}

// The size of the file at `utf8`, read with the test's own conversion;
// -1 where there is none.
long long fileSize(const std::string& utf8)
{
    std::error_code error;
    const auto size = std::filesystem::file_size(nativePath(utf8), error);
    return error ? -1 : static_cast<long long>(size);
}

#ifdef _WIN32
// The system's ANSI code page, which GetACP() answers only without the
// manifest.
UINT systemCodePage()
{
    DWORD value = 0;
    GetLocaleInfoEx(LOCALE_NAME_SYSTEM_DEFAULT, LOCALE_IDEFAULTANSICODEPAGE | LOCALE_RETURN_NUMBER,
                    reinterpret_cast<LPWSTR>(&value), sizeof(value) / sizeof(WCHAR));
    return value;
}

// `utf8` in `codePage`, a legacy one; empty when it has no bytes for it.
std::string inCodePage(const std::string& utf8, UINT codePage)
{
    if (codePage == CP_UTF8)
        return {};
    const std::wstring wide = nativePath(utf8).native();
    BOOL usedDefault = FALSE;
    const int length = WideCharToMultiByte(codePage, WC_NO_BEST_FIT_CHARS, wide.data(),
                                           static_cast<int>(wide.size()), nullptr, 0, nullptr,
                                           &usedDefault);
    if (length <= 0 || usedDefault)
        return {};
    std::string bytes(static_cast<size_t>(length), '\0');
    WideCharToMultiByte(codePage, WC_NO_BEST_FIT_CHARS, wide.data(),
                        static_cast<int>(wide.size()), bytes.data(), length, nullptr, &usedDefault);
    return usedDefault ? std::string() : bytes;
}
#endif

void checkFolderAndFile(const Name& name)
{
    NIBBLER_DATA_ROW(name.label);

    const std::string folder = g_base + "/files/" + name.utf8;
    NIBBLER_VERIFY(Paths::makePath(folder));
    std::error_code fsError;
    NIBBLER_VERIFY(std::filesystem::is_directory(nativePath(folder), fsError));

    const std::string file = folder + "/" + name.utf8 + ".json";
    const std::string data = "{ \"name\": \"" + name.utf8 + "\" }";
    std::string error;
    NIBBLER_VERIFY(Paths::writeFileAtomically(file, data, &error));
    NIBBLER_COMPARE(error, std::string());
    NIBBLER_VERIFY(Paths::isFile(file));
    NIBBLER_COMPARE(fileSize(file), static_cast<long long>(data.size()));

    std::string read;
    NIBBLER_VERIFY(Paths::readFile(file, &read));
    NIBBLER_COMPARE(read, data);

    // Written under its own name, not the ANSI code page's reading of it.
    NIBBLER_COMPARE(namesOnDisk(folder), std::vector<std::string>{ name.utf8 + ".json" });

    NIBBLER_COMPARE(Paths::fileName(file), name.utf8 + ".json");
    NIBBLER_COMPARE(Paths::parentDir(file), folder);
    NIBBLER_COMPARE(Paths::fromFsPath(Paths::toFsPath(file)), file);

    // Replaced in place, as a second save is.
    NIBBLER_VERIFY(Paths::writeFileAtomically(file, data + "\n", &error));
    NIBBLER_COMPARE(fileSize(file), static_cast<long long>(data.size() + 1));

    // The C runtime's own way in, which libraries open their files by.
    std::FILE* opened = Paths::openFile(folder + "/" + name.utf8 + ".log", "ab");
    NIBBLER_VERIFY(opened != nullptr);
    std::fputs("line\n", opened);
    std::fclose(opened);
    NIBBLER_COMPARE(fileSize(folder + "/" + name.utf8 + ".log"), 5LL);
}

void checkDatabase(const Name& name)
{
    NIBBLER_DATA_ROW(name.label);

    // Where SettingsManager puts it under a profile of that name.
    const std::string dbPath =
        g_base + "/profiles/" + name.utf8 + "/AppData/Roaming/Nibbler/settings.db";
    {
        DatabaseManager db;
        NIBBLER_VERIFY(db.open(dbPath));
        NIBBLER_VERIFY(db.setValue("Settings/Test/name", name.utf8, "Settings", "string"));
    }
    std::error_code error;
    NIBBLER_VERIFY(std::filesystem::is_regular_file(nativePath(dbPath), error));

    DatabaseManager reopened;
    NIBBLER_VERIFY(reopened.open(dbPath));
    NIBBLER_COMPARE(toString(reopened.getValue("Settings/Test/name", "string")), name.utf8);
}

void checkHomeHidden(const Name& name)
{
    NIBBLER_DATA_ROW(name.label);

    const std::string home = Paths::home();
    const std::string tail = "/Documents/Some Folder/" + name.utf8 + ".json";
    NIBBLER_COMPARE(loggablePath(home + tail), "~" + tail);
    // Inside a message, as the system puts it.
    NIBBLER_COMPARE(loggablePath("cannot open " + home + tail + " (missing)"),
                  "cannot open ~" + tail + " (missing)");
    NIBBLER_COMPARE(loggablePath("cannot open " + Paths::toNative(home + tail)),
                  "cannot open ~" + Paths::toNative(tail));
}

// The folder made for each name by the init, with the test's own
// conversion rather than by Paths, for the case that finds it by another
// spelling of its name.
std::string givenFolder(const std::string& name)
{
    return g_base + "/given/" + name;
}

} // namespace

NIBBLER_INIT_TEST_CASE()
{
    g_dir = new TempDir("nibbler-paths-unicode");
    NIBBLER_VERIFY(g_dir->isValid());
    g_base = Paths::fromFsPath(Paths::toFsPath(g_dir->path()));
    for (const Name& name : names()) {
        const std::filesystem::path folder = nativePath(givenFolder(name.utf8));
        std::error_code error;
        std::filesystem::create_directories(folder, error);
    }
    // The home stays the account running the test: Windows takes the
    // profile folder from the registry, not from the environment, so it
    // cannot be pointed at a folder of one of these names from here.
}

NIBBLER_CLEANUP_TEST_CASE()
{
    delete g_dir;
    g_dir = nullptr;
}

NIBBLER_TEST_CASE(foldersAndFilesKeepTheirNames)
{
    for (const Name& name : names())
        checkFolderAndFile(name);
}

// A file read again and again by another thread, as a page does with the
// state a job writes: each write goes through all the same.
NIBBLER_TEST_CASE(aFileBeingReadIsReplaced)
{
    const std::string path = g_base + "/read-while-written.json";
    NIBBLER_VERIFY(Paths::writeFileAtomically(path, std::string(4000, '0')));
    std::atomic<bool> done { false };
    std::thread reader([&] {
        std::string text;
        while (!done) {
            Paths::readFile(path, &text);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    });
    int failed = 0;
    for (int i = 0; i < 200; ++i)
        if (!Paths::writeFileAtomically(path, std::string(4000, static_cast<char>('a' + i % 26))))
            ++failed;
    done = true;
    reader.join();
    NIBBLER_COMPARE(failed, 0);
    std::string text;
    NIBBLER_VERIFY(Paths::readFile(path, &text));
    NIBBLER_COMPARE(text, std::string(4000, static_cast<char>('a' + 199 % 26)));
}

NIBBLER_TEST_CASE(theDatabaseOpensWritesAndReopens)
{
    for (const Name& name : names())
        checkDatabase(name);
}

NIBBLER_TEST_CASE(theLogIsWrittenUnderAnyName)
{
    // Lukasz: the name the ANSI code page of a Western Windows has no bytes
    // for.
    const std::string logs = g_base + "/profiles/\xC5\x81ukasz/AppData/Roaming/Nibbler/logs";
    {
        // Errors, which pass whatever level a run before left the log at.
        LogManager logger;
        // Before the file: kept, and written once it is open.
        logCritical(lcSettings) << "before the file," << "\xC5\x81ukasz";
        NIBBLER_VERIFY(logger.initialize(logs));
        logCritical(lcApp) << "after the file," << "\xD0\x92\xD0\xBB\xD0\xB0\xD0\xB4";
        NIBBLER_COMPARE(logger.logFilePath(), Paths::toNative(logs + "/nibbler.log"));
    }
    std::string text;
    NIBBLER_VERIFY(Paths::readFile(logs + "/nibbler.log", &text));
    NIBBLER_VERIFY(text.find("before the file, \xC5\x81ukasz") != std::string::npos);
    NIBBLER_VERIFY(text.find("after the file, \xD0\x92\xD0\xBB\xD0\xB0\xD0\xB4") != std::string::npos);
    NIBBLER_COMPARE(namesOnDisk(logs), std::vector<std::string>{ "nibbler.log" });
}

NIBBLER_TEST_CASE(loggablePathHidesTheHomeAnywhere)
{
    const std::string home = Paths::home();
    NIBBLER_VERIFY(!home.empty());
    NIBBLER_VERIFY(isValidUtf8(home));
    for (const Name& name : names())
        checkHomeHidden(name);
    // A longer folder name beginning with the home's is another's.
    NIBBLER_COMPARE(loggablePath(home + "x/notes.txt"), home + "x/notes.txt");
    NIBBLER_COMPARE(loggablePath(home), std::string("~"));
}

NIBBLER_TEST_CASE(textInTheCodePageReadsAsUtf8)
{
    for (const Name& name : names())
        NIBBLER_COMPARE(Paths::asUtf8(name.utf8), name.utf8);

    // No UTF-8 at all: still UTF-8 out, whatever the system's code page
    // makes of it.
    NIBBLER_VERIFY(isValidUtf8(Paths::asUtf8("\xFF\xFE\x80 \xC3")));
    NIBBLER_VERIFY(isValidUtf8(Paths::asUtf8("\xED\xA0\x80")));   // a surrogate, encoded

    // "München" in Windows-1252, as a narrow string has it on a Western
    // Windows that ignores the manifest. On Linux no code page reads it:
    // still UTF-8 out, with U+FFFD for the byte.
    const std::string legacy = "M\xFCnchen";
    const std::string utf8 = "M\xC3\xBCnchen";
#ifdef _WIN32
    const bool western = systemCodePage() == 1252;
#else
    const bool western = false;
    NIBBLER_COMPARE(Paths::asUtf8(legacy), std::string("M\xEF\xBF\xBDnchen"));
#endif
    if (western)
        NIBBLER_COMPARE(Paths::asUtf8(legacy), utf8);
    else
        NIBBLER_VERIFY(isValidUtf8(Paths::asUtf8(legacy)));

    // Through the database, and on into JSON, which throws on text that
    // is not UTF-8 when it writes.
    DatabaseManager db;
    NIBBLER_VERIFY(db.open(g_base + "/legacy/settings.db"));
    NIBBLER_VERIFY(db.setValue("Settings/Test/legacy", legacy, "Settings", "string"));
    const Variant value = db.getValue("Settings/Test/legacy", "string");
    NIBBLER_VERIFY(isValidUtf8(toString(value)));
    if (western)
        NIBBLER_COMPARE(toString(value), utf8);
    const VariantMap all = db.getAll();
    NIBBLER_VERIFY(isValidUtf8(toString(valueOf(all, "Settings/Test/legacy"))));
    VariantMap document = VariantMap::object();
    document["name"] = value;
    NIBBLER_VERIFY(!document.dump().empty());
}

#ifdef _WIN32
NIBBLER_TEST_CASE(aNameInTheCodePageFindsItsFolder)
{
    // A path in the system's code page -- argv or the environment on a
    // Windows that ignores the manifest -- names the folder the UTF-8 one
    // does.
    int tried = 0;
    for (const Name& name : names()) {
        const std::string legacy = inCodePage(name.utf8, systemCodePage());
        if (legacy.empty() || legacy == name.utf8)
            continue;
        ++tried;
        const std::string folder = givenFolder(legacy);
        std::error_code error;
        NIBBLER_VERIFY(std::filesystem::is_directory(Paths::toFsPath(folder), error));
        NIBBLER_COMPARE(Paths::fileName(folder), name.utf8);
    }
    if (tried == 0)
        NIBBLER_SKIP("the system's code page spells none of the names differently");
}
#endif

NIBBLER_TEST_CASE(nothingThrowsForTextThatIsNoName)
{
    // Neither UTF-8 nor, in some code pages, anything at all. Each call
    // answers, whatever it answers: none of them may throw.
    const std::vector<std::string> broken = {
        "\xFF\xFE", "\xED\xA0\x80", "\x81", "\xC3", "\xE3\x83",
    };
    const std::string folder = g_base + "/broken/";
    for (const std::string& text : broken) {
        const std::string path = folder + text;
        NIBBLER_VERIFY(!Paths::isFile(path + ".missing"));
        std::string read;
        NIBBLER_VERIFY(!Paths::readFile(path + ".missing", &read));
        (void)Paths::makePath(path);
        (void)Paths::isFile(path);
        (void)Paths::fileName(path);
        (void)Paths::parentDir(path);
        (void)Paths::toFsPath(path);
        (void)Paths::openFile(path + ".missing", "rb");
        NIBBLER_VERIFY(isValidUtf8(Paths::asUtf8(path)));
    }
#ifdef _WIN32
    // A file name with an unpaired surrogate, which NTFS allows and UTF-8
    // cannot spell: no name rather than a wrong one.
    NIBBLER_COMPARE(Paths::fromFsPath(std::filesystem::path(L"a\xD800" L"b")), std::string());
#endif
}
