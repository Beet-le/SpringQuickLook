#pragma once

#include <QWidget>

#include "viewers/IViewer.h"

class TitleBar;
class BusyIndicator;
class QLabel;
class QVBoxLayout;

// Frameless preview window shell: fade-in, drag, resize borders, Esc /
// focus-loss close, fullscreen and topmost toggles. The window itself is
// reused; viewer content widgets are destroyed on close (memory-first).
class PreviewWindow : public QWidget
{
    Q_OBJECT
public:
    explicit PreviewWindow(QWidget* parent = nullptr);

    void prepareShow(const ViewerContext& ctx);
    void applyContext(const ViewerContext& ctx);
    void setContent(QWidget* content); // takes ownership
    void clearContent();
    void setBusy(bool busy, const QString& message = QString());
    void showError(const QString& message);
    void toggleFullscreen();
    void toggleTopmost();

signals:
    void closed();
    void openRequested();

protected:
    void closeEvent(QCloseEvent* e) override;
    void changeEvent(QEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;
    void paintEvent(QPaintEvent* e) override;
    bool nativeEvent(const QByteArray& eventType, void* message, qintptr* result) override;

private:
    void applyTheme();

    TitleBar* m_titleBar = nullptr;
    QWidget* m_contentHost = nullptr;
    QVBoxLayout* m_contentLayout = nullptr;
    BusyIndicator* m_busy = nullptr;
    QLabel* m_statusLabel = nullptr;
    bool m_canResize = true;
    bool m_fullDrag = false;
    bool m_fullscreen = false;
    bool m_dragging = false;
    bool m_dark = true;
    bool m_acrylicApplied = false;
    QPoint m_dragOffset;
};