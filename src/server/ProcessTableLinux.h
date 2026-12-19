#pragma once

// Linux only: what /proc says about the machine's processes, for the
// places that on Windows ask the system's process and TCP tables -- which
// server runs, from where, and who listens on its port.

#ifndef _WIN32

#include <string>
#include <string_view>
#include <vector>

namespace nibbler::ProcessTable {

// The program a process runs, as /proc/<pid>/exe names it, without the
// " (deleted)" the kernel adds once the file has been replaced: an
// updated server still runs from the path it was started from. Empty
// where it cannot be read (another user's process).
std::string executable(int pid);

// The processes whose program file is named `name` ("nibbler"), by the
// last part of their executable(), else by their command name where the
// executable cannot be read.
std::vector<int> named(const std::string& name);

// The processes listening on TCP `port` on any of the machine's addresses,
// IPv4 or IPv6, as far as /proc lets this user see them: another user's
// listener is counted with pid 0. `known` false where the tables could not
// be read at all.
std::vector<int> listeners(int port, bool* known = nullptr);

// The socket inodes /proc/net/tcp or tcp6 (`table`) lists as listening on
// `port`. Text in, so the parsing is tested without a network.
std::vector<unsigned long> listeningInodes(std::string_view table, int port);

} // namespace nibbler::ProcessTable

#endif
