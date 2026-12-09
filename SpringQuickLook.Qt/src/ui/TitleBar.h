#pragma once

#include <QWidget>
#include <QPoint>

class QLabel;
class QToolButton;

// Custom title bar: icon, elided title, open / topmost / close buttons, drag-to-move.
class TitleBar : public QWidget
{
    Q_OBJECT
public:
    explicit TitleBar(QWidget* parent = nullptr);

    void setTitle(const QString& title);
    void setTopmostChecked(bool on);

signals:
    void closeClicked();
    void openClicked();
    void topClicked();
    void dragMove(const QPoint& delta);

protected:
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;

private:
    void elideTitle();

    QLabel* m_icon = nullptr;
    QLabel* m_title = nullptr;
    QToolButton* m_open = nullptr;
    QToolButton* m_top = nullptr;
    QToolButton* m_close = nullptr;
    QString m_fullTitle;
    bool m_dragging = false;
    QPoint m_lastGlobal;
};