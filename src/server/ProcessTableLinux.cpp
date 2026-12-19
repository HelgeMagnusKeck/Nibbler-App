// The process table on Linux, read from /proc: the programs that run, and
// which of them listens on a TCP port (the socket's inode in
// /proc/net/tcp*, found again among a process's descriptors).

#include "ProcessTableLinux.h"

#ifndef _WIN32

#include "core/utils/Paths.h"
#include "core/utils/StringUtils.h"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <set>

#include <unistd.h>

namespace nibbler::ProcessTable {

namespace {

namespace fs = std::filesystem;

// The numbers among /proc's folders: the processes.
std::vector<int> allPids()
{
    std::vector<int> pids;
    std::error_code error;
    for (fs::directory_iterator it("/proc", error); !error && it != fs::directory_iterator(); it.increment(error)) {
        const std::string name = it->path().filename().string();
        if (name.empty() || name.find_first_not_of("0123456789") != std::string::npos)
            continue;
        pids.push_back(std::atoi(name.c_str()));
    }
    return pids;
}

std::string commandName(int pid)
{
    std::string text;
    if (!Paths::readFile(format("/proc/%d/comm", pid), &text))
        return {};
    return trimmed(text);
}

} // namespace

std::string executable(int pid)
{
    std::error_code error;
    std::string path = fs::read_symlink(format("/proc/%d/exe", pid), error).string();
    if (error)
        return {};
    constexpr std::string_view kDeleted = " (deleted)";
    if (path.size() > kDeleted.size() && path.ends_with(kDeleted))
        path.resize(path.size() - kDeleted.size());
    return path;
}

std::vector<int> named(const std::string& name)
{
    std::vector<int> out;
    for (const int pid : allPids()) {
        const std::string exe = executable(pid);
        const std::string program = exe.empty() ? commandName(pid) : Paths::fileName(exe);
        if (program == name)
            out.push_back(pid);
    }
    return out;
}

std::vector<unsigned long> listeningInodes(std::string_view table, int port)
{
    // "  sl  local_address rem_address   st tx_queue rx_queue tr tm->when
    // retrnsmt   uid  timeout inode": the local address ends in ":<port in
    // hex>", and state 0A is LISTEN.
    std::vector<unsigned long> inodes;
    bool header = true;
    for (const std::string& raw : split(table, '\n')) {
        if (header) {
            header = false;
            continue;
        }
        std::vector<std::string> fields;
        for (const std::string& field : split(trimmed(raw), ' '))
            if (!field.empty())
                fields.push_back(field);
        if (fields.size() < 10 || fields[3] != "0A")
            continue;
        const size_t colon = fields[1].rfind(':');
        if (colon == std::string::npos)
            continue;
        const long local = std::strtol(fields[1].c_str() + colon + 1, nullptr, 16);
        if (local != port)
            continue;
        inodes.push_back(std::strtoul(fields[9].c_str(), nullptr, 10));
    }
    return inodes;
}

std::vector<int> listeners(int port, bool* known)
{
    std::set<unsigned long> inodes;
    bool read = false;
    for (const char* file : { "/proc/net/tcp", "/proc/net/tcp6" }) {
        std::string text;
        if (!Paths::readFile(file, &text))
            continue;
        read = true;
        for (const unsigned long inode : listeningInodes(text, port))
            if (inode != 0)
                inodes.insert(inode);
    }
    if (known)
        *known = read;
    std::vector<int> out;
    if (inodes.empty())
        return out;

    std::set<unsigned long> found;
    for (const int pid : allPids()) {
        std::error_code error;
        for (fs::directory_iterator it(format("/proc/%d/fd", pid), error);
             !error && it != fs::directory_iterator(); it.increment(error)) {
            std::error_code linkError;
            const std::string target = fs::read_symlink(it->path(), linkError).string();
            // "socket:[12345]"
            if (linkError || !startsWith(target, "socket:["))
                continue;
            const unsigned long inode = std::strtoul(target.c_str() + 8, nullptr, 10);
            if (!inodes.count(inode))
                continue;
            found.insert(inode);
            if (std::find(out.begin(), out.end(), pid) == out.end())
                out.push_back(pid);
        }
    }
    // A socket no process of this user's holds: someone else's listener.
    if (found.size() < inodes.size())
        out.push_back(0);
    return out;
}

} // namespace nibbler::ProcessTable

#endif
