/**
 * @file test_data_manager.cpp
 * @brief Real Qt6::Core unit test for src/ui/DataManager.
 *
 * Tests:
 * 1. Initial asynchronous load from MFDS_DATA_DIR (system, notices, weather, telemetry).
 * 2. Granular signals (contentChanged vs weatherChanged vs telemetryChanged) via split
 *    MFDS_STATE_DIR/state.json — proves 5s telemetry updates NEVER emit contentChanged.
 * 3. Burst atomic writes + back-to-back reload() coalescing via m_reloadPending
 *    (verifies the latest update is NEVER dropped).
 * 4. Corrupted JSON fallback cache retention (retains last known good state).
 * 5. Recovery atomic write updates weather & telemetry properties cleanly.
 */

#include "DataManager.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QThread>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <unistd.h>

#define REQUIRE(cond)                                                                              \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            std::cerr << "[FAIL] " << __FILE__ << ":" << __LINE__ << " failed: " #cond << "\n";    \
            std::exit(1);                                                                          \
        }                                                                                          \
    } while (0)

namespace {

QJsonObject buildPayload(const QString &deviceName,
                         double socTempC,
                         bool screenPower,
                         int buttonCount,
                         const QString &weatherText)
{
    QJsonObject sys;
    sys.insert(QStringLiteral("device_name"), deviceName);
    sys.insert(QStringLiteral("location"), QStringLiteral("Lab Test"));
    sys.insert(QStringLiteral("banner_title"), QStringLiteral("MFDS TEST"));

    QJsonObject notice;
    notice.insert(QStringLiteral("id"), 1);
    notice.insert(QStringLiteral("title"), QStringLiteral("Notice 1"));
    notice.insert(QStringLiteral("content"), QStringLiteral("Payload check"));
    notice.insert(QStringLiteral("priority"), QStringLiteral("info"));
    notice.insert(QStringLiteral("date"), QStringLiteral("2026-11-20"));
    notice.insert(QStringLiteral("active"), true);
    QJsonArray notices;
    notices.append(notice);

    QJsonObject sched;
    sched.insert(QStringLiteral("id"), 1);
    sched.insert(QStringLiteral("time_slot"), QStringLiteral("09:00 - 10:00"));
    sched.insert(QStringLiteral("event_name"), QStringLiteral("Sync"));
    sched.insert(QStringLiteral("room"), QStringLiteral("R1"));
    sched.insert(QStringLiteral("host"), QStringLiteral("Ops"));
    QJsonArray schedules;
    schedules.append(sched);

    QJsonArray ticker;
    ticker.append(QStringLiteral("MFDS TICKER OK"));

    QJsonObject weather;
    weather.insert(QStringLiteral("temperature_c"), 30.5);
    weather.insert(QStringLiteral("humidity_pct"), 62);
    weather.insert(QStringLiteral("icon"), QStringLiteral("SUN"));
    weather.insert(QStringLiteral("description"), QStringLiteral("Sunny"));
    weather.insert(QStringLiteral("text"), weatherText);
    weather.insert(QStringLiteral("updated_at"), QStringLiteral("2026-11-20T08:00:00Z"));

    QJsonObject telemetry;
    telemetry.insert(QStringLiteral("soc_temp_c"), socTempC);
    telemetry.insert(QStringLiteral("screen_power"), screenPower);
    telemetry.insert(QStringLiteral("button_count"), buttonCount);
    telemetry.insert(QStringLiteral("watchdog_mode"), QStringLiteral("systemd-sd_notify"));
    telemetry.insert(QStringLiteral("ipc_status"), QStringLiteral("synced"));
    telemetry.insert(QStringLiteral("updated_at"), QStringLiteral("2026-11-20T08:00:00Z"));

    QJsonObject root;
    root.insert(QStringLiteral("version"), QStringLiteral("1.0.0"));
    root.insert(QStringLiteral("system"), sys);
    root.insert(QStringLiteral("notices"), notices);
    root.insert(QStringLiteral("schedules"), schedules);
    root.insert(QStringLiteral("news_ticker"), ticker);
    root.insert(QStringLiteral("weather"), weather);
    root.insert(QStringLiteral("telemetry"), telemetry);
    return root;
}

void writeAtomicJsonFile(const QString &dirPath, const QString &fileName, const QJsonObject &root)
{
    const QDir dir(dirPath);
    const QString tmpPath = dir.filePath(QStringLiteral("%1.tmp.%2").arg(fileName).arg(::getpid()));
    const QString finalPath = dir.filePath(fileName);

    QFile f(tmpPath);
    REQUIRE(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    const QByteArray bytes = QJsonDocument(root).toJson(QJsonDocument::Compact);
    REQUIRE(f.write(bytes) == bytes.size());
    f.flush();
    f.close();

    const QByteArray tmpEnc = QFile::encodeName(tmpPath);
    const QByteArray finalEnc = QFile::encodeName(finalPath);
    REQUIRE(std::rename(tmpEnc.constData(), finalEnc.constData()) == 0);
}

bool waitUntil(const std::function<bool()> &predicate, int timeoutMs = 3000)
{
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < timeoutMs) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        if (predicate()) {
            return true;
        }
        QThread::msleep(10);
    }
    return predicate();
}

} // namespace

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);

    std::cout << "[TEST] Running real DataManager unit tests..." << std::endl;

    QTemporaryDir dataDir;
    QTemporaryDir stateDir;
    REQUIRE(dataDir.isValid());
    REQUIRE(stateDir.isValid());

    // Seed initial valid data.json before constructing DataManager
    writeAtomicJsonFile(dataDir.path(), QStringLiteral("data.json"),
                        buildPayload(QStringLiteral("Node-Initial"), 48.5, true, 2,
                                     QStringLiteral("30.5°C | Độ ẩm: 62%")));

    REQUIRE(qputenv("MFDS_DATA_DIR", dataDir.path().toUtf8()));
    REQUIRE(qputenv("MFDS_STATE_DIR", stateDir.path().toUtf8()));

    DataManager dm;

    int contentSignals = 0;
    int weatherSignals = 0;
    int telemetrySignals = 0;
    QObject::connect(&dm, &DataManager::contentChanged, [&]() { ++contentSignals; });
    QObject::connect(&dm, &DataManager::weatherChanged, [&]() { ++weatherSignals; });
    QObject::connect(&dm, &DataManager::telemetryChanged, [&]() { ++telemetrySignals; });

    // Test 1: Initial load from MFDS_DATA_DIR
    REQUIRE(waitUntil([&]() { return dm.hasValidData() && dm.buttonCount() == 2; }));
    REQUIRE(dm.deviceName() == QStringLiteral("Node-Initial"));
    REQUIRE(dm.notices().size() == 1);
    REQUIRE(dm.weatherIcon() == QStringLiteral("SUN"));
    REQUIRE(dm.weatherText() == QStringLiteral("30.5°C | Độ ẩm: 62%"));
    REQUIRE(dm.screenPower() == true);
    REQUIRE(std::abs(dm.socTempC() - 48.5) < 1e-6);
    std::cout << "  [PASS] Test 1: Initial async load parsed system, weather, and telemetry." << std::endl;

    // Test 2: Granular signals via split state.json (telemetry update must NOT emit contentChanged)
    contentSignals = 0;
    weatherSignals = 0;
    telemetrySignals = 0;

    QJsonObject stateOnlyTelemetry;
    QJsonObject telObj;
    telObj.insert(QStringLiteral("soc_temp_c"), 53.7);
    telObj.insert(QStringLiteral("screen_power"), true);
    telObj.insert(QStringLiteral("button_count"), 7);
    telObj.insert(QStringLiteral("watchdog_mode"), QStringLiteral("systemd-sd_notify"));
    telObj.insert(QStringLiteral("ipc_status"), QStringLiteral("synced"));
    telObj.insert(QStringLiteral("updated_at"), QStringLiteral("2026-11-20T08:05:00Z"));
    stateOnlyTelemetry.insert(QStringLiteral("telemetry"), telObj);

    writeAtomicJsonFile(stateDir.path(), QStringLiteral("state.json"), stateOnlyTelemetry);
    dm.reloadState();

    REQUIRE(waitUntil([&]() {
        return dm.buttonCount() == 7 && std::abs(dm.socTempC() - 53.7) < 1e-6;
    }));
    REQUIRE(telemetrySignals >= 1);
    REQUIRE(contentSignals == 0);
    REQUIRE(weatherSignals == 0);

    // Update weather only in state.json -> emits weatherChanged, contentChanged stays 0
    QJsonObject stateWithWeather = stateOnlyTelemetry;
    QJsonObject wxObj;
    wxObj.insert(QStringLiteral("temperature_c"), 27.0);
    wxObj.insert(QStringLiteral("humidity_pct"), 70);
    wxObj.insert(QStringLiteral("icon"), QStringLiteral("RAIN"));
    wxObj.insert(QStringLiteral("description"), QStringLiteral("Rain"));
    wxObj.insert(QStringLiteral("text"), QStringLiteral("27.0°C | Độ ẩm: 70%"));
    wxObj.insert(QStringLiteral("updated_at"), QStringLiteral("2026-11-20T08:06:00Z"));
    stateWithWeather.insert(QStringLiteral("weather"), wxObj);

    writeAtomicJsonFile(stateDir.path(), QStringLiteral("state.json"), stateWithWeather);
    dm.reloadState();

    REQUIRE(waitUntil([&]() { return dm.weatherIcon() == QStringLiteral("RAIN"); }));
    REQUIRE(weatherSignals >= 1);
    REQUIRE(contentSignals == 0);
    std::cout << "  [PASS] Test 2: Granular signals verified (state.json telemetry/weather did NOT emit contentChanged)."
              << std::endl;

    // Test 3: Burst atomic writes triggering m_reloadPending coalescing
    for (int i = 10; i <= 14; ++i) {
        const bool pwr = (i % 2 == 1); // ends false on i == 14
        const double temp = 50.0 + (i - 10) * 6.375; // ends 75.5 on i == 14
        writeAtomicJsonFile(dataDir.path(), QStringLiteral("data.json"),
                            buildPayload(QStringLiteral("Node-Burst-%1").arg(i), temp, pwr, i,
                                         QStringLiteral("31.0°C | Burst %1").arg(i)));
        dm.reload(); // intentionally invoke while previous async reload may still be active
    }

    REQUIRE(waitUntil([&]() {
        return dm.buttonCount() == 14 &&
               dm.screenPower() == false &&
               std::abs(dm.socTempC() - 75.5) < 1e-6 &&
               dm.deviceName() == QStringLiteral("Node-Burst-14");
    }));
    std::cout << "  [PASS] Test 3: Burst atomic writes coalesced via m_reloadPending (latest state applied)."
              << std::endl;

    // Test 4: Corrupt JSON fallback cache retention
    {
        QFile corrupt(QDir(dataDir.path()).filePath(QStringLiteral("data.json")));
        REQUIRE(corrupt.open(QIODevice::WriteOnly | QIODevice::Truncate));
        corrupt.write("{truncated_corrupt_json");
        corrupt.close();
    }
    dm.reload();
    QElapsedTimer pause;
    pause.start();
    while (pause.elapsed() < 300) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        QThread::msleep(10);
    }
    REQUIRE(dm.hasValidData());
    REQUIRE(dm.deviceName() == QStringLiteral("Node-Burst-14"));
    REQUIRE(dm.buttonCount() == 14);
    REQUIRE(dm.screenPower() == false);
    std::cout << "  [PASS] Test 4: Corrupt JSON preserved last known good cached state." << std::endl;

    // Test 5: Recovery write updates weather & telemetry properties cleanly
    writeAtomicJsonFile(dataDir.path(), QStringLiteral("data.json"),
                        buildPayload(QStringLiteral("Node-Recovered"), 42.0, true, 15,
                                     QStringLiteral("28.0°C | Độ ẩm: 60%")));
    REQUIRE(waitUntil([&]() {
        return dm.buttonCount() == 15 &&
               dm.screenPower() == true &&
               std::abs(dm.socTempC() - 42.0) < 1e-6 &&
               dm.weatherText() == QStringLiteral("28.0°C | Độ ẩm: 60%");
    }));
    std::cout << "  [PASS] Test 5: Recovery atomic write restored live property updates." << std::endl;

    qunsetenv("MFDS_DATA_DIR");
    qunsetenv("MFDS_STATE_DIR");
    std::cout << "[TEST] All real DataManager unit tests PASSED!" << std::endl;
    return 0;
}
