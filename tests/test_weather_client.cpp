/**
 * @file test_weather_client.cpp
 * @brief Real Qt6::Core + Qt6::Network unit test for src/agent/WeatherClient.
 *
 * Verifies:
 * 1. Valid Open-Meteo JSON parsing and WeatherData::toJson() schema compatibility.
 * 2. Malformed JSON, missing fields, and empty payload rejection.
 * 3. Oversized payload (> 64 KiB) rejection.
 * 4. Out-of-range temperature (999.0 / -100.0) and invalid humidity (150 / -5) rejection.
 * 5. WMO weather code mapping across clear/cloudy/fog/drizzle/rain/thunderstorm/default.
 * 6. WeatherData::isStale() TTL evaluation.
 * 7. WeatherClient::computeNextBackoffMs() +-20% jitter bounds & 300000ms cap.
 */

#include "WeatherClient.hpp"

#include <QByteArray>
#include <QCoreApplication>
#include <QDateTime>
#include <QJsonDocument>
#include <QJsonObject>

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>

#define REQUIRE(cond)                                                                              \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            std::cerr << "[FAIL] " << __FILE__ << ":" << __LINE__ << " failed: " #cond << "\n";    \
            std::exit(1);                                                                          \
        }                                                                                          \
    } while (0)

namespace {

QByteArray makeOpenMeteoJson(double tempC, double humidityPct, int weatherCode)
{
    QJsonObject current;
    current.insert(QStringLiteral("temperature_2m"), tempC);
    current.insert(QStringLiteral("relative_humidity_2m"), humidityPct);
    current.insert(QStringLiteral("weather_code"), weatherCode);

    QJsonObject root;
    root.insert(QStringLiteral("current"), current);
    return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

} // namespace

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    std::cout << "[TEST] Running real WeatherClient unit tests..." << std::endl;

    // Test 1: Valid Open-Meteo JSON response
    {
        bool ok = false;
        const WeatherData data =
            WeatherClient::parseOpenMeteoResponse(makeOpenMeteoJson(28.44, 72.0, 1), &ok);
        REQUIRE(ok);
        REQUIRE(data.valid);
        REQUIRE(std::abs(data.temperatureC - 28.4) < 1e-6);
        REQUIRE(data.humidityPct == 72);
        REQUIRE(!data.icon.isEmpty());
        REQUIRE(!data.description.isEmpty());
        REQUIRE(data.text.contains(QStringLiteral("28.4")));
        REQUIRE(data.text.contains(QStringLiteral("72%")));
        REQUIRE(!data.updatedAt.isEmpty());
        REQUIRE(!data.isStale(7200));

        const QJsonObject json = data.toJson();
        REQUIRE(std::abs(json.value(QStringLiteral("temperature_c")).toDouble() - 28.4) < 1e-6);
        REQUIRE(json.value(QStringLiteral("humidity_pct")).toInt() == 72);
        REQUIRE(json.value(QStringLiteral("stale")).isBool());
        REQUIRE(json.value(QStringLiteral("stale")).toBool() == false);
        std::cout << "  [PASS] Test 1: Valid Open-Meteo JSON parsed and serialized." << std::endl;
    }

    // Test 2: Malformed JSON & missing fields rejected
    {
        bool ok = true;
        REQUIRE(!WeatherClient::parseOpenMeteoResponse("{not_json", &ok).valid);
        REQUIRE(!ok);

        ok = true;
        REQUIRE(!WeatherClient::parseOpenMeteoResponse("{\"other\":1}", &ok).valid);
        REQUIRE(!ok);

        ok = true;
        REQUIRE(!WeatherClient::parseOpenMeteoResponse(QByteArray(), &ok).valid);
        REQUIRE(!ok);
        std::cout << "  [PASS] Test 2: Malformed/incomplete/empty JSON rejected." << std::endl;
    }

    // Test 3: Oversized payload (> 64 KiB) rejected
    {
        QByteArray oversized = makeOpenMeteoJson(25.0, 60.0, 0);
        oversized.append(QByteArray(66000, ' '));
        bool ok = true;
        const WeatherData data = WeatherClient::parseOpenMeteoResponse(oversized, &ok);
        REQUIRE(!ok);
        REQUIRE(!data.valid);
        std::cout << "  [PASS] Test 3: Oversized payload (> 64 KiB) rejected." << std::endl;
    }

    // Test 4: Out-of-range temperature (999.0 / -100.0) & invalid humidity (150 / -5)
    {
        bool ok = true;
        REQUIRE(!WeatherClient::parseOpenMeteoResponse(makeOpenMeteoJson(999.0, 50.0, 0), &ok).valid);
        REQUIRE(!ok);

        ok = true;
        REQUIRE(!WeatherClient::parseOpenMeteoResponse(makeOpenMeteoJson(-100.0, 50.0, 0), &ok).valid);
        REQUIRE(!ok);

        ok = true;
        REQUIRE(!WeatherClient::parseOpenMeteoResponse(makeOpenMeteoJson(25.0, 150.0, 0), &ok).valid);
        REQUIRE(!ok);

        ok = true;
        REQUIRE(!WeatherClient::parseOpenMeteoResponse(makeOpenMeteoJson(25.0, -5.0, 0), &ok).valid);
        REQUIRE(!ok);
        std::cout << "  [PASS] Test 4: Out-of-range temperature and invalid humidity rejected." << std::endl;
    }

    // Test 5: WMO weather code mapping
    {
        const int codes[] = {0, 2, 3, 45, 53, 63, 82, 95, 999};
        for (int code : codes) {
            bool ok = false;
            const WeatherData d = WeatherClient::parseOpenMeteoResponse(makeOpenMeteoJson(30.0, 70.0, code), &ok);
            REQUIRE(ok && d.valid);
            REQUIRE(!d.icon.isEmpty() && !d.description.isEmpty());
        }
        bool ok0 = false;
        bool ok95 = false;
        const WeatherData clear = WeatherClient::parseOpenMeteoResponse(makeOpenMeteoJson(30.0, 70.0, 0), &ok0);
        const WeatherData storm = WeatherClient::parseOpenMeteoResponse(makeOpenMeteoJson(30.0, 70.0, 95), &ok95);
        REQUIRE(ok0 && ok95);
        REQUIRE(clear.description != storm.description);
        std::cout << "  [PASS] Test 5: WMO weather code mapping verified." << std::endl;
    }

    // Test 6: WeatherData::isStale() TTL check
    {
        WeatherData empty;
        REQUIRE(empty.isStale(7200));

        bool ok = false;
        WeatherData fresh = WeatherClient::parseOpenMeteoResponse(makeOpenMeteoJson(26.0, 65.0, 1), &ok);
        REQUIRE(ok);
        REQUIRE(!fresh.isStale(7200));

        fresh.updatedAt = QDateTime::currentDateTimeUtc().addSecs(-7201).toString(Qt::ISODate);
        REQUIRE(fresh.isStale(7200));
        REQUIRE(fresh.toJson().value(QStringLiteral("stale")).toBool() == true);
        std::cout << "  [PASS] Test 6: WeatherData::isStale() TTL check verified." << std::endl;
    }

    // Test 7: computeNextBackoffMs() jitter bounds [0.8x, 1.2x] and 300000ms cap
    {
        REQUIRE(WeatherClient::computeNextBackoffMs(10000, 0.0) == 10000);
        REQUIRE(WeatherClient::computeNextBackoffMs(10000, -0.2) == 8000);
        REQUIRE(WeatherClient::computeNextBackoffMs(10000, 0.2) == 12000);
        REQUIRE(WeatherClient::computeNextBackoffMs(300000, 0.2) == 300000);
        REQUIRE(WeatherClient::computeNextBackoffMs(10000, -1.0) == 8000);
        REQUIRE(WeatherClient::computeNextBackoffMs(10000, 1.0) == 12000);
        REQUIRE(WeatherClient::computeNextBackoffMs(10000, 2.0) == 12000);
        const int nanBackoff = WeatherClient::computeNextBackoffMs(
            10000, std::numeric_limits<double>::quiet_NaN());
        REQUIRE(nanBackoff >= 8000 && nanBackoff <= 12000);
        std::cout << "  [PASS] Test 7: computeNextBackoffMs() jitter bounds, NaN safety & cap verified." << std::endl;
    }

    std::cout << "[TEST] All real WeatherClient unit tests PASSED!" << std::endl;
    return 0;
}
