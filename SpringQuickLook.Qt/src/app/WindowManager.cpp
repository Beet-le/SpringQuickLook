#include "app/WindowManager.h"

#include "app/NativeSelection.h"
#include "app/Settings.h"
#include "app/TelemetryService.h"
#include "ui/PreviewWindow.h"
#include "viewers/InfoPanelViewer.h"
#include "viewers/ViewerRegistry.h"

#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTimer>
#include <QUrl>

#include <windows.h>
#include <objbase.h>
#include <psapi.h>

#include <exception>

namespace {

// Lightweight append-only trace used to diagnose window lifecycle issues.
void logLine(const QString& msg)
{
    QFile f(Settings::localDataPath() + QStringLiteral("window.log"));
    if (!f.open(QIODevice::WriteOnly | QIODevice::Append))
        return;
    f.write((QDateTime::currentDateTime().toString(Qt::ISODateWithMs) + QLatin1Char(' ')
             + msg + QLatin1Char('\n')).toUtf8());
}

QString memoryString()
{
    PROCESS_MEMORY_COUNTERS pmc{};
    if (!GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc)))
        return QStringLiteral("ws=? private=?");
    return QStringLiteral("ws=%1MB private=%2MB")
        .arg(pmc.WorkingSetSize / (1024 * 1024))
        .arg(pmc.PagefileUsage / (1024 * 1024));
}

// Windows paths are case-insensitive; Explorer and CLI may disagree on casing.
bool samePath(const QString& a, const QString& b)
{
    if (a.isEmpty() || b.isEmpty())
        return false;
    const QString ca = QDir::cleanPath(QDir::fromNativeSeparators(a));
    const QString cb = QDir::cleanPath(QDir::fromNativeSeparators(b));
    return ca.compare(cb, Qt::CaseInsensitive) == 0;
}

} // namespace

void LoadWorker::load(IViewer* viewer, const QString& path)
{
    // Some viewers use shell COM (thumbnails, icons); this thread needs an STA.
    const HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    bool ok = true;
    QString error;
    try {
        viewer->load(path);
    } catch (const std::exception& e) {
        ok = false;
        error = QString::fromUtf8(e.what());
    } catch (...) {
        ok = false;
        error = QStringLiteral("未知加载错误");
    }
    if (SUCCEEDED(hr))
        CoUninitialize();
    emit loaded(ok, error);
}

WindowManager::WindowManager(QObject* parent)
    : QObject(parent)
{
    m_selectionWorker = new SelectionWorker;
    m_selectionWorker->moveToThread(&m_selectionThread);
    connect(&m_selectionThread, &QThread::finished, m_selectionWorker, &QObject::deleteLater);
    connect(m_selectionWorker, &SelectionWorker::ready, this, &WindowManager::onSelectionReady);
    m_selectionThread.start();

    m_loadWorker = new LoadWorker;
    m_loadWorker->moveToThread(&m_loadThread);
    connect(&m_loadThread, &QThread::finished, m_loadWorker, &QObject::deleteLater);
    connect(m_loadWorker, &LoadWorker::loaded, this, &WindowManager::onLoaded);
    m_loadThread.start();
}

WindowManager::~WindowManager()
{
    m_loadThread.quit();
    m_loadThread.wait();
    m_selectionThread.quit();
    m_selectionThread.wait(3000);
    unloadViewer();
    delete m_window;
}

void WindowManager::toggle(const QString& path)
{
    if (!path.isEmpty()) {
        doToggle(path);
        return;
    }
    requestSelection(false);
}

void WindowManager::preview(const QString& path)
{
    beginPreview(path);
}

void WindowManager::close()
{
    if (m_window)
        m_window->hide();
    m_currentPath.clear();
    m_pendingPreviewPath.clear();
    // While a load is in flight the viewer must stay alive until onLoaded().
    if (!m_loading)
        unloadViewer();
    scheduleWorkingSetTrim();
}

void WindowManager::switchNext()
{
    if (!m_window || !m_window->isVisible())
        return;
    requestSelection(true);
}

void WindowManager::reload()
{
    if (m_window && m_window->isVisible() && !m_currentPath.isEmpty())
        beginPreview(m_currentPath, true);
}

void WindowManager::toggleFullscreen()
{
    if (m_window && m_window->isVisible())
        m_window->toggleFullscreen();
}

void WindowManager::runAndClose()
{
    if (!m_window || !m_window->isVisible())
        return;

    // Focus in Explorer/Desktop: just close, let the system handle Enter.
    if (NativeSelection::focusedWindowType() != NativeSelection::FocusedWindowType::Invalid) {
        close();
        return;
    }

    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    if (pid != GetCurrentProcessId())
        return;

    if (!m_currentPath.isEmpty())
        QDesktopServices::openUrl(QUrl::fromLocalFile(m_currentPath));
    close();
}

void WindowManager::onForegroundChanged()
{
    // CloseOnLostFocus: Win32 foreground tracking instead of QWidget activation —
    // tool windows do not always surface QEvent::WindowDeactivate on Windows.
    if (!m_window || !m_window->isVisible() || m_loading)
        return;
    if (!Settings::getBool(QStringLiteral("CloseOnLostFocus"), false))
        return;
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    if (pid != GetCurrentProcessId()) {
        logLine(QStringLiteral("foreground left -> close"));
        close();
    }
}

void WindowManager::doToggle(const QString& path)
{
    const bool vis = m_window && m_window->isVisible();
    logLine(QStringLiteral("toggle path=%1 visible=%2 current=%3 loading=%4")
                .arg(path, vis ? QStringLiteral("1") : QStringLiteral("0"), m_currentPath,
                     m_loading ? QStringLiteral("1") : QStringLiteral("0")));
    if (m_window && m_window->isVisible() && (path.isEmpty() || samePath(path, m_currentPath)))
        close();
    else if (!path.isEmpty())
        beginPreview(path);
}

void WindowManager::requestSelection(bool forSwitch)
{
    if (m_pendingToggle || m_pendingSwitch)
        return;
    m_pendingToggle = !forSwitch;
    m_pendingSwitch = forSwitch;
    QMetaObject::invokeMethod(m_selectionWorker, &SelectionWorker::fetch, Qt::QueuedConnection);
}

void WindowManager::onSelectionReady(const QString& path)
{
    if (m_pendingToggle) {
        m_pendingToggle = false;
        doToggle(path);
    } else if (m_pendingSwitch) {
        m_pendingSwitch = false;
        if (m_window && m_window->isVisible() && !path.isEmpty() && !samePath(path, m_currentPath))
            beginPreview(path);
    }
}

void WindowManager::beginPreview(const QString& path, bool force)
{
    if (path.isEmpty())
        return;
    if (m_loading) {
        m_pendingPreviewPath = path;
        m_pendingPreviewForce = force;
        logLine(QStringLiteral("beginPreview queued path=%1 force=%2")
                    .arg(path, force ? QStringLiteral("1") : QStringLiteral("0")));
        return;
    }

    const QFileInfo info(path);
    // Shell virtual items (This PC, Recycle Bin) arrive as ::{CLSID} parsing
    // names; the C# edition accepts them, so keep them for the info panel.
    if (!path.startsWith(QLatin1String("::")) && !info.exists())
        return;
    if (!force && m_window && m_window->isVisible() && samePath(path, m_currentPath))
        return;

    logLine(QStringLiteral("beginPreview %1").arg(path));

    unloadViewer();
    m_currentPath = path;
    TelemetryService::instance().recordPreview(path);
    m_viewer = ViewerRegistry::findMatch(path);
    m_ctx = ViewerContext{};
    m_ctx.onStatus = [this](const QString& message) {
        QMetaObject::invokeMethod(m_window, [this, message] {
            if (m_window)
                m_window->setBusy(true, message);
        }, Qt::QueuedConnection);
    };
    m_viewer->prepare(path, m_ctx);
    if (m_ctx.title.isEmpty())
        m_ctx.title = info.fileName();

    if (!m_window) {
        m_window = new PreviewWindow;
        connect(m_window, &PreviewWindow::closed, this, &WindowManager::onWindowClosed);
        connect(m_window, &PreviewWindow::openRequested, this, [this] {
            if (!m_currentPath.isEmpty())
                QDesktopServices::openUrl(QUrl::fromLocalFile(m_currentPath));
            close();
        });
    }
    m_window->prepareShow(m_ctx);

    m_loading = true;
    IViewer* viewer = m_viewer;
    const QString p = path;
    QMetaObject::invokeMethod(m_loadWorker, [this, viewer, p] { m_loadWorker->load(viewer, p); },
                              Qt::QueuedConnection);
}

void WindowManager::onLoaded(bool ok, const QString& error)
{
    m_loading = false;
    logLine(QStringLiteral("onLoaded ok=%1 visible=%2 current=%3 error=%4")
                .arg(ok ? QStringLiteral("1") : QStringLiteral("0"),
                     (m_window && m_window->isVisible()) ? QStringLiteral("1")
                                                         : QStringLiteral("0"),
                     m_currentPath, error));
    IViewer* viewer = m_viewer;
    if (!viewer)
        return;

    const QString pendingPath = m_pendingPreviewPath;
    const bool pendingForce = m_pendingPreviewForce;
    m_pendingPreviewPath.clear();
    m_pendingPreviewForce = false;

    // Stale load: the window was closed while loading.
    const bool stale = !m_window || !m_window->isVisible() || m_currentPath.isEmpty();
    if (stale) {
        viewer->cleanup();
        delete viewer;
        m_viewer = nullptr;
        if (!pendingPath.isEmpty())
            beginPreview(pendingPath, pendingForce);
        return;
    }

    // A newer selection arrived during conversion; replace the finished viewer
    // without briefly showing stale content.
    if (!pendingPath.isEmpty()
        && (pendingForce || !samePath(pendingPath, m_currentPath))) {
        beginPreview(pendingPath, pendingForce);
        return;
    }

    QWidget* content = nullptr;
    QString createError;
    if (ok) {
        try {
            content = viewer->createWidget(m_currentPath, m_ctx);
        } catch (const std::exception& e) {
            createError = QString::fromUtf8(e.what());
        } catch (...) {
            createError = QStringLiteral("预览界面创建失败");
        }
    }
    if (!content) {
        const QString message = !error.isEmpty() ? error : createError;
        if (!message.isEmpty()) {
            viewer->cleanup();
            delete viewer;
            m_viewer = nullptr;
            m_window->showError(message);
        } else {
            showFallback();
        }
        return;
    }
    m_window->setContent(content);
}

void WindowManager::onWindowClosed()
{
    m_currentPath.clear();
    m_pendingPreviewPath.clear();
    if (!m_loading)
        unloadViewer();
    scheduleWorkingSetTrim();
}

void WindowManager::scheduleWorkingSetTrim()
{
    // Memory-first: after a preview closes, return heap pages to standby so an
    // idle tray app measures close to its startup baseline.
    QTimer::singleShot(250, this, [this] {
        if (m_loading || (m_window && m_window->isVisible()))
            return;
        SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);
        logLine(QStringLiteral("trim %1").arg(memoryString()));
    });
}

void WindowManager::unloadViewer()
{
    if (m_viewer) {
        m_viewer->cleanup();
        delete m_viewer;
        m_viewer = nullptr;
    }
    if (m_window)
        m_window->clearContent();
}

void WindowManager::showFallback()
{
    unloadViewer();

    auto* fallback = new InfoPanelViewer;
    m_viewer = fallback;
    m_ctx = ViewerContext{};
    fallback->prepare(m_currentPath, m_ctx);
    if (m_ctx.title.isEmpty())
        m_ctx.title = QFileInfo(m_currentPath).fileName();
    try {
        fallback->load(m_currentPath); // trivial shell call, safe on the GUI thread
    } catch (...) {
    }
    QWidget* content = fallback->createWidget(m_currentPath, m_ctx);
    m_window->applyContext(m_ctx);
    m_window->setContent(content);
}