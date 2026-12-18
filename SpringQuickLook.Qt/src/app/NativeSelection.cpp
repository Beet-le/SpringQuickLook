#include <QtGlobal>

#ifdef Q_OS_WIN

#include "app/NativeSelection.h"

#include "app/Settings.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>

#include <windows.h>
#include <shobjidl.h>
#include <objbase.h>

#include <thread>

namespace {

// Selection diagnostics share the window lifecycle log for easy correlation.
void slog(const QString& msg)
{
    QFile f(Settings::localDataPath() + QStringLiteral("window.log"));
    if (!f.open(QIODevice::WriteOnly | QIODevice::Append))
        return;
    f.write((QDateTime::currentDateTime().toString(Qt::ISODateWithMs) + QLatin1Char(' ')
             + msg + QLatin1Char('\n')).toUtf8());
}

using InitFn = void (*)();
using GetTypeFn = int (*)();
using GetSelectionFn = void (*)(wchar_t*);

HMODULE g_lib = nullptr;
InitFn g_init = nullptr;
GetTypeFn g_getType = nullptr;
GetSelectionFn g_getSelection = nullptr;

QString resolveShortcut(const QString& path)
{
    if (QFileInfo(path).suffix().compare(QLatin1String("lnk"), Qt::CaseInsensitive) != 0)
        return path;

    IShellLinkW* link = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_IShellLinkW, reinterpret_cast<void**>(&link));
    if (FAILED(hr) || !link)
        return path;

    QString result = path;
    IPersistFile* persist = nullptr;
    if (SUCCEEDED(link->QueryInterface(IID_IPersistFile, reinterpret_cast<void**>(&persist)))) {
        if (SUCCEEDED(persist->Load(path.toStdWString().c_str(), STGM_READ))) {
            wchar_t target[MAX_PATH] = {};
            WIN32_FIND_DATAW data = {};
            if (SUCCEEDED(link->GetPath(target, MAX_PATH, &data, 0)) && target[0])
                result = QString::fromWCharArray(target);
        }
        persist->Release();
    }
    link->Release();
    return result;
}

} // namespace

namespace NativeSelection {

bool init()
{
    if (g_lib)
        return true;

    const QString dllPath = QCoreApplication::applicationDirPath()
        + QStringLiteral("/SpringQuickLook.Native64.dll");
    g_lib = LoadLibraryW(dllPath.toStdWString().c_str());
    if (!g_lib)
        return false;

    g_init = reinterpret_cast<InitFn>(GetProcAddress(g_lib, "Init"));
    g_getType = reinterpret_cast<GetTypeFn>(GetProcAddress(g_lib, "GetFocusedWindowType"));
    g_getSelection = reinterpret_cast<GetSelectionFn>(GetProcAddress(g_lib, "GetCurrentSelection"));
    if (!g_init || !g_getType || !g_getSelection) {
        FreeLibrary(g_lib);
        g_lib = nullptr;
        return false;
    }

    g_init();
    return true;
}

FocusedWindowType focusedWindowType()
{
    if (!g_getType)
        return FocusedWindowType::Invalid;
    return static_cast<FocusedWindowType>(g_getType());
}

QString currentSelection()
{
    if (!g_getSelection)
        return {};

    wchar_t buffer[32768] = {};
    g_getSelection(buffer);

    QString path = QString::fromWCharArray(buffer);
    if (path.size() > 2 && path.startsWith(QLatin1Char('"')) && path.endsWith(QLatin1Char('"')))
        path = path.mid(1, path.size() - 2);

    return resolveShortcut(path);
}

QStringList currentSelectionList()
{
    const QString path = currentSelection();
    return path.isEmpty() ? QStringList() : QStringList{path};
}

} // namespace NativeSelection

void SelectionWorker::fetch()
{
    // Mirror the C# wrapper: a fresh STA thread per call. A persistent thread
    // accumulates COM references (the native side CoInitialize's without
    // CoUninitialize) and AttachThreadInput side effects, which broke
    // Explorer selection while the Desktop kept working.
    QString path;
    std::thread([&path] {
        const HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        path = NativeSelection::currentSelection();
        if (SUCCEEDED(hr))
            CoUninitialize();
    }).join();

    wchar_t cls[128] = {};
    const HWND fg = GetForegroundWindow();
    GetClassNameW(fg, cls, 128);
    slog(QStringLiteral("selection type=%1 fg=%2 class=%3 path=%4")
             .arg(int(NativeSelection::focusedWindowType()))
             .arg(quintptr(fg), 0, 16)
             .arg(QString::fromWCharArray(cls), path));
    emit ready(path);
}

#else // !Q_OS_WIN

#include "app/NativeSelection.h"

#include <QClipboard>
#include <QFileInfo>
#include <QGuiApplication>
#include <QMimeData>
#include <QUrl>

namespace {

// GNOME-family file managers (Nautilus, Nemo, Caja) put copied files on the
// clipboard as "copy\nfile:///path1\nfile:///path2" under this mimetype
// (older Nautilus used x-special/nautilus-clipboard).
QStringList fromGnomeCopiedFiles(const QByteArray& raw)
{
    QStringList result;
    const QStringList lines = QString::fromUtf8(raw).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    for (const QString& line : lines) {
        const QString t = line.trimmed();
        if (t.startsWith(QLatin1String("file://"))) {
            const QString local = QUrl(t).toLocalFile();
            if (!local.isEmpty() && QFileInfo(local).exists())
                result.append(local);
        }
    }
    return result;
}

QStringList clipboardPaths(const QMimeData* mime)
{
    // GNOME-family file managers.
    for (const QString& format : {QStringLiteral("x-special/gnome-copied-files"),
                                  QStringLiteral("x-special/nautilus-clipboard")}) {
        if (mime->hasFormat(format)) {
            const QStringList paths = fromGnomeCopiedFiles(mime->data(format));
            if (!paths.isEmpty())
                return paths;
        }
    }

    // KDE/Klipper and most others expose copied files as text/uri-list.
    QStringList urls;
    for (const QUrl& url : mime->urls()) {
        if (url.isLocalFile() && QFileInfo::exists(url.toLocalFile()))
            urls.append(url.toLocalFile());
    }
    if (!urls.isEmpty())
        return urls;

    // Plain-text absolute path (copied from a terminal or via "Copy as path").
    QString text = mime->text().trimmed();
    if (text.size() > 2 && text.startsWith(QLatin1Char('"')) && text.endsWith(QLatin1Char('"')))
        text = text.mid(1, text.size() - 2);
    if (!text.isEmpty() && !text.contains(QLatin1Char('\n')) && QFileInfo::exists(text))
        return {text};

    return {};
}

} // namespace

// Other platforms have no Explorer-style shell API to read the selection.
// Instead, preview targets a file copied in a file manager (or a path copied
// from a terminal): Ctrl+C, then Space toggles the preview; arrow keys cycle
// through multiple copied files. currentSelection() must be called on the GUI
// thread (QClipboard is not thread-safe).
namespace NativeSelection {

bool init()
{
    return true;
}

FocusedWindowType focusedWindowType()
{
    return FocusedWindowType::Invalid;
}

QStringList currentSelectionList()
{
    const QClipboard* cb = QGuiApplication::clipboard();
    if (!cb)
        return {};
    const QMimeData* mime = cb->mimeData();
    if (!mime)
        return {};
    return clipboardPaths(mime);
}

QString currentSelection()
{
    return currentSelectionList().value(0);
}

} // namespace NativeSelection

void SelectionWorker::fetch()
{
    // Not used on this platform: WindowManager::requestSelection reads the
    // clipboard directly on the GUI thread.
    emit ready(QString());
}

#endif // Q_OS_WIN
