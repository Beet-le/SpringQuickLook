#include "app/TrayIcon.h"

#include "app/AutoStartup.h"
#include "app/Settings.h"
#include "app/Translation.h"
#include "app/Updater.h"

#include <QDesktopServices>
#include <QGuiApplication>
#include <QSettings>
#include <QUrl>

namespace {

bool systemUsesDarkTheme()
{
#ifdef Q_OS_WIN
    QSettings reg(QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize"),
                  QSettings::NativeFormat);
    return reg.value(QStringLiteral("AppsUseLightTheme"), 1).toInt() == 0;
#else
    const QString forced = qEnvironmentVariable("SPRINGQUICKLOOK_THEME");
    if (forced.compare(QLatin1String("light"), Qt::CaseInsensitive) == 0)
        return false;
    if (forced.compare(QLatin1String("dark"), Qt::CaseInsensitive) == 0)
        return true;
    return QGuiApplication::palette().color(QPalette::Window).lightness() < 128;
#endif
}

} // namespace

TrayIcon::TrayIcon(QObject* parent)
    : QObject(parent)
{
    m_menu.addAction(Translation::get(QStringLiteral("Icon_OpenDataFolder")), this, [] {
        QDesktopServices::openUrl(QUrl::fromLocalFile(Settings::localDataPath()));
    });

    m_autorun = m_menu.addAction(Translation::get(QStringLiteral("Icon_RunAtStartup")));
    m_autorun->setCheckable(true);
    connect(m_autorun, &QAction::triggered, this, [] {
        if (AutoStartup::isAutorun())
            AutoStartup::remove();
        else
            AutoStartup::create();
    });

    m_closeOnLostFocus = m_menu.addAction(Translation::get(QStringLiteral("Icon_CloseOnLostFocus")));
    m_closeOnLostFocus->setCheckable(true);
    connect(m_closeOnLostFocus, &QAction::triggered, this, [] {
        Settings::set(QStringLiteral("CloseOnLostFocus"),
                      !Settings::getBool(QStringLiteral("CloseOnLostFocus"), false));
    });

    m_menu.addSeparator();
    m_menu.addAction(Translation::get(QStringLiteral("Icon_CheckUpdate")), this, [this] {
        Updater::checkForUpdates(this, false);
    });
    m_menu.addAction(Translation::get(QStringLiteral("Icon_Restart")), this, [this] { emit restartRequested(); });
    m_menu.addAction(Translation::get(QStringLiteral("Icon_Quit")), this, [this] { emit quitRequested(); });

    connect(&m_menu, &QMenu::aboutToShow, this, [this] {
        m_autorun->setChecked(AutoStartup::isAutorun());
        m_closeOnLostFocus->setChecked(Settings::getBool(QStringLiteral("CloseOnLostFocus"), false));
    });

    m_icon.setContextMenu(&m_menu);
    m_icon.setToolTip(Translation::get(QStringLiteral("Icon_ToolTip")));
    refreshIcon();
    m_icon.setVisible(Settings::getBool(QStringLiteral("ShowTrayIcon"), true));
}

void TrayIcon::showNotification(const QString& title, const QString& body, bool isError)
{
    m_icon.showMessage(title, body,
                       isError ? QSystemTrayIcon::Critical : QSystemTrayIcon::Information, 5000);
}

void TrayIcon::refreshIcon()
{
    m_icon.setIcon(QIcon(systemUsesDarkTheme()
        ? QStringLiteral(":/app_white.ico")
        : QStringLiteral(":/app_black.ico")));
}