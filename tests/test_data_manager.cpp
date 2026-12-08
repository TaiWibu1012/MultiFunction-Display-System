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
#include <ctime>
#include <fcntl.h>
#include <functional>
#include <iostream>
#include <memory>
#include <sys/stat.h>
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

    {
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
    }

    // Fresh isolated directories and DataManager for Tests 3-9 (zero pending state.json debounce timer from Test 2)
    QTemporaryDir dataDir;
    QTemporaryDir stateDir;
    REQUIRE(dataDir.isValid());
    REQUIRE(stateDir.isValid());

    writeAtomicJsonFile(dataDir.path(), QStringLiteral("data.json"),
                        buildPayload(QStringLiteral("Node-Initial"), 48.5, true, 2,
                                     QStringLiteral("30.5°C | Độ ẩm: 62%")));

    REQUIRE(qputenv("MFDS_DATA_DIR", dataDir.path().toUtf8()));
    REQUIRE(qputenv("MFDS_STATE_DIR", stateDir.path().toUtf8()));

    DataManager dm;
    REQUIRE(waitUntil([&]() { return dm.hasValidData() && dm.buttonCount() == 2; }));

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

    // Test 6: Notice with "active": false is excluded while "active": true (and omitted) is retained
    {
        QJsonObject payload = buildPayload(QStringLiteral("Node-Notices"), 42.0, true, 16,
                                           QStringLiteral("28.0°C | Độ ẩm: 60%"));
        QJsonArray notices;
        QJsonObject n1;
        n1.insert(QStringLiteral("id"), 1);
        n1.insert(QStringLiteral("title"), QStringLiteral("Active-1"));
        n1.insert(QStringLiteral("content"), QStringLiteral("Shown"));
        n1.insert(QStringLiteral("priority"), QStringLiteral("info"));
        n1.insert(QStringLiteral("date"), QStringLiteral("2026-12-08"));
        n1.insert(QStringLiteral("active"), true);

        QJsonObject n2;
        n2.insert(QStringLiteral("id"), 2);
        n2.insert(QStringLiteral("title"), QStringLiteral("Inactive-2"));
        n2.insert(QStringLiteral("content"), QStringLiteral("Hidden"));
        n2.insert(QStringLiteral("priority"), QStringLiteral("urgent"));
        n2.insert(QStringLiteral("date"), QStringLiteral("2026-12-08"));
        n2.insert(QStringLiteral("active"), false);

        QJsonObject n3;
        n3.insert(QStringLiteral("id"), 3);
        n3.insert(QStringLiteral("title"), QStringLiteral("DefaultActive-3"));
        n3.insert(QStringLiteral("content"), QStringLiteral("Shown by default"));
        n3.insert(QStringLiteral("priority"), QStringLiteral("notice"));
        n3.insert(QStringLiteral("date"), QStringLiteral("2026-12-08"));

        notices.append(n1);
        notices.append(n2);
        notices.append(n3);
        payload.insert(QStringLiteral("notices"), notices);

        writeAtomicJsonFile(dataDir.path(), QStringLiteral("data.json"), payload);
        dm.reload();

        REQUIRE(waitUntil([&]() {
            return dm.deviceName() == QStringLiteral("Node-Notices") && dm.buttonCount() == 16;
        }));
        REQUIRE(dm.notices().size() == 2);
        REQUIRE(dm.notices().at(0).toMap().value(QStringLiteral("title")).toString() == QStringLiteral("Active-1"));
        REQUIRE(dm.notices().at(1).toMap().value(QStringLiteral("title")).toString() == QStringLiteral("DefaultActive-3"));
        std::cout << "  [PASS] Test 6: Inactive notices (active: false) filtered cleanly." << std::endl;
    }

    // Test 7: Oversized data.json (> 1 MiB) and state.json (> 1 MiB) are rejected cleanly
    {
        QJsonObject oversizedData = buildPayload(QStringLiteral("Node-Oversized"), 88.8, false, 99,
                                                 QStringLiteral("99.0°C"));
        oversizedData.insert(QStringLiteral("padding"), QString(1024 * 1024 + 512, QLatin1Char('A')));
        writeAtomicJsonFile(dataDir.path(), QStringLiteral("data.json"), oversizedData);
        dm.reload();

        QElapsedTimer waitOversized;
        waitOversized.start();
        while (waitOversized.elapsed() < 300) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
            QThread::msleep(10);
        }
        REQUIRE(dm.hasValidData());
        REQUIRE(dm.deviceName() == QStringLiteral("Node-Notices"));
        REQUIRE(dm.buttonCount() == 16);

        QJsonObject oversizedState;
        QJsonObject bigTel;
        bigTel.insert(QStringLiteral("soc_temp_c"), 99.9);
        bigTel.insert(QStringLiteral("button_count"), 999);
        bigTel.insert(QStringLiteral("ipc_status"), QStringLiteral("oversized"));
        oversizedState.insert(QStringLiteral("telemetry"), bigTel);
        oversizedState.insert(QStringLiteral("padding"), QString(1024 * 1024 + 512, QLatin1Char('B')));
        writeAtomicJsonFile(stateDir.path(), QStringLiteral("state.json"), oversizedState);
        dm.reloadState();

        waitOversized.restart();
        while (waitOversized.elapsed() < 300) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
            QThread::msleep(10);
        }
        REQUIRE(std::abs(dm.socTempC() - 42.0) < 1e-6);
        REQUIRE(dm.buttonCount() == 16);
        std::cout << "  [PASS] Test 7: Oversized (> 1 MiB) data.json & state.json rejected cleanly." << std::endl;
    }

    // Test 8: stateDir removal/recreation watcher recovery + > 60s mtime agent_stale detection
    {
        REQUIRE(QDir(stateDir.path()).removeRecursively());
        QElapsedTimer settle;
        settle.start();
        while (settle.elapsed() < 150) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
            QThread::msleep(10);
        }

        REQUIRE(QDir().mkpath(stateDir.path()));
        QJsonObject recoveredState;
        QJsonObject telRecovered;
        telRecovered.insert(QStringLiteral("soc_temp_c"), 61.2);
        telRecovered.insert(QStringLiteral("screen_power"), true);
        telRecovered.insert(QStringLiteral("button_count"), 21);
        telRecovered.insert(QStringLiteral("watchdog_mode"), QStringLiteral("systemd-sd_notify"));
        telRecovered.insert(QStringLiteral("ipc_status"), QStringLiteral("synced"));
        recoveredState.insert(QStringLiteral("telemetry"), telRecovered);

        writeAtomicJsonFile(stateDir.path(), QStringLiteral("state.json"), recoveredState);

        // Must recover automatically via checkWatcherHealth() WITHOUT manual reloadState()
        REQUIRE(waitUntil([&]() {
            return dm.buttonCount() == 21 &&
                   std::abs(dm.socTempC() - 61.2) < 1e-6 &&
                   dm.ipcStatus() == QStringLiteral("synced");
        }, 4000));

        // Backdate state.json mtime > 60s to simulate hung/dead mfds-agent
        const QByteArray stateEnc = QFile::encodeName(QDir(stateDir.path()).filePath(QStringLiteral("state.json")));
        struct timespec times[2];
        const std::time_t staleSec = std::time(nullptr) - 120;
        times[0].tv_sec = staleSec;
        times[0].tv_nsec = 0;
        times[1].tv_sec = staleSec;
        times[1].tv_nsec = 0;
        REQUIRE(::utimensat(AT_FDCWD, stateEnc.constData(), times, 0) == 0);

        REQUIRE(waitUntil([&]() {
            return dm.ipcStatus() == QStringLiteral("agent_stale");
        }, 4000));
        std::cout << "  [PASS] Test 8: Watcher health recovery & agent_stale (>60s mtime) verified." << std::endl;
    }

    // Test 9: Rapid create/destroy stress test while async reloads are in flight (ASan/UBSan/TSan)
    {
        writeAtomicJsonFile(dataDir.path(), QStringLiteral("data.json"),
                            buildPayload(QStringLiteral("Node-Stress"), 45.0, true, 1,
                                         QStringLiteral("25.0°C | Stress")));
        QJsonObject freshState;
        QJsonObject telFresh;
        telFresh.insert(QStringLiteral("soc_temp_c"), 46.5);
        telFresh.insert(QStringLiteral("button_count"), 2);
        telFresh.insert(QStringLiteral("ipc_status"), QStringLiteral("synced"));
        freshState.insert(QStringLiteral("telemetry"), telFresh);
        writeAtomicJsonFile(stateDir.path(), QStringLiteral("state.json"), freshState);

        for (int i = 0; i < 40; ++i) {
            if (i % 5 == 0) {
                writeAtomicJsonFile(dataDir.path(), QStringLiteral("data.json"),
                                    buildPayload(QStringLiteral("Node-Stress-%1").arg(i), 45.0 + i * 0.1,
                                                 (i % 2 == 0), i, QStringLiteral("25.0°C | Stress")));
            }
            auto dmStress = std::make_unique<DataManager>();
            dmStress->reload();
            dmStress->reloadState();
            if (i % 2 == 1) {
                QCoreApplication::processEvents(QEventLoop::AllEvents, 2);
            }
            dmStress.reset();
        }
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);

        DataManager verifyDm;
        REQUIRE(waitUntil([&]() {
            return verifyDm.hasValidData() && std::abs(verifyDm.socTempC() - 46.5) < 1e-6;
        }));
        std::cout << "  [PASS] Test 9: Rapid create/destroy stress test (40 cycles) passed cleanly." << std::endl;
    }

    qunsetenv("MFDS_DATA_DIR");
    qunsetenv("MFDS_STATE_DIR");
    std::cout << "[TEST] All real DataManager unit tests PASSED!" << std::endl;
    return 0;
}
