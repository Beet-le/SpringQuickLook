#include "ui/BusyIndicator.h"

#include <QPainter>

BusyIndicator::BusyIndicator(QWidget* parent)
    : QWidget(parent)
{
    setFixedSize(48, 48);
    setAttribute(Qt::WA_TransparentForMouseEvents);
    m_timer.setInterval(16);
    connect(&m_timer, &QTimer::timeout, this, [this] {
        m_angle = (m_angle + 8) % 360;
        update();
    });
    hide();
}

void BusyIndicator::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    QPen pen(QColor(0x4c, 0xc2, 0xff));
    pen.setWidth(4);
    pen.setCapStyle(Qt::RoundCap);
    p.setPen(pen);
    p.drawArc(rect().adjusted(5, 5, -5, -5), m_angle * 16, 100 * 16);
}

void BusyIndicator::showEvent(QShowEvent* e)
{
    m_timer.start();
    QWidget::showEvent(e);
}

void BusyIndicator::hideEvent(QHideEvent* e)
{
    m_timer.stop();
    QWidget::hideEvent(e);
}