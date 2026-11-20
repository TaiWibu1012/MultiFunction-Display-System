#include "SysfsTelemetry.hpp"
#include "mfds_ctrl.h"

#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>

#include <array>
#include <cerrno>
#include <cmath>
#include <cstring>
#include <fcntl.h>
#include <unistd.h>

namespace {
constexpr int kTelemetryRefreshMs = 5000;
constexpr const char *kFallbackThermalZone = "/sys/class/thermal/thermal_zone0/temp";
} // namespace

QJsonObject TelemetryData::toJson() const
{
    QJsonObject obj;
    obj.insert(QStringLiteral("soc_temp_c"), socTempC);
    obj.insert(QStringLiteral("screen_power"), screenPower);
    obj.insert(QStringLiteral("button_count"), buttonCount);
    obj.insert(QStringLiteral("watchdog_mode"), watchdogMode);
    obj.insert(QStringLiteral("ipc_status"), ipcStatus);
    obj.insert(QStringLiteral("updated_at"), updatedAt);
    return obj;
}

SysfsTelemetry::SysfsTelemetry(const QString &sysfsBasePath, QObject *parent)
    : QObject(parent)
{
    if (!sysfsBasePath.trimmed().isEmpty()) {
        m_sysfsBasePath = QDir::cleanPath(sysfsBasePath.trimmed());
    } else {
        const QByteArray envPath = qgetenv("MFDS_SYSFS_PATH").trimmed();
        m_sysfsBasePath = envPath.isEmpty()
                              ? QString::fromLatin1(MFDS_SYSFS_PATH)
                              : QDir::cleanPath(QString::fromUtf8(envPath));
    }

    m_data.updatedAt = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);

    m_pollTimer.setInterval(kTelemetryRefreshMs);
    connect(&m_pollTimer, &QTimer::timeout, this, &SysfsTelemetry::onPeriodicRefresh);
}

SysfsTelemetry::~SysfsTelemetry()
{
    stop();
}

void SysfsTelemetry::start()
{
    if (m_running) {
        return;
    }
    m_running = true;

    openScreenPowerWatcher();
    refreshAndEmit(true);
    writeHeartbeatIfWritable();
    m_pollTimer.start();
}

void SysfsTelemetry::stop()
{
    m_running = false;
    m_pollTimer.stop();
    closeScreenPowerWatcher();
}

const TelemetryData &SysfsTelemetry::latestTelemetry() const
{
    return m_data;
}

void SysfsTelemetry::setWatchdogMode(const QString &mode)
{
    m_data.watchdogMode = mode;
}

void SysfsTelemetry::setIpcStatus(const QString &status)
{
    m_data.ipcStatus = status;
}

void SysfsTelemetry::openScreenPowerWatcher()
{
    closeScreenPowerWatcher();

    const QString path = QDir(m_sysfsBasePath).filePath(QStringLiteral("screen_power"));
    const QByteArray encodedPath = QFile::encodeName(path);

    const int fd = ::open(encodedPath.constData(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
        qInfo() << "[SysfsTelemetry] Driver sysfs not present at" << path
                << "- running in host fallback mode";
        return;
    }

    // Perform initial read from offset 0 to clear sysfs poll state before arming notifier.
    std::array<char, 32> buf{};
    const ssize_t initialRead = ::pread(fd, buf.data(), buf.size() - 1, 0);
    (void)initialRead;

    m_screenPowerFd = fd;
    m_screenPowerNotifier = std::make_unique<QSocketNotifier>(
        m_screenPowerFd, QSocketNotifier::Exception, this);
    connect(m_screenPowerNotifier.get(), &QSocketNotifier::activated,
            this, &SysfsTelemetry::onScreenPowerEvent);

    qInfo() << "[SysfsTelemetry] Watching sysfs events via poll/QSocketNotifier on" << path;
}

void SysfsTelemetry::closeScreenPowerWatcher()
{
    if (m_screenPowerNotifier) {
        m_screenPowerNotifier->setEnabled(false);
        m_screenPowerNotifier.reset();
    }
    if (m_screenPowerFd >= 0) {
        ::close(m_screenPowerFd);
        m_screenPowerFd = -1;
    }
}

void SysfsTelemetry::onScreenPowerEvent()
{
    if (m_screenPowerFd >= 0) {
        std::array<char, 32> buf{};
        const ssize_t n = ::pread(m_screenPowerFd, buf.data(), buf.size() - 1, 0);
        if (n > 0) {
            const QString val = QString::fromLatin1(buf.data(), static_cast<int>(n)).trimmed();
            m_data.screenPower = (val != QLatin1String("0"));
        }
    }

    refreshAndEmit(true);
}

void SysfsTelemetry::onPeriodicRefresh()
{
    writeHeartbeatIfWritable();
    refreshAndEmit(false);
}

bool SysfsTelemetry::readSysfsString(const QString &filePath, QString &valueOut) const
{
    QFile file(filePath);
    if (!file.exists() || !file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return false;
    }
    valueOut = QString::fromLatin1(file.readAll()).trimmed();
    return !valueOut.isEmpty();
}

double SysfsTelemetry::readSocTempC() const
{
    const QDir base(m_sysfsBasePath);
    QString raw;

    if (readSysfsString(base.filePath(QStringLiteral("temp_mc")), raw)) {
        bool ok = false;
        const double milliC = raw.toDouble(&ok);
        if (ok && std::isfinite(milliC)) {
            return std::round((milliC / 1000.0) * 10.0) / 10.0;
        }
    }

    if (readSysfsString(base.filePath(QStringLiteral("soc_temp")), raw)) {
        bool ok = false;
        const double val = raw.toDouble(&ok);
        if (ok && std::isfinite(val)) {
            const double tempC = (val > 200.0) ? (val / 1000.0) : val;
            return std::round(tempC * 10.0) / 10.0;
        }
    }

    if (readSysfsString(QString::fromLatin1(kFallbackThermalZone), raw)) {
        bool ok = false;
        const double milliC = raw.toDouble(&ok);
        if (ok && std::isfinite(milliC)) {
            return std::round((milliC / 1000.0) * 10.0) / 10.0;
        }
    }

    return 0.0;
}

bool SysfsTelemetry::readScreenPower(bool fallback) const
{
    QString raw;
    if (!readSysfsString(QDir(m_sysfsBasePath).filePath(QStringLiteral("screen_power")), raw)) {
        return fallback;
    }
    return raw != QLatin1String("0");
}

int SysfsTelemetry::readButtonCount(int fallback) const
{
    QString raw;
    if (!readSysfsString(QDir(m_sysfsBasePath).filePath(QStringLiteral("button_count")), raw)) {
        return fallback;
    }
    bool ok = false;
    const int count = raw.toInt(&ok);
    return (ok && count >= 0) ? count : fallback;
}

void SysfsTelemetry::writeHeartbeatIfWritable()
{
    const QString heartbeatPath = QDir(m_sysfsBasePath).filePath(QStringLiteral("heartbeat"));
    const QByteArray encodedPath = QFile::encodeName(heartbeatPath);

    const int fd = ::open(encodedPath.constData(), O_WRONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
        // Expected when driver is absent or attribute is read-only for unprivileged user.
        return;
    }

    ++m_heartbeatSeq;
    const QByteArray payload = QByteArray::number(static_cast<qulonglong>(m_heartbeatSeq)) + '\n';
    const ssize_t written = ::write(fd, payload.constData(), static_cast<std::size_t>(payload.size()));
    (void)written;
    ::close(fd);
}

void SysfsTelemetry::refreshAndEmit(bool forceEmit)
{
    const double newTemp = readSocTempC();
    const bool newScreenPower = readScreenPower(m_data.screenPower);
    const int newButtonCount = readButtonCount(m_data.buttonCount);

    const bool changed = forceEmit ||
                         std::abs(newTemp - m_data.socTempC) >= 0.1 ||
                         newScreenPower != m_data.screenPower ||
                         newButtonCount != m_data.buttonCount;

    m_data.socTempC = newTemp;
    m_data.screenPower = newScreenPower;
    m_data.buttonCount = newButtonCount;
    m_data.updatedAt = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);

    if (changed) {
        emit telemetryChanged(m_data);
    }
}
