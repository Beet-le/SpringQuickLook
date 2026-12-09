#include "ui/TitleBar.h"

#include "app/Translation.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QStyle>
#include <QToolButton>

TitleBar::TitleBar(QWidget* parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("titleBar"));
    setFixedHeight(36);

    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(10, 0, 4, 0);
    layout->setSpacing(6);

    m_icon = new QLabel(this);
    m_icon->setPixmap(QIcon(QStringLiteral(":/app.ico")).pixmap(16, 16));
    m_icon->setFixedSize(16, 16);
    layout->addWidget(m_icon);

    m_title = new QLabel(this);
    m_title->setObjectName(QStringLiteral("titleLabel"));
    layout->addWidget(m_title, 1);

    QFont glyphFont(QStringLiteral("Segoe MDL2 Assets"));
    glyphFont.setPixelSize(12);

    auto makeButton = [&](const QString& glyph, const QString& tip) {
        auto* btn = new QToolButton(this);
        btn->setText(glyph);
        btn->setFont(glyphFont);
        btn->setToolTip(tip);
        btn->setFixedSize(36, 28);
        btn->setCursor(Qt::ArrowCursor);
        layout->addWidget(btn);
        return btn;
    };

    m_open = makeButton(QStringLiteral(""), Translation::get(QStringLiteral("MW_Open")));
    m_top = makeButton(QStringLiteral(""), Translation::get(QStringLiteral("MW_Pin"), QStringLiteral("置顶")));
    m_close = makeButton(QStringLiteral(""), Translation::get(QStringLiteral("MW_Close"), QStringLiteral("关闭")));

    connect(m_open, &QToolButton::clicked, this, [this] { emit openClicked(); });
    connect(m_top, &QToolButton::clicked, this, [this] { emit topClicked(); });
    connect(m_close, &QToolButton::clicked, this, [this] { emit closeClicked(); });
}

void TitleBar::setTitle(const QString& title)
{
    m_fullTitle = title;
    elideTitle();
}

void TitleBar::setTopmostChecked(bool on)
{
    m_top->setProperty("pinned", on);
    style()->unpolish(m_top);
    style()->polish(m_top);
}

void TitleBar::elideTitle()
{
    const QFontMetrics fm(m_title->font());
    m_title->setText(fm.elidedText(m_fullTitle, Qt::ElideMiddle, qMax(50, m_title->width())));
}

void TitleBar::resizeEvent(QResizeEvent* e)
{
    QWidget::resizeEvent(e);
    elideTitle();
}

void TitleBar::mousePressEvent(QMouseEvent* e)
{
    if (e->button() == Qt::LeftButton) {
        m_dragging = true;
        m_lastGlobal = e->globalPosition().toPoint();
    }
    QWidget::mousePressEvent(e);
}

void TitleBar::mouseMoveEvent(QMouseEvent* e)
{
    if (m_dragging) {
        const QPoint now = e->globalPosition().toPoint();
        emit dragMove(now - m_lastGlobal);
        m_lastGlobal = now;
    }
    QWidget::mouseMoveEvent(e);
}

void TitleBar::mouseReleaseEvent(QMouseEvent* e)
{
    m_dragging = false;
    QWidget::mouseReleaseEvent(e);
}