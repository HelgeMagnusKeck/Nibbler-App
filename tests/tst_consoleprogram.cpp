#define NIBBLER_TEST_SUITE "TestConsoleProgram"
#include "NibblerTest.h"
#include "TempDir.h"

#include "core/utils/Paths.h"
#include "core/utils/StringUtils.h"
#include "server/ConsoleProgram.h"

#include <atomic>
#include <chrono>
#include <string>

using namespace nibbler;
using nibbler::test::TempDir;

namespace {

std::string cmd()
{
    return ConsoleProgram::systemProgram("cmd.exe");
}

// ping, waiting a second between its tries: a program that runs for as
// long as a case needs it to and says nothing on stdin.
std::string ping()
{
    return ConsoleProgram::systemProgram("PING.EXE");
}

void checkQuoting(const std::string& argument, const std::string& expected)
{
    NIBBLER_DATA_ROW(argument);
    NIBBLER_COMPARE(ConsoleProgram::quoteArgument(argument), expected);
}

} // namespace

// Quoting as the C runtime splits a command line: only where needed, and
// backslashes doubled only before a quote.
NIBBLER_TEST_CASE(quotesAsTheRuntimeSplits)
{
    checkQuoting("plain", "plain");
    checkQuoting("--format=csv,noheader,nounits", "--format=csv,noheader,nounits");
    checkQuoting("", "\"\"");
    checkQuoting("two words", "\"two words\"");
    checkQuoting("C:\\Program Files\\x", "\"C:\\Program Files\\x\"");
    checkQuoting("C:\\no spaces\\", "\"C:\\no spaces\\\\\"");
    checkQuoting("say \"hi\"", "\"say \\\"hi\\\"\"");
    checkQuoting("a\\\"b", "\"a\\\\\\\"b\"");
    checkQuoting("C:\\path\\without\\spaces", "C:\\path\\without\\spaces");
}

NIBBLER_TEST_CASE(systemProgramIsInSystem32)
{
    const std::string tar = ConsoleProgram::systemProgram("tar.exe");
    NIBBLER_VERIFY(tar.find('\\') == std::string::npos);
    // Windows spells the folder as it likes, "system32" as often as not.
    const std::string lower = toLower(tar);
    NIBBLER_VERIFY(lower.size() > 20 && lower.substr(lower.size() - 17) == "/system32/tar.exe");
    NIBBLER_VERIFY(Paths::isFile(tar));
}

// The output, the exit code, and stderr kept apart unless asked for.
NIBBLER_TEST_CASE(capturesOutputAndExitCode)
{
    const ConsoleProgram::Result echo = ConsoleProgram::run(cmd(), { "/c", "echo hello" });
    NIBBLER_VERIFY(echo.started);
    NIBBLER_VERIFY(echo.ok());
    NIBBLER_COMPARE(echo.output, std::string("hello\r\n"));

    const ConsoleProgram::Result exit3 = ConsoleProgram::run(cmd(), { "/c", "exit 3" });
    NIBBLER_VERIFY(exit3.started);
    NIBBLER_VERIFY(!exit3.ok());
    NIBBLER_COMPARE(exit3.exitCode, 3ul);

    const ConsoleProgram::Result quiet = ConsoleProgram::run(cmd(), { "/c", "echo oops 1>&2" });
    NIBBLER_VERIFY(quiet.ok());
    NIBBLER_COMPARE(quiet.output, std::string());

    ConsoleProgram::Options options;
    options.captureErrors = true;
    const ConsoleProgram::Result loud = ConsoleProgram::run(cmd(), { "/c", "echo oops 1>&2" }, options);
    NIBBLER_VERIFY(loud.ok());
    NIBBLER_VERIFY(loud.output.find("oops") != std::string::npos);
}

// tar answers with its version: the program the package installer runs.
NIBBLER_TEST_CASE(runsTar)
{
    const ConsoleProgram::Result tar =
        ConsoleProgram::run(ConsoleProgram::systemProgram("tar.exe"), { "--version" });
    NIBBLER_VERIFY(tar.ok());
    NIBBLER_VERIFY(tar.output.find("bsdtar") != std::string::npos);
}

// The program runs in the folder it is given, one with a space and a
// letter beyond ASCII in its name.
NIBBLER_TEST_CASE(runsInTheWorkingFolder)
{
    TempDir dir("nibbler-console");
    NIBBLER_VERIFY(dir.isValid());
    const std::string folder = Paths::fromFsPath(dir.path()) + "/Fold\xc3\xa9r two";
    NIBBLER_VERIFY(Paths::makePath(folder));
    NIBBLER_VERIFY(Paths::writeFileAtomically(folder + "/marker.txt", "here"));

    ConsoleProgram::Options options;
    options.workingDir = folder;
    const ConsoleProgram::Result result =
        ConsoleProgram::run(cmd(), { "/c", "if exist marker.txt (echo found) else (echo missing)" },
                            options);
    NIBBLER_VERIFY(result.ok());
    NIBBLER_COMPARE(result.output, std::string("found\r\n"));
}

NIBBLER_TEST_CASE(missingProgramDoesNotStart)
{
    const ConsoleProgram::Result result =
        ConsoleProgram::run(ConsoleProgram::systemProgram("no-such-program-here.exe"), {});
    NIBBLER_VERIFY(!result.started);
    NIBBLER_VERIFY(!result.ok());
    NIBBLER_VERIFY(!result.error.empty());
}

// A program that runs too long is ended, and the call returns soon after
// the limit rather than when the program would have finished.
NIBBLER_TEST_CASE(endsAProgramThatTakesTooLong)
{
    ConsoleProgram::Options options;
    options.timeoutMs = 300;
    const auto start = std::chrono::steady_clock::now();
    const ConsoleProgram::Result result = ConsoleProgram::run(ping(), { "-n", "30", "127.0.0.1" }, options);
    const auto took = std::chrono::steady_clock::now() - start;
    NIBBLER_VERIFY(result.started);
    NIBBLER_VERIFY(result.timedOut);
    NIBBLER_VERIFY(!result.ok());
    NIBBLER_VERIFY(!result.error.empty());
    NIBBLER_VERIFY(took < std::chrono::seconds(10));
}

NIBBLER_TEST_CASE(endsAProgramWhenCancelled)
{
    std::atomic<int> asked { 0 };
    ConsoleProgram::Options options;
    options.cancelled = [&asked] { return ++asked > 5; };
    const auto start = std::chrono::steady_clock::now();
    const ConsoleProgram::Result result = ConsoleProgram::run(ping(), { "-n", "30", "127.0.0.1" }, options);
    const auto took = std::chrono::steady_clock::now() - start;
    NIBBLER_VERIFY(result.started);
    NIBBLER_VERIFY(result.cancelled);
    NIBBLER_VERIFY(!result.timedOut);
    NIBBLER_VERIFY(!result.ok());
    NIBBLER_VERIFY(took < std::chrono::seconds(10));
}

// More output than is kept: the program still runs to its end, and the
// output stops at the limit.
NIBBLER_TEST_CASE(keepsOutputUpToTheLimit)
{
    ConsoleProgram::Options options;
    options.maxOutputBytes = 100;
    const ConsoleProgram::Result result =
        ConsoleProgram::run(cmd(), { "/c", "for /L %i in (1,1,2000) do @echo line %i" }, options);
    NIBBLER_VERIFY(result.ok());
    NIBBLER_COMPARE(result.output.size(), size_t(100));
}
