#include "app/AutoStartup.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>

#ifdef Q_OS_WIN
#include <windows.h>
#include <shobjidl.h>
#include <shlobj.h>
#include <objbase.h>
#else
#include <QFile>
#include <QStandardPaths>
#include <QTextStream>
#endif

namespace {

#ifdef Q_OS_WIN

QString shortcutPath()
{
    QString startup;
    PWSTR raw = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Startup, 0, nullptr, &raw))) {
        startup = QString::fromWCharArray(raw);
        CoTaskMemFree(raw);
    } else {
        startup = qEnvironmentVariable("APPDATA")
            + QStringLiteral("/Microsoft/Windows/Start Menu/Programs/Startup");
    }
    return startup + QStringLiteral("/SpringQuickLook.Qt.lnk");
}

#else

// XDG autostart entry (~/.config/autostart/*.desktop).
QString shortcutPath()
{
    return QStandardPaths::writableLocation(QStandardPaths::ConfigLocation)
        + QStringLiteral("/autostart/SpringQuickLook.Qt.desktop");
}

#endif

} // namespace

namespace AutoStartup {

bool isAutorun()
{
    return QFileInfo::exists(shortcutPath());
}

bool create()
{
    remove();

#ifdef Q_OS_WIN
    IShellLinkW* link = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_IShellLinkW, reinterpret_cast<void**>(&link));
    if (FAILED(hr) || !link)
        return false;

    const QString exe = QCoreApplication::applicationFilePath();
    link->SetPath(exe.toStdWString().c_str());
    link->SetArguments(L"/autorun");
    link->SetIconLocation(exe.toStdWString().c_str(), 0);
    link->SetWorkingDirectory(QCoreApplication::applicationDirPath().toStdWString().c_str());

    bool ok = false;
    IPersistFile* persist = nullptr;
    if (SUCCEEDED(link->QueryInterface(IID_IPersistFile, reinterpret_cast<void**>(&persist)))) {
        ok = SUCCEEDED(persist->Save(shortcutPath().toStdWString().c_str(), TRUE));
        persist->Release();
    }
    link->Release();
    return ok;
#else
    const QString path = shortcutPath();
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    const QString exe = QCoreApplication::applicationFilePath().replace(QLatin1Char('"'),
                                                                         QStringLiteral("\\\""));
    QTextStream out(&f);
    out << "[Desktop Entry]\n"
        << "Type=Application\n"
        << "Name=SpringQuickLook\n"
        << "Comment=Quick file preview\n"
        << "Exec=\"" << exe << "\" /autorun\n"
        << "X-GNOME-Autostart-enabled=true\n";
    return true;
#endif
}

bool remove()
{
    const QString path = shortcutPath();
    if (!QFileInfo::exists(path))
        return true;
    return QFile::remove(path);
}

} // namespace AutoStartup
