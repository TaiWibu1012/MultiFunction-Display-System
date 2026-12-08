#include "WeatherClient.hpp"

#include <QDateTime>
#include <QDebug>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRandomGenerator>
#include <QSslConfiguration>
#include <QSslError>

#include <algorithm>
#include <cmath>

namespace {
constexpr int kTransferTimeoutMs = 10000;
constexpr int kInitialBackoffMs = 10000;
constexpr int kMaxBackoffMs = 300000;
constexpr int kSuccessRefreshMs = 60000;
constexpr qint64 kMaxPayloadBytes = 65536;

constexpr const char *kDefaultWeatherUrl =
    "https://api.open-meteo.com/v1/forecast"
    "?latitude=10.8700&longitude=106.8031"
    "&current=temperature_2m,relative_humidity_2m,weather_code"
    "&timezone=Asia%2FHo_Chi_Minh";

void mapWmoWeatherCode(int weatherCode, QString &iconOut, QString &descOut)
{
    switch (weatherCode) {
    case 0:
        iconOut = QStringLiteral("☀️");
        descOut = QStringLiteral("Trời quang");
        break;
    case 1:
    case 2:
        iconOut = QStringLiteral("🌤️");
        descOut = QStringLiteral("Nắng dịu");
        break;
    case 3:
        iconOut = QStringLiteral("☁️");
        descOut = QStringLiteral("Nhiều mây");
        break;
    case 45:
    case 48:
        iconOut = QStringLiteral("🌫️");
        descOut = QStringLiteral("Sương mù");
        break;
    case 51:
    case 53:
    case 55:
        iconOut = QStringLiteral("🌦️");
        descOut = QStringLiteral("Mưa phùn");
        break;
    case 61:
    case 63:
    case 65:
        iconOut = QStringLiteral("🌧️");
        descOut = QStringLiteral("Mưa rào");
        break;
    case 80:
    case 81:
    case 82:
        iconOut = QStringLiteral("🌧️");
        descOut = QStringLiteral("Mưa to");
        break;
    case 95:
    case 96:
    case 99:
        iconOut = QStringLiteral("⛈️");
        descOut = QStringLiteral("Có dông sét");
        break;
    default:
        iconOut = QStringLiteral("🌤️");
        descOut = QStringLiteral("Thời tiết tốt");
        break;
    }
}
} // namespace

bool WeatherData::isStale(qint64 maxAgeSec) const
{
    if (!valid || updatedAt.isEmpty()) {
        return true;
    }
    const QDateTime updated = QDateTime::fromString(updatedAt, Qt::ISODate);
    if (!updated.isValid()) {
        return true;
    }
    const qint64 ageSec = updated.toUTC().secsTo(QDateTime::currentDateTimeUtc());
    return ageSec > maxAgeSec;
}

QJsonObject WeatherData::toJson() const
{
    QJsonObject obj;
    obj.insert(QStringLiteral("temperature_c"), temperatureC);
    obj.insert(QStringLiteral("humidity_pct"), humidityPct);
    obj.insert(QStringLiteral("icon"), icon);
    obj.insert(QStringLiteral("description"), description);
    obj.insert(QStringLiteral("text"), text);
    obj.insert(QStringLiteral("updated_at"), updatedAt);
    obj.insert(QStringLiteral("stale"), isStale());
    return obj;
}

WeatherClient::WeatherClient(QObject *parent)
    : QObject(parent),
      m_backoffMs(kInitialBackoffMs)
{
    const QByteArray envUrl = qgetenv("MFDS_WEATHER_URL").trimmed();
    m_endpointUrl = envUrl.isEmpty()
                        ? QUrl(QString::fromLatin1(kDefaultWeatherUrl))
                        : QUrl(QString::fromUtf8(envUrl));

    m_timer.setSingleShot(true);
    connect(&m_timer, &QTimer::timeout, this, &WeatherClient::fetchWeather);
    connect(&m_networkManager, &QNetworkAccessManager::finished,
            this, &WeatherClient::onNetworkReply);
}

void WeatherClient::start()
{
    if (m_running) {
        return;
    }
    m_running = true;
    m_backoffMs = kInitialBackoffMs;
    fetchWeather();
}

void WeatherClient::stop()
{
    m_running = false;
    m_timer.stop();
    if (m_activeReply) {
        m_activeReply->abort();
        m_activeReply.clear();
    }
    m_requestInFlight = false;
}

const WeatherData &WeatherClient::latestWeather() const
{
    return m_latest;
}

void WeatherClient::scheduleNextFetch(int delayMs)
{
    if (!m_running) {
        return;
    }
    m_timer.start(delayMs);
}

void WeatherClient::fetchWeather()
{
    if (!m_running || m_requestInFlight) {
        return;
    }

    if (!m_endpointUrl.isValid() || m_endpointUrl.scheme() != QLatin1String("https")) {
        handleFailure(QStringLiteral("Invalid or non-HTTPS weather endpoint URL"));
        return;
    }

    QNetworkRequest request(m_endpointUrl);
    QSslConfiguration sslCfg = QSslConfiguration::defaultConfiguration();
    sslCfg.setProtocol(QSsl::TlsV1_2OrLater);
    request.setSslConfiguration(sslCfg);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::ManualRedirectPolicy);
    request.setTransferTimeout(kTransferTimeoutMs);
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      QStringLiteral("mfds-agent/1.0 (Linux; Qt6)"));

    m_requestInFlight = true;
    QNetworkReply *reply = m_networkManager.get(request);
    m_activeReply = reply;

    // Strict TLS: log certificate errors without ever calling ignoreSslErrors().
    connect(reply, &QNetworkReply::sslErrors, this, [](const QList<QSslError> &errors) {
        for (const QSslError &err : errors) {
            qWarning() << "[WeatherClient] Strict TLS verification failed:" << err.errorString();
        }
    });
}

void WeatherClient::onNetworkReply(QNetworkReply *reply)
{
    m_requestInFlight = false;
    if (m_activeReply == reply) {
        m_activeReply.clear();
    }

    if (!m_running) {
        reply->deleteLater();
        return;
    }

    const int statusCode = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (reply->error() != QNetworkReply::NoError) {
        const QString reason = QStringLiteral("HTTP/TLS error (%1): %2")
                                   .arg(statusCode)
                                   .arg(reply->errorString());
        reply->deleteLater();
        handleFailure(reason);
        return;
    }

    if (reply->attribute(QNetworkRequest::RedirectionTargetAttribute).isValid()) {
        reply->deleteLater();
        handleFailure(QStringLiteral("Rejected unexpected HTTP redirect from weather endpoint"));
        return;
    }

    if (statusCode != 200) {
        reply->deleteLater();
        handleFailure(QStringLiteral("Unexpected HTTP status code: %1").arg(statusCode));
        return;
    }

    const QByteArray payload = reply->read(kMaxPayloadBytes + 1);
    reply->deleteLater();

    if (payload.isEmpty() || payload.size() > kMaxPayloadBytes) {
        handleFailure(QStringLiteral("Rejected weather payload size: %1 bytes").arg(payload.size()));
        return;
    }

    bool ok = false;
    WeatherData parsed = parseOpenMeteoResponse(payload, &ok);
    if (!ok) {
        handleFailure(QStringLiteral("Malformed Open-Meteo JSON payload"));
        return;
    }

    const bool changed = !m_latest.valid ||
                         parsed.text != m_latest.text ||
                         parsed.description != m_latest.description ||
                         parsed.icon != m_latest.icon;
    m_latest = parsed;
    m_backoffMs = kInitialBackoffMs;
    if (changed) {
        qInfo() << "[WeatherClient] Updated weather:" << m_latest.text << m_latest.description;
    }
    emit weatherUpdated(m_latest);
    scheduleNextFetch(kSuccessRefreshMs);
}

int WeatherClient::computeNextBackoffMs(int currentBackoffMs, double jitterFactor)
{
    const int clampedBase = std::clamp(currentBackoffMs, 1000, kMaxBackoffMs);
    const double safeJitter = std::isfinite(jitterFactor) ? jitterFactor : 0.0;
    const double clampedJitter = std::clamp(safeJitter, -0.2, 0.2);
    const double jittered = static_cast<double>(clampedBase) * (1.0 + clampedJitter);
    return std::clamp(static_cast<int>(std::llround(jittered)), 1000, kMaxBackoffMs);
}

void WeatherClient::handleFailure(const QString &reason)
{
    const double jitterFactor = (QRandomGenerator::global()->generateDouble() * 0.4) - 0.2;
    const int delayMs = computeNextBackoffMs(m_backoffMs, jitterFactor);
    qWarning() << "[WeatherClient]" << reason << "- retrying in" << (delayMs / 1000.0) << "s";
    emit fetchFailed(reason);

    m_backoffMs = std::min(m_backoffMs * 2, kMaxBackoffMs);
    scheduleNextFetch(delayMs);
}

WeatherData WeatherClient::parseOpenMeteoResponse(const QByteArray &payload, bool *ok)
{
    if (ok != nullptr) {
        *ok = false;
    }

    if (payload.isEmpty() || payload.size() > kMaxPayloadBytes) {
        return {};
    }

    QJsonParseError parseError{};
    const QJsonDocument doc = QJsonDocument::fromJson(payload, &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
        return {};
    }

    const QJsonObject root = doc.object();
    if (!root.value(QStringLiteral("current")).isObject()) {
        return {};
    }

    const QJsonObject current = root.value(QStringLiteral("current")).toObject();
    if (!current.value(QStringLiteral("temperature_2m")).isDouble() ||
        !current.value(QStringLiteral("relative_humidity_2m")).isDouble() ||
        !current.value(QStringLiteral("weather_code")).isDouble()) {
        return {};
    }

    const double tempC = current.value(QStringLiteral("temperature_2m")).toDouble();
    const int humidityPct = qRound(current.value(QStringLiteral("relative_humidity_2m")).toDouble());
    const int weatherCode = current.value(QStringLiteral("weather_code")).toInt();

    if (!std::isfinite(tempC) || tempC < -80.0 || tempC > 80.0 ||
        humidityPct < 0 || humidityPct > 100) {
        return {};
    }

    WeatherData data;
    data.temperatureC = std::round(tempC * 10.0) / 10.0;
    data.humidityPct = humidityPct;
    mapWmoWeatherCode(weatherCode, data.icon, data.description);
    data.text = QStringLiteral("%1°C | Độ ẩm: %2%")
                    .arg(QString::number(data.temperatureC, 'f', 1))
                    .arg(data.humidityPct);
    data.updatedAt = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
    data.valid = true;

    if (ok != nullptr) {
        *ok = true;
    }
    return data;
}
