// Opening web pages, folders and text files on Linux: handed to xdg-open,
// which asks the desktop for the program it opens each with -- see
// ShellOpen.h.
#include "ShellOpen.h"

#include "core/logging/LogCategories.h"

#include <cerrno>
#include <fcntl.h>
#include <linux/close_range.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <system_error>

namespace nibbler::ShellOpen {

namespace {

bool startsWithNoCase(const std::string& text, const char* prefix)
{
    size_t i = 0;
    for (; prefix[i]; ++i) {
        if (i >= text.size())
            return false;
        if (std::tolower(static_cast<unsigned char>(text[i])) != prefix[i])
            return false;
    }
    return true;
}

// Starts `xdg-open target`, without a shell -- the target is one argument
// whatever it holds -- and without waiting for it: a browser started by it
// may run for as long as the session. Twice forked, so the program is
// nobody's child here and leaves no zombie behind. True once xdg-open has
// started; a pipe the exec closes says whether it did.
bool startXdgOpen(const std::string& target)
{
    // Everything the children need, made before the fork: after it, in a
    // process with threads, only async-signal-safe calls are allowed.
    const char* argv[] = { "xdg-open", target.c_str(), nullptr };
    int report[2];
    if (::pipe2(report, O_CLOEXEC) != 0)
        return false;

    const pid_t child = ::fork();
    if (child < 0) {
        ::close(report[0]);
        ::close(report[1]);
        return false;
    }
    if (child == 0) {
        ::setsid();
        const pid_t grandchild = ::fork();
        if (grandchild == 0) {
            // None of the application's files -- its bus connection, its
            // logs -- go on into the program it starts.
            ::syscall(SYS_close_range, 3u, ~0u, CLOSE_RANGE_CLOEXEC);
            ::execvp(argv[0], const_cast<char* const*>(argv));
            const int error = errno;
            [[maybe_unused]] const ssize_t written = ::write(report[1], &error, sizeof(error));
            ::_exit(127);
        }
        ::_exit(grandchild < 0 ? 1 : 0);
    }

    ::close(report[1]);
    int status = 0;
    while (::waitpid(child, &status, 0) < 0 && errno == EINTR) {
    }
    int error = 0;
    ssize_t got = 0;
    do {
        got = ::read(report[0], &error, sizeof(error));
    } while (got < 0 && errno == EINTR);
    ::close(report[0]);
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0)
        return false;
    // Nothing read: the exec went through and closed the pipe.
    return got == 0;
}

} // namespace

bool isWebUrl(const std::string& url)
{
    const bool http = startsWithNoCase(url, "http://");
    const bool https = startsWithNoCase(url, "https://");
    if (!http && !https)
        return false;
    const size_t hostStart = https ? 8 : 7;
    if (url.size() <= hostStart)
        return false;
    // No spaces, quotes or control characters: nothing a program down the
    // line could split or read as more than the one address.
    return std::none_of(url.begin(), url.end(), [](char c) {
        const auto u = static_cast<unsigned char>(c);
        return u <= 0x20 || u == 0x7f || c == '"' || c == '<' || c == '>' || c == '|'
            || c == '^' || c == '`';
    });
}

bool openUrl(const std::string& url)
{
    if (!isWebUrl(url))
        return false;
    if (!startXdgOpen(url)) {
        logWarning(lcApp) << "the browser could not be opened at" << url;
        return false;
    }
    return true;
}

bool openFolder(const std::string& folder)
{
    std::error_code error;
    if (folder.empty() || !std::filesystem::is_directory(std::filesystem::path(folder), error))
        return false;
    if (!startXdgOpen(folder)) {
        logWarning(lcApp) << "the file manager could not be opened at" << loggablePath(folder);
        return false;
    }
    return true;
}

bool openTextFile(const std::string& path)
{
    std::error_code error;
    if (path.empty() || !std::filesystem::is_regular_file(std::filesystem::path(path), error))
        return false;
    // The desktop's own choice for the file: Linux has no one editor that
    // every desktop carries, as Windows has Notepad.
    if (!startXdgOpen(path)) {
        logWarning(lcApp) << "no program could be opened on" << loggablePath(path);
        return false;
    }
    return true;
}

} // namespace nibbler::ShellOpen
