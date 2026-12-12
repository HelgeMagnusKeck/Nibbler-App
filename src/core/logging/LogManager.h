#pragma once

#include "LogCategories.h"

#include <atomic>
#include <cstdio>
#include <mutex>
#include <string>

namespace nibbler {

// The log file, logs/nibbler.log in the app data folder (Paths::appData()),
// which receives every line the category macros produce, from any thread.
//
// Call sites do not talk to this class. They use the macros through a
// category -- logInfo(lcApp) and friends, see LogCategories.h -- and
// logMessage() brings the result here. That keeps one way of logging
// rather than two, and gives every line a category worth filtering on.
//
// The file-side severity filter is setLogLevel(); the level is kept in a
// file of its own beside the settings database.
//
// Thread safety: a line is written on whichever thread logged it. One
// static mutex guards both the instance pointer and the file, so a thread
// cannot be part-way through a write while the logger is being destroyed.
class LogManager
{
public:
    enum Level { Debug = 0, Info = 1, Warn = 2, Error = 3 };

    LogManager();
    ~LogManager();

    LogManager(const LogManager&) = delete;
    LogManager& operator=(const LogManager&) = delete;

    // Opens nibbler.log in `logsDir`, creating the folder. False when the
    // file cannot be opened.
    bool initialize(const std::string& logsDir);

    // The log file's path, in Windows' separators; empty before
    // initialize() opened it.
    std::string logFilePath() const;

    // Lines below `value` are not written to the file. Kept for the next
    // run.
    void setLogLevel(int value);

    // The entry point the category macros call. Safe on any thread and
    // with no logger installed.
    static void handle(LogLevel level, const char* category, const std::string& message,
                       const char* file, int line);

private:
    // Both assume s_mutex is held.
    void writeLineLocked(int level, const std::string& category, const std::string& msg,
                         const char* file, int line);
    // Moves the file aside once it passes the size threshold. Checked on
    // every write, not only at start-up: a session that runs for days
    // would otherwise grow without any cap at all.
    void rotateIfNeededLocked();

    // The persisted level, kept in a small file beside the database:
    // the logger comes up before the settings do.
    std::string levelFilePath() const;

    static std::mutex s_mutex;
    static LogManager* s_instance;

    std::FILE* m_file = nullptr;
    std::string m_logFilePath;
    std::string m_logsDir;
    // The lines logged before initialize() opened the file, as they would
    // have been written, put into it once it is open, so that nothing
    // logged while this logger is installed is lost. Capped, so a logger
    // that never gets a file does not grow for ever.
    std::string m_pending;
    int m_pendingDropped = 0;
    // Read on every logged line from any thread.
    std::atomic<int> m_logLevel{Info};
};

} // namespace nibbler
