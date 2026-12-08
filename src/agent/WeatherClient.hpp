#ifndef MFDS_AGENT_WEATHER_CLIENT_HPP
#define MFDS_AGENT_WEATHER_CLIENT_HPP

#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QTimer>
#include <QUrl>

class QNetworkReply;

struct WeatherData
{
    double temperatureC = 0.0;
    int humidityPct = 0;
    QString icon;
    QString description;
    QString text;
    QString updatedAt;
    bool valid = false;

    bool isStale(qint64 maxAgeSec = 7200) const;
    QJsonObject toJson() const;
};

/**
 * @brief Strict-TLS Open-Meteo REST client with transfer timeout and exponential backoff.
 *
 * Never ignores TLS certificate errors and never mutates system clock (chronyd owns NTP).
 */
class WeatherClient : public QObject
{
    Q_OBJECT

public:
    explicit WeatherClient(QObject *parent = nullptr);

    void start();
    void stop();
    const WeatherData &latestWeather() const;

    static WeatherData parseOpenMeteoResponse(const QByteArray &payload, bool *ok);
    static int computeNextBackoffMs(int currentBackoffMs, double jitterFactor);

signals:
    void weatherUpdated(const WeatherData &data);
    void fetchFailed(const QString &reason);

private slots:
    void fetchWeather();
    void onNetworkReply(QNetworkReply *reply);

private:
    void scheduleNextFetch(int delayMs);
    void handleFailure(const QString &reason);

    QNetworkAccessManager m_networkManager;
    QTimer m_timer;
    QUrl m_endpointUrl;
    QPointer<QNetworkReply> m_activeReply;
    WeatherData m_latest;
    int m_backoffMs;
    bool m_running = false;
    bool m_requestInFlight = false;
};

#endif // MFDS_AGENT_WEATHER_CLIENT_HPP
