#pragma once

#include "ServerLayout.h"

#include <ctime>
#include <string>

namespace nibbler {

// The server's systemd user service on Linux, nibbler.service, as the
// server's install.sh writes it for every installation (and enables it
// with --autostart): ExecStart runs the installation's start-nibbler.sh,
// which reads settings.json and replaces itself with bin/nibbler, so the
// server is the service's main process.
//
// Its scripts decide by it as this does: start-nibbler.sh --service starts
// the unit where it is this installation's; stop-nibbler.sh stops a server
// through systemd where it is the unit's main process, so systemd neither
// counts it as failed nor starts it again. systemctl is found on PATH, as
// the scripts find it. Every call runs systemctl --user and waits for it:
// for worker threads.
namespace UserService {

// ${XDG_CONFIG_HOME:-~/.config}/systemd/user/nibbler.service.
std::string unitFile();

// `path` as one word of a unit's ExecStart, as install.sh writes it: in
// double quotes, \ and " escaped, % and $ doubled.
std::string unitWord(const std::string& path);

// Whether the unit file is there and starts this installation (its
// ExecStart is `layout`'s start-nibbler.sh). Reads the file alone.
bool isFor(const ServerLayout& layout);

// What systemd says of the unit.
struct State {
    // systemctl was found and the user's systemd answered.
    bool reachable = false;
    // ActiveState: "active", "activating", "inactive", "failed", ...
    std::string active;
    // UnitFileState: "enabled" where it starts with the user's session.
    std::string unitFile;
    // The main process (the server, once start-nibbler.sh has replaced
    // itself); 0 for none.
    int mainPid = 0;
    // How the last main process ended: ExecMainPID, and ExecMainCode (1
    // exited, 2 killed, 3 dumped) with ExecMainStatus (its exit code or
    // signal).
    int lastPid = 0;
    int lastCode = 0;
    int lastStatus = 0;

    bool running() const { return active == "active" || active == "activating" || active == "reloading"; }
    bool enabled() const { return unitFile == "enabled"; }
};

// `systemctl --user show nibbler.service` read: nothing reachable where
// systemctl is not on PATH or fails.
State query();
// Its output parsed (the Key=value lines of the properties above).
State parseShow(const std::string& text);

// systemctl --user start / stop nibbler.service. Stop does not wait for
// the server to end (--no-block): the caller waits, and can give up. False
// with the reason in `why`.
bool start(std::string* why);
bool stop(std::string* why);

// The service's output since `since` (its journal, as journalctl --user
// -u nibbler.service gives it), the last `lines` lines; empty where there
// is none or journalctl is missing.
std::string journalTail(std::time_t since, size_t lines);

} // namespace UserService
} // namespace nibbler
