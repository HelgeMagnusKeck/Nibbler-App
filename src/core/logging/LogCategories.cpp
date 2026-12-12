#include "LogCategories.h"

#include "LogManager.h"
#include "core/utils/Paths.h"

#include <cctype>
#include <cstdio>
#include <utility>

namespace nibbler {

const LogCategory lcSettings { "nibbler.settings" };
const LogCategory lcUi       { "nibbler.ui" };
const LogCategory lcAssets   { "nibbler.assets" };
const LogCategory lcApp      { "nibbler.app" };
const LogCategory lcServer   { "nibbler.server" };

void logMessage(LogLevel level, const LogCategory& category, const std::string& message,
                const char* file, int line)
{
    // The file first, then the terminal, so the terminal keeps working
    // whatever the file filter is set to.
    LogManager::handle(level, category.name, message, file, line);

    const char* tag = "INFO ";
    switch (level) {
    case LogLevel::Debug: tag = "DEBUG"; break;
    case LogLevel::Info:  tag = "INFO "; break;
    case LogLevel::Warn:  tag = "WARN "; break;
    case LogLevel::Error: tag = "ERROR"; break;
    }
    std::fprintf(stderr, "%s [%s] %s\n", tag, category.name, message.c_str());
}

namespace {

// `text` with `home` replaced by "~" wherever it stands as a folder: a
// longer name beginning with it -- the account "Jo" in "C:/Users/Joe" --
// is someone else's and stays.
std::string withHomeHidden(std::string text, const std::string& home)
{
    for (size_t at = text.find(home); at != std::string::npos; at = text.find(home, at)) {
        const size_t end = at + home.size();
        const unsigned char next = end < text.size() ? static_cast<unsigned char>(text[end]) : 0;
        const bool folder = next == 0 || next == '/' || next == '\\'
                         || (next < 0x80 && !std::isalnum(next) && next != ' ' && next != '.'
                             && next != '-' && next != '_');
        if (folder) {
            text.replace(at, home.size(), "~");
            at += 1;
        } else {
            at = end;
        }
    }
    return text;
}

// The home folder as withHomeHidden() looks for it: with no separator at
// its end -- HOME=/home/jo/ has one -- since the character after it is
// what tells its own folders from a longer name. Empty for a home at the
// root, the fallback where HOME is unset, which names no account.
std::string homeToHide()
{
    std::string home = Paths::home();
    while (!home.empty() && (home.back() == '/' || home.back() == '\\'))
        home.pop_back();
    if (home.empty() || home.back() == ':')
        return {};
    return home;
}

} // namespace

std::string loggablePath(const std::string& path)
{
    static const std::string home = homeToHide();
    if (home.empty())
        return path;
    // As Windows writes it too: a path the system put into a message has backslashes.
    static const std::string nativeHome = Paths::toNative(home);
    std::string out = withHomeHidden(path, home);
    return nativeHome == home ? out : withHomeHidden(std::move(out), nativeHome);
}

} // namespace nibbler
