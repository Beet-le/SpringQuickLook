#pragma once

#include <QObject>
#include <QThread>

#include <atomic>
#include <memory>

#include "viewers/IViewer.h"

class PreviewWindow;
class SelectionWorker;

// Runs IViewer::load() off the GUI thread; widget creation stays on the GUI thread.
class LoadWorker : public QObject
{
    Q_OBJECT
public slots:
    void load(IViewer* viewer, const QString& path);
signals:
    void loaded(bool ok, const QString& error = QString());
};

// Preview lifecycle equivalent of the C# ViewWindowManager:
// toggle / close / switch / reload / fullscreen / run-and-close,
// with on-demand viewer creation and destruction (memory-first).
class WindowManager : public QObject
{
    Q_OBJECT
public:
    explicit WindowManager(QObject* parent = nullptr);
    ~WindowManager() override;

public slots:
    void toggle(const QString& path = QString());
    void preview(const QString& path);
    void close();
    void switchNext();
    void reload();
    void toggleFullscreen();
    void runAndClose();
    void onForegroundChanged();
    // Global Esc hook: closes the Ctrl+F find bar first when it is focused,
    // returns false when the preview window itself should close.
    bool handleEscape();

private:
    void doToggle(const QString& path);
    void beginPreview(const QString& path, bool force = false);
    void onSelectionReady(const QString& path);
    void onLoaded(bool ok, const QString& error);
    void onWindowClosed();
    void forgetCurrentWindow();
    void openWithCurrent();
    void openWithPath(const QString& path);
    void unloadViewer();
    void showFallback();
    void requestSelection(bool forSwitch);
    void scheduleWorkingSetTrim();

    PreviewWindow* m_window = nullptr;
    IViewer* m_viewer = nullptr;
    QString m_currentPath;
    QString m_pendingPreviewPath;
    ViewerContext m_ctx;
    // Set when the in-flight load is superseded so viewers can abort it.
    std::shared_ptr<std::atomic_bool> m_cancelFlag;
    bool m_loading = false;
    bool m_pendingPreviewForce = false;
    bool m_pendingForget = false;
    bool m_pendingToggle = false;
    bool m_pendingSwitch = false;

    QThread m_selectionThread;
    SelectionWorker* m_selectionWorker = nullptr;
    QThread m_loadThread;
    LoadWorker* m_loadWorker = nullptr;
};