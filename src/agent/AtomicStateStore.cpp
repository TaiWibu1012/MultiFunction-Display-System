#include "AtomicStateStore.hpp"

#include <QByteArray>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QRegularExpression>
#include <QSet>

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <unistd.h>

namespace {
constexpr const char *kDefaultDataDir = "/var/lib/mfds";
constexpr const char *kDefaultRuntimeStateDir = "/run/mfds";
constexpr const char *kDataFileName = "data.json";
constexpr const char *kStateFileName = "state.json";
constexpr int kMaxAllowedFailures = 3;
constexpr qint64 kMaxJsonBytes = 1 * 1024 * 1024;

bool isValidPriority(const QString &priority)
{
    static const QSet<QString> kAllowed = {
        QStringLiteral("normal"),
        QStringLiteral("urgent"),
        QStringLiteral("info"),
        QStringLiteral("update"),
        QStringLiteral("notice")
    };
    return kAllowed.contains(priority);
}

bool isValidTimeSlot(const QString &timeSlot)
{
    static const QRegularExpression kTimeSlotRe(
        QStringLiteral("^([01][0-9]|2[0-3]):[0-5][0-9] - ([01][0-9]|2[0-3]):[0-5][0-9]$"));
    return kTimeSlotRe.match(timeSlot).hasMatch();
}

void setError(QString *errorOut, const QString &message)
{
    if (errorOut != nullptr) {
        *errorOut = message;
    }
}

bool fsyncDirectory(const QByteArray &dirPath, QString *errorOut)
{
    const int dirFd = ::open(dirPath.constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (dirFd < 0) {
        setError(errorOut, QStringLiteral("open(%1) for dir fsync failed: %2")
                               .arg(QFile::decodeName(dirPath),
                                    QString::fromLocal8Bit(std::strerror(errno))));
        return false;
    }

    if (::fsync(dirFd) != 0) {
        const int savedErr = errno;
        ::close(dirFd);
        setError(errorOut, QStringLiteral("fsync(%1) failed: %2")
                               .arg(QFile::decodeName(dirPath),
                                    QString::fromLocal8Bit(std::strerror(savedErr))));
        return false;
    }

    if (::close(dirFd) != 0) {
        const int savedErr = errno;
        setError(errorOut, QStringLiteral("close(%1) after dir fsync failed: %2")
                               .arg(QFile::decodeName(dirPath),
                                    QString::fromLocal8Bit(std::strerror(savedErr))));
        return false;
    }

    return true;
}

void preserveRejectedFile(const QString &sourcePath, const QString &reason)
{
    const QString rejectedPath = sourcePath + QStringLiteral(".rejected");
    qWarning() << "[AtomicStateStore] Rejecting corrupt/invalid state file" << sourcePath
               << ":" << reason << "- saving copy to" << rejectedPath;

    QFile::remove(rejectedPath);
    if (!QFile::copy(sourcePath, rejectedPath)) {
        const QByteArray srcEnc = QFile::encodeName(sourcePath);
        const QByteArray dstEnc = QFile::encodeName(rejectedPath);
        if (::rename(srcEnc.constData(), dstEnc.constData()) != 0) {
            qWarning() << "[AtomicStateStore] Failed to preserve rejected file" << rejectedPath
                       << ":" << QString::fromLocal8Bit(std::strerror(errno));
        }
    }
}
} // namespace

AtomicStateStore::AtomicStateStore(const QString &dataDirOverride,
                                   const QString &stateDirOverride)
{
    if (!dataDirOverride.trimmed().isEmpty()) {
        m_dataDir = QDir::cleanPath(dataDirOverride.trimmed());
    } else {
        const QByteArray envDir = qgetenv("MFDS_DATA_DIR").trimmed();
        m_dataDir = envDir.isEmpty()
                        ? QString::fromLatin1(kDefaultDataDir)
                        : QDir::cleanPath(QString::fromUtf8(envDir));
    }

    m_dataFilePath = QDir(m_dataDir).filePath(QString::fromLatin1(kDataFileName));

    if (!stateDirOverride.trimmed().isEmpty()) {
        m_stateDir = QDir::cleanPath(stateDirOverride.trimmed());
    } else {
        const QByteArray envStateDir = qgetenv("MFDS_STATE_DIR").trimmed();
        if (!envStateDir.isEmpty()) {
            m_stateDir = QDir::cleanPath(QString::fromUtf8(envStateDir));
        } else if (::access(kDefaultRuntimeStateDir, W_OK | X_OK) == 0) {
            m_stateDir = QString::fromLatin1(kDefaultRuntimeStateDir);
        } else {
            m_stateDir = m_dataDir;
        }
    }

    m_stateFilePath = QDir(m_stateDir).filePath(QString::fromLatin1(kStateFileName));
}

QString AtomicStateStore::dataDir() const
{
    return m_dataDir;
}

QString AtomicStateStore::dataFilePath() const
{
    return m_dataFilePath;
}

QString AtomicStateStore::stateDir() const
{
    return m_stateDir;
}

QString AtomicStateStore::stateFilePath() const
{
    return m_stateFilePath;
}

bool AtomicStateStore::isHealthy() const
{
    return m_consecutiveFailures < kMaxAllowedFailures;
}

int AtomicStateStore::consecutiveFailures() const
{
    return m_consecutiveFailures;
}

bool AtomicStateStore::loadExisting(QJsonObject &outRoot, QString *errorOut) const
{
    QFile file(m_dataFilePath);
    if (!file.exists()) {
        setError(errorOut, QStringLiteral("State file does not exist: %1").arg(m_dataFilePath));
        return false;
    }

    if (file.size() > kMaxJsonBytes) {
        const QString errMsg = QStringLiteral("State file %1 size (%2 bytes) exceeds %3 byte cap")
                                   .arg(m_dataFilePath)
                                   .arg(file.size())
                                   .arg(kMaxJsonBytes);
        preserveRejectedFile(m_dataFilePath, errMsg);
        setError(errorOut, errMsg);
        return false;
    }

    if (!file.open(QIODevice::ReadOnly)) {
        setError(errorOut, QStringLiteral("Failed to open %1: %2").arg(m_dataFilePath, file.errorString()));
        return false;
    }

    const QByteArray raw = file.read(kMaxJsonBytes + 1);
    file.close();

    if (raw.size() > kMaxJsonBytes) {
        const QString errMsg = QStringLiteral("State file %1 payload exceeds %2 byte cap")
                                   .arg(m_dataFilePath)
                                   .arg(kMaxJsonBytes);
        preserveRejectedFile(m_dataFilePath, errMsg);
        setError(errorOut, errMsg);
        return false;
    }

    QJsonParseError parseError{};
    const QJsonDocument doc = QJsonDocument::fromJson(raw, &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
        const QString errMsg = QStringLiteral("Invalid JSON in %1: %2")
                                   .arg(m_dataFilePath, parseError.errorString());
        preserveRejectedFile(m_dataFilePath, errMsg);
        setError(errorOut, errMsg);
        return false;
    }

    const QJsonObject obj = doc.object();
    QString validationErr;
    if (!validatePayload(obj, &validationErr)) {
        preserveRejectedFile(m_dataFilePath, validationErr);
        setError(errorOut, validationErr);
        return false;
    }

    outRoot = obj;
    return true;
}

QJsonObject AtomicStateStore::defaultBaselineState()
{
    QJsonObject systemObj;
    systemObj.insert(QStringLiteral("device_name"), QStringLiteral("MFDS-Display-Node-01"));
    systemObj.insert(QStringLiteral("location"), QStringLiteral("Khu Vực Trung Tâm Điều Hành"));
    systemObj.insert(QStringLiteral("banner_title"), QStringLiteral("HỆ THỐNG HIỂN THỊ ĐA CHỨC NĂNG (MFDS)"));

    QJsonArray newsTicker;
    newsTicker.append(QStringLiteral("HỆ THỐNG HIỂN THỊ ĐA CHỨC NĂNG (MFDS) - CHẾ ĐỘ VẬN HÀNH ỔN ĐỊNH"));

    QJsonObject root;
    root.insert(QStringLiteral("version"), QStringLiteral("1.0.0"));
    root.insert(QStringLiteral("system"), systemObj);
    root.insert(QStringLiteral("notices"), QJsonArray());
    root.insert(QStringLiteral("schedules"), QJsonArray());
    root.insert(QStringLiteral("news_ticker"), newsTicker);
    return root;
}

bool AtomicStateStore::validateRuntimeState(const QJsonObject &stateRoot, QString *errorOut)
{
    // Optional weather object validation
    if (stateRoot.contains(QStringLiteral("weather"))) {
        if (!stateRoot.value(QStringLiteral("weather")).isObject()) {
            setError(errorOut, QStringLiteral("weather must be an object"));
            return false;
        }
        const QJsonObject w = stateRoot.value(QStringLiteral("weather")).toObject();
        if (!w.value(QStringLiteral("temperature_c")).isDouble() ||
            !w.value(QStringLiteral("humidity_pct")).isDouble() ||
            !w.value(QStringLiteral("icon")).isString() ||
            !w.value(QStringLiteral("description")).isString() ||
            !w.value(QStringLiteral("text")).isString() ||
            !w.value(QStringLiteral("updated_at")).isString()) {
            setError(errorOut, QStringLiteral("weather object failed schema validation"));
            return false;
        }
    }

    // Optional telemetry object validation
    if (stateRoot.contains(QStringLiteral("telemetry"))) {
        if (!stateRoot.value(QStringLiteral("telemetry")).isObject()) {
            setError(errorOut, QStringLiteral("telemetry must be an object"));
            return false;
        }
        const QJsonObject t = stateRoot.value(QStringLiteral("telemetry")).toObject();
        if (!t.value(QStringLiteral("soc_temp_c")).isDouble() ||
            !t.value(QStringLiteral("screen_power")).isBool() ||
            !t.value(QStringLiteral("button_count")).isDouble() ||
            !t.value(QStringLiteral("watchdog_mode")).isString() ||
            !t.value(QStringLiteral("ipc_status")).isString() ||
            !t.value(QStringLiteral("updated_at")).isString()) {
            setError(errorOut, QStringLiteral("telemetry object failed schema validation"));
            return false;
        }
    }

    return true;
}

bool AtomicStateStore::validatePayload(const QJsonObject &root, QString *errorOut)
{
    if (!root.value(QStringLiteral("version")).isString()) {
        setError(errorOut, QStringLiteral("Missing or invalid string field: version"));
        return false;
    }

    if (!root.value(QStringLiteral("system")).isObject()) {
        setError(errorOut, QStringLiteral("Missing or invalid object field: system"));
        return false;
    }
    const QJsonObject sys = root.value(QStringLiteral("system")).toObject();
    if (!sys.value(QStringLiteral("device_name")).isString() ||
        !sys.value(QStringLiteral("location")).isString() ||
        !sys.value(QStringLiteral("banner_title")).isString()) {
        setError(errorOut, QStringLiteral("system requires string fields: device_name, location, banner_title"));
        return false;
    }

    if (!root.value(QStringLiteral("notices")).isArray()) {
        setError(errorOut, QStringLiteral("Missing or invalid array field: notices"));
        return false;
    }
    const QJsonArray notices = root.value(QStringLiteral("notices")).toArray();
    for (int i = 0; i < notices.size(); ++i) {
        if (!notices.at(i).isObject()) {
            setError(errorOut, QStringLiteral("notices[%1] must be an object").arg(i));
            return false;
        }
        const QJsonObject n = notices.at(i).toObject();
        const QString priority = n.value(QStringLiteral("priority")).toString();
        if (!n.value(QStringLiteral("id")).isDouble() ||
            !n.value(QStringLiteral("title")).isString() ||
            !n.value(QStringLiteral("content")).isString() ||
            !n.value(QStringLiteral("priority")).isString() ||
            !isValidPriority(priority) ||
            !n.value(QStringLiteral("date")).isString() ||
            !n.value(QStringLiteral("active")).isBool()) {
            setError(errorOut, QStringLiteral("notices[%1] failed schema validation").arg(i));
            return false;
        }
    }

    if (!root.value(QStringLiteral("schedules")).isArray()) {
        setError(errorOut, QStringLiteral("Missing or invalid array field: schedules"));
        return false;
    }
    const QJsonArray schedules = root.value(QStringLiteral("schedules")).toArray();
    for (int i = 0; i < schedules.size(); ++i) {
        if (!schedules.at(i).isObject()) {
            setError(errorOut, QStringLiteral("schedules[%1] must be an object").arg(i));
            return false;
        }
        const QJsonObject s = schedules.at(i).toObject();
        const QString timeSlot = s.value(QStringLiteral("time_slot")).toString();
        if (!s.value(QStringLiteral("id")).isDouble() ||
            !s.value(QStringLiteral("time_slot")).isString() ||
            !isValidTimeSlot(timeSlot) ||
            !s.value(QStringLiteral("event_name")).isString() ||
            !s.value(QStringLiteral("room")).isString() ||
            !s.value(QStringLiteral("host")).isString()) {
            setError(errorOut, QStringLiteral("schedules[%1] failed schema validation").arg(i));
            return false;
        }
    }

    if (!root.value(QStringLiteral("news_ticker")).isArray()) {
        setError(errorOut, QStringLiteral("Missing or invalid array field: news_ticker"));
        return false;
    }
    const QJsonArray ticker = root.value(QStringLiteral("news_ticker")).toArray();
    for (int i = 0; i < ticker.size(); ++i) {
        if (!ticker.at(i).isString()) {
            setError(errorOut, QStringLiteral("news_ticker[%1] must be a string").arg(i));
            return false;
        }
    }

    return validateRuntimeState(root, errorOut);
}

bool AtomicStateStore::writeJsonFileAtomic(const QString &targetDir,
                                           const QString &targetFileName,
                                           const QJsonObject &root,
                                           bool syncToDisk,
                                           QString *errorOut)
{
    QDir dir(targetDir);
    if (!dir.exists() && !dir.mkpath(QStringLiteral("."))) {
        ++m_consecutiveFailures;
        setError(errorOut, QStringLiteral("Failed to create directory: %1").arg(targetDir));
        return false;
    }

    const QByteArray serialized = QJsonDocument(root).toJson(QJsonDocument::Indented);
    const QString tmpPathStr = dir.filePath(QStringLiteral("%1.tmp.%2").arg(targetFileName).arg(::getpid()));
    const QString targetPathStr = dir.filePath(targetFileName);
    const QByteArray tmpPath = QFile::encodeName(tmpPathStr);
    const QByteArray targetPath = QFile::encodeName(targetPathStr);

    const int fd = ::open(tmpPath.constData(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0640);
    if (fd < 0) {
        ++m_consecutiveFailures;
        setError(errorOut, QStringLiteral("open(%1) failed: %2")
                               .arg(tmpPathStr, QString::fromLocal8Bit(std::strerror(errno))));
        return false;
    }

    const char *buf = serialized.constData();
    std::size_t remaining = static_cast<std::size_t>(serialized.size());
    while (remaining > 0) {
        const ssize_t written = ::write(fd, buf, remaining);
        if (written < 0) {
            if (errno == EINTR) {
                continue;
            }
            const int savedErr = errno;
            ::close(fd);
            ::unlink(tmpPath.constData());
            ++m_consecutiveFailures;
            setError(errorOut, QStringLiteral("write(%1) failed: %2")
                                   .arg(tmpPathStr, QString::fromLocal8Bit(std::strerror(savedErr))));
            return false;
        }
        buf += written;
        remaining -= static_cast<std::size_t>(written);
    }

    if (syncToDisk && ::fsync(fd) != 0) {
        const int savedErr = errno;
        ::close(fd);
        ::unlink(tmpPath.constData());
        ++m_consecutiveFailures;
        setError(errorOut, QStringLiteral("fsync(%1) failed: %2")
                               .arg(tmpPathStr, QString::fromLocal8Bit(std::strerror(savedErr))));
        return false;
    }

    if (::close(fd) != 0) {
        const int savedErr = errno;
        ::unlink(tmpPath.constData());
        ++m_consecutiveFailures;
        setError(errorOut, QStringLiteral("close(%1) failed: %2")
                               .arg(tmpPathStr, QString::fromLocal8Bit(std::strerror(savedErr))));
        return false;
    }

    if (::rename(tmpPath.constData(), targetPath.constData()) != 0) {
        const int savedErr = errno;
        ::unlink(tmpPath.constData());
        ++m_consecutiveFailures;
        setError(errorOut, QStringLiteral("rename(%1 -> %2) failed: %3")
                               .arg(tmpPathStr, targetPathStr, QString::fromLocal8Bit(std::strerror(savedErr))));
        return false;
    }

    if (syncToDisk) {
        QString dirErr;
        if (!fsyncDirectory(QFile::encodeName(targetDir), &dirErr)) {
            qWarning() << "[AtomicStateStore]" << dirErr;
            ++m_consecutiveFailures;
            setError(errorOut, dirErr);
            return false;
        }
    }

    m_consecutiveFailures = 0;
    return true;
}

bool AtomicStateStore::writeAtomic(const QJsonObject &root, QString *errorOut)
{
    if (!validatePayload(root, errorOut)) {
        ++m_consecutiveFailures;
        return false;
    }

    return writeJsonFileAtomic(m_dataDir,
                               QString::fromLatin1(kDataFileName),
                               root,
                               true,
                               errorOut);
}

bool AtomicStateStore::writeRuntimeStateAtomic(const QJsonObject &stateRoot, QString *errorOut)
{
    if (!validateRuntimeState(stateRoot, errorOut)) {
        ++m_consecutiveFailures;
        return false;
    }

    const bool syncToDisk = !m_stateFilePath.startsWith(QLatin1String("/run/"));
    return writeJsonFileAtomic(m_stateDir,
                               QString::fromLatin1(kStateFileName),
                               stateRoot,
                               syncToDisk,
                               errorOut);
}
