#pragma once

#include <QAbstractButton>
#include <QColor>
#include <QPoint>
#include <QWidget>

class QAction;
class QLabel;
class QMenu;

// Flat caption button matching the C# CaptionButtonStyle: 45x32, 13px
// Segoe Fluent glyph, hover / pressed fill and optional checked badge look.
class TitleBarButton : public QAbstractButton
{
    Q_OBJECT
public:
    enum class Badge { None, Top, Pin };

    explicit TitleBarButton(const QString& glyph, Badge badge = Badge::None,
                            QWidget* parent = nullptr);

    void setGlyph(const QString& glyph);
    void setCloseButton(bool close) { m_close = close; update(); }
    void setCheckedState(bool on) { m_checked = on; update(); }
    void setDarkTheme(bool dark);

protected:
    void paintEvent(QPaintEvent* e) override;
    void enterEvent(QEnterEvent* e) override;
    void leaveEvent(QEvent* e) override;

private:
    QString m_glyph;
    Badge m_badge = Badge::None;
    bool m_close = false;
    bool m_checked = false;
    bool m_hover = false;
    QColor m_fg, m_hoverBg, m_pressBg;
    QColor m_closeHoverFg, m_closeHoverBg, m_closePressBg;
};

// Custom title bar equivalent of the C# ViewerWindow caption: 32px high,
// Stay-on-Top / Pin / title on the left, More / Reload / Open / Open With /
// Share / Maximize / Close on the right; drag-to-move the window.
class TitleBar : public QWidget
{
    Q_OBJECT
public:
    static constexpr int kCaptionHeight = 32;
    static constexpr int kButtonWidth = 45;

    explicit TitleBar(QWidget* parent = nullptr);

    void setTitle(const QString& title);
    void setTopmostChecked(bool on);
    void setPinnedChecked(bool on);
    void setMaximized(bool on);
    void setCanResize(bool canResize);
    void setShowReload(bool show);
    void setShareSupported(bool supported);
    void setOpenToolTip(const QString& text);
    void setDarkTheme(bool dark);

signals:
    void closeClicked();
    void openClicked();
    void openWithClicked();
    void shareClicked();
    void topClicked();
    void pinClicked();
    void reloadClicked();
    void windowStatusClicked();
    void copyAsPathRequested();
    void dragMove(const QPoint& delta);
    void titleDoubleClicked();

protected:
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void mouseDoubleClickEvent(QMouseEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;

private:
    TitleBarButton* addButton(const QString& glyph, const QString& tip,
                              TitleBarButton::Badge badge = TitleBarButton::Badge::None);
    void elideTitle();
    void showMoreMenu();

    QLabel* m_title = nullptr;
    TitleBarButton* m_top = nullptr;
    TitleBarButton* m_pin = nullptr;
    TitleBarButton* m_more = nullptr;
    TitleBarButton* m_reload = nullptr;
    TitleBarButton* m_open = nullptr;
    TitleBarButton* m_openWith = nullptr;
    TitleBarButton* m_share = nullptr;
    TitleBarButton* m_windowStatus = nullptr;
    TitleBarButton* m_close = nullptr;
    QMenu* m_moreMenu = nullptr;
    QAction* m_reloadAction = nullptr;
    QAction* m_copyAction = nullptr;
    QString m_fullTitle;
    bool m_dragging = false;
    bool m_dark = false;
    QPoint m_lastGlobal;
};
