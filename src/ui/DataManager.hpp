#pragma once

#include <QObject>
#include <QVariantList>
#include <QStringList>
#include <QFileSystemWatcher>
#include <QJsonObject>
#include <QJsonArray>
#include <QJsonDocument>
#include <QFile>
#include <QSocketNotifier>
#include <QTimer>
#include <QDebug>

#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>

class DataManager : public QObject
{
    Q_OBJECT

    // Content properties (CMS data.json -> NOTIFY contentChanged)
    Q_PROPERTY(QVariantList notices READ notices NOTIFY contentChanged)
    Q_PROPERTY(QVariantList schedules READ schedules NOTIFY contentChanged)
    Q_PROPERTY(QStringList newsTicker READ newsTicker NOTIFY contentChanged)
    Q_PROPERTY(QString deviceName READ deviceName NOTIFY contentChanged)
    Q_PROPERTY(QString location READ location NOTIFY contentChanged)
    Q_PROPERTY(QString bannerTitle READ bannerTitle NOTIFY contentChanged)

    // Weather properties (runtime state.json or data.json -> NOTIFY weatherChanged)
    Q_PROPERTY(QString weatherIcon READ weatherIcon NOTIFY weatherChanged)
    Q_PROPERTY(QString weatherText READ weatherText NOTIFY weatherChanged)
    Q_PROPERTY(QString weatherDescription READ weatherDescription NOTIFY weatherChanged)

    // Telemetry properties (runtime state.json or data.json -> NOTIFY telemetryChanged)
    Q_PROPERTY(bool screenPower READ screenPower NOTIFY telemetryChanged)
    Q_PROPERTY(QString socTempText READ socTempText NOTIFY telemetryChanged)
    Q_PROPERTY(double socTempC READ socTempC NOTIFY telemetryChanged)
    Q_PROPERTY(int buttonCount READ buttonCount NOTIFY telemetryChanged)
    Q_PROPERTY(QString watchdogStatus READ watchdogStatus NOTIFY telemetryChanged)
    Q_PROPERTY(QString ipcStatus READ ipcStatus NOTIFY telemetryChanged)

public:
    explicit DataManager(QObject *parent = nullptr);
    ~DataManager() override;

    QVariantList notices() const { return m_notices; }
    QVariantList schedules() const { return m_schedules; }
    QStringList newsTicker() const { return m_newsTicker; }
    QString deviceName() const { return m_deviceName; }
    QString location() const { return m_location; }
    QString bannerTitle() const { return m_bannerTitle; }

    QString weatherIcon() const { return m_weatherIcon; }
    QString weatherText() const { return m_weatherText; }
    QString weatherDescription() const { return m_weatherDescription; }

    bool screenPower() const { return m_screenPower; }
    QString socTempText() const { return m_socTempText; }
    double socTempC() const { return m_socTempC; }
    int buttonCount() const { return m_buttonCount; }
    QString watchdogStatus() const { return m_watchdogStatus; }
    QString ipcStatus() const { return m_ipcStatus; }

    bool hasValidData() const { return m_hasValidData; }
    QString currentDataFilePath() const { return m_dataFilePath; }
    QString currentStateFilePath() const { return m_stateFilePath; }

public slots:
    void reload();
    void reloadState();

signals:
    void contentChanged();
    void weatherChanged();
    void telemetryChanged();
    void dataChanged();
    void dataReadSuccessful();
    void healthHeartbeat();

private slots:
    void handleWatchedPathChanged(const QString &path);
    void checkWatcherHealth();
    void applyParsedData(const QJsonObject &root, bool success);
    void applyParsedState(const QJsonObject &root);
    void processPendingIo();

private:
    static QString resolveCanonicalPath();
    static QString resolveStateFilePath(const QString &canonicalDataPath);
    static QString resolveFallbackPath();
    static QString sanitizeWeatherIcon(const QString &rawIcon);

    bool parseWeatherObject(const QJsonObject &weatherObj);
    bool parseTelemetryObject(const QJsonObject &telObj);

    void loadDefaults();
    void setupWatchers();
    void enqueueIoTask(std::function<void()> task);

    const QString m_canonicalPath;
    const QString m_stateFilePath;
    const QString m_fallbackPath;
    QString m_dataFilePath;
    QString m_parentDirPath;
    QString m_stateParentDirPath;

    QFileSystemWatcher m_watcher;
    QTimer m_debounceTimer;
    QTimer m_stateDebounceTimer;
    QTimer m_healthTimer;
    struct PendingIo {
        std::mutex mutex;
        bool hasDataResult{false};
        bool dataOpenError{false};
        bool dataOversized{false};
        qint64 dataOversizedBytes{0};
        bool dataEmpty{false};
        QString dataParseError;
        QJsonObject dataRoot;
        bool hasStateResult{false};
        bool stateOpenError{false};
        bool stateOversized{false};
        qint64 stateOversizedBytes{0};
        bool stateEmpty{false};
        QString stateParseError;
        QJsonObject stateRoot;
    };

    std::mutex m_queueMutex;
    std::condition_variable m_queueCv;
    std::deque<std::function<void()>> m_ioQueue;
    bool m_stopWorker{false};
    std::thread m_ioWorker;
    int m_ioNotifyPipe[2]{-1, -1};
    QSocketNotifier *m_ioNotifier{nullptr};
    std::shared_ptr<std::atomic<bool>> m_alive;
    std::shared_ptr<PendingIo> m_ioState;
    bool m_hasValidData;
    bool m_reloadInProgress;
    bool m_reloadPending;
    bool m_stateReloadInProgress;
    bool m_stateReloadPending;

    QVariantList m_notices;
    QVariantList m_schedules;
    QStringList m_newsTicker;
    QString m_deviceName;
    QString m_location;
    QString m_bannerTitle;

    QString m_weatherIcon;
    QString m_weatherText;
    QString m_weatherDescription;

    bool m_screenPower;
    double m_socTempC;
    QString m_socTempText;
    int m_buttonCount;
    QString m_watchdogStatus;
    QString m_ipcStatus;
};
