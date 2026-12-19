// Linux only: nibbler.service, the server's systemd user service, as the
// application finds and drives it -- against stand-ins for systemctl and
// journalctl on PATH in a folder of the test's own, never the system's.
#define NIBBLER_TEST_SUITE "TestUserService"
#include "NibblerTest.h"
#include "TempDir.h"

#include "core/utils/Paths.h"
#include "server/UserServiceLinux.h"

#include <cstdlib>
#include <iostream>
#include <optional>
#include <string>

#include <sys/stat.h>

using namespace nibbler;
using nibbler::test::TempDir;

namespace {

// Sets an environment variable for one scope, and puts back what was there.
class EnvironmentScope
{
public:
    EnvironmentScope(const char* name, const std::string& value) : m_name(name)
    {
        if (const char* old = std::getenv(name))
            m_old = old;
        ::setenv(name, value.c_str(), 1);
    }
    ~EnvironmentScope()
    {
        if (m_old)
            ::setenv(m_name, m_old->c_str(), 1);
        else
            ::unsetenv(m_name);
    }
    EnvironmentScope(const EnvironmentScope&) = delete;
    EnvironmentScope& operator=(const EnvironmentScope&) = delete;

private:
    const char* m_name;
    std::optional<std::string> m_old;
};

// systemctl's stand-in: writes its arguments to calls, answers show with
// the file show, and fails a start where start-fails holds a message.
const char* const kSystemctl = R"sh(#!/bin/sh
here=$(dirname "$0")
echo "$*" >> "$here/calls"
case "$2" in
  show) cat "$here/show" ;;
  start) if [ -f "$here/start-fails" ]; then cat "$here/start-fails" >&2; exit 1; fi ;;
esac
exit 0
)sh";

// journalctl's: its arguments, and the journal.
const char* const kJournalctl = R"sh(#!/bin/sh
here=$(dirname "$0")
echo "$*" >> "$here/journal-calls"
printf 'first line\n\n  second line  \nthird line\n'
)sh";

bool writeProgram(const std::string& path, const char* text)
{
    return Paths::writeFileAtomically(path, text) && ::chmod(path.c_str(), 0755) == 0;
}

std::string readText(const std::string& path)
{
    std::string text;
    Paths::readFile(path, &text);
    return text;
}

// A folder with the stand-ins, first on PATH, and a config folder of its
// own (XDG_CONFIG_HOME) for the unit.
struct FakeSystemd {
    TempDir dir { "nibbler-userservice" };
    std::string bin = dir.path() + "/bin";
    std::string config = dir.path() + "/config";
    bool ready = Paths::makePath(bin) && Paths::makePath(config) && writeProgram(bin + "/systemctl", kSystemctl)
                 && writeProgram(bin + "/journalctl", kJournalctl);
    EnvironmentScope path { "PATH", bin + ":" + (std::getenv("PATH") ? std::getenv("PATH") : "/usr/bin:/bin") };
    EnvironmentScope xdg { "XDG_CONFIG_HOME", config };

    std::string calls() const { return readText(bin + "/calls"); }
};

} // namespace

// A path as install.sh writes it into ExecStart: quoted, \ and " escaped,
// % and $ doubled.
NIBBLER_TEST_CASE(unitWordsAsInstallShWritesThem)
{
    NIBBLER_COMPARE(UserService::unitWord("/home/a/.local/share/nibbler/start-nibbler.sh"),
                    std::string("\"/home/a/.local/share/nibbler/start-nibbler.sh\""));
    NIBBLER_COMPARE(UserService::unitWord("/srv/my models/100%/$x/\"q\"/b\\s"),
                    std::string("\"/srv/my models/100%%/$$x/\\\"q\\\"/b\\\\s\""));
}

// The unit is this installation's only where its ExecStart starts this
// installation's script; the file is found under XDG_CONFIG_HOME.
NIBBLER_TEST_CASE(theUnitIsThisInstallationsOnlyByItsExecStart)
{
    FakeSystemd fake;
    NIBBLER_VERIFY(fake.ready);
    NIBBLER_COMPARE(UserService::unitFile(), fake.config + "/systemd/user/nibbler.service");
    const ServerLayout layout(fake.dir.path() + "/my nibbler");
    NIBBLER_VERIFY(!UserService::isFor(layout));

    NIBBLER_VERIFY(Paths::makePath(fake.config + "/systemd/user"));
    const std::string unit = "[Unit]\nDescription=Nibbler server\n\n[Service]\nType=exec\nExecStart=\""
                           + layout.root + "/start-nibbler.sh\"\nKillSignal=SIGTERM\n";
    NIBBLER_VERIFY(Paths::writeFileAtomically(UserService::unitFile(), unit));
    NIBBLER_VERIFY(UserService::isFor(layout));
    // Another installation's, and one whose line only begins the same.
    NIBBLER_VERIFY(!UserService::isFor(ServerLayout(fake.dir.path() + "/other")));
    NIBBLER_VERIFY(!UserService::isFor(ServerLayout(fake.dir.path() + "/my")));
    NIBBLER_VERIFY(!UserService::isFor(ServerLayout()));
}

// systemctl show's properties read; nothing reachable without them.
NIBBLER_TEST_CASE(showIsRead)
{
    UserService::State state = UserService::parseShow(
        "MainPID=4242\nActiveState=active\nUnitFileState=enabled\nExecMainPID=4242\nExecMainCode=0\n"
        "ExecMainStatus=0\n");
    NIBBLER_VERIFY(state.reachable);
    NIBBLER_VERIFY(state.running());
    NIBBLER_VERIFY(state.enabled());
    NIBBLER_COMPARE(state.mainPid, 4242);

    state = UserService::parseShow("ActiveState=failed\nUnitFileState=disabled\nMainPID=0\nExecMainPID=77\n"
                                   "ExecMainCode=2\nExecMainStatus=9\n");
    NIBBLER_VERIFY(state.reachable);
    NIBBLER_VERIFY(!state.running());
    NIBBLER_VERIFY(!state.enabled());
    NIBBLER_COMPARE(state.mainPid, 0);
    NIBBLER_COMPARE(state.lastPid, 77);
    NIBBLER_COMPARE(state.lastCode, 2);
    NIBBLER_COMPARE(state.lastStatus, 9);
    NIBBLER_VERIFY(UserService::parseShow("ActiveState=activating\n").running());

    NIBBLER_VERIFY(!UserService::parseShow("").reachable);
    NIBBLER_VERIFY(!UserService::parseShow("Failed to connect to bus: No medium found\n").reachable);
}

// The calls as the server's scripts make them: --user, the unit, a stop
// that does not wait.
NIBBLER_TEST_CASE(systemctlIsCalledAsTheScriptsCallIt)
{
    FakeSystemd fake;
    NIBBLER_VERIFY(fake.ready);
    NIBBLER_VERIFY(Paths::writeFileAtomically(fake.bin + "/show",
                                              "ActiveState=activating\nUnitFileState=enabled\nMainPID=99\n"));
    const UserService::State state = UserService::query();
    NIBBLER_VERIFY(state.reachable);
    NIBBLER_COMPARE(state.active, std::string("activating"));
    NIBBLER_COMPARE(state.mainPid, 99);

    std::string why;
    NIBBLER_VERIFY(UserService::start(&why));
    NIBBLER_VERIFY(UserService::stop(&why));
    const std::string calls = fake.calls();
    std::cout << calls;
    NIBBLER_VERIFY(calls.find("--user show nibbler.service -p ActiveState -p UnitFileState -p MainPID")
                   != std::string::npos);
    NIBBLER_VERIFY(calls.find("--user start nibbler.service\n") != std::string::npos);
    NIBBLER_VERIFY(calls.find("--user stop --no-block nibbler.service\n") != std::string::npos);

    // A start systemd refuses: its first line is the reason.
    NIBBLER_VERIFY(Paths::writeFileAtomically(fake.bin + "/start-fails",
                                              "Job for nibbler.service failed.\nSee journalctl.\n"));
    NIBBLER_VERIFY(!UserService::start(&why));
    NIBBLER_COMPARE(why, std::string("Job for nibbler.service failed."));
}

// The journal since a time, its last lines, without the empty ones.
NIBBLER_TEST_CASE(theJournalIsRead)
{
    FakeSystemd fake;
    NIBBLER_VERIFY(fake.ready);
    NIBBLER_COMPARE(UserService::journalTail(1766000000, 40), std::string("first line\nsecond line\nthird line"));
    NIBBLER_COMPARE(readText(fake.bin + "/journal-calls"),
                    std::string("--user -u nibbler.service --no-pager -o cat -n 40 --since=@1766000000\n"));
}

// No systemctl on PATH, or a user session it cannot reach: no service.
NIBBLER_TEST_CASE(withoutSystemdThereIsNoService)
{
    TempDir empty("nibbler-userservice");
    const EnvironmentScope path("PATH", empty.path());
    const UserService::State state = UserService::query();
    NIBBLER_VERIFY(!state.reachable);
    NIBBLER_VERIFY(!state.running());
    std::string why;
    NIBBLER_VERIFY(!UserService::start(&why));
    NIBBLER_COMPARE(why, std::string("systemctl is not on PATH"));
    NIBBLER_COMPARE(UserService::journalTail(0, 8), std::string());

    // One whose show fails, as with no user bus.
    FakeSystemd fake;
    NIBBLER_VERIFY(fake.ready);
    NIBBLER_VERIFY(writeProgram(fake.bin + "/systemctl",
                                "#!/bin/sh\necho 'Failed to connect to bus: No medium found' >&2\nexit 1\n"));
    NIBBLER_VERIFY(!UserService::query().reachable);
}
