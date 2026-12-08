#ifndef MFDS_AGENT_SYSFS_TELEMETRY_HPP
#define MFDS_AGENT_SYSFS_TELEMETRY_HPP

#include <QElapsedTimer>
#include <QJsonObject>
#include <QObject>
#include <QSocketNotifier>
#include <QString>
#include <QTimer>

#include <cstdint>
#include <memory>

struct TelemetryData
{
    double socTempC = 0.0;
    bool screenPower = true;
    int buttonCount = 0;
    QString watchdogMode = QStringLiteral("systemd-sd_notify");
    QString ipcStatus = QStringLiteral("synced");
    QString updatedAt;

    QJsonObject toJson() const;
};

/**
 * @brief Reads mfds_ctrl sysfs telemetry with poll/QSocketNotifier on screen_power.
 *
 * Degrades gracefully when running on a host machine without mfds_ctrl.ko loaded.
 */
class SysfsTelemetry : public QObject
{
    Q_OBJECT

public:
    explicit SysfsTelemetry(const QString &sysfsBasePath = QString(), QObject *parent = nullptr);
    ~SysfsTelemetry() override;

    void start();
    void stop();
    const TelemetryData &latestTelemetry() const;
    void setWatchdogMode(const QString &mode);
    void setIpcStatus(const QString &status);
    void setKeepaliveIntervalMs(qint64 intervalMs);
    bool isScreenPowerWatcherActive() const;

signals:
    void telemetryChanged(const TelemetryData &data);

private slots:
    void onScreenPowerEvent();
    void onPeriodicRefresh();

private:
    void openScreenPowerWatcher();
    void closeScreenPowerWatcher();
    bool readSysfsString(const QString &filePath, QString &valueOut) const;
    double readSocTempC() const;
    bool readScreenPower(bool fallback) const;
    int readButtonCount(int fallback) const;
    void writeHeartbeatIfWritable();
    void refreshAndEmit(bool forceEmit);

    QString m_sysfsBasePath;
    TelemetryData m_data;
    QTimer m_pollTimer;
    QElapsedTimer m_lastEmitTimer;
    qint64 m_keepaliveIntervalMs = 25000;
    int m_screenPowerFd = -1;
    std::unique_ptr<QSocketNotifier> m_screenPowerNotifier;
    std::uint64_t m_heartbeatSeq = 0;
    bool m_running = false;
    bool m_loggedMissingSysfs = false;
};

#endif // MFDS_AGENT_SYSFS_TELEMETRY_HPP
