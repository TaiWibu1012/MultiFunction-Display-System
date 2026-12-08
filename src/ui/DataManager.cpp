#include "DataManager.hpp"

#include <QCoreApplication>
#include <QDate>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <cerrno>
#include <cmath>
#include <cstring>
#include <fcntl.h>
#include <unistd.h>

namespace {
constexpr qint64 kMaxJsonFileBytes = 1 * 1024 * 1024;
} // namespace

QString DataManager::resolveCanonicalPath()
{
    const QString envDir = qEnvironmentVariable("MFDS_DATA_DIR").trimmed();
    if (!envDir.isEmpty()) {
        return QDir(envDir).filePath(QStringLiteral("data.json"));
    }

    const QString persistentPath = QStringLiteral("/data/mfds/data.json");
    if (QFile::exists(persistentPath)) {
        return persistentPath;
    }

    return QStringLiteral("/var/lib/mfds/data.json");
}

QString DataManager::resolveStateFilePath(const QString &canonicalDataPath)
{
    const QString envStateDir = qEnvironmentVariable("MFDS_STATE_DIR").trimmed();
    if (!envStateDir.isEmpty()) {
        return QDir(envStateDir).filePath(QStringLiteral("state.json"));
    }

    const QString runtimeStatePath = QStringLiteral("/run/mfds/state.json");
    if (QFile::exists(runtimeStatePath) || QDir(QStringLiteral("/run/mfds")).exists()) {
        return runtimeStatePath;
    }

    return QDir(QFileInfo(canonicalDataPath).absolutePath()).filePath(QStringLiteral("state.json"));
}

QString DataManager::resolveFallbackPath()
{
    const QString appLocalSample = QCoreApplication::applicationDirPath() + QStringLiteral("/data_sample.json");
    if (QFile::exists(appLocalSample)) {
        return appLocalSample;
    }

    const QString systemSample = QStringLiteral("/usr/share/mfds/data_sample.json");
    if (QFile::exists(systemSample)) {
        return systemSample;
    }

    return appLocalSample;
}

QString DataManager::sanitizeWeatherIcon(const QString &rawIcon)
{
    const QString trimmed = rawIcon.trimmed();
    if (trimmed.isEmpty()) {
        return QStringLiteral("WX");
    }

    // Map common Unicode weather emojis to clean monochrome ASCII tags (no missing-glyph tofu boxes)
    if (trimmed.contains(QStringLiteral("\xE2\x98\x80")) || trimmed.contains(QStringLiteral("\xF0\x9F\x8C\x9E"))) {
        return QStringLiteral("SUN");
    }
    if (trimmed.contains(QStringLiteral("\xF0\x9F\x8C\xA4")) ||
        trimmed.contains(QStringLiteral("\xE2\x9B\x85")) ||
        trimmed.contains(QStringLiteral("\xE2\x98\x81"))) {
        return QStringLiteral("CLD");
    }
    if (trimmed.contains(QStringLiteral("\xF0\x9F\x8C\xAB"))) {
        return QStringLiteral("FOG");
    }
    if (trimmed.contains(QStringLiteral("\xF0\x9F\x8C\xA6")) ||
        trimmed.contains(QStringLiteral("\xF0\x9F\x8C\xA7")) ||
        trimmed.contains(QStringLiteral("\xE2\x98\x94"))) {
        return QStringLiteral("RAIN");
    }
    if (trimmed.contains(QStringLiteral("\xE2\x9B\x88")) ||
        trimmed.contains(QStringLiteral("\xE2\x9A\xA1"))) {
        return QStringLiteral("STRM");
    }
    if (trimmed.contains(QStringLiteral("\xE2\x9D\x84"))) {
        return QStringLiteral("SNOW");
    }

    // Preserve clean ASCII/monochrome codes (e.g. "SUN", "CLD", "RAIN", "WX")
    bool allPrintableAscii = true;
    for (const QChar &ch : trimmed) {
        if (ch.unicode() < 0x20 || ch.unicode() > 0x7E) {
            allPrintableAscii = false;
            break;
        }
    }
    if (allPrintableAscii) {
        return trimmed.left(6).toUpper();
    }

    return QStringLiteral("WX");
}

DataManager::DataManager(QObject *parent)
    : QObject(parent)
    , m_canonicalPath(resolveCanonicalPath())
    , m_stateFilePath(resolveStateFilePath(m_canonicalPath))
    , m_fallbackPath(resolveFallbackPath())
    , m_dataFilePath(m_canonicalPath)
    , m_alive(std::make_shared<std::atomic<bool>>(true))
    , m_ioState(std::make_shared<PendingIo>())
    , m_hasValidData(false)
    , m_reloadInProgress(false)
    , m_reloadPending(false)
    , m_stateReloadInProgress(false)
    , m_stateReloadPending(false)
    , m_deviceName(QStringLiteral("MFDS-Display-Box"))
    , m_location(QStringLiteral("Trung Tâm Điều Hành Hệ Thống"))
    , m_bannerTitle(QStringLiteral("HỆ THỐNG HIỂN THỊ ĐA CHỨC NĂNG (MFDS)"))
    , m_weatherIcon(QStringLiteral("CLD"))
    , m_weatherText(QStringLiteral("--°C | Độ ẩm: --%"))
    , m_weatherDescription(QStringLiteral("Đang đồng bộ"))
    , m_screenPower(true)
    , m_socTempC(0.0)
    , m_socTempText(QStringLiteral("--°C"))
    , m_buttonCount(0)
    , m_watchdogStatus(QStringLiteral("systemd (15s)"))
    , m_ipcStatus(QStringLiteral("Inotify Active"))
{
    m_parentDirPath = QFileInfo(m_canonicalPath).absolutePath();
    m_stateParentDirPath = QFileInfo(m_stateFilePath).absolutePath();

    m_ioWorker = std::thread([this]() {
        while (true) {
            std::function<void()> task;
            {
                std::unique_lock<std::mutex> lock(m_queueMutex);
                m_queueCv.wait(lock, [this]() {
                    return m_stopWorker || !m_ioQueue.empty();
                });
                if (m_stopWorker && m_ioQueue.empty()) {
                    return;
                }
                task = std::move(m_ioQueue.front());
                m_ioQueue.pop_front();
            }
            if (task) {
                task();
            }
        }
    });

    if (::pipe(m_ioNotifyPipe) == 0) {
        if (::fcntl(m_ioNotifyPipe[0], F_SETFD, FD_CLOEXEC) != 0 ||
            ::fcntl(m_ioNotifyPipe[1], F_SETFD, FD_CLOEXEC) != 0 ||
            ::fcntl(m_ioNotifyPipe[0], F_SETFL, O_NONBLOCK) != 0 ||
            ::fcntl(m_ioNotifyPipe[1], F_SETFL, O_NONBLOCK) != 0) {
            qWarning() << "[DataManager] Failed to configure IO notification pipe flags:" << std::strerror(errno);
        }
        m_ioNotifier = new QSocketNotifier(m_ioNotifyPipe[0], QSocketNotifier::Read, this);
        connect(m_ioNotifier, &QSocketNotifier::activated, this, &DataManager::processPendingIo);
    } else {
        qWarning() << "[DataManager] Failed to create IO notification pipe:" << std::strerror(errno);
    }

    // Verify canonical path existence; fallback to application/system sample if missing initially
    if (!QFile::exists(m_canonicalPath) && QFile::exists(m_fallbackPath)) {
        m_dataFilePath = m_fallbackPath;
        qInfo() << "[DataManager] Canonical path" << m_canonicalPath
                << "not found at startup; using fallback" << m_fallbackPath;
    } else {
        m_dataFilePath = m_canonicalPath;
    }

    // Debounce timer (150ms) for CMS data.json
    m_debounceTimer.setSingleShot(true);
    m_debounceTimer.setInterval(150);
    connect(&m_debounceTimer, &QTimer::timeout, this, &DataManager::reload);

    // Debounce timer (100ms) for runtime state.json (weather + telemetry)
    m_stateDebounceTimer.setSingleShot(true);
    m_stateDebounceTimer.setInterval(100);
    connect(&m_stateDebounceTimer, &QTimer::timeout, this, &DataManager::reloadState);

    // Periodic health heartbeat timer (2000ms) to monitor watcher & event loop liveness
    connect(&m_healthTimer, &QTimer::timeout, this, &DataManager::checkWatcherHealth);
    m_healthTimer.start(2000);

    setupWatchers();

    // Initial asynchronous loads
    reload();
    if (QFile::exists(m_stateFilePath)) {
        reloadState();
    }
}

DataManager::~DataManager()
{
    if (m_alive) {
        m_alive->store(false, std::memory_order_release);
    }
    m_healthTimer.stop();
    m_debounceTimer.stop();
    m_stateDebounceTimer.stop();
    if (m_ioNotifier) {
        m_ioNotifier->setEnabled(false);
        delete m_ioNotifier;
        m_ioNotifier = nullptr;
    }
    {
        std::lock_guard<std::mutex> lock(m_queueMutex);
        m_stopWorker = true;
    }
    m_queueCv.notify_all();
    if (m_ioWorker.joinable()) {
        m_ioWorker.join();
    }
    if (m_ioNotifyPipe[0] >= 0) {
        ::close(m_ioNotifyPipe[0]);
        m_ioNotifyPipe[0] = -1;
    }
    if (m_ioNotifyPipe[1] >= 0) {
        ::close(m_ioNotifyPipe[1]);
        m_ioNotifyPipe[1] = -1;
    }
}

void DataManager::setupWatchers()
{
    // Watch canonical data parent directory if it exists
    if (QDir(m_parentDirPath).exists() && !m_watcher.directories().contains(m_parentDirPath)) {
        m_watcher.addPath(m_parentDirPath);
    }

    // Watch runtime state parent directory if distinct and present
    if (m_stateParentDirPath != m_parentDirPath &&
        QDir(m_stateParentDirPath).exists() &&
        !m_watcher.directories().contains(m_stateParentDirPath)) {
        m_watcher.addPath(m_stateParentDirPath);
    }

    // Watch active data.json and state.json directly if present
    if (QFile::exists(m_dataFilePath) && !m_watcher.files().contains(m_dataFilePath)) {
        m_watcher.addPath(m_dataFilePath);
    }
    if (QFile::exists(m_stateFilePath) && !m_watcher.files().contains(m_stateFilePath)) {
        m_watcher.addPath(m_stateFilePath);
    }

    connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, &DataManager::handleWatchedPathChanged);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, &DataManager::handleWatchedPathChanged);
}

void DataManager::handleWatchedPathChanged(const QString &path)
{
    if (path == m_parentDirPath) {
        if (QFile::exists(m_canonicalPath)) {
            if (m_dataFilePath != m_canonicalPath) {
                qInfo() << "[DataManager] Canonical data.json detected in" << m_parentDirPath << "; switching target.";
                m_dataFilePath = m_canonicalPath;
            }
            if (!m_watcher.files().contains(m_canonicalPath)) {
                m_watcher.addPath(m_canonicalPath);
            }
            m_debounceTimer.start();
        }
        // If state.json shares the same parent directory as data.json, check state.json too
        if (m_stateParentDirPath == m_parentDirPath && QFile::exists(m_stateFilePath)) {
            if (!m_watcher.files().contains(m_stateFilePath)) {
                m_watcher.addPath(m_stateFilePath);
            }
            m_stateDebounceTimer.start();
        }
        return;
    }

    if (path == m_stateParentDirPath) {
        if (QFile::exists(m_stateFilePath)) {
            if (!m_watcher.files().contains(m_stateFilePath)) {
                m_watcher.addPath(m_stateFilePath);
            }
            m_stateDebounceTimer.start();
        }
        return;
    }

    if (path == m_stateFilePath) {
        if (QFile::exists(m_stateFilePath) && !m_watcher.files().contains(m_stateFilePath)) {
            m_watcher.addPath(m_stateFilePath);
        }
        m_stateDebounceTimer.start();
        return;
    }

    if (path == m_dataFilePath || path == m_canonicalPath) {
        if (QFile::exists(path) && !m_watcher.files().contains(path)) {
            m_watcher.addPath(path);
        }
        m_debounceTimer.start();
    }
}

void DataManager::checkWatcherHealth()
{
    // Re-attach directory watchers if directories appeared (or were recreated) after startup
    if (QDir(m_parentDirPath).exists() && !m_watcher.directories().contains(m_parentDirPath)) {
        m_watcher.addPath(m_parentDirPath);
        if (QFile::exists(m_canonicalPath)) {
            if (!m_watcher.files().contains(m_canonicalPath)) {
                m_watcher.addPath(m_canonicalPath);
            }
            reload();
        }
    }
    if (m_stateParentDirPath != m_parentDirPath &&
        QDir(m_stateParentDirPath).exists() &&
        !m_watcher.directories().contains(m_stateParentDirPath)) {
        m_watcher.addPath(m_stateParentDirPath);
        if (QFile::exists(m_stateFilePath)) {
            if (!m_watcher.files().contains(m_stateFilePath)) {
                m_watcher.addPath(m_stateFilePath);
            }
            reloadState();
        }
    } else if (QFile::exists(m_stateFilePath) && !m_watcher.files().contains(m_stateFilePath)) {
        m_watcher.addPath(m_stateFilePath);
        reloadState();
    }

    // Detect stale runtime state.json (> 60s old indicates hung/dead mfds-agent)
    const QFileInfo stateInfo(m_stateFilePath);
    if (stateInfo.exists() && stateInfo.lastModified().secsTo(QDateTime::currentDateTime()) > 60) {
        if (m_ipcStatus != QStringLiteral("agent_stale")) {
            m_ipcStatus = QStringLiteral("agent_stale");
            emit telemetryChanged();
            emit dataChanged();
        }
    }

    const bool watcherOk = !m_watcher.directories().isEmpty() || !m_watcher.files().isEmpty();
    const bool fileOk = QFile::exists(m_dataFilePath) || QFile::exists(m_canonicalPath) || m_hasValidData;

    if (watcherOk && fileOk) {
        emit healthHeartbeat();
    } else {
        qWarning() << "[DataManager] Watcher health degraded (watcherOk:" << watcherOk
                   << "fileOk:" << fileOk << ")";
    }
}

void DataManager::enqueueIoTask(std::function<void()> task)
{
    {
        std::lock_guard<std::mutex> lock(m_queueMutex);
        if (m_stopWorker) {
            return;
        }
        m_ioQueue.push_back(std::move(task));
    }
    m_queueCv.notify_one();
}

void DataManager::reload()
{
    if (m_reloadInProgress) {
        m_reloadPending = true;
        return;
    }
    m_reloadInProgress = true;

    if (m_dataFilePath != m_canonicalPath && QFile::exists(m_canonicalPath)) {
        m_dataFilePath = m_canonicalPath;
        if (!m_watcher.files().contains(m_canonicalPath)) {
            m_watcher.addPath(m_canonicalPath);
        }
    }

    const QString targetFile = m_dataFilePath;
    const std::shared_ptr<std::atomic<bool>> alive = m_alive;
    const std::shared_ptr<PendingIo> ioState = m_ioState;
    const int notifyWriteFd = m_ioNotifyPipe[1];

    // Offload disk I/O and JSON deserialization to dedicated single-thread IO worker
    enqueueIoTask([alive, ioState, notifyWriteFd, targetFile]() {
        if (!alive->load(std::memory_order_acquire)) {
            return;
        }

        auto submitDataResult = [&](auto &&fillFn) {
            if (!alive->load(std::memory_order_acquire)) {
                return;
            }
            {
                std::lock_guard<std::mutex> lock(ioState->mutex);
                if (!alive->load(std::memory_order_acquire)) {
                    return;
                }
                ioState->hasDataResult = true;
                ioState->dataOpenError = false;
                ioState->dataOversized = false;
                ioState->dataOversizedBytes = 0;
                ioState->dataEmpty = false;
                ioState->dataParseError.clear();
                ioState->dataRoot = QJsonObject();
                fillFn();
            }
            if (alive->load(std::memory_order_acquire) && notifyWriteFd >= 0) {
                const char wake = 1;
                if (::write(notifyWriteFd, &wake, 1) < 0 &&
                    errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) {
                    // Pipe write error during teardown
                }
            }
        };

        QFile file(targetFile);
        if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
            submitDataResult([&]() { ioState->dataOpenError = true; });
            return;
        }

        if (file.size() > kMaxJsonFileBytes) {
            const qint64 actualSize = file.size();
            file.close();
            submitDataResult([&]() {
                ioState->dataOversized = true;
                ioState->dataOversizedBytes = actualSize;
            });
            return;
        }

        const QByteArray rawData = file.read(kMaxJsonFileBytes + 1);
        file.close();

        if (rawData.size() > kMaxJsonFileBytes) {
            const qint64 actualSize = rawData.size();
            submitDataResult([&]() {
                ioState->dataOversized = true;
                ioState->dataOversizedBytes = actualSize;
            });
            return;
        }

        if (rawData.trimmed().isEmpty()) {
            submitDataResult([&]() { ioState->dataEmpty = true; });
            return;
        }

        QJsonParseError parseError;
        const QJsonDocument doc = QJsonDocument::fromJson(rawData, &parseError);
        if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
            const QString errStr = parseError.errorString();
            submitDataResult([&]() { ioState->dataParseError = errStr; });
            return;
        }

        QJsonObject rootObj = doc.object();
        submitDataResult([&]() { ioState->dataRoot = std::move(rootObj); });
    });
}

void DataManager::reloadState()
{
    if (m_stateReloadInProgress) {
        m_stateReloadPending = true;
        return;
    }
    m_stateReloadInProgress = true;

    const QString targetFile = m_stateFilePath;
    const std::shared_ptr<std::atomic<bool>> alive = m_alive;
    const std::shared_ptr<PendingIo> ioState = m_ioState;
    const int notifyWriteFd = m_ioNotifyPipe[1];

    enqueueIoTask([alive, ioState, notifyWriteFd, targetFile]() {
        if (!alive->load(std::memory_order_acquire)) {
            return;
        }

        auto submitStateResult = [&](auto &&fillFn) {
            if (!alive->load(std::memory_order_acquire)) {
                return;
            }
            {
                std::lock_guard<std::mutex> lock(ioState->mutex);
                if (!alive->load(std::memory_order_acquire)) {
                    return;
                }
                ioState->hasStateResult = true;
                ioState->stateOpenError = false;
                ioState->stateOversized = false;
                ioState->stateOversizedBytes = 0;
                ioState->stateEmpty = false;
                ioState->stateParseError.clear();
                ioState->stateRoot = QJsonObject();
                fillFn();
            }
            if (alive->load(std::memory_order_acquire) && notifyWriteFd >= 0) {
                const char wake = 1;
                if (::write(notifyWriteFd, &wake, 1) < 0 &&
                    errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) {
                    // Pipe write error during teardown
                }
            }
        };

        QFile file(targetFile);
        if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
            submitStateResult([&]() { ioState->stateOpenError = true; });
            return;
        }

        if (file.size() > kMaxJsonFileBytes) {
            const qint64 actualSize = file.size();
            file.close();
            submitStateResult([&]() {
                ioState->stateOversized = true;
                ioState->stateOversizedBytes = actualSize;
            });
            return;
        }

        const QByteArray rawData = file.read(kMaxJsonFileBytes + 1);
        file.close();

        if (rawData.size() > kMaxJsonFileBytes) {
            const qint64 actualSize = rawData.size();
            submitStateResult([&]() {
                ioState->stateOversized = true;
                ioState->stateOversizedBytes = actualSize;
            });
            return;
        }

        if (rawData.trimmed().isEmpty()) {
            submitStateResult([&]() { ioState->stateEmpty = true; });
            return;
        }

        QJsonParseError parseError;
        const QJsonDocument doc = QJsonDocument::fromJson(rawData, &parseError);
        if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
            const QString errStr = parseError.errorString();
            submitStateResult([&]() { ioState->stateParseError = errStr; });
            return;
        }

        QJsonObject rootObj = doc.object();
        submitStateResult([&]() { ioState->stateRoot = std::move(rootObj); });
    });
}

void DataManager::processPendingIo()
{
    if (m_ioNotifyPipe[0] >= 0) {
        char drainBuf[64];
        while (::read(m_ioNotifyPipe[0], drainBuf, sizeof(drainBuf)) > 0) {
        }
    }

    if (!m_alive || !m_alive->load(std::memory_order_acquire)) {
        return;
    }

    bool hasData = false;
    bool dataOpenError = false;
    bool dataOversized = false;
    qint64 dataOversizedBytes = 0;
    bool dataEmpty = false;
    QString dataParseError;
    QJsonObject dataRoot;

    bool hasState = false;
    bool stateOpenError = false;
    bool stateOversized = false;
    qint64 stateOversizedBytes = 0;
    bool stateEmpty = false;
    QString stateParseError;
    QJsonObject stateRoot;

    {
        std::lock_guard<std::mutex> lock(m_ioState->mutex);
        if (m_ioState->hasDataResult) {
            hasData = true;
            dataOpenError = m_ioState->dataOpenError;
            dataOversized = m_ioState->dataOversized;
            dataOversizedBytes = m_ioState->dataOversizedBytes;
            dataEmpty = m_ioState->dataEmpty;
            dataParseError = std::move(m_ioState->dataParseError);
            dataRoot = std::move(m_ioState->dataRoot);
            m_ioState->hasDataResult = false;
        }
        if (m_ioState->hasStateResult) {
            hasState = true;
            stateOpenError = m_ioState->stateOpenError;
            stateOversized = m_ioState->stateOversized;
            stateOversizedBytes = m_ioState->stateOversizedBytes;
            stateEmpty = m_ioState->stateEmpty;
            stateParseError = std::move(m_ioState->stateParseError);
            stateRoot = std::move(m_ioState->stateRoot);
            m_ioState->hasStateResult = false;
        }
    }

    if (hasData) {
        if (dataOpenError) {
            qWarning() << "[DataManager] Asynchronous reader cannot open file:" << m_dataFilePath;
            if (!m_hasValidData) {
                loadDefaults();
            }
        } else if (dataOversized) {
            qWarning() << "[DataManager] Rejecting oversized data.json (" << dataOversizedBytes
                       << "bytes >" << kMaxJsonFileBytes << "). Preserving cache.";
            if (!m_hasValidData) {
                loadDefaults();
            }
        } else if (dataEmpty) {
            qWarning() << "[DataManager] Read empty payload (atomic write in progress). Preserving cache.";
        } else if (!dataParseError.isEmpty()) {
            qWarning() << "[DataManager] Asynchronous JSON parse error:" << dataParseError;
            if (!m_hasValidData) {
                loadDefaults();
            }
        } else {
            applyParsedData(dataRoot, true);
        }

        m_reloadInProgress = false;
        if (m_reloadPending) {
            m_reloadPending = false;
            m_debounceTimer.start();
        }
    }

    if (hasState) {
        if (stateOpenError || stateEmpty) {
            // Transient error or atomic write in progress
        } else if (stateOversized) {
            qWarning() << "[DataManager] Rejecting oversized state.json (" << stateOversizedBytes
                       << "bytes >" << kMaxJsonFileBytes << "). Preserving cache.";
        } else if (!stateParseError.isEmpty()) {
            qWarning() << "[DataManager] Runtime state.json parse error:" << stateParseError;
        } else {
            applyParsedState(stateRoot);
        }

        m_stateReloadInProgress = false;
        if (m_stateReloadPending) {
            m_stateReloadPending = false;
            m_stateDebounceTimer.start();
        }
    }
}

bool DataManager::parseWeatherObject(const QJsonObject &weatherObj)
{
    bool modified = false;

    if (weatherObj.contains(QStringLiteral("icon"))) {
        const QString newIcon = sanitizeWeatherIcon(weatherObj.value(QStringLiteral("icon")).toString());
        if (newIcon != m_weatherIcon) {
            m_weatherIcon = newIcon;
            modified = true;
        }
    }

    if (weatherObj.contains(QStringLiteral("description"))) {
        const QString newDesc = weatherObj.value(QStringLiteral("description")).toString(m_weatherDescription);
        if (newDesc != m_weatherDescription) {
            m_weatherDescription = newDesc;
            modified = true;
        }
    }

    QString newText = m_weatherText;
    const QString explicitText = weatherObj.value(QStringLiteral("text")).toString().trimmed();
    if (!explicitText.isEmpty()) {
        newText = explicitText;
    } else if (weatherObj.contains(QStringLiteral("temperature_c"))) {
        const double tempC = weatherObj.value(QStringLiteral("temperature_c")).toDouble(0.0);
        if (weatherObj.contains(QStringLiteral("humidity_pct"))) {
            const int humidityPct = qRound(weatherObj.value(QStringLiteral("humidity_pct")).toDouble(0.0));
            newText = QStringLiteral("%1°C | Độ ẩm: %2%")
                          .arg(tempC, 0, 'f', 1)
                          .arg(humidityPct);
        } else {
            newText = QStringLiteral("%1°C").arg(tempC, 0, 'f', 1);
        }
    }

    if (newText != m_weatherText) {
        m_weatherText = newText;
        modified = true;
    }

    return modified;
}

bool DataManager::parseTelemetryObject(const QJsonObject &telObj)
{
    bool modified = false;

    if (telObj.contains(QStringLiteral("soc_temp_c")) && telObj[QStringLiteral("soc_temp_c")].isDouble()) {
        const double newTemp = telObj.value(QStringLiteral("soc_temp_c")).toDouble();
        const QString newTempText = QStringLiteral("%1°C").arg(newTemp, 0, 'f', 1);
        if (std::fabs(newTemp - m_socTempC) > 1e-6 || newTempText != m_socTempText) {
            m_socTempC = newTemp;
            m_socTempText = newTempText;
            modified = true;
        }
    }

    if (telObj.contains(QStringLiteral("screen_power")) && telObj[QStringLiteral("screen_power")].isBool()) {
        const bool newPower = telObj.value(QStringLiteral("screen_power")).toBool(true);
        if (newPower != m_screenPower) {
            m_screenPower = newPower;
            modified = true;
        }
    }

    if (telObj.contains(QStringLiteral("button_count"))) {
        const int newCount = telObj.value(QStringLiteral("button_count")).toInt(m_buttonCount);
        if (newCount != m_buttonCount) {
            m_buttonCount = newCount;
            modified = true;
        }
    }

    const QString wdMode = telObj.value(QStringLiteral("watchdog_mode")).toString().trimmed();
    if (!wdMode.isEmpty() && wdMode != m_watchdogStatus) {
        m_watchdogStatus = wdMode;
        modified = true;
    }

    const QString ipc = telObj.value(QStringLiteral("ipc_status")).toString().trimmed();
    if (!ipc.isEmpty() && ipc != m_ipcStatus) {
        m_ipcStatus = ipc;
        modified = true;
    }

    return modified;
}

void DataManager::applyParsedState(const QJsonObject &root)
{
    bool weatherModified = false;
    bool telemetryModified = false;

    if (root.contains(QStringLiteral("weather")) && root[QStringLiteral("weather")].isObject()) {
        weatherModified = parseWeatherObject(root[QStringLiteral("weather")].toObject());
    }

    if (root.contains(QStringLiteral("telemetry")) && root[QStringLiteral("telemetry")].isObject()) {
        telemetryModified = parseTelemetryObject(root[QStringLiteral("telemetry")].toObject());
    }

    const QFileInfo stateInfo(m_stateFilePath);
    if (stateInfo.exists() && stateInfo.lastModified().secsTo(QDateTime::currentDateTime()) > 60) {
        if (m_ipcStatus != QStringLiteral("agent_stale")) {
            m_ipcStatus = QStringLiteral("agent_stale");
            telemetryModified = true;
        }
    }

    if (weatherModified) {
        emit weatherChanged();
    }
    if (telemetryModified) {
        emit telemetryChanged();
    }
    if (weatherModified || telemetryModified) {
        emit dataChanged();
    }

    emit healthHeartbeat();
}

void DataManager::applyParsedData(const QJsonObject &root, bool success)
{
    if (!success) {
        if (!m_hasValidData) {
            loadDefaults();
        }
        return;
    }

    bool contentModified = false;
    bool weatherModified = false;
    bool telemetryModified = false;

    // 1. System info
    if (root.contains(QStringLiteral("system")) && root[QStringLiteral("system")].isObject()) {
        const QJsonObject sysObj = root[QStringLiteral("system")].toObject();
        const QString newDevice = sysObj.value(QStringLiteral("device_name")).toString(m_deviceName);
        const QString newLoc = sysObj.value(QStringLiteral("location")).toString(m_location);
        const QString newBanner = sysObj.value(QStringLiteral("banner_title")).toString(m_bannerTitle);
        if (newDevice != m_deviceName) {
            m_deviceName = newDevice;
            contentModified = true;
        }
        if (newLoc != m_location) {
            m_location = newLoc;
            contentModified = true;
        }
        if (newBanner != m_bannerTitle) {
            m_bannerTitle = newBanner;
            contentModified = true;
        }
    }

    // 2. Notices array (filter out deactivated notices where active == false)
    if (root.contains(QStringLiteral("notices")) && root[QStringLiteral("notices")].isArray()) {
        QVariantList newNotices;
        const QJsonArray noticeArray = root[QStringLiteral("notices")].toArray();
        newNotices.reserve(noticeArray.size());
        for (const auto &val : noticeArray) {
            if (val.isObject()) {
                const QJsonObject obj = val.toObject();
                if (obj.value(QStringLiteral("active")).toBool(true)) {
                    newNotices.append(obj.toVariantMap());
                }
            }
        }
        if (newNotices != m_notices) {
            m_notices = std::move(newNotices);
            contentModified = true;
        }
    }

    // 3. Schedules array
    if (root.contains(QStringLiteral("schedules")) && root[QStringLiteral("schedules")].isArray()) {
        QVariantList newSchedules;
        const QJsonArray schedArray = root[QStringLiteral("schedules")].toArray();
        newSchedules.reserve(schedArray.size());
        for (const auto &val : schedArray) {
            if (val.isObject()) {
                newSchedules.append(val.toObject().toVariantMap());
            }
        }
        if (newSchedules != m_schedules) {
            m_schedules = std::move(newSchedules);
            contentModified = true;
        }
    }

    // 4. News ticker
    if (root.contains(QStringLiteral("news_ticker")) && root[QStringLiteral("news_ticker")].isArray()) {
        QStringList newTicker;
        const QJsonArray tickerArray = root[QStringLiteral("news_ticker")].toArray();
        newTicker.reserve(tickerArray.size());
        for (const auto &val : tickerArray) {
            newTicker.append(val.toString());
        }
        if (newTicker != m_newsTicker) {
            m_newsTicker = std::move(newTicker);
            contentModified = true;
        }
    }

    // 5. Optional embedded weather object (single-file compatibility / data_sample.json)
    if (root.contains(QStringLiteral("weather")) && root[QStringLiteral("weather")].isObject()) {
        weatherModified = parseWeatherObject(root[QStringLiteral("weather")].toObject());
    }

    // 6. Optional embedded telemetry object (single-file compatibility / data_sample.json)
    if (root.contains(QStringLiteral("telemetry")) && root[QStringLiteral("telemetry")].isObject()) {
        telemetryModified = parseTelemetryObject(root[QStringLiteral("telemetry")].toObject());
    }

    const QFileInfo stateInfo(m_stateFilePath);
    if (stateInfo.exists() && stateInfo.lastModified().secsTo(QDateTime::currentDateTime()) > 60) {
        if (m_ipcStatus != QStringLiteral("agent_stale")) {
            m_ipcStatus = QStringLiteral("agent_stale");
            telemetryModified = true;
        }
    }

    qDebug() << "[DataManager] Data updated asynchronously:"
             << m_notices.size() << "notices,"
             << m_schedules.size() << "schedules,"
             << m_newsTicker.size() << "tickers,"
             << "screenPower:" << m_screenPower
             << "socTemp:" << m_socTempText;

    m_hasValidData = true;
    if (contentModified) {
        emit contentChanged();
    }
    if (weatherModified) {
        emit weatherChanged();
    }
    if (telemetryModified) {
        emit telemetryChanged();
    }
    if (contentModified || weatherModified || telemetryModified) {
        emit dataChanged();
    }
    emit dataReadSuccessful();
    emit healthHeartbeat();
}

void DataManager::loadDefaults()
{
    m_notices.clear();
    QVariantMap defNotice;
    defNotice[QStringLiteral("title")] = QStringLiteral("Hệ thống Đang Khởi tạo");
    defNotice[QStringLiteral("content")] = QStringLiteral("Đang chờ nạp dữ liệu từ dịch vụ mfds-agent...");
    defNotice[QStringLiteral("priority")] = QStringLiteral("info");
    defNotice[QStringLiteral("date")] = QDate::currentDate().toString(Qt::ISODate);
    defNotice[QStringLiteral("active")] = true;
    m_notices.append(defNotice);

    m_schedules.clear();
    QVariantMap defSched;
    defSched[QStringLiteral("time_slot")] = QStringLiteral("08:00 - 17:00");
    defSched[QStringLiteral("event_name")] = QStringLiteral("Vận hành Hệ thống Kiosk Thông minh");
    defSched[QStringLiteral("room")] = QStringLiteral("Toàn hệ thống");
    defSched[QStringLiteral("host")] = QStringLiteral("Admin");
    m_schedules.append(defSched);

    m_newsTicker.clear();
    m_newsTicker.append(QStringLiteral("HỆ THỐNG HIỂN THỊ ĐA CHỨC NĂNG (MFDS) - VẬN HÀNH TRÊN CUSTOM YOCTO LINUX"));

    emit contentChanged();
    emit dataChanged();
}
