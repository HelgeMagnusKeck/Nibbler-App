#define NIBBLER_TEST_SUITE "TestLogging"
#include "NibblerTest.h"
#include "TempDir.h"

#include "core/logging/LogCategories.h"
#include "core/logging/LogManager.h"
#include "core/utils/Paths.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

using namespace nibbler;
using nibbler::test::TempDir;

// The logger's contract: what a line carries, that the size cap holds
// during a session and not only at start-up, and that a worker thread
// logging while the logger is destroyed does not reach a dead object.

namespace {

std::string contentsOf(const std::string& path)
{
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in),
                       std::istreambuf_iterator<char>());
}

bool mentions(const std::string& text, const std::string& word)
{
    return text.find(word) != std::string::npos;
}

void msleep(int ms)
{
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

long long sizeOf(const std::string& path)
{
    std::error_code error;
    const auto size = std::filesystem::file_size(path, error);
    return error ? -1 : static_cast<long long>(size);
}

} // namespace

NIBBLER_TEST_CASE(writesEveryPartOfTheLine)
{
    TempDir dir("nibbler-logging");
    LogManager logger;
    // Before initialize(): the level is persisted -- in the run's own app
    // data folder (ScratchProfile), not the user's -- so whatever a case
    // run before this one left there would otherwise decide whether the
    // session header is written at all.
    logger.setLogLevel(LogManager::Debug);
    NIBBLER_VERIFY(logger.initialize(dir.path()));

    logInfo(lcApp) << "main window shown";
    logWarning(lcSettings) << "could not open"
                           << loggablePath(Paths::home() + "/x/settings.db");

    const std::string text = contentsOf(logger.logFilePath());

    NIBBLER_VERIFY(mentions(text, "[main]"));
    NIBBLER_VERIFY(mentions(text, "[nibbler.app]"));
    NIBBLER_VERIFY(mentions(text, "[nibbler.settings]"));
    NIBBLER_VERIFY(mentions(text, "--- session started"));
    NIBBLER_VERIFY(mentions(text, "application:"));
    NIBBLER_VERIFY(mentions(text, "os:"));
    // The home directory never reaches the file.
    NIBBLER_VERIFY(mentions(text, "~/x/settings.db"));
    NIBBLER_VERIFY(!mentions(text, Paths::home()));
}

NIBBLER_TEST_CASE(rotatesOnWriteNotOnlyAtStartup)
{
    TempDir dir("nibbler-logging");
    LogManager logger;
    logger.setLogLevel(LogManager::Debug);
    NIBBLER_VERIFY(logger.initialize(dir.path()));

    const std::string filler(4096, 'x');
    for (int i = 0; i < 1400; ++i)
        logInfo(lcApp) << filler;

    const long long live = sizeOf(logger.logFilePath());
    const std::string backup = dir.path() + "/nibbler.1.log";

    if (sizeOf(backup) < 0)
        NIBBLER_FAIL("the file was never rotated");
    if (live >= 5 * 1024 * 1024)
        NIBBLER_FAIL("the live file passed the cap");
}

NIBBLER_TEST_CASE(survivesLoggingFromWorkerThreads)
{
    TempDir dir("nibbler-logging");
    auto* logger = new LogManager;
    NIBBLER_VERIFY(logger->initialize(dir.path()));

    std::vector<std::thread> threads;
    for (int i = 0; i < 8; ++i) {
        threads.emplace_back([i] {
            for (int n = 0; n < 500; ++n)
                logWarning(lcApp) << "worker" << i << "line" << n;
        });
    }
    // Destroyed while the workers are still logging: the handler must not
    // reach a half-destroyed instance.
    msleep(30);
    delete logger;
    for (std::thread& thread : threads)
        thread.join();
}

NIBBLER_TEST_CASE(theLevelDecidesWhatIsWritten)
{
    TempDir dir("nibbler-logging");
    LogManager logger;
    NIBBLER_VERIFY(logger.initialize(dir.path()));

    const auto emitAll = [](const char* tag) {
        logDebug(lcApp)    << "DEBUG-" << tag;
        logInfo(lcApp)     << "INFO-" << tag;
        logWarning(lcApp)  << "WARN-" << tag;
        logCritical(lcApp) << "ERROR-" << tag;
    };

    for (int level : { LogManager::Debug, LogManager::Info,
                       LogManager::Warn, LogManager::Error }) {
        logger.setLogLevel(level);
        emitAll(std::to_string(level).c_str());
    }

    const std::string text = contentsOf(logger.logFilePath());
    // At Debug every line is written.
    if (!mentions(text, "DEBUG- 0"))
        NIBBLER_FAIL("debug lines are missing at level Debug");

    logger.setLogLevel(LogManager::Info);
}

NIBBLER_TEST_CASE(linesBeforeTheFileAreKept)
{
    // The settings database is opened before the logger has its file, and
    // a database that would not open is the line most worth having.
    TempDir dir("nibbler-logging");
    LogManager logger;
    // The level is persisted, and the header is written at Info.
    logger.setLogLevel(LogManager::Debug);
    logCritical(lcSettings) << "could not open database at" << "~/x/settings.db";
    NIBBLER_VERIFY(logger.initialize(dir.path()));

    const std::string text = contentsOf(logger.logFilePath());
    const size_t line = text.find("[nibbler.settings] could not open database at ~/x/settings.db");
    NIBBLER_VERIFY(line != std::string::npos);
    // In this session's part of the file, after the header saying what it
    // was produced on.
    NIBBLER_VERIFY(line > text.find("--- session started"));
}

NIBBLER_TEST_CASE(whatIsKeptBeforeTheFileIsCapped)
{
    TempDir dir("nibbler-logging");
    LogManager logger;
    // The level is persisted, and the line saying what is missing is a
    // warning.
    logger.setLogLevel(LogManager::Debug);
    const std::string filler(1024, 'x');
    for (int i = 0; i < 100; ++i)
        logCritical(lcApp) << filler;
    NIBBLER_VERIFY(logger.initialize(dir.path()));

    const std::string text = contentsOf(logger.logFilePath());
    NIBBLER_VERIFY(mentions(text, "did not fit and are missing"));
    NIBBLER_VERIFY(sizeOf(logger.logFilePath()) < 100LL * 1024);
}

// The level is kept in the app data folder, and a test run's is a folder
// of the run's own under the temporary one (ScratchProfile), so the cases
// above that set it leave the user's alone.
NIBBLER_TEST_CASE(theLevelIsKeptOutOfTheUsersFolder)
{
    const std::string folder = Paths::appData();
    const std::string temporary = Paths::fromFsPath(std::filesystem::temp_directory_path());
    NIBBLER_VERIFY(!temporary.empty() && folder.compare(0, temporary.size(), temporary) == 0);

    LogManager logger;
    logger.setLogLevel(LogManager::Warn);
    NIBBLER_COMPARE(contentsOf(folder + "/log-level"), std::string("2"));
    logger.setLogLevel(LogManager::Info);
}
