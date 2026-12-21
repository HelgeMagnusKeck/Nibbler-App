#pragma once

#include "ServerLayout.h"

#include <string>

namespace nibbler {

// What a ServerLayout's folder holds, as far as the files say.
struct InstalledServer {
    // bin\nibbler.exe is there.
    bool present = false;
    // From package.json; empty where it is missing, is not JSON or does
    // not say.
    std::string version;
    std::string commit;
    // The Visual C++ runtime (ARM64) this build of nibbler.exe needs, as
    // package.json's vcRuntime has it ("14.44"); empty when it needs none,
    // which is what a server built with a static runtime says.
    std::string vcRuntime;
#ifndef _WIN32
    // What the Linux build needs of the machine, as its package.json says:
    // the C library's version ("2.39") and the CUDA version it was built
    // with ("13.5"), which the driver has to know. Empty where it does
    // not say.
    std::string glibc;
    std::string cuda;
#endif
    // models.json is there: the list of the model files this version
    // needs.
    bool hasManifest = false;
};

// Reading an installation and its settings, and writing the settings back
// as the server's own installer (install.ps1) writes them, so that its
// start script (start-nibbler.ps1) and a later run of that installer read
// the file the same way.
namespace ServerInstallation {

// Never fails: what cannot be read is left empty. Reads the package
// folder of an unpacked release just as well, which has the same
// bin\nibbler.exe, package.json and models.json.
InstalledServer inspect(const ServerLayout& layout);

// settings.json. A missing file, a key that is missing, null, 0 or empty,
// all take the default, as start-nibbler.ps1 takes them; a number written
// as a string ("8086") is read as the number, as PowerShell reads it. A
// file that is not a JSON object gives the defaults, and `warning` says
// so; so does a value that is no number where one belongs, which then
// takes its default alone.
//
// The server's other options (ServerSettings from alias on) are read as
// the start script reads them: a key that is missing or null is the
// server's default, and 0 or -1 is a value (thinkingLoop 0 is "never"); a
// number out of the server's range (ServerLimits), or a value of the
// wrong kind, is warned about and leaves the default.
//
// `newDefaults`: the installed server is one whose kv8, promptR16,
// promptHc2, promptGdnc, promptA16, copyWide, snapStride and qsaKey16 are
// on by default (ServerSettings::newDefaults, which the answer carries):
// a key left out is on then -- copyWide and qsaKey16 off with tablesGpu --
// and false (copyWide, snapStride: 0) is off. Otherwise left out is off.
ServerSettings readSettings(const ServerLayout& layout, std::string* warning = nullptr,
                            bool newDefaults = false);

// Writes settings.json: port, ctx, slots, listen and apiKey in the server
// installer's order, then every other key the file already has, in its
// order and with its value, so whatever a later server version keeps
// there survives. kvGib only where it is not 0 or the file has it already:
// the server's installer does not write it, and its absence means 0 to
// start-nibbler.ps1.
//
// The options are written where the file has them, those new to it at the
// end; an option back at its default leaves the file, so the server's own
// default holds again. The eight switches whose defaults depend on the
// server (see readSettings) go by settings.newDefaults and tablesGpu: off
// away from an on default is written as false (copyWide, snapStride: 0).
// Settings for an older server keep a key of theirs that the file has and
// that says what the settings say ("kv8": false, "copyWide": 0), so that
// an older App or installer writing a newer server's file loses no off of
// it; w4 is kept so for either.
//
// UTF-8 without a byte order mark, Windows line ends (Linux ones on
// Linux, as install.sh writes them), written to a
// temporary and renamed into place. A file there that is not a JSON
// object is kept as settings.json.bad first, as the server's installer
// keeps it. Makes the installation's folder if it is missing.
bool writeSettings(const ServerLayout& layout, const ServerSettings& settings,
                   std::string* error = nullptr);

} // namespace ServerInstallation
} // namespace nibbler
