#include "LogManager.h"

#include "core/Machine.h"
#include "core/MainThread.h"
#include "core/utils/Paths.h"
#include "core/utils/StringUtils.h"

#include <chrono>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <sstream>
#include <thread>
#include <utility>
#include <vector>

#include <imgui.h>

#ifndef _WIN32
#include <sys/utsname.h>
#endif

namespace nibbler {

namespace {
constexpr long long kRotationThresholdBytes = 5 * 1024 * 1024;
// What is kept of the lines logged before the file is open. A start-up
// writes a few dozen.
constexpr size_t kMaxPendingBytes = size_t{64} * 1024;
constexpr const char* kLogFileName = "nibbler.log";
constexpr const char* kBackupFileName = "nibbler.1.log";
constexpr const char* kLevelFileName = "log-level";

const char* levelTag(int level)
{
    switch (level) {
    case LogManager::Debug: return "DEBUG";
    case LogManager::Info:  return "INFO ";
    case LogManager::Warn:  return "WARN ";
    case LogManager::Error: return "ERROR";
    default:                return "?????";
    }
}

// Which thread a line came from: "main", or the end of another's id.
std::string threadTag()
{
    if (MainThread::isMainThread())
        return "main";
    std::ostringstream id;
    id << std::this_thread::get_id();
    const std::string full = id.str();
    return "t" + (full.size() > 4 ? full.substr(full.size() - 4) : full);
}

std::string timestamp()
{
    const auto now = std::chrono::system_clock::now();
    const std::time_t seconds = std::chrono::system_clock::to_time_t(now);
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                        now.time_since_epoch()).count() % 1000;
    std::tm local {};
#ifdef _WIN32
    localtime_s(&local, &seconds);
#else
    localtime_r(&seconds, &local);
#endif
    char buffer[40];
    std::strftime(buffer, sizeof(buffer), "%Y-%m-%dT%H:%M:%S", &local);
    return format("%s.%03lld", buffer, static_cast<long long>(ms));
}

std::string osDescription()
{
#ifdef _WIN32
    // The system and the processor the application is built for.
    return Machine::kX64 ? "Windows (x64)" : "Windows (ARM64)";
#else
    // The kernel's release and the machine, as uname gives them.
    utsname name {};
    if (::uname(&name) != 0)
        return "Linux";
    return format("Linux %s (%s)", name.release, name.machine);
#endif
}

// The build and system lines written at the top of every session.
std::vector<std::string> diagnosticLines()
{
    return { format("application: Nibbler %s", APP_VERSION),
             format("ui: Dear ImGui %s", IMGUI_VERSION), "os: " + osDescription() };
}

} // namespace

std::mutex LogManager::s_mutex;
LogManager* LogManager::s_instance = nullptr;

LogManager::LogManager()
{
    // Restore the persisted level before any messages are filtered.
    std::string text;
    if (Paths::readFile(levelFilePath(), &text)) {
        const int level = std::atoi(trimmed(text).c_str());
        if (level >= Debug && level <= Error)
            m_logLevel.store(level, std::memory_order_relaxed);
    }

    std::lock_guard<std::mutex> lock(s_mutex);
    s_instance = this;
}

LogManager::~LogManager()
{
    // Under the lock, so a worker part-way through the handler finishes
    // its write before the file goes. One that has not started yet finds
    // no instance and writes nothing.
    std::lock_guard<std::mutex> lock(s_mutex);
    s_instance = nullptr;
    if (m_file) {
        std::fflush(m_file);
        std::fclose(m_file);
        m_file = nullptr;
    }
}

std::string LogManager::levelFilePath() const
{
    return Paths::appData() + "/" + kLevelFileName;
}

bool LogManager::initialize(const std::string& logsDir)
{
    Paths::makePath(logsDir);

    std::lock_guard<std::mutex> lock(s_mutex);

    m_logsDir = logsDir;
    const std::string logPath = logsDir + "/" + kLogFileName;

    m_file = Paths::openFile(logPath, "ab");
    if (!m_file)
        return false;

    m_logFilePath = Paths::toNative(logPath);

    // A file left large by the previous run is moved aside before the
    // first line of this one, so a session starts at the top of a page.
    rotateIfNeededLocked();

    // Session marker so a single file can be sliced into runs by eye, and
    // so a file sent in says what it was produced on.
    writeLineLocked(Info, "nibbler.app",
                    format("--- session started (level=%s) ---",
                           levelTag(m_logLevel.load(std::memory_order_relaxed))),
                    nullptr, 0);
    for (const std::string& line : diagnosticLines())
        writeLineLocked(Info, "nibbler.app", line, nullptr, 0);

    // Then what this session logged before there was a file, at the time
    // it was logged. (A rotation above that could not reopen the file has
    // left none to write it to.)
    if (m_file && !m_pending.empty()) {
        std::fputs(m_pending.c_str(), m_file);
        std::fflush(m_file);
        m_pending = std::string();
        rotateIfNeededLocked();
    }
    if (m_file && m_pendingDropped > 0) {
        const int dropped = std::exchange(m_pendingDropped, 0);
        writeLineLocked(Warn, "nibbler.app",
                        format("%d lines logged before the file was open did not fit and "
                               "are missing",
                               dropped),
                        nullptr, 0);
    }
    return true;
}

std::string LogManager::logFilePath() const
{
    return m_logFilePath;
}

void LogManager::setLogLevel(int value)
{
    if (value < Debug || value > Error || value == m_logLevel.load(std::memory_order_relaxed))
        return;

    m_logLevel.store(value, std::memory_order_relaxed);

    Paths::makePath(Paths::appData());
    Paths::writeFileAtomically(levelFilePath(), std::to_string(value));

    std::lock_guard<std::mutex> lock(s_mutex);
    writeLineLocked(Info, "nibbler.app", format("Log level changed to %s", levelTag(value)),
                    nullptr, 0);
}

void LogManager::handle(LogLevel level, const char* category, const std::string& message,
                        const char* file, int line)
{
    // Held across the whole write: the instance cannot go while a line is
    // being put down, which is the shutdown case -- a worker thread
    // logging as the application tears itself down.
    std::lock_guard<std::mutex> lock(s_mutex);
    if (s_instance)
        s_instance->writeLineLocked(static_cast<int>(level), category ? category : "default",
                                    message, file, line);
}

void LogManager::rotateIfNeededLocked()
{
    if (!m_file)
        return;
    const long position = std::ftell(m_file);
    if (position < kRotationThresholdBytes)
        return;

    std::fflush(m_file);
    std::fclose(m_file);
    m_file = nullptr;

    // The rename replaces the backup the time before left.
    const std::string current = m_logsDir + "/" + kLogFileName;
    const std::string backup = m_logsDir + "/" + kBackupFileName;
    std::error_code ec;
    std::filesystem::rename(Paths::toFsPath(current), Paths::toFsPath(backup), ec);

    m_file = Paths::openFile(current, "ab");
}

void LogManager::writeLineLocked(int level, const std::string& category, const std::string& msg,
                                 const char* file, int line)
{
    if (level < m_logLevel.load(std::memory_order_relaxed))
        return;

    std::string text = format("%s [%s] [%s] [%s] %s", timestamp().c_str(), levelTag(level),
                              threadTag().c_str(),
                              category.empty() ? "default" : category.c_str(), msg.c_str());
    if (file && line > 0)
        text += format(" (%s:%d)", Paths::fileName(file).c_str(), line);
    text += '\n';

    if (!m_file) {
        if (m_pending.size() + text.size() <= kMaxPendingBytes)
            m_pending += text;
        else
            ++m_pendingDropped;
        return;
    }
    std::fputs(text.c_str(), m_file);
    std::fflush(m_file);

    rotateIfNeededLocked();
}

} // namespace nibbler
