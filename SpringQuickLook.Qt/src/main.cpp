#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QFontDatabase>
#include <QProcess>
#include <QTimer>

#include "app/KeyboardHook.h"
#include "app/NativeSelection.h"
#include "app/Settings.h"
#include "app/SingleInstance.h"
#include "app/TelemetryService.h"
#include "app/Translation.h"
#include "app/TrayIcon.h"
#include "app/Updater.h"
#include "app/WindowManager.h"

int main(int argc, char* argv[])
{
#ifndef Q_OS_WIN
    // Qt 6.4 Multimedia is fragile on Linux: the GStreamer backend crashes
    // when system plugins are missing, and the FFmpeg backend falls back to
    // non-VAAPI hardware devices (Vulkan/CUDA/VDPAU) whose frames it cannot
    // convert (SIGFPE inside av_hwframe_transfer_data). Pin the FFmpeg
    // backend and force software decoding so previews behave the same on
    // every setup.
    if (qEnvironmentVariableIsEmpty("QT_MEDIA_BACKEND"))
        qputenv("QT_MEDIA_BACKEND", "ffmpeg");
    qputenv("VK_ICD_FILENAMES", "/dev/null");
    qputenv("VK_DRIVER_FILES", "/dev/null");
    qputenv("CUDA_VISIBLE_DEVICES", "");
    qputenv("VDPAU_DRIVER", "nonexistent");
    qputenv("LIBVA_DRIVER_NAME", "nonexistent");
#endif
#ifdef SQR_HAS_WEBENGINE
    // Qt WebEngine needs shared OpenGL contexts; must be set before QApplication.
    QCoreApplication::setAttribute(Qt::AA_ShareOpenGLContexts);
#endif
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("SpringQuickLook.Qt"));
    QApplication::setApplicationVersion(QStringLiteral("0.1.0"));
    QApplication::setWindowIcon(QIcon(QStringLiteral(":/app.ico")));
    QApplication::setQuitOnLastWindowClosed(false); // tray-resident app

    QFontDatabase::addApplicationFont(QStringLiteral(":/segfluent.ttf"));
    QFontDatabase::addApplicationFont(QStringLiteral(":/segmdl2.ttf"));

    const QStringList args = QApplication::arguments();
    QString filePath;
    for (int i = 1; i < args.size(); ++i) {
#ifdef Q_OS_WIN
        if (!args.at(i).startsWith(QLatin1Char('/')))
#else
        // POSIX absolute paths start with '/', so only skip '-' switches and
        // the autostart marker written by the .desktop entry.
        if (!args.at(i).startsWith(QLatin1Char('-')) && args.at(i) != QLatin1String("/autorun"))
#endif
        {
            filePath = args.at(i);
            break;
        }
    }
    // Relative CLI paths resolve against the caller's intent, not our CWD;
    // ::{CLSID} shell virtual paths must stay untouched.
    if (!filePath.isEmpty() && !filePath.startsWith(QLatin1String("::")))
        filePath = QDir::toNativeSeparators(QFileInfo(filePath).absoluteFilePath());

    if (!SingleInstance::tryAcquire()) {
#ifdef Q_OS_WIN
        SingleInstance::sendToPrimary(QStringLiteral("TOGGLE"), filePath);
#else
        // Launched from the file manager's context menu ("用 SpringQuickLook 查看"):
        // always show the preview instead of toggling an already visible one closed.
        SingleInstance::sendToPrimary(filePath.isEmpty() ? QStringLiteral("TOGGLE")
                                                         : QStringLiteral("PREVIEW"),
                                      filePath);
#endif
        return 0;
    }

    Translation::load();
    NativeSelection::init();
    TelemetryService::instance().start();
    QObject::connect(&app, &QApplication::aboutToQuit, [] { TelemetryService::instance().stop(); });

    WindowManager manager;
    TrayIcon tray;
    QObject::connect(&tray, &TrayIcon::quitRequested, &app, &QApplication::quit);
    QObject::connect(&tray, &TrayIcon::restartRequested, &app, [] {
        QProcess::startDetached(QApplication::applicationFilePath());
        QApplication::quit();
    });

    SingleInstance server;
    QObject::connect(&server, &SingleInstance::messageReceived, &manager,
                     [&manager](const QString& cmd, const QString& path) {
        if (cmd == QLatin1String("TOGGLE"))
            manager.toggle(path);
        else if (cmd == QLatin1String("PREVIEW"))
            manager.preview(path);
        else if (cmd == QLatin1String("CLOSE"))
            manager.close();
    });

    KeyboardHook hook;
    hook.install();
    QObject::connect(&hook, &KeyboardHook::togglePreview, &manager, [&manager] { manager.toggle(); });
    QObject::connect(&hook, &KeyboardHook::closePreview, &manager, [&manager] {
        if (!manager.handleEscape())
            manager.close();
    });
    QObject::connect(&hook, &KeyboardHook::switchPreview, &manager, &WindowManager::switchNext);
    QObject::connect(&hook, &KeyboardHook::reloadPreview, &manager, &WindowManager::reload);
    QObject::connect(&hook, &KeyboardHook::fullscreenPreview, &manager, &WindowManager::toggleFullscreen);
    QObject::connect(&hook, &KeyboardHook::runAndClose, &manager, &WindowManager::runAndClose);
    QObject::connect(&hook, &KeyboardHook::foregroundChanged, &manager,
                     &WindowManager::onForegroundChanged, Qt::QueuedConnection);

    if (!args.contains(QStringLiteral("/autorun")))
        tray.showNotification(QString(), Translation::get(QStringLiteral("APP_START")));

    // Background update check (mirrors the C# 120s-delayed silent check).
    if (!Settings::getBool(QStringLiteral("DisableAutoUpdateCheck"), false))
        QTimer::singleShot(120 * 1000, &tray, [&tray] { Updater::checkForUpdates(&tray, true); });

    if (!filePath.isEmpty())
        manager.preview(filePath);

    return app.exec();
}