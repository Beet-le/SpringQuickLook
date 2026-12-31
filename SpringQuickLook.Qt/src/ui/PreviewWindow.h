#pragma once

#include <QElapsedTimer>
#include <QList>
#include <QPersistentModelIndex>
#include <QPointer>
#include <QVector>
#include <QWidget>

#include "viewers/IViewer.h"

class TitleBar;
class FindBar;
class BusyIndicator;
class QLabel;
class QVBoxLayout;

// Frameless preview window shell: fade-in, drag, resize borders, Esc / focus-loss
// close, fullscreen and topmost toggles. Caption and palette mirror the C#
// ViewerWindow (32px caption, MainWindowBackground chrome, CaptionBackground
// overlay). The window itself is reused; viewer content widgets are destroyed
// on close (memory-first).
class PreviewWindow : public QWidget
{
    Q_OBJECT
public:
    explicit PreviewWindow(QWidget* parent = nullptr);
    ~PreviewWindow() override;

    void prepareShow(const ViewerContext& ctx);
    void applyContext(const ViewerContext& ctx);
    void setContent(QWidget* content); // takes ownership
    void clearContent();
    void setBusy(bool busy, const QString& message = QString());
    void showError(const QString& message);
    void toggleFullscreen();
    void toggleTopmost();
    void setTopmost(bool on);
    void setPinned(bool on);
    bool isPinned() const { return m_pinned; }
    QString filePath() const { return m_path; }
    // Ctrl+F find bar: lets the host suppress global shortcuts (Enter, Space,
    // arrows) while the user is typing in the find field.
    bool isFindBarFocused() const;
    bool dismissFindBar();
    // True once after Esc dismissed the find bar in this widget, so the
    // global Esc hook does not close the preview on the same keystroke.
    bool consumeRecentFindDismiss();

signals:
    void closed();
    void openRequested();
    void openWithRequested();
    void reloadRequested();
    void forgetRequested();

protected:
    void closeEvent(QCloseEvent* e) override;
    void hideEvent(QHideEvent* e) override;
    void changeEvent(QEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;
    void paintEvent(QPaintEvent* e) override;
    bool nativeEvent(const QByteArray& eventType, void* message, qintptr* result) override;
#ifndef Q_OS_WIN
    bool eventFilter(QObject* watched, QEvent* event) override;
#endif

private:
    void applyTheme();
    void showToast(const QString& text);
    void copyAsPath();
    void onPinClicked();
    void toggleMaximized();
    bool maximizedState() const;

    // Ctrl+F find bar: searches the current viewer content (text editors and
    // text browsers, web pages, item views and SearchableWidget pages).
    enum class FindKind { None, Text, Web, Items, Searchable };
    struct FindRange {
        int start = 0;
        int len = 0;
    };
    void openFind();
    void closeFind();
    void onFindQueryChanged(const QString& query);
    void findStep(bool backward);
    void runFind();
    void locateFindTarget();
    void dropFindState();
    void resetFind();
    void applyTextFind();
    void showItemFindMatch();
    void showSearchableMatch();
    void stepWebFind(bool backward);
    void positionFindBar();
#ifndef Q_OS_WIN
    Qt::Edges resizeEdgesAt(const QPoint& globalPos) const;
    void updateResizeCursor(const QPoint& globalPos);
    void clearResizeCursor();
#endif

    TitleBar* m_titleBar = nullptr;
    QWidget* m_contentHost = nullptr;
    QVBoxLayout* m_contentLayout = nullptr;
    BusyIndicator* m_busy = nullptr;
    QLabel* m_statusLabel = nullptr;
    FindBar* m_findBar = nullptr;
    QPointer<QWidget> m_findTargetWidget;
    QList<QPersistentModelIndex> m_findModelIndexes;
    QList<QWidget*> m_findSearchables;
    QVector<int> m_findSearchableCounts;
    QVector<FindRange> m_textMatches;
    QString m_path;
    QString m_findQuery;
    int m_findTotal = 0;
    int m_findCurrent = -1;
    int m_findWebCurrent = 0;
    FindKind m_findKind = FindKind::None;
    bool m_canResize = true;
    bool m_fullDrag = false;
    bool m_fullscreen = false;
    bool m_dragging = false;
    bool m_dark = true;
    bool m_pinned = false;
    bool m_acrylicApplied = false;
    QPoint m_dragOffset;
    QElapsedTimer m_findDismissTimer;
#ifndef Q_OS_WIN
    // X11/Wayland tool windows are not allowed to maximize by most window
    // managers, so the maximized state is emulated with saved geometry.
    bool m_maximized = false;
    QRect m_normalGeometry;
    bool m_edgeCursorActive = false;
#endif
};
