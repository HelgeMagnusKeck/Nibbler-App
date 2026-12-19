// nibbler.service, the server's systemd user service: found, asked, started
// and stopped through systemctl --user, as the server's own scripts do.

#include "UserServiceLinux.h"

#include "ConsoleProgram.h"
#include "core/utils/Paths.h"
#include "core/utils/StringUtils.h"

#include <cstdlib>

namespace nibbler::UserService {

namespace {

constexpr const char* kUnit = "nibbler.service";
// systemctl answers at once; start returns once the server's script runs
// (Type=exec). Longer means a systemd that hangs.
constexpr int kSystemctlTimeoutMs = 30000;

ConsoleProgram::Result systemctl(const std::vector<std::string>& arguments, int timeoutMs = kSystemctlTimeoutMs)
{
    const std::string program = ConsoleProgram::onPath("systemctl");
    if (program.empty()) {
        ConsoleProgram::Result none;
        none.error = "systemctl is not on PATH";
        return none;
    }
    std::vector<std::string> all = { "--user" };
    all.insert(all.end(), arguments.begin(), arguments.end());
    ConsoleProgram::Options options;
    options.timeoutMs = timeoutMs;
    options.captureErrors = true;
    options.maxOutputBytes = 64 * 1024;
    return ConsoleProgram::run(program, all, options);
}

// What a failed systemctl said, as one line for a message.
std::string failure(const ConsoleProgram::Result& result)
{
    if (!result.started || result.timedOut)
        return result.error;
    std::string said = trimmed(result.output);
    const size_t newline = said.find('\n');
    if (newline != std::string::npos)
        said.erase(newline);
    return said.empty() ? format("systemctl ended with exit code %lu", result.exitCode) : said;
}

int number(const std::string& text)
{
    char* end = nullptr;
    const long value = std::strtol(text.c_str(), &end, 10);
    return end != text.c_str() && value > 0 && value < (1L << 30) ? static_cast<int>(value) : 0;
}

} // namespace

std::string unitFile()
{
    return Paths::configHome() + "/systemd/user/" + kUnit;
}

std::string unitWord(const std::string& path)
{
    std::string word = replaceAll(path, "\\", "\\\\");
    word = replaceAll(std::move(word), "\"", "\\\"");
    word = replaceAll(std::move(word), "%", "%%");
    word = replaceAll(std::move(word), "$", "$$");
    return "\"" + word + "\"";
}

bool isFor(const ServerLayout& layout)
{
    std::string text;
    if (layout.root.empty() || !Paths::readFile(unitFile(), &text))
        return false;
    const std::string line = "ExecStart=" + unitWord(layout.root + "/start-nibbler.sh");
    for (const std::string& each : split(text, '\n'))
        if (trimmed(each) == line)
            return true;
    return false;
}

State parseShow(const std::string& text)
{
    State state;
    for (const std::string& line : split(text, '\n')) {
        const size_t equals = line.find('=');
        if (equals == std::string::npos)
            continue;
        const std::string key = line.substr(0, equals);
        const std::string value = trimmed(std::string_view(line).substr(equals + 1));
        if (key == "ActiveState")
            state.active = value;
        else if (key == "UnitFileState")
            state.unitFile = value;
        else if (key == "MainPID")
            state.mainPid = number(value);
        else if (key == "ExecMainPID")
            state.lastPid = number(value);
        else if (key == "ExecMainCode")
            state.lastCode = number(value);
        else if (key == "ExecMainStatus")
            state.lastStatus = number(value);
    }
    state.reachable = !state.active.empty();
    return state;
}

State query()
{
    const ConsoleProgram::Result result =
        systemctl({ "show", kUnit, "-p", "ActiveState", "-p", "UnitFileState", "-p", "MainPID", "-p",
                    "ExecMainPID", "-p", "ExecMainCode", "-p", "ExecMainStatus" });
    if (!result.ok())
        return {};
    return parseShow(result.output);
}

bool start(std::string* why)
{
    const ConsoleProgram::Result result = systemctl({ "start", kUnit });
    if (result.ok())
        return true;
    if (why)
        *why = failure(result);
    return false;
}

bool stop(std::string* why)
{
    const ConsoleProgram::Result result = systemctl({ "stop", "--no-block", kUnit });
    if (result.ok())
        return true;
    if (why)
        *why = failure(result);
    return false;
}

std::string journalTail(std::time_t since, size_t lines)
{
    const std::string program = ConsoleProgram::onPath("journalctl");
    if (program.empty())
        return {};
    ConsoleProgram::Options options;
    options.timeoutMs = 10000;
    options.maxOutputBytes = 256 * 1024;
    const ConsoleProgram::Result result =
        ConsoleProgram::run(program,
                            { "--user", "-u", kUnit, "--no-pager", "-o", "cat", "-n", std::to_string(lines),
                              format("--since=@%lld", static_cast<long long>(since)) },
                            options);
    if (!result.ok())
        return {};
    std::string out;
    for (const std::string& line : split(Paths::asUtf8(result.output), '\n')) {
        const std::string clean = trimmed(line);
        if (!clean.empty())
            out += (out.empty() ? "" : "\n") + clean;
    }
    return out;
}

} // namespace nibbler::UserService
