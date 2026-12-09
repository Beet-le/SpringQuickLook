#pragma once

#include <QObject>
#include <QSystemTrayIcon>
#include <QMenu>

// Tray icon + context menu aligned with the C# TrayIconManager:
// OpenDataFolder / RunAtStartup / CloseOnLostFocus / Restart / Quit.
class TrayIcon : public QObject
{
    Q_OBJECT
public:
    explicit TrayIcon(QObject* parent = nullptr);

    void showNotification(const QString& title, const QString& body, bool isError = false);

signals:
    void quitRequested();
    void restartRequested();

private:
    void refreshIcon();

    QSystemTrayIcon m_icon;
    QMenu m_menu;
    QAction* m_autorun = nullptr;
    QAction* m_closeOnLostFocus = nullptr;
};