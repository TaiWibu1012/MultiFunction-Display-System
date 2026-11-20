#ifndef MFDS_AGENT_ATOMIC_STATE_STORE_HPP
#define MFDS_AGENT_ATOMIC_STATE_STORE_HPP

#include <QJsonObject>
#include <QString>

/**
 * @brief Schema-validated, crash-safe atomic JSON state publisher for mfds-agent.
 *
 * Splits static CMS content (<dataDir>/data.json, written only on first-boot seed
 * or by CMS) from high-frequency runtime telemetry/weather (<stateDir>/state.json,
 * placed on /run/mfds tmpfs when available to prevent SD card flash wear and
 * eliminate 2-writer lost-update races).
 */
class AtomicStateStore
{
public:
    explicit AtomicStateStore(const QString &dataDirOverride = QString(),
                              const QString &stateDirOverride = QString());

    QString dataDir() const;
    QString dataFilePath() const;
    QString stateDir() const;
    QString stateFilePath() const;
    bool isHealthy() const;
    int consecutiveFailures() const;

    /**
     * @brief Loads existing data.json if valid; returns false if missing/corrupt.
     *
     * If data.json exists on disk but fails JSON parsing or schema validation,
     * logs a warning and preserves a copy at data.json.rejected for debugging.
     */
    bool loadExisting(QJsonObject &outRoot, QString *errorOut = nullptr) const;

    /**
     * @brief Returns a schema-compliant default payload for first-boot seeding.
     */
    static QJsonObject defaultBaselineState();

    /**
     * @brief Validates full CMS/unified payload against the MFDS data contract schema.
     */
    static bool validatePayload(const QJsonObject &root, QString *errorOut = nullptr);

    /**
     * @brief Validates runtime state object (optional weather & telemetry sections).
     */
    static bool validateRuntimeState(const QJsonObject &stateRoot, QString *errorOut = nullptr);

    /**
     * @brief Validates and atomically writes root to data.json (tmp.<pid> -> fsync -> rename).
     */
    bool writeAtomic(const QJsonObject &root, QString *errorOut = nullptr);

    /**
     * @brief Atomically writes runtime weather/telemetry to state.json (tmp.<pid> -> rename).
     *
     * Skips fsync when stateFilePath() resides under /run/ (tmpfs).
     */
    bool writeRuntimeStateAtomic(const QJsonObject &stateRoot, QString *errorOut = nullptr);

private:
    bool writeJsonFileAtomic(const QString &targetDir,
                             const QString &targetFileName,
                             const QJsonObject &root,
                             bool syncToDisk,
                             QString *errorOut);

    QString m_dataDir;
    QString m_dataFilePath;
    QString m_stateDir;
    QString m_stateFilePath;
    int m_consecutiveFailures = 0;
};

#endif // MFDS_AGENT_ATOMIC_STATE_STORE_HPP
