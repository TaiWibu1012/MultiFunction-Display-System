/**
 * @file test_atomic_state_store.cpp
 * @brief Real Qt6::Core unit test for src/agent/AtomicStateStore.
 *
 * Verifies:
 * 1. Schema validation (including notices[].priority enum & schedules[].time_slot regex).
 * 2. Atomic write (tmp.<pid> -> fsync -> rename) to data.json with no leftover .tmp* files.
 * 3. Split runtime state write via writeRuntimeStateAtomic() to state.json.
 * 4. Corrupt / empty data.json rejection AND preservation of data.json.rejected ([AGT-3]).
 * 5. Recovery write restores store health.
 */

#include "AtomicStateStore.hpp"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>

#include <cstdlib>
#include <iostream>
#include <sys/stat.h>

#define REQUIRE(cond)                                                                              \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            std::cerr << "[FAIL] " << __FILE__ << ":" << __LINE__ << " failed: " #cond << "\n";    \
            std::exit(1);                                                                          \
        }                                                                                          \
    } while (0)

int main()
{
    std::cout << "[TEST] Running real AtomicStateStore unit tests..." << std::endl;

    QTemporaryDir dataDir;
    QTemporaryDir stateDir;
    REQUIRE(dataDir.isValid());
    REQUIRE(stateDir.isValid());

    AtomicStateStore store(dataDir.path(), stateDir.path());
    REQUIRE(store.isHealthy());
    REQUIRE(store.consecutiveFailures() == 0);
    REQUIRE(store.stateDir() == QDir::cleanPath(stateDir.path()));

    // Test 1: Default baseline state + valid schedule time_slot passes validation & writes atomically
    QJsonObject state = AtomicStateStore::defaultBaselineState();
    QJsonObject validSched;
    validSched.insert(QStringLiteral("id"), 1);
    validSched.insert(QStringLiteral("time_slot"), QStringLiteral("09:00 - 10:30"));
    validSched.insert(QStringLiteral("event_name"), QStringLiteral("Standup"));
    validSched.insert(QStringLiteral("room"), QStringLiteral("Lab A"));
    validSched.insert(QStringLiteral("host"), QStringLiteral("Eng"));
    QJsonArray schedules;
    schedules.append(validSched);
    state.insert(QStringLiteral("schedules"), schedules);

    QString err;
    REQUIRE(AtomicStateStore::validatePayload(state, &err));

    QJsonObject weather;
    weather.insert(QStringLiteral("temperature_c"), 29.5);
    weather.insert(QStringLiteral("humidity_pct"), 65);
    weather.insert(QStringLiteral("icon"), QStringLiteral("SUN"));
    weather.insert(QStringLiteral("description"), QStringLiteral("Clear"));
    weather.insert(QStringLiteral("text"), QStringLiteral("29.5C | 65%"));
    weather.insert(QStringLiteral("updated_at"), QStringLiteral("2026-10-28T07:30:00Z"));
    state.insert(QStringLiteral("weather"), weather);

    QJsonObject telemetry;
    telemetry.insert(QStringLiteral("soc_temp_c"), 46.2);
    telemetry.insert(QStringLiteral("screen_power"), true);
    telemetry.insert(QStringLiteral("button_count"), 3);
    telemetry.insert(QStringLiteral("watchdog_mode"), QStringLiteral("systemd-sd_notify"));
    telemetry.insert(QStringLiteral("ipc_status"), QStringLiteral("synced"));
    telemetry.insert(QStringLiteral("updated_at"), QStringLiteral("2026-10-28T07:30:00Z"));
    state.insert(QStringLiteral("telemetry"), telemetry);

    REQUIRE(store.writeAtomic(state, &err));
    REQUIRE(store.isHealthy());
    REQUIRE(QFile::exists(store.dataFilePath()));
    REQUIRE(QDir(dataDir.path()).entryList({QStringLiteral("data.json.tmp*")}, QDir::Files).isEmpty());
    std::cout << "  [PASS] Atomic write created data.json with no leftover .tmp* file." << std::endl;

    // Test 2: loadExisting reads back identical validated payload
    QJsonObject loaded;
    REQUIRE(store.loadExisting(loaded, &err));
    REQUIRE(loaded.value(QStringLiteral("version")).toString() == QStringLiteral("1.0.0"));
    REQUIRE(loaded.value(QStringLiteral("weather")).toObject().value(QStringLiteral("humidity_pct")).toInt() == 65);
    REQUIRE(loaded.value(QStringLiteral("telemetry")).toObject().value(QStringLiteral("button_count")).toInt() == 3);
    std::cout << "  [PASS] loadExisting() verified persisted JSON contract." << std::endl;

    // Test 3: Split runtime state write via writeRuntimeStateAtomic() to state.json
    QJsonObject runtimeState;
    runtimeState.insert(QStringLiteral("weather"), weather);
    runtimeState.insert(QStringLiteral("telemetry"), telemetry);
    REQUIRE(AtomicStateStore::validateRuntimeState(runtimeState, &err));
    REQUIRE(store.writeRuntimeStateAtomic(runtimeState, &err));
    REQUIRE(QFile::exists(store.stateFilePath()));
    REQUIRE(QDir(stateDir.path()).entryList({QStringLiteral("state.json.tmp*")}, QDir::Files).isEmpty());
    {
        QFile sf(store.stateFilePath());
        REQUIRE(sf.open(QIODevice::ReadOnly));
        const QJsonDocument doc = QJsonDocument::fromJson(sf.readAll());
        REQUIRE(doc.isObject());
        REQUIRE(doc.object().value(QStringLiteral("telemetry")).toObject().value(QStringLiteral("button_count")).toInt() == 3);
    }
    std::cout << "  [PASS] writeRuntimeStateAtomic() wrote state.json cleanly with no leftover .tmp*." << std::endl;

    // Test 4: Schema rejection for invalid priority enum AND malformed schedule time_slot ("9am-5pm")
    {
        QJsonObject badState = state;
        QJsonArray badNotices;
        QJsonObject badNotice;
        badNotice.insert(QStringLiteral("id"), 1);
        badNotice.insert(QStringLiteral("title"), QStringLiteral("Bad"));
        badNotice.insert(QStringLiteral("content"), QStringLiteral("Invalid priority"));
        badNotice.insert(QStringLiteral("priority"), QStringLiteral("critical_invalid"));
        badNotice.insert(QStringLiteral("date"), QStringLiteral("2026-10-28"));
        badNotice.insert(QStringLiteral("active"), true);
        badNotices.append(badNotice);
        badState.insert(QStringLiteral("notices"), badNotices);

        REQUIRE(!AtomicStateStore::validatePayload(badState, &err));
        REQUIRE(!store.writeAtomic(badState, &err));
        REQUIRE(store.consecutiveFailures() == 1);
    }
    {
        QJsonObject badTimeState = state;
        QJsonObject badSched = validSched;
        badSched.insert(QStringLiteral("time_slot"), QStringLiteral("9am-5pm"));
        QJsonArray badSchedules;
        badSchedules.append(badSched);
        badTimeState.insert(QStringLiteral("schedules"), badSchedules);

        REQUIRE(!AtomicStateStore::validatePayload(badTimeState, &err));
        REQUIRE(!store.writeAtomic(badTimeState, &err));
        REQUIRE(store.consecutiveFailures() == 2);
    }
    std::cout << "  [PASS] Invalid priority enum and malformed time_slot ('9am-5pm') rejected." << std::endl;

    // Test 5: Corrupt data.json rejected AND preserved at data.json.rejected ([AGT-3])
    {
        const QString rejectedPath = store.dataFilePath() + QStringLiteral(".rejected");
        QFile::remove(rejectedPath);

        QFile corrupt(store.dataFilePath());
        REQUIRE(corrupt.open(QIODevice::WriteOnly | QIODevice::Truncate));
        corrupt.write("{truncated_json");
        corrupt.close();

        QJsonObject out;
        REQUIRE(!store.loadExisting(out, &err));
        REQUIRE(QFile::exists(rejectedPath));
    }
    {
        QFile empty(store.dataFilePath());
        REQUIRE(empty.open(QIODevice::WriteOnly | QIODevice::Truncate));
        empty.close();

        QJsonObject out;
        REQUIRE(!store.loadExisting(out, &err));
    }
    std::cout << "  [PASS] Corrupt data.json rejected and preserved at data.json.rejected." << std::endl;

    // Test 6: Recovery write resets failure counter
    REQUIRE(store.writeAtomic(state, &err));
    REQUIRE(store.consecutiveFailures() == 0);
    REQUIRE(store.isHealthy());
    std::cout << "  [PASS] Recovery atomic write restored store health." << std::endl;

    // Test 7: File permissions are strictly 0640 (owner RW, group R, world 0)
    {
        struct stat stData {};
        REQUIRE(::stat(store.dataFilePath().toLocal8Bit().constData(), &stData) == 0);
        REQUIRE((stData.st_mode & 0777) == 0640);

        struct stat stState {};
        REQUIRE(::stat(store.stateFilePath().toLocal8Bit().constData(), &stState) == 0);
        REQUIRE((stState.st_mode & 0777) == 0640);
        std::cout << "  [PASS] data.json and state.json created with mode 0640." << std::endl;
    }

    // Test 8: Oversized data.json (> 1 MiB) rejected cleanly without OOM and preserved
    {
        const QString rejectedPath = store.dataFilePath() + QStringLiteral(".rejected");
        QFile::remove(rejectedPath);

        QFile oversized(store.dataFilePath());
        REQUIRE(oversized.open(QIODevice::WriteOnly | QIODevice::Truncate));
        const QByteArray payload((1024 * 1024) + 64, 'a');
        REQUIRE(oversized.write(payload) == payload.size());
        oversized.close();

        QJsonObject out;
        REQUIRE(!store.loadExisting(out, &err));
        REQUIRE(err.contains(QStringLiteral("1048576")) || err.contains(QStringLiteral("exceeds")));
        REQUIRE(QFile::exists(rejectedPath));
        std::cout << "  [PASS] Oversized data.json (> 1 MiB) rejected cleanly and preserved." << std::endl;
    }

    std::cout << "[TEST] All real AtomicStateStore unit tests PASSED!" << std::endl;
    return 0;
}
