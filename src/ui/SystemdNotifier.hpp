#pragma once

#include <QObject>
#include <QTimer>
#include <atomic>
#include <string>

class SystemdNotifier : public QObject
{
    Q_OBJECT

public:
    static constexpr int MAX_ALLOWED_MISSED_CYCLES = 2;

    explicit SystemdNotifier(int pingIntervalMs = 5000, QObject *parent = nullptr);
    ~SystemdNotifier() override;

    // Low-level POSIX AF_UNIX SOCK_DGRAM sd_notify client (safe no-op if NOTIFY_SOCKET unset)
    bool notify(const char *state) const;
    bool notifyReady() const;
    bool notifyWatchdog() const;
    bool notifyStopping() const;

    bool isSocketConfigured() const;
    int pingIntervalMs() const { return m_pingIntervalMs; }
    int missedHeartbeatCycles() const { return m_missedHeartbeatCycles.load(std::memory_order_relaxed); }
    bool renderHeartbeat() const { return m_renderHeartbeat.load(std::memory_order_relaxed); }
    bool dataHeartbeat() const { return m_dataHeartbeat.load(std::memory_order_relaxed); }
    bool isWatchdogHealthy() const { return missedHeartbeatCycles() < MAX_ALLOWED_MISSED_CYCLES; }

public slots:
    void startWatchdog();
    void stopWatchdog();
    void ping();
    void feedDataHeartbeat();
    Q_INVOKABLE void feedRenderHeartbeat();

private:
    int resolvePingIntervalMs(int defaultIntervalMs) const;

    int m_pingIntervalMs;
    QTimer m_pingTimer;

    std::atomic<bool> m_renderHeartbeat;
    std::atomic<bool> m_dataHeartbeat;
    std::atomic<int> m_missedHeartbeatCycles;
};
