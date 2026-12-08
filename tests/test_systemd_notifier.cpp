/**
 * @file test_systemd_notifier.cpp
 * @brief Real POSIX AF_UNIX SOCK_DGRAM unit test for src/agent/SystemdNotifier.
 *
 * Binds an actual temporary UNIX datagram socket, points NOTIFY_SOCKET at it,
 * invokes the production SystemdNotifier class, and asserts exact datagrams
 * ("READY=1", "WATCHDOG=1", "STOPPING=1", "STATUS=...") arrive on the socket.
 */

#include "SystemdNotifier.hpp"

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

#define REQUIRE(cond)                                                                              \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            std::cerr << "[FAIL] " << __FILE__ << ":" << __LINE__ << " failed: " #cond << "\n";    \
            std::exit(1);                                                                          \
        }                                                                                          \
    } while (0)

namespace {

int bindUnixDgramSocket(const std::string &path)
{
    ::unlink(path.c_str());

    int fd = ::socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    REQUIRE(fd >= 0);

    struct timeval tv{};
    tv.tv_sec = 2;
    tv.tv_usec = 0;
    REQUIRE(::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv)) == 0);

    struct sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    REQUIRE(path.size() < sizeof(addr.sun_path));
    std::memcpy(addr.sun_path, path.c_str(), path.size() + 1);

    const socklen_t addrLen =
        static_cast<socklen_t>(offsetof(struct sockaddr_un, sun_path) + path.size() + 1);
    REQUIRE(::bind(fd, reinterpret_cast<const struct sockaddr *>(&addr), addrLen) == 0);
    return fd;
}

std::string recvDatagram(int fd)
{
    char buf[256] = {};
    const ssize_t n = ::recv(fd, buf, sizeof(buf) - 1, 0);
    REQUIRE(n > 0);
    return std::string(buf, static_cast<std::size_t>(n));
}

} // namespace

int main()
{
    std::cout << "[TEST] Running real POSIX SystemdNotifier AF_UNIX tests..." << std::endl;

    // Test 1: Safe no-op when NOTIFY_SOCKET is unset
    {
        ::unsetenv("NOTIFY_SOCKET");
        ::unsetenv("WATCHDOG_USEC");
        SystemdNotifier notifier;
        REQUIRE(!notifier.isEnabled());
        REQUIRE(!notifier.notifyReady());
        REQUIRE(!notifier.notifyWatchdog());
        REQUIRE(!notifier.notifyStopping());
        REQUIRE(notifier.watchdogIntervalUs() == 0);
        std::cout << "  [PASS] Unset NOTIFY_SOCKET behaves as safe no-op." << std::endl;
    }

    // Test 2: Real AF_UNIX SOCK_DGRAM delivery via NOTIFY_SOCKET env var
    const std::string sockPath = "/tmp/mfds_sd_notify_agent_" + std::to_string(::getpid()) + ".sock";
    const int serverFd = bindUnixDgramSocket(sockPath);

    REQUIRE(::setenv("NOTIFY_SOCKET", sockPath.c_str(), 1) == 0);
    REQUIRE(::setenv("WATCHDOG_USEC", "15000000", 1) == 0);

    {
        SystemdNotifier notifier;
        REQUIRE(notifier.isEnabled());
        REQUIRE(notifier.watchdogIntervalUs() == 15000000ULL);

        REQUIRE(notifier.notifyReady());
        REQUIRE(recvDatagram(serverFd) == "READY=1");

        REQUIRE(notifier.notifyWatchdog());
        REQUIRE(recvDatagram(serverFd) == "WATCHDOG=1");

        REQUIRE(notifier.notifyStatus("Synchronizing telemetry"));
        REQUIRE(recvDatagram(serverFd) == "STATUS=Synchronizing telemetry");

        REQUIRE(notifier.notifyStopping());
        REQUIRE(recvDatagram(serverFd) == "STOPPING=1");

        std::cout << "  [PASS] Received exact READY=1, WATCHDOG=1, STATUS=..., STOPPING=1 datagrams."
                  << std::endl;
    }

    // Test 3: Explicit socketPathOverride works even when NOTIFY_SOCKET is unset
    ::unsetenv("NOTIFY_SOCKET");
    {
        SystemdNotifier notifier(sockPath);
        REQUIRE(notifier.isEnabled());
        REQUIRE(notifier.notifyWatchdog());
        REQUIRE(recvDatagram(serverFd) == "WATCHDOG=1");
        std::cout << "  [PASS] Explicit socketPathOverride delivered WATCHDOG=1." << std::endl;
    }

    // Test 4: WATCHDOG_PID match/mismatch and strict WATCHDOG_USEC validation
    {
        REQUIRE(::setenv("WATCHDOG_USEC", "15000000", 1) == 0);

        const std::string otherPid = std::to_string(::getpid() + 1);
        REQUIRE(::setenv("WATCHDOG_PID", otherPid.c_str(), 1) == 0);
        SystemdNotifier notifier;
        REQUIRE(notifier.watchdogIntervalUs() == 0);

        REQUIRE(::setenv("WATCHDOG_PID", "invalid_pid", 1) == 0);
        REQUIRE(notifier.watchdogIntervalUs() == 0);

        const std::string myPid = std::to_string(::getpid());
        REQUIRE(::setenv("WATCHDOG_PID", myPid.c_str(), 1) == 0);
        REQUIRE(notifier.watchdogIntervalUs() == 15000000ULL);

        REQUIRE(::setenv("WATCHDOG_USEC", "0", 1) == 0);
        REQUIRE(notifier.watchdogIntervalUs() == 0);

        ::unsetenv("WATCHDOG_PID");
        ::unsetenv("WATCHDOG_USEC");
        std::cout << "  [PASS] WATCHDOG_PID match/mismatch and strict WATCHDOG_USEC verified." << std::endl;
    }

    ::close(serverFd);
    ::unlink(sockPath.c_str());

    std::cout << "[TEST] All real SystemdNotifier unit tests PASSED!" << std::endl;
    return 0;
}
