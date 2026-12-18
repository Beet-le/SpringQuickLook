#include "app/SingleInstance.h"

#include <QLocalSocket>
#include <QDataStream>

#ifdef Q_OS_WIN
#include <windows.h>
#else
#include <QDir>
#include <QLockFile>
#include <QStandardPaths>
#endif

namespace {
#ifdef Q_OS_WIN
constexpr wchar_t kMutexName[] = L"SpringQuickLook.Qt.App.Mutex";
HANDLE g_mutex = nullptr;
#else
QLockFile* g_lock = nullptr;
#endif
const QString kPipeName = QStringLiteral("SpringQuickLook.Qt.Pipe");
} // namespace

bool SingleInstance::tryAcquire()
{
#ifdef Q_OS_WIN
    g_mutex = CreateMutexW(nullptr, FALSE, kMutexName);
    return g_mutex && GetLastError() != ERROR_ALREADY_EXISTS;
#else
    QString dir = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    if (dir.isEmpty())
        dir = QDir::tempPath();
    QDir().mkpath(dir);
    // QLockFile releases on process death and reaps stale locks automatically.
    g_lock = new QLockFile(dir + QStringLiteral("/SpringQuickLook.Qt.lock"));
    return g_lock->tryLock(0);
#endif
}

void SingleInstance::sendToPrimary(const QString& command, const QString& path)
{
    QLocalSocket socket;
    socket.connectToServer(kPipeName);
    if (!socket.waitForConnected(1000))
        return;
    socket.write((command + QLatin1Char('\n') + path + QLatin1Char('\n')).toUtf8());
    socket.waitForBytesWritten(1000);
    socket.disconnectFromServer();
}

SingleInstance::SingleInstance(QObject* parent)
    : QObject(parent)
{
    QLocalServer::removeServer(kPipeName); // clean up stale socket after a crash
    m_server.listen(kPipeName);

    connect(&m_server, &QLocalServer::newConnection, this, [this] {
        QLocalSocket* socket = m_server.nextPendingConnection();
        if (!socket)
            return;
        connect(socket, &QLocalSocket::readyRead, this, [this, socket] {
            const QStringList lines = QString::fromUtf8(socket->readAll()).split(QLatin1Char('\n'));
            if (lines.size() >= 2)
                emit messageReceived(lines[0].trimmed(), lines[1].trimmed());
            socket->deleteLater();
        });
        // Some clients write and disconnect immediately; read whatever is already buffered.
        if (socket->bytesAvailable() > 0) {
            const QStringList lines = QString::fromUtf8(socket->readAll()).split(QLatin1Char('\n'));
            if (lines.size() >= 2)
                emit messageReceived(lines[0].trimmed(), lines[1].trimmed());
            socket->deleteLater();
        }
    });
}
