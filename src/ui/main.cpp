#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QCursor>
#include <QFontDatabase>
#include <QFont>
#include <QSocketNotifier>
#include <QQuickWindow>
#include <QPointer>
#include <QTimer>

#include <csignal>
#include <ctime>
#include <sys/socket.h>
#include <unistd.h>

#include "DataManager.hpp"
#include "SystemdNotifier.hpp"

// Socketpair descriptor for asynchronous POSIX signal delivery into Qt Event Loop
static int sigFd[2] = {-1, -1};

static void posixSignalHandler(int sig)
{
    char a = static_cast<char>(sig);
    if (sigFd[0] >= 0) {
        ssize_t ret = ::write(sigFd[0], &a, sizeof(a));
        (void)ret;
    }
}

int main(int argc, char *argv[])
{
    // Initialize C runtime timezone from OS (/etc/localtime or TZ environment)
    ::tzset();

    // Default to native KMS/DRM (Direct HDMI via EGLFS)
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) {
        qputenv("QT_QPA_PLATFORM", "eglfs");
    }

    QGuiApplication app(argc, argv);

    // Hide mouse cursor for dedicated kiosk appliance
    app.setOverrideCursor(QCursor(Qt::BlankCursor));

    // Load bundled Vietnamese typography (Be Vietnam Pro)
    QFontDatabase::addApplicationFont(QStringLiteral(":/qt/qml/MultiFunctionDisplay/assets/fonts/BeVietnamPro-Regular.ttf"));
    QFontDatabase::addApplicationFont(QStringLiteral(":/qt/qml/MultiFunctionDisplay/assets/fonts/BeVietnamPro-SemiBold.ttf"));
    QFontDatabase::addApplicationFont(QStringLiteral(":/qt/qml/MultiFunctionDisplay/assets/fonts/BeVietnamPro-Bold.ttf"));

    QFont appFont(QStringLiteral("Be Vietnam Pro"));
    appFont.setStyleHint(QFont::SansSerif);
    app.setFont(appFont);

    // 1. Setup POSIX signal handler with non-blocking socketpair
    if (::socketpair(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0, sigFd) == 0) {
        struct sigaction sa;
        sa.sa_handler = posixSignalHandler;
        sigemptyset(&sa.sa_mask);
        sa.sa_flags = SA_RESTART;

        sigaction(SIGTERM, &sa, nullptr);
        sigaction(SIGINT, &sa, nullptr);

        auto *sn = new QSocketNotifier(sigFd[1], QSocketNotifier::Read, &app);
        QObject::connect(sn, &QSocketNotifier::activated, [&app]() {
            char sig = 0;
            if (::read(sigFd[1], &sig, sizeof(sig)) > 0) {
                qInfo() << "[Main] Received shutdown signal (" << int(sig) << "). Gracefully closing mfds-ui...";
                app.quit();
            }
        });
    } else {
        qWarning() << "[Main] Failed to create signal socketpair. Falling back to default signal disposition.";
    }

    // 2. Initialize systemd Watchdog / sd_notify supervisor (5s heartbeat interval for WatchdogSec=15s)
    SystemdNotifier systemdNotifier(5000);

    // 3. Initialize read-only DataManager (inotify atomic IPC reader)
    DataManager dataManager;

    // Gate WATCHDOG=1 pings on DataManager health heartbeat
    QObject::connect(&dataManager, &DataManager::healthHeartbeat,
                     &systemdNotifier, &SystemdNotifier::feedDataHeartbeat);
    QObject::connect(&dataManager, &DataManager::dataReadSuccessful,
                     &systemdNotifier, &SystemdNotifier::feedDataHeartbeat);

    // Honest Render Watchdog (ARCH-G):
    // - During DPMS standby (screenPower == false): feed render heartbeat directly while rendering is paused.
    // - During active display (screenPower == true): request a frame update so QQuickWindow::frameSwapped
    //   is the sole feeder of feedRenderHeartbeat(), catching real GPU/render thread stalls.
    QPointer<QQuickWindow> mainWindow;
    auto *guiHeartbeatTimer = new QTimer(&app);
    QObject::connect(guiHeartbeatTimer, &QTimer::timeout,
                     &app, [&systemdNotifier, &dataManager, &mainWindow]() {
        if (!dataManager.screenPower()) {
            systemdNotifier.feedRenderHeartbeat();
        } else if (mainWindow && !systemdNotifier.renderHeartbeat()) {
            mainWindow->update();
        }
    });
    guiHeartbeatTimer->start(2000);

    // 4. Initialize QML Engine (pure presentation layer, zero network access)
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("dataManager"), &dataManager);

    const QUrl url(QStringLiteral("qrc:/qt/qml/MultiFunctionDisplay/Main.qml"));

#if defined(QT_VERSION) && (QT_VERSION >= 0x060400)
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed,
        &app, []() {
            qCritical() << "[Main] FATAL: Failed to instantiate QML root object!";
            QCoreApplication::exit(-1);
        },
        Qt::QueuedConnection);
#endif

    // Hook frameSwapped to feed render heartbeat during active EGLFS rendering
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreated,
                     &app, [&systemdNotifier, &mainWindow](QObject *object, const QUrl &objUrl) {
        if (!object) {
            qCritical() << "[Main] Object creation failed for:" << objUrl;
            QCoreApplication::exit(-1);
            return;
        }
        qInfo() << "[Main] QML root object loaded successfully:" << objUrl;
        auto *window = qobject_cast<QQuickWindow *>(object);
        if (window) {
            mainWindow = window;
            QObject::connect(window, &QQuickWindow::frameSwapped,
                             &systemdNotifier, &SystemdNotifier::feedRenderHeartbeat,
                             Qt::DirectConnection);
            qInfo() << "[Main] Render loop hooked to SystemdNotifier via QQuickWindow::frameSwapped.";
        }
        systemdNotifier.notifyReady();
        systemdNotifier.startWatchdog();
    });

    // Load Main QML
    engine.load(url);
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    if (engine.rootObjects().isEmpty()) {
        qWarning() << "[Main] Direct QRC load returned no root objects. Attempting loadFromModule...";
        engine.loadFromModule("MultiFunctionDisplay", "Main");
    }
#endif

    // Execute application event loop
    const int exitCode = app.exec();

    // Notify systemd of clean shutdown
    systemdNotifier.stopWatchdog();
    systemdNotifier.notifyStopping();

    // Orderly cleanup of signal socket descriptors
    if (sigFd[0] >= 0) {
        ::close(sigFd[0]);
        sigFd[0] = -1;
    }
    if (sigFd[1] >= 0) {
        ::close(sigFd[1]);
        sigFd[1] = -1;
    }

    return exitCode;
}
