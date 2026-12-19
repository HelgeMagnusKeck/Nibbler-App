#pragma once

#include <functional>
#include <string>
#include <vector>

namespace nibbler {

// Runs one of Windows' own console programs -- tar to unpack the server's
// package, nvidia-smi to read the GPU -- without a window, and waits for
// it to end.
//
// Never through a shell: the program is started by its full path with
// CreateProcessW and its arguments quoted as the C runtime splits them
// again, so nothing in a path or a version string can become a command.
//
// The program inherits only the handles made for it -- its output pipe
// and NUL -- and none of the others this process has open. Two workers
// starting programs at once would otherwise hand each other's pipes on,
// and a pipe whose writing end lives on in another program never ends.
//
// On Linux -- tar, nvidia-smi, the server's --help and --plan -- the
// same through posix_spawn: never a shell, its arguments handed over as
// they are, its input /dev/null, and only its output pipe and /dev/null
// among the descriptors it gets. It runs in a process group of its own,
// and ending it (a cancel, a timeout) ends that group: tar's gzip too.
//
// Blocking: for worker threads.
namespace ConsoleProgram {

struct Options {
    // Where the program runs (UTF-8); empty for this process's current
    // folder.
    std::string workingDir;
    // How long it may run before it is ended; 0 or less waits for ever.
    int timeoutMs = 60000;
    // Its error output joins `output`. Otherwise it goes to NUL, so a
    // warning on stderr cannot end up in the middle of what is parsed.
    bool captureErrors = false;
    // Asked while it runs; true ends it.
    std::function<bool()> cancelled;
    // The most of its output kept. The rest is still read, and dropped,
    // so the program never blocks on a full pipe.
    size_t maxOutputBytes = 1u << 20;
};

struct Result {
    bool started = false;
    bool timedOut = false;
    bool cancelled = false;
    // The program's exit code, once it has ended by itself.
    unsigned long exitCode = 0;
    // What it wrote to its standard output (and, with captureErrors, to
    // its error output), as it wrote it.
    std::string output;
    // Why it did not start or did not end by itself, in words.
    std::string error;

    bool ok() const { return started && !timedOut && !cancelled && exitCode == 0; }
};

// Runs `program`, a full path (UTF-8), with `arguments`, and waits for it.
Result run(const std::string& program, const std::vector<std::string>& arguments,
           const Options& options = {});

// `argument` as one word of a Windows command line: quoted where it has
// to be, its quotes and the backslashes before them escaped, so that
// CommandLineToArgvW and the C runtime read back exactly `argument`.
std::string quoteArgument(const std::string& argument);

// The full path of `name` in Windows' System32 folder, forward slashes:
// where tar.exe is, and where the NVIDIA driver puts nvidia-smi.exe. On
// Linux the first of /usr/bin, /bin, /usr/sbin and /sbin that has it as a
// program (else /usr/bin/<name>): the system's folders, not PATH.
std::string systemProgram(const std::string& name);

#ifndef _WIN32
// The first absolute folder of PATH that has `name` as a program, as a
// shell's `command -v` finds it (relative entries skipped); empty for
// none. For programs the server's own scripts find that way: systemctl.
std::string onPath(const std::string& name);
#endif

} // namespace ConsoleProgram
} // namespace nibbler
