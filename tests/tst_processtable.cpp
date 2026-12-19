// Linux only: what /proc says about the processes -- the program each runs,
// those of one name, and who listens on a TCP port -- which ServerProcess,
// ServerMemory and the package installer ask in place of Windows' tables.
#define NIBBLER_TEST_SUITE "TestProcessTable"
#include "NibblerTest.h"

#include "server/ProcessTableLinux.h"

#include <algorithm>
#include <climits>
#include <cstdlib>
#include <string>
#include <vector>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

using namespace nibbler;

namespace {

bool contains(const std::vector<int>& pids, int pid)
{
    return std::find(pids.begin(), pids.end(), pid) != pids.end();
}

// A listening socket of this process's on a free port of the loopback
// address (IPv4 or IPv6); closed with the object.
class Listener
{
public:
    explicit Listener(bool ipv6)
    {
        m_socket = ::socket(ipv6 ? AF_INET6 : AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
        if (m_socket < 0)
            return;
        bool bound = false;
        if (ipv6) {
            sockaddr_in6 address = {};
            address.sin6_family = AF_INET6;
            address.sin6_addr = in6addr_loopback;
            bound = ::bind(m_socket, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0;
        } else {
            sockaddr_in address = {};
            address.sin_family = AF_INET;
            address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
            bound = ::bind(m_socket, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0;
        }
        if (!bound || ::listen(m_socket, 4) != 0)
            return;
        sockaddr_storage address = {};
        socklen_t length = sizeof(address);
        if (::getsockname(m_socket, reinterpret_cast<sockaddr*>(&address), &length) != 0)
            return;
        m_port = ipv6 ? ntohs(reinterpret_cast<sockaddr_in6*>(&address)->sin6_port)
                      : ntohs(reinterpret_cast<sockaddr_in*>(&address)->sin_port);
    }
    ~Listener()
    {
        if (m_socket >= 0)
            ::close(m_socket);
    }
    Listener(const Listener&) = delete;
    Listener& operator=(const Listener&) = delete;

    int port() const { return m_port; }

private:
    int m_socket = -1;
    int m_port = 0;
};

// /proc/net/tcp as the kernel writes it: a listener on 0.0.0.0:8085 (1F95),
// one on 127.0.0.1:8086, an established connection from port 8085, and a
// line that is cut short.
const char* kTcpTable =
    "  sl  local_address rem_address   st tx_queue rx_queue tr tm->when retrnsmt   uid  timeout inode\n"
    "   0: 00000000:1F95 00000000:0000 0A 00000000:00000000 00:00000000 00000000  1000        0 41234 1 "
    "0000000000000000 100 0 0 10 0\n"
    "   1: 0100007F:1F96 00000000:0000 0A 00000000:00000000 00:00000000 00000000  1000        0 41299 1 "
    "0000000000000000 100 0 0 10 0\n"
    "   2: 0100007F:1F95 0100007F:C350 01 00000000:00000000 00:00000000 00000000  1000        0 41300 1 "
    "0000000000000000 20 4 30 10 -1\n"
    "   3: 0100007F:1F95\n";

// /proc/net/tcp6: a listener on [::]:8085.
const char* kTcp6Table =
    "  sl  local_address                         remote_address                        st tx_queue rx_queue tr "
    "tm->when retrnsmt   uid  timeout inode\n"
    "   0: 00000000000000000000000000000000:1F95 00000000000000000000000000000000:0000 0A 00000000:00000000 "
    "00:00000000 00000000  1000        0 52001 1 0000000000000000 100 0 0 10 0\n";

} // namespace

// Only listeners on the port, by their inodes.
NIBBLER_TEST_CASE(parsesTheTcpTables)
{
    NIBBLER_COMPARE(ProcessTable::listeningInodes(kTcpTable, 8085), (std::vector<unsigned long>{ 41234 }));
    NIBBLER_COMPARE(ProcessTable::listeningInodes(kTcpTable, 8086), (std::vector<unsigned long>{ 41299 }));
    NIBBLER_VERIFY(ProcessTable::listeningInodes(kTcpTable, 50000).empty());
    NIBBLER_COMPARE(ProcessTable::listeningInodes(kTcp6Table, 8085), (std::vector<unsigned long>{ 52001 }));
    NIBBLER_VERIFY(ProcessTable::listeningInodes("", 8085).empty());
    // The header alone, or no header: nothing read from it.
    NIBBLER_VERIFY(ProcessTable::listeningInodes(
                       "   0: 00000000:1F95 00000000:0000 0A 00000000:00000000 00:00000000 00000000  1000 0 41234\n",
                       8085)
                       .empty());
}

// This process: its program, found by name, and found listening on a port
// it holds, IPv4 and IPv6.
NIBBLER_TEST_CASE(findsThisProcess)
{
    const int self = static_cast<int>(::getpid());
    char resolved[PATH_MAX] = {};
    NIBBLER_VERIFY(::realpath("/proc/self/exe", resolved) != nullptr);
    NIBBLER_COMPARE(ProcessTable::executable(self), std::string(resolved));
    NIBBLER_VERIFY(contains(ProcessTable::named("tst_processtable"), self));
    NIBBLER_VERIFY(!contains(ProcessTable::named("no-such-program-here"), self));
    NIBBLER_COMPARE(ProcessTable::executable(-5), std::string());

    for (const bool ipv6 : { false, true }) {
        NIBBLER_DATA_ROW(ipv6 ? "IPv6" : "IPv4");
        const Listener listener(ipv6);
        if (listener.port() == 0) {
            // A machine without IPv6 on its loopback.
            NIBBLER_VERIFY(ipv6);
            continue;
        }
        bool known = false;
        const std::vector<int> pids = ProcessTable::listeners(listener.port(), &known);
        NIBBLER_VERIFY(known);
        NIBBLER_COMPARE(pids, (std::vector<int>{ self }));
    }
}

// A port nobody listens on.
NIBBLER_TEST_CASE(aFreePortHasNoListeners)
{
    int port = 0;
    {
        const Listener listener(false);
        port = listener.port();
    }
    NIBBLER_VERIFY(port > 0);
    bool known = false;
    NIBBLER_VERIFY(ProcessTable::listeners(port, &known).empty());
    NIBBLER_VERIFY(known);
}
