#pragma once

#include <QWidget>

class QLabel;
class QLineEdit;
class QToolButton;

// Floating find bar (Ctrl+F) shown over the preview content: search field,
// match counter, previous / next navigation and a close button. Follows the
// preview light / dark theme like the title bar does.
class FindBar : public QWidget
{
    Q_OBJECT
public:
    explicit FindBar(QWidget* parent = nullptr);

    void setDarkTheme(bool dark);
    // Shows the bar, fills in initial (when non-empty) and focuses the field
    // with its text selected.
    void activate(const QString& initial = QString());
    // 1-based current match of total; total == 0 shows "no results".
    void setResult(int current, int total);
    void clearResult();
    void clearText();
    QString text() const;

signals:
    void queryChanged(const QString& text);
    void nextRequested(bool backward);
    void closed();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    QLineEdit* m_edit = nullptr;
    QLabel* m_status = nullptr;
    QToolButton* m_prev = nullptr;
    QToolButton* m_next = nullptr;
    QToolButton* m_close = nullptr;
};
