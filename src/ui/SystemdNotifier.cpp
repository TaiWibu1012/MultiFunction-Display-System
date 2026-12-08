#include "SystemdNotifier.hpp"
#include "SdNotify.hpp"

#include <QDebug>

#include <algorithm>
#include <cstdlib>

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
    const std::uint64_t usec = mfds::readWatchdogIntervalUs();
    if (usec > 0) {
        // Ping at half the configured systemd WatchdogSec interval, clamped >= 1000ms
        const std::uint64_t halfMs = usec / 2000ULL;
        const int clampedDefault = std::max(1000, defaultIntervalMs);
        const std::uint64_t bounded = std::min<std::uint64_t>(halfMs, static_cast<std::uint64_t>(clampedDefault));
        return static_cast<int>(std::max<std::uint64_t>(1000ULL, bounded));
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
    return mfds::sdNotifySend(state);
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
