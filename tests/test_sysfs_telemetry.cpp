/**
 * @file test_sysfs_telemetry.cpp
 * @brief Real Qt6::Core unit test for src/agent/SysfsTelemetry.
 *
 * Creates a temporary mock sysfs directory with temp_mc, screen_power,
 * button_count, and heartbeat files, configures MFDS_SYSFS_PATH, and verifies
 * SysfsTelemetry parsing, telemetryChanged signal emission, heartbeat sequence
 * writes, and TelemetryData::toJson() serialization.
 */

#include "SysfsTelemetry.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QJsonObject>
#include <QMetaObject>
#include <QTemporaryDir>
#include <QTimer>

#include <cmath>
#include <cstdlib>
#include <iostream>

#define REQUIRE(cond)                                                                              \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            std::cerr << "[FAIL] " << __FILE__ << ":" << __LINE__ << " failed: " #cond << "\n";    \
            std::exit(1);                                                                          \
        }                                                                                          \
    } while (0)

namespace {

void writeTextFile(const QString &path, const QByteArray &content)
{
    QFile f(path);
    REQUIRE(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    REQUIRE(f.write(content) == content.size());
    f.close();
}

QByteArray readTextFile(const QString &path)
{
    QFile f(path);
    REQUIRE(f.open(QIODevice::ReadOnly));
    return f.readAll();
}

} // namespace

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);

    std::cout << "[TEST] Running real SysfsTelemetry unit tests..." << std::endl;

    QTemporaryDir tempDir;
    REQUIRE(tempDir.isValid());

    const QDir dir(tempDir.path());
    writeTextFile(dir.filePath(QStringLiteral("temp_mc")), "76200\n");
    writeTextFile(dir.filePath(QStringLiteral("screen_power")), "0\n");
    writeTextFile(dir.filePath(QStringLiteral("button_count")), "5\n");
    writeTextFile(dir.filePath(QStringLiteral("heartbeat")), "0\n");

    REQUIRE(qputenv("MFDS_SYSFS_PATH", tempDir.path().toUtf8()));

    SysfsTelemetry telemetry;
    int signalCount = 0;
    TelemetryData lastEmitted;
    QObject::connect(&telemetry, &SysfsTelemetry::telemetryChanged,
                     [&](const TelemetryData &data) {
                         ++signalCount;
                         lastEmitted = data;
                     });

    telemetry.setWatchdogMode(QStringLiteral("systemd-sd_notify"));
    telemetry.setIpcStatus(QStringLiteral("synced"));
    telemetry.start();

    // Test 1: Initial sysfs read & heartbeat write
    REQUIRE(signalCount >= 1);
    const TelemetryData &t1 = telemetry.latestTelemetry();
    REQUIRE(std::abs(t1.socTempC - 76.2) < 1e-6);
    REQUIRE(t1.screenPower == false);
    REQUIRE(t1.buttonCount == 5);
    REQUIRE(std::abs(lastEmitted.socTempC - 76.2) < 1e-6);
    REQUIRE(readTextFile(dir.filePath(QStringLiteral("heartbeat"))).trimmed() == "1");
    std::cout << "  [PASS] Test 1: Parsed temp_mc=76200 (76.2C), screen_power=0, button_count=5, heartbeat=1."
              << std::endl;

    // Test 2: Periodic refresh picks up updated sysfs attributes & increments heartbeat
    writeTextFile(dir.filePath(QStringLiteral("temp_mc")), "51400\n");
    writeTextFile(dir.filePath(QStringLiteral("screen_power")), "1\n");
    writeTextFile(dir.filePath(QStringLiteral("button_count")), "8\n");

    const int prevSignals = signalCount;
    REQUIRE(QMetaObject::invokeMethod(&telemetry, "onPeriodicRefresh", Qt::DirectConnection));

    const TelemetryData &t2 = telemetry.latestTelemetry();
    REQUIRE(signalCount == prevSignals + 1);
    REQUIRE(std::abs(t2.socTempC - 51.4) < 1e-6);
    REQUIRE(t2.screenPower == true);
    REQUIRE(t2.buttonCount == 8);
    REQUIRE(readTextFile(dir.filePath(QStringLiteral("heartbeat"))).trimmed() == "2");
    std::cout << "  [PASS] Test 2: Periodic refresh updated telemetry (51.4C, power=true, btn=8, heartbeat=2)."
              << std::endl;

    // Test 3: TelemetryData::toJson() schema contract
    const QJsonObject json = t2.toJson();
    REQUIRE(std::abs(json.value(QStringLiteral("soc_temp_c")).toDouble() - 51.4) < 1e-6);
    REQUIRE(json.value(QStringLiteral("screen_power")).toBool() == true);
    REQUIRE(json.value(QStringLiteral("button_count")).toInt() == 8);
    REQUIRE(json.value(QStringLiteral("watchdog_mode")).toString() == QStringLiteral("systemd-sd_notify"));
    REQUIRE(json.value(QStringLiteral("ipc_status")).toString() == QStringLiteral("synced"));
    REQUIRE(!json.value(QStringLiteral("updated_at")).toString().isEmpty());
    std::cout << "  [PASS] Test 3: TelemetryData::toJson() matches schema contract." << std::endl;

    // Test 4: soc_temp fallback parses "45.2 C" and "46.8 °C" when temp_mc is absent
    QFile::remove(dir.filePath(QStringLiteral("temp_mc")));
    writeTextFile(dir.filePath(QStringLiteral("soc_temp")), "45.2 C\n");
    REQUIRE(QMetaObject::invokeMethod(&telemetry, "onPeriodicRefresh", Qt::DirectConnection));
    REQUIRE(std::abs(telemetry.latestTelemetry().socTempC - 45.2) < 1e-6);

    writeTextFile(dir.filePath(QStringLiteral("soc_temp")), "46.8 \xC2\xB0" "C\n");
    REQUIRE(QMetaObject::invokeMethod(&telemetry, "onPeriodicRefresh", Qt::DirectConnection));
    REQUIRE(std::abs(telemetry.latestTelemetry().socTempC - 46.8) < 1e-6);
    std::cout << "  [PASS] Test 4: soc_temp parsed '45.2 C' and '46.8 °C' cleanly." << std::endl;

    // Test 5: ENODEV / screen_power removal closes watcher and recovers when recreated
    REQUIRE(telemetry.isScreenPowerWatcherActive());
    writeTextFile(dir.filePath(QStringLiteral("screen_power")), "");
    QFile::remove(dir.filePath(QStringLiteral("screen_power")));
    REQUIRE(QMetaObject::invokeMethod(&telemetry, "onScreenPowerEvent", Qt::DirectConnection));
    REQUIRE(!telemetry.isScreenPowerWatcherActive());

    // Periodic refresh while missing must not crash or re-arm watcher
    REQUIRE(QMetaObject::invokeMethod(&telemetry, "onPeriodicRefresh", Qt::DirectConnection));
    REQUIRE(!telemetry.isScreenPowerWatcherActive());

    // Recreate screen_power -> periodic refresh re-arms watcher & updates value
    writeTextFile(dir.filePath(QStringLiteral("screen_power")), "0\n");
    REQUIRE(QMetaObject::invokeMethod(&telemetry, "onPeriodicRefresh", Qt::DirectConnection));
    REQUIRE(telemetry.isScreenPowerWatcherActive());
    REQUIRE(telemetry.latestTelemetry().screenPower == false);
    std::cout << "  [PASS] Test 5: screen_power watcher closed on EOF/ENODEV and recovered on recreation."
              << std::endl;

    // Test 6: Monotonic keepalive emission even when telemetry values are unchanged
    telemetry.setKeepaliveIntervalMs(40);
    const int beforeKeepalive = signalCount;
    REQUIRE(QMetaObject::invokeMethod(&telemetry, "onPeriodicRefresh", Qt::DirectConnection));
    REQUIRE(signalCount == beforeKeepalive);

    QEventLoop loop;
    QTimer::singleShot(60, &loop, &QEventLoop::quit);
    loop.exec();

    REQUIRE(QMetaObject::invokeMethod(&telemetry, "onPeriodicRefresh", Qt::DirectConnection));
    REQUIRE(signalCount == beforeKeepalive + 1);
    std::cout << "  [PASS] Test 6: Monotonic keepalive emitted telemetryChanged when values unchanged."
              << std::endl;

    telemetry.stop();
    qunsetenv("MFDS_SYSFS_PATH");

    std::cout << "[TEST] All real SysfsTelemetry unit tests PASSED!" << std::endl;
    return 0;
}
