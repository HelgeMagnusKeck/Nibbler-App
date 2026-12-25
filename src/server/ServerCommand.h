#pragma once

#include "ServerLayout.h"

#include <string>
#include <string_view>
#include <vector>

namespace nibbler {

// The options an installed nibbler.exe takes, as its --help lists them.
//
// A server refuses a command line with an option it does not know: it
// prints its usage and ends. Servers before 0.2 have no --no-vision and no
// --image-* options, so the application asks the one installed what it
// takes (`nibbler.exe --help`, which only prints and ends) and passes it
// nothing else.
struct ServerOptions {
    // Whether the list was read from the server. Until it is, only the
    // options every server has taken (baseFlags()) are passed.
    bool known = false;
    // "--port", "--no-vision", ...: sorted, each once.
    std::vector<std::string> flags;

    // Whether `flag` ("--alias") may be passed: listed, or, with no list,
    // one of the base flags.
    bool supports(std::string_view flag) const;

    // Whether this is a server whose kv8, wide copy rounds, snapshot
    // stride and 16-bit index copy are on by default (after 0.4.8): it
    // takes --no-kv8. Such a server is told only what is off
    // (ServerSettings::defaultsFor).
    bool newDefaults() const;

    // The options in `help`, the output of --help: every line that starts,
    // after its indent, with "--" names one (its first word), and so does
    // every "--no-..." anywhere -- the newer servers name their off
    // switches in their on switches' lines ("default: on; --no-kv8 keeps
    // it 16-bit"). The Qwen options the Mistral server says it accepts
    // without effect are not listed. Known when there is at least one.
    static ServerOptions parseHelp(std::string_view help);

    // Runs `exe --help` -- without a window, at most `timeoutMs` -- and
    // reads its list. Not known, `error` saying why, where it does not
    // start or lists nothing. Blocking: for a worker thread.
    static ServerOptions probe(const std::string& exe, std::string* error = nullptr,
                               int timeoutMs = 10000);

    // The list as one line ("--alias --api-key ..."), for the settings
    // database, and back; an empty line is an unknown list.
    std::string toText() const;
    static ServerOptions fromText(std::string_view text);

    // What the application passed before it asked: the installer's
    // settings, the models folder and the W4 side file.
    static const std::vector<std::string>& baseFlags();

    bool operator==(const ServerOptions&) const = default;
};

// The server's command line, made from its settings for the options the
// installed server takes.
namespace ServerCommand {

// The arguments after the program, each as it is to arrive: --port, --ctx,
// --slots and --host always; then the API key, the cache's size, the
// models folder, the W4 side file (where the file is there), the model
// folder (--model-dir, where one is set and there) and the other options,
// each where it is set (ServerSettings) and the server takes it. To a
// server with the newer defaults (ServerOptions::newDefaults) the four
// switches whose defaults changed are said only where they differ from
// them: off as --no-kv8, --copy-wide 0, ..., and the wide rounds and the
// index copy on as --copy-wide 128 and --qsa-key16 with the tables in the
// share.
// `forLog` puts "(hidden)" in the key's place.
std::vector<std::string> arguments(const ServerLayout& layout, const ServerSettings& settings,
                                   const ServerOptions& options, bool forLog = false);

// The whole line, for CreateProcessW: the program quoted, and each
// argument quoted where it has to be (paths always), as the C runtime
// splits them again.
std::string commandLine(const ServerLayout& layout, const ServerSettings& settings,
                        const ServerOptions& options, bool forLog = false);

// The settings the server cannot be given, by their options
// ("--no-vision", "--image-cache-mib"): set, but not listed by its --help.
std::vector<std::string> leftOut(const ServerSettings& settings, const ServerOptions& options);

// What NIBBLER_PROMPT_K8 is set to in the server's environment: "1" for
// the 8-bit prompt path on, "0" for off, empty to leave it as the
// application has it (the build's default where it has none).
std::string promptK8Value(const ServerSettings& settings);

// A number as the server reads it: a point for the decimals, whatever the
// locale, and no more digits than it needs.
std::string numberText(double value);

} // namespace ServerCommand
} // namespace nibbler
