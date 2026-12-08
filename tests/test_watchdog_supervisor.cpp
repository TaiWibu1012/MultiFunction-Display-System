/**
 * @file test_watchdog_supervisor.cpp
 * @brief Real Integration & Concurrency Test for src/ui/SystemdNotifier watchdog gate.
 *
 * Compiles and exercises the production src/ui/SystemdNotifier class against a real
 * bound AF_UNIX SOCK_DGRAM socket (NOTIFY_SOCKET):
 * 1. Static data keepalive (100 cycles): WATCHDOG=1 datagrams arrive, 0 missed cycles.
 * 2. Subsystem stall detection: Halts WATCHDOG=1 datagrams after >= 2 missed cycles.
 * 3. READY=1 / STOPPING=1 lifecycle datagrams.
 * 4. Multi-threaded concurrency safety (render + data + ping threads, 1000 cycles).
 */

#include "SystemdNotifier.hpp"

#include <QCoreApplication>

#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <thread>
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
    tv.tv_sec = 0;
    tv.tv_usec = 100000; // 100 ms timeout for negative assertions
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

bool tryRecvDatagram(int fd, std::string &out)
{
    char buf[256] = {};
    const ssize_t n = ::recv(fd, buf, sizeof(buf) - 1, 0);
    if (n <= 0) {
        return false;
    }
    out.assign(buf, static_cast<std::size_t>(n));
    return true;
}

void drainSocket(int fd)
{
    char buf[256];
    while (::recv(fd, buf, sizeof(buf), MSG_DONTWAIT) > 0) {
    }
}

} // namespace

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);

    std::cout << "[TEST] Running real UI SystemdNotifier Watchdog Gate tests..." << std::endl;

    const std::string sockPath = "/tmp/mfds_sd_notify_ui_" + std::to_string(::getpid()) + ".sock";
    const int serverFd = bindUnixDgramSocket(sockPath);
    REQUIRE(::setenv("NOTIFY_SOCKET", sockPath.c_str(), 1) == 0);

    // Test 1: Lifecycle READY=1 / STOPPING=1 and static data keepalive (100 cycles)
    {
        SystemdNotifier notifier(5000);
        REQUIRE(notifier.isSocketConfigured());

        std::string msg;
        REQUIRE(notifier.notifyReady());
        REQUIRE(tryRecvDatagram(serverFd, msg) && msg == "READY=1");

        for (int cycle = 0; cycle < 100; ++cycle) {
            notifier.feedDataHeartbeat();
            notifier.feedRenderHeartbeat();
            notifier.ping();
            REQUIRE(tryRecvDatagram(serverFd, msg) && msg == "WATCHDOG=1");
            REQUIRE(notifier.missedHeartbeatCycles() == 0);
            REQUIRE(notifier.isWatchdogHealthy());
        }

        REQUIRE(notifier.notifyStopping());
        REQUIRE(tryRecvDatagram(serverFd, msg) && msg == "STOPPING=1");
        std::cout << "  [PASS] Test 1: Static data keepalive (100 WATCHDOG=1 cycles) + READY/STOPPING ok."
                  << std::endl;
    }

    // Test 2: Subsystem Stall Detection halts WATCHDOG=1 at missed cycle 2
    {
        drainSocket(serverFd);
        SystemdNotifier notifier(5000);
        // Consume initial armed heartbeats first
        notifier.ping();
        std::string msg;
        REQUIRE(tryRecvDatagram(serverFd, msg) && msg == "WATCHDOG=1");

        // Cycle 1: Render stalled (only data fed) -> 1 missed cycle, still pings
        notifier.feedDataHeartbeat();
        notifier.ping();
        REQUIRE(notifier.missedHeartbeatCycles() == 1);
        REQUIRE(notifier.isWatchdogHealthy());
        REQUIRE(tryRecvDatagram(serverFd, msg) && msg == "WATCHDOG=1");

        // Cycle 2: Render still stalled -> 2 missed cycles, MUST halt WATCHDOG=1
        notifier.feedDataHeartbeat();
        notifier.ping();
        REQUIRE(notifier.missedHeartbeatCycles() == 2);
        REQUIRE(!notifier.isWatchdogHealthy());
        REQUIRE(!tryRecvDatagram(serverFd, msg));

        std::cout << "  [PASS] Test 2: Stalled render subsystem halted WATCHDOG=1 at cycle 2." << std::endl;
    }

    // Test 3: Multi-Threaded Stress Test (Render + Data + Watchdog Ping)
    {
        drainSocket(serverFd);
        SystemdNotifier notifier(5000);
        std::atomic<bool> running{true};
        std::atomic<std::uint64_t> renderBeats{0};
        std::atomic<std::uint64_t> dataBeats{0};

        std::thread renderThread([&]() {
            while (running.load(std::memory_order_relaxed)) {
                notifier.feedRenderHeartbeat();
                renderBeats.fetch_add(1, std::memory_order_release);
            }
        });

        std::thread dataThread([&]() {
            while (running.load(std::memory_order_relaxed)) {
                notifier.feedDataHeartbeat();
                dataBeats.fetch_add(1, std::memory_order_release);
            }
        });

        for (int i = 0; i < 1000; ++i) {
            notifier.ping();
            drainSocket(serverFd);
            std::this_thread::sleep_for(std::chrono::microseconds(50));
        }

        // Wait for at least two full feed cycles on both worker threads after the burst
        // so one final ping() deterministically observes fresh render + data heartbeats.
        const std::uint64_t rSnap = renderBeats.load(std::memory_order_acquire);
        const std::uint64_t dSnap = dataBeats.load(std::memory_order_acquire);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        while ((renderBeats.load(std::memory_order_acquire) < rSnap + 2 ||
                dataBeats.load(std::memory_order_acquire) < dSnap + 2) &&
               std::chrono::steady_clock::now() < deadline) {
            std::this_thread::yield();
        }
        REQUIRE(renderBeats.load(std::memory_order_acquire) >= rSnap + 2);
        REQUIRE(dataBeats.load(std::memory_order_acquire) >= dSnap + 2);

        notifier.ping();
        drainSocket(serverFd);

        running.store(false, std::memory_order_relaxed);
        renderThread.join();
        dataThread.join();

        REQUIRE(notifier.isWatchdogHealthy());
        REQUIRE(notifier.missedHeartbeatCycles() == 0);
        std::cout << "  [PASS] Test 3: Multi-threaded concurrent heartbeat feeding passed (1,000 pings)."
                  << std::endl;
    }

    // Test 4: SdNotify delegation & WATCHDOG_PID / WATCHDOG_USEC interval resolution
    {
        REQUIRE(::setenv("WATCHDOG_USEC", "6000000", 1) == 0);
        REQUIRE(::unsetenv("WATCHDOG_PID") == 0);
        {
            SystemdNotifier n(10000);
            REQUIRE(n.pingIntervalMs() == 3000);
        }

        const std::string selfPid = std::to_string(::getpid());
        REQUIRE(::setenv("WATCHDOG_PID", selfPid.c_str(), 1) == 0);
        {
            SystemdNotifier n(10000);
            REQUIRE(n.pingIntervalMs() == 3000);
        }

        const std::string otherPid = std::to_string(::getpid() + 100000);
        REQUIRE(::setenv("WATCHDOG_PID", otherPid.c_str(), 1) == 0);
        {
            SystemdNotifier n(10000);
            REQUIRE(n.pingIntervalMs() == 10000);
        }

        REQUIRE(::unsetenv("NOTIFY_SOCKET") == 0);
        {
            SystemdNotifier n(5000);
            REQUIRE(!n.isSocketConfigured());
            REQUIRE(!n.notifyReady());
        }

        REQUIRE(::unsetenv("WATCHDOG_PID") == 0);
        REQUIRE(::unsetenv("WATCHDOG_USEC") == 0);
        std::cout << "  [PASS] Test 4: SdNotify delegation & WATCHDOG_PID/WATCHDOG_USEC verified." << std::endl;
    }

    ::close(serverFd);
    ::unlink(sockPath.c_str());

    std::cout << "[TEST] All real UI SystemdNotifier Watchdog tests PASSED!" << std::endl;
    return 0;
}
