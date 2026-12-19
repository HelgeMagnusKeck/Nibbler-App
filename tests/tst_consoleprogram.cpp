#define NIBBLER_TEST_SUITE "TestConsoleProgram"
#include "NibblerTest.h"
#include "TempDir.h"

#include "core/utils/Paths.h"
#include "core/utils/StringUtils.h"
#include "server/ConsoleProgram.h"

#include <atomic>
#include <chrono>
#include <string>
#include <vector>

using namespace nibbler;
using nibbler::test::TempDir;

namespace {

#ifdef _WIN32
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
#else
std::string sh()
{
    return ConsoleProgram::systemProgram("sh");
}
#endif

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

#ifdef _WIN32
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
#else
// The system's folders, by an absolute path.
NIBBLER_TEST_CASE(systemProgramIsInTheSystemsFolders)
{
    const std::string tar = ConsoleProgram::systemProgram("tar");
    NIBBLER_VERIFY(startsWith(tar, "/usr/bin/") || startsWith(tar, "/bin/"));
    NIBBLER_VERIFY(Paths::isFile(tar));
    // One that is nowhere is named in /usr/bin all the same, and does not
    // start there.
    NIBBLER_COMPARE(ConsoleProgram::systemProgram("no-such-program-here"),
                    std::string("/usr/bin/no-such-program-here"));
}

// The output, the exit code, and stderr kept apart unless asked for.
NIBBLER_TEST_CASE(capturesOutputAndExitCode)
{
    const ConsoleProgram::Result echo = ConsoleProgram::run(ConsoleProgram::systemProgram("echo"), { "hello" });
    NIBBLER_VERIFY(echo.started);
    NIBBLER_VERIFY(echo.ok());
    NIBBLER_COMPARE(echo.output, std::string("hello\n"));

    const ConsoleProgram::Result exit3 = ConsoleProgram::run(sh(), { "-c", "exit 3" });
    NIBBLER_VERIFY(exit3.started);
    NIBBLER_VERIFY(!exit3.ok());
    NIBBLER_COMPARE(exit3.exitCode, 3ul);

    const ConsoleProgram::Result quiet = ConsoleProgram::run(sh(), { "-c", "echo oops 1>&2" });
    NIBBLER_VERIFY(quiet.ok());
    NIBBLER_COMPARE(quiet.output, std::string());

    ConsoleProgram::Options options;
    options.captureErrors = true;
    const ConsoleProgram::Result loud = ConsoleProgram::run(sh(), { "-c", "echo oops 1>&2" }, options);
    NIBBLER_VERIFY(loud.ok());
    NIBBLER_COMPARE(loud.output, std::string("oops\n"));
}

// Each argument arrives as it was given: no shell splits or expands them.
NIBBLER_TEST_CASE(argumentsArriveWhole)
{
    const ConsoleProgram::Result result = ConsoleProgram::run(
        sh(), { "-c", "printf '[%s]' \"$@\"", "sh", "two words", "$HOME", "say \"hi\"", "" });
    NIBBLER_VERIFY(result.ok());
    NIBBLER_COMPARE(result.output, std::string("[two words][$HOME][say \"hi\"][]"));
}

// A program a signal ends: not ok, with the signal in the code and the
// error.
NIBBLER_TEST_CASE(aSignalIsAFailure)
{
    const ConsoleProgram::Result result = ConsoleProgram::run(sh(), { "-c", "kill -TERM $$" });
    NIBBLER_VERIFY(result.started);
    NIBBLER_VERIFY(!result.ok());
    NIBBLER_COMPARE(result.exitCode, 128ul + 15ul);
    NIBBLER_VERIFY(!result.error.empty());
}

// tar answers with its version: the program the package installer runs.
NIBBLER_TEST_CASE(runsTar)
{
    const ConsoleProgram::Result tar = ConsoleProgram::run(ConsoleProgram::systemProgram("tar"), { "--version" });
    NIBBLER_VERIFY(tar.ok());
    NIBBLER_VERIFY(tar.output.find("tar") != std::string::npos);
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
        ConsoleProgram::run(sh(), { "-c", "if [ -f marker.txt ]; then echo found; else echo missing; fi" }, options);
    NIBBLER_VERIFY(result.ok());
    NIBBLER_COMPARE(result.output, std::string("found\n"));

    // A folder that is not there: the program does not start.
    options.workingDir = folder + "/not here";
    const ConsoleProgram::Result missing = ConsoleProgram::run(sh(), { "-c", "true" }, options);
    NIBBLER_VERIFY(!missing.started);
    NIBBLER_VERIFY(!missing.error.empty());
}

// The program has none of this process's open files but the three it is
// given: nothing beyond descriptor 2 in its /proc/self/fd.
NIBBLER_TEST_CASE(inheritsNoOtherFiles)
{
    const ConsoleProgram::Result result =
        ConsoleProgram::run(sh(), { "-c", "ls /proc/self/fd | sort -n | tr '\\n' ' '" });
    NIBBLER_VERIFY(result.ok());
    // ls's own directory descriptor shows as 3.
    NIBBLER_COMPARE(result.output, std::string("0 1 2 3 "));
}
#endif

NIBBLER_TEST_CASE(missingProgramDoesNotStart)
{
#ifdef _WIN32
    const char* name = "no-such-program-here.exe";
#else
    const char* name = "no-such-program-here";
#endif
    const ConsoleProgram::Result result = ConsoleProgram::run(ConsoleProgram::systemProgram(name), {});
    NIBBLER_VERIFY(!result.started);
    NIBBLER_VERIFY(!result.ok());
    NIBBLER_VERIFY(!result.error.empty());
}

namespace {

// A program that runs for as long as a case needs it to and says nothing
// on stdin, and what it is given.
std::string slowProgram()
{
#ifdef _WIN32
    return ping();
#else
    return ConsoleProgram::systemProgram("sleep");
#endif
}

std::vector<std::string> slowArguments()
{
#ifdef _WIN32
    return { "-n", "30", "127.0.0.1" };
#else
    return { "30" };
#endif
}

} // namespace

// A program that runs too long is ended, and the call returns soon after
// the limit rather than when the program would have finished.
NIBBLER_TEST_CASE(endsAProgramThatTakesTooLong)
{
    ConsoleProgram::Options options;
    options.timeoutMs = 300;
    const auto start = std::chrono::steady_clock::now();
    const ConsoleProgram::Result result = ConsoleProgram::run(slowProgram(), slowArguments(), options);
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
    const ConsoleProgram::Result result = ConsoleProgram::run(slowProgram(), slowArguments(), options);
    const auto took = std::chrono::steady_clock::now() - start;
    NIBBLER_VERIFY(result.started);
    NIBBLER_VERIFY(result.cancelled);
    NIBBLER_VERIFY(!result.timedOut);
    NIBBLER_VERIFY(!result.ok());
    NIBBLER_VERIFY(took < std::chrono::seconds(10));
}

#ifndef _WIN32
// A program that leaves a child behind holding its output: the timeout
// ends the whole group, so the call does not wait for the child.
NIBBLER_TEST_CASE(endsTheProgramsChildrenToo)
{
    ConsoleProgram::Options options;
    options.timeoutMs = 300;
    const auto start = std::chrono::steady_clock::now();
    const ConsoleProgram::Result result = ConsoleProgram::run(sh(), { "-c", "sleep 30 & sleep 30" }, options);
    const auto took = std::chrono::steady_clock::now() - start;
    NIBBLER_VERIFY(result.timedOut);
    NIBBLER_VERIFY(took < std::chrono::seconds(10));
}
#endif

// More output than is kept: the program still runs to its end, and the
// output stops at the limit.
NIBBLER_TEST_CASE(keepsOutputUpToTheLimit)
{
    ConsoleProgram::Options options;
    options.maxOutputBytes = 100;
#ifdef _WIN32
    const ConsoleProgram::Result result =
        ConsoleProgram::run(cmd(), { "/c", "for /L %i in (1,1,2000) do @echo line %i" }, options);
#else
    const ConsoleProgram::Result result =
        ConsoleProgram::run(sh(), { "-c", "i=0; while [ $i -lt 2000 ]; do echo line $i; i=$((i+1)); done" }, options);
#endif
    NIBBLER_VERIFY(result.ok());
    NIBBLER_COMPARE(result.output.size(), size_t(100));
}
