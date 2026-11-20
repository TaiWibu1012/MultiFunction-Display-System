#include "SystemdNotifier.hpp"

#include <QDebug>

#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

SystemdNotifier::SystemdNotifier(int pingIntervalMs, QObject *parent)
    : QObject(parent)
    , m_pingIntervalMs(resolvePingIntervalMs(pingIntervalMs))
    , m_renderHeartbeat(true)
    , m_dataHeartbeat(true)
    , m_missedHeartbeatCycles(0)
{
    connect(&m_pingTimer, &QTimer::timeout, this, &SystemdNotifier::ping);
}

SystemdNotifier::~SystemdNotifier()
{
    stopWatchdog();
}

int SystemdNotifier::resolvePingIntervalMs(int defaultIntervalMs) const
{
    const char *wdUsecEnv = std::getenv("WATCHDOG_USEC");
    if (wdUsecEnv && wdUsecEnv[0] != '\0') {
        char *endPtr = nullptr;
        long long usec = std::strtoll(wdUsecEnv, &endPtr, 10);
        if (endPtr != wdUsecEnv && usec > 0) {
            // Ping at half the configured systemd WatchdogSec interval, clamped >= 1000ms
            long long halfMs = usec / 2000;
            int computed = static_cast<int>(std::max<long long>(1000, std::min<long long>(halfMs, defaultIntervalMs)));
            return computed;
        }
    }
    return std::max(1000, defaultIntervalMs);
}

bool SystemdNotifier::isSocketConfigured() const
{
    const char *socketPath = std::getenv("NOTIFY_SOCKET");
    return socketPath != nullptr && (socketPath[0] == '/' || socketPath[0] == '@');
}

bool SystemdNotifier::notify(const char *state) const
{
    if (!state || state[0] == '\0') {
        return false;
    }

    const char *socketPath = std::getenv("NOTIFY_SOCKET");
    if (!socketPath || socketPath[0] == '\0') {
        return false;
    }

    if (socketPath[0] != '/' && socketPath[0] != '@') {
        return false;
    }

    const std::size_t pathLen = std::strlen(socketPath);
    struct sockaddr_un addr;
    std::memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;

    if (pathLen >= sizeof(addr.sun_path)) {
        qWarning() << "[SystemdNotifier] NOTIFY_SOCKET path too long:" << pathLen;
        return false;
    }

    std::memcpy(addr.sun_path, socketPath, pathLen);
    socklen_t addrLen = 0;
    if (socketPath[0] == '@') {
        // Abstract namespace socket: leading '@' becomes NUL byte
        addr.sun_path[0] = '\0';
        addrLen = static_cast<socklen_t>(offsetof(struct sockaddr_un, sun_path) + pathLen);
    } else {
        addr.sun_path[pathLen] = '\0';
        addrLen = static_cast<socklen_t>(offsetof(struct sockaddr_un, sun_path) + pathLen + 1);
    }

    int fd = ::socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        qWarning() << "[SystemdNotifier] Failed to create AF_UNIX SOCK_DGRAM socket.";
        return false;
    }

    const std::size_t stateLen = std::strlen(state);
    ssize_t sent = -1;
    do {
        sent = ::sendto(
            fd,
            state,
            stateLen,
            MSG_NOSIGNAL,
            reinterpret_cast<const struct sockaddr *>(&addr),
            addrLen
        );
    } while (sent < 0 && errno == EINTR);

    ::close(fd);
    return sent == static_cast<ssize_t>(stateLen);
}

bool SystemdNotifier::notifyReady() const
{
    bool ok = notify("READY=1");
    if (ok) {
        qInfo() << "[SystemdNotifier] Sent READY=1 to systemd.";
    }
    return ok;
}

bool SystemdNotifier::notifyWatchdog() const
{
    return notify("WATCHDOG=1");
}

bool SystemdNotifier::notifyStopping() const
{
    bool ok = notify("STOPPING=1");
    if (ok) {
        qInfo() << "[SystemdNotifier] Sent STOPPING=1 to systemd.";
    }
    return ok;
}

void SystemdNotifier::startWatchdog()
{
    m_renderHeartbeat.store(true, std::memory_order_relaxed);
    m_dataHeartbeat.store(true, std::memory_order_relaxed);
    m_missedHeartbeatCycles.store(0, std::memory_order_relaxed);

    if (!m_pingTimer.isActive()) {
        m_pingTimer.start(m_pingIntervalMs);
        qInfo() << "[SystemdNotifier] Watchdog heartbeat gate active (interval:"
                << m_pingIntervalMs << "ms, socketConfigured:" << isSocketConfigured() << ").";
    }
    ping();
}

void SystemdNotifier::stopWatchdog()
{
    if (m_pingTimer.isActive()) {
        m_pingTimer.stop();
    }
}

void SystemdNotifier::feedDataHeartbeat()
{
    m_dataHeartbeat.store(true, std::memory_order_relaxed);
}

void SystemdNotifier::feedRenderHeartbeat()
{
    m_renderHeartbeat.store(true, std::memory_order_relaxed);
}

void SystemdNotifier::ping()
{
    const bool renderOk = m_renderHeartbeat.exchange(false, std::memory_order_acq_rel);
    const bool dataOk = m_dataHeartbeat.exchange(false, std::memory_order_acq_rel);

    if (!renderOk || !dataOk) {
        const int misses = ++m_missedHeartbeatCycles;
        qWarning() << "[SystemdNotifier] Subsystem health check missing cycle!"
                   << "Misses:" << misses << "/" << MAX_ALLOWED_MISSED_CYCLES
                   << "(Render:" << renderOk << "Data:" << dataOk << ")";

        if (misses >= MAX_ALLOWED_MISSED_CYCLES) {
            qCritical() << "[SystemdNotifier] SUBSYSTEM STALLED! Halting WATCHDOG=1 pings so systemd restarts service.";
            return;
        }
    } else {
        m_missedHeartbeatCycles.store(0, std::memory_order_relaxed);
    }

    notifyWatchdog();
}
