#pragma once

#include <QObject>
#include <QLocalServer>
#include <QString>

// Mutex-based single instance with a QLocalServer pipe for second-instance
// argument forwarding. Names are Qt-specific so the C# edition can run side by side.
class SingleInstance : public QObject
{
    Q_OBJECT
public:
    // Returns true for the first instance; false if another instance owns the mutex.
    static bool tryAcquire();
    static void sendToPrimary(const QString& command, const QString& path);

    explicit SingleInstance(QObject* parent = nullptr);

signals:
    void messageReceived(const QString& command, const QString& path);

private:
    QLocalServer m_server;
};