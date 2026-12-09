#pragma once

#include <QWidget>
#include <QTimer>

// Lightweight rotating-arc spinner; animates only while visible.
class BusyIndicator : public QWidget
{
public:
    explicit BusyIndicator(QWidget* parent = nullptr);

protected:
    void paintEvent(QPaintEvent* e) override;
    void showEvent(QShowEvent* e) override;
    void hideEvent(QHideEvent* e) override;

private:
    QTimer m_timer;
    int m_angle = 0;
};