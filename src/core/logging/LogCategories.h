#pragma once

#include <sstream>
#include <string>

// The logging categories the application writes under.
//
// Every call site logs through one of these -- logInfo(lcApp) rather
// than a bare stream -- so the category column of the log file says which
// subsystem a line came from. The names are what the file carries.
//
// The macros build a LogStream that writes its line when it goes out of
// scope, so a call reads as one statement:
//
//     logInfo(lcSettings) << "could not open" << path;
//
// Each `<<` after the first puts a space before its argument, so the
// parts of a message need none of their own.
namespace nibbler {

struct LogCategory {
    const char* name;
};

// The settings database and everything persisted through it.
extern const LogCategory lcSettings;
// The windows, the renderer and the rest of the widget toolkit.
extern const LogCategory lcUi;
// Icon and font loading.
extern const LogCategory lcAssets;
// Start-up, shutdown and the logger itself.
extern const LogCategory lcApp;
// The Nibbler server: installing it and its model files, starting and
// stopping it, and what it reports.
extern const LogCategory lcServer;

enum class LogLevel { Debug = 0, Info = 1, Warn = 2, Error = 3 };

// Hands a finished line to the installed handler (LogManager) and to
// stderr.
void logMessage(LogLevel level, const LogCategory& category, const std::string& message,
                const char* file, int line);

class LogStream
{
public:
    LogStream(LogLevel level, const LogCategory& category, const char* file, int line)
        : m_level(level), m_category(category), m_file(file), m_line(line)
    {
    }
    ~LogStream() { logMessage(m_level, m_category, m_stream.str(), m_file, m_line); }

    LogStream(const LogStream&) = delete;
    LogStream& operator=(const LogStream&) = delete;

    template <typename T>
    LogStream& operator<<(const T& value)
    {
        if (!m_first)
            m_stream << ' ';
        m_first = false;
        m_stream << value;
        return *this;
    }

    // A bool prints as true or false rather than 1 or 0.
    LogStream& operator<<(bool value) { return *this << (value ? "true" : "false"); }

private:
    LogLevel m_level;
    const LogCategory& m_category;
    const char* m_file;
    int m_line;
    std::ostringstream m_stream;
    bool m_first = true;
};

// A path fit to log: the user's home directory is replaced by "~".
//
// A log is something a user mails in, and an absolute path carries their
// account name with it. The tail is what makes a line useful -- which
// folder, which file -- so only the part that identifies the person goes.
// The same for a message with a path in it, such as a library's errors:
// the home directory goes wherever it appears, with either separator.
std::string loggablePath(const std::string& path);

} // namespace nibbler

#define logDebug(category)   ::nibbler::LogStream(::nibbler::LogLevel::Debug, category, __FILE__, __LINE__)
#define logInfo(category)    ::nibbler::LogStream(::nibbler::LogLevel::Info, category, __FILE__, __LINE__)
#define logWarning(category) ::nibbler::LogStream(::nibbler::LogLevel::Warn, category, __FILE__, __LINE__)
#define logCritical(category) ::nibbler::LogStream(::nibbler::LogLevel::Error, category, __FILE__, __LINE__)
