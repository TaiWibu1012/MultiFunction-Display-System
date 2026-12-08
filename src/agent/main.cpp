#include "AtomicStateStore.hpp"
#include "SysfsTelemetry.hpp"
#include "SystemdNotifier.hpp"
#include "WeatherClient.hpp"

#include <QCoreApplication>
#include <QDebug>
#include <QJsonObject>
#include <QSocketNotifier>
#include <QTimer>

#include <algorithm>
#include <csignal>
#include <cstdint>
#include <sys/socket.h>
#include <unistd.h>

namespace {
int g_signalPipe[2] = {-1, -1};

void posixSignalHandler(int signum)
{
    const char sigByte = static_cast<char>(signum & 0xFF);
    if (g_signalPipe[0] >= 0) {
        const ssize_t ignored = ::write(g_signalPipe[0], &sigByte, sizeof(sigByte));
        (void)ignored;
    }
}

bool installSignalHandlers()
{
    if (::socketpair(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0, g_signalPipe) != 0) {
        return false;
    }

    struct sigaction sa {};
    sa.sa_handler = posixSignalHandler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_RESTART;

    if (::sigaction(SIGTERM, &sa, nullptr) != 0 || ::sigaction(SIGINT, &sa, nullptr) != 0) {
        ::close(g_signalPipe[0]);
        ::close(g_signalPipe[1]);
        g_signalPipe[0] = -1;
        g_signalPipe[1] = -1;
        return false;
    }
    return true;
}

int computeWatchdogIntervalMs(const SystemdNotifier &notifier)
{
    const std::uint64_t usec = notifier.watchdogIntervalUs();
    if (usec == 0) {
        return 5000;
    }
    const std::uint64_t halfMs = (usec / 2000ULL);
    return static_cast<int>(std::clamp<std::uint64_t>(halfMs, 1000ULL, 5000ULL));
}
} // namespace

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("mfds-agent"));
    app.setApplicationVersion(QStringLiteral("1.0.0"));

    SystemdNotifier notifier;
    AtomicStateStore store;
    WeatherClient weatherClient;
    SysfsTelemetry sysfsTelemetry;

    if (notifier.isEnabled()) {
        sysfsTelemetry.setWatchdogMode(QStringLiteral("systemd-sd_notify"));
    } else {
        sysfsTelemetry.setWatchdogMode(QStringLiteral("standalone"));
    }

    // Seed data.json ONCE on first boot if missing/corrupt; CMS owns data.json thereafter.
    QJsonObject initialContent;
    QString loadErr;
    if (!store.loadExisting(initialContent, &loadErr)) {
        qInfo() << "[mfds-agent] Seeding baseline CMS data.json:" << loadErr;
        QString seedErr;
        if (!store.writeAtomic(AtomicStateStore::defaultBaselineState(), &seedErr)) {
            qWarning() << "[mfds-agent] Failed to seed baseline data.json:" << seedErr;
        }
    }

    auto publishUnifiedState = [&]() {
        QJsonObject runtimeState;
        if (weatherClient.latestWeather().valid) {
            runtimeState.insert(QStringLiteral("weather"), weatherClient.latestWeather().toJson());
        }
        sysfsTelemetry.setIpcStatus(QStringLiteral("synced"));
        runtimeState.insert(QStringLiteral("telemetry"), sysfsTelemetry.latestTelemetry().toJson());

        QString writeErr;
        if (!store.writeRuntimeStateAtomic(runtimeState, &writeErr)) {
            qWarning() << "[mfds-agent] Atomic runtime state write failed:" << writeErr;
            sysfsTelemetry.setIpcStatus(QStringLiteral("write_error"));
        }
    };

    QObject::connect(&weatherClient, &WeatherClient::weatherUpdated, &app,
                     [&](const WeatherData &) { publishUnifiedState(); });

    QObject::connect(&sysfsTelemetry, &SysfsTelemetry::telemetryChanged, &app,
                     [&](const TelemetryData &) { publishUnifiedState(); });

    // POSIX SIGTERM / SIGINT graceful shutdown via non-blocking socketpair + QSocketNotifier.
    QSocketNotifier *signalNotifier = nullptr;
    if (installSignalHandlers()) {
        signalNotifier = new QSocketNotifier(g_signalPipe[1], QSocketNotifier::Read, &app);
        QObject::connect(signalNotifier, &QSocketNotifier::activated, &app, [&]() {
            char sigByte = 0;
            while (::read(g_signalPipe[1], &sigByte, sizeof(sigByte)) > 0) {
                qInfo() << "[mfds-agent] Received signal" << static_cast<int>(sigByte)
                        << "- initiating graceful shutdown";
            }
            notifier.notifyStopping();
            weatherClient.stop();
            sysfsTelemetry.stop();
            app.quit();
        });
    } else {
        qWarning() << "[mfds-agent] Failed to install POSIX signal socketpair handler";
    }

    // Watchdog keepalive gated on event loop responsiveness + AtomicStateStore health.
    QTimer watchdogTimer;
    watchdogTimer.setInterval(computeWatchdogIntervalMs(notifier));
    QObject::connect(&watchdogTimer, &QTimer::timeout, &app, [&]() {
        if (!store.isHealthy()) {
            qWarning() << "[mfds-agent] State store unhealthy ("
                       << store.consecutiveFailures()
                       << "consecutive failures) - withholding WATCHDOG=1";
            return;
        }
        if (notifier.isEnabled()) {
            notifier.notifyWatchdog();
        }
    });

    qInfo() << "[mfds-agent] Starting edge sync daemon, data path:" << store.dataFilePath()
            << "runtime state path:" << store.stateFilePath();
    sysfsTelemetry.start();
    weatherClient.start();
    publishUnifiedState();
    watchdogTimer.start();

    if (notifier.isEnabled()) {
        notifier.notifyReady();
        notifier.notifyStatus("Running");
    }

    const int exitCode = app.exec();

    if (notifier.isEnabled()) {
        notifier.notifyStopping();
    }

    if (g_signalPipe[0] >= 0) {
        ::close(g_signalPipe[0]);
        g_signalPipe[0] = -1;
    }
    if (g_signalPipe[1] >= 0) {
        ::close(g_signalPipe[1]);
        g_signalPipe[1] = -1;
    }

    return exitCode;
}
