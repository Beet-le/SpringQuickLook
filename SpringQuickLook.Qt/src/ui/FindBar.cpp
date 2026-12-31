#include "ui/FindBar.h"

#include "app/Translation.h"

#include <QEvent>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QSignalBlocker>
#include <QToolButton>

namespace {

const QString kGlyphFamily = QStringLiteral("Segoe Fluent Icons");

} // namespace

FindBar::FindBar(QWidget* parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("findBar"));
    setAttribute(Qt::WA_StyledBackground, true);
    setFixedSize(380, 34);

    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(10, 0, 4, 0);
    layout->setSpacing(2);

    m_edit = new QLineEdit(this);
    m_edit->setFrame(false);
    m_edit->setPlaceholderText(Translation::get(QStringLiteral("Find_Placeholder"), QStringLiteral("查找")));
    m_edit->installEventFilter(this);
    layout->addWidget(m_edit, 1);

    m_status = new QLabel(this);
    m_status->setObjectName(QStringLiteral("findStatus"));
    m_status->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_status->setMinimumWidth(56);
    layout->addWidget(m_status);

    // Glyphs match the caption buttons: Segoe Fluent Icons at 11px.
    QFont glyphFont(kGlyphFamily);
    glyphFont.setPixelSize(11);
    const auto makeButton = [this, &glyphFont, layout](const QString& glyph, const QString& tip) {
        auto* b = new QToolButton(this);
        b->setText(glyph);
        b->setFont(glyphFont);
        b->setToolTip(tip);
        b->setFixedSize(24, 24);
        b->setFocusPolicy(Qt::NoFocus);
        b->setCursor(Qt::PointingHandCursor);
        b->setAutoRaise(true);
        layout->addWidget(b);
        return b;
    };
    m_prev = makeButton(QStringLiteral("\uE70E"), // U+E70E ChevronUp
                        Translation::get(QStringLiteral("Find_Prev"), QStringLiteral("上一个")));
    m_next = makeButton(QStringLiteral("\uE70D"), // U+E70D ChevronDown
                        Translation::get(QStringLiteral("Find_Next"), QStringLiteral("下一个")));
    m_close = makeButton(QStringLiteral("\uE711"), // U+E711 Cancel
                         Translation::get(QStringLiteral("MW_Close"), QStringLiteral("关闭")));

    connect(m_prev, &QToolButton::clicked, this, [this] { emit nextRequested(true); });
    connect(m_next, &QToolButton::clicked, this, [this] { emit nextRequested(false); });
    connect(m_close, &QToolButton::clicked, this, &FindBar::closed);
    connect(m_edit, &QLineEdit::textChanged, this, &FindBar::queryChanged);

    setDarkTheme(false);
}

void FindBar::setDarkTheme(bool dark)
{
    const QString bg = dark ? QStringLiteral("#2B2B2B") : QStringLiteral("#F9F9F9");
    const QString fg = dark ? QStringLiteral("#EFEFEF") : QStringLiteral("#0E0E0E");
    const QString border = dark ? QStringLiteral("#3D3D3D") : QStringLiteral("#C8C8C8");
    const QString hover = dark ? QStringLiteral("rgba(255, 255, 255, 40)") : QStringLiteral("rgba(0, 0, 0, 26)");
    const QString press = dark ? QStringLiteral("rgba(255, 255, 255, 68)") : QStringLiteral("rgba(0, 0, 0, 51)");
    const QString muted = dark ? QStringLiteral("#A0A0A0") : QStringLiteral("#666666");

    // Mirrors the more-menu palette: flat background, subtle border.
    setStyleSheet(QStringLiteral(
        "#findBar { background: %1; border: 1px solid %2; }"
        "QLineEdit { border: none; background: transparent; color: %3; font-size: 13px; }"
        "QLabel#findStatus { color: %4; font-size: 12px; }"
        "QToolButton { border: none; border-radius: 4px; color: %3; background: transparent; }"
        "QToolButton:hover { background: %5; }"
        "QToolButton:pressed { background: %6; }"
    ).arg(bg, border, fg, muted, hover, press));
}

void FindBar::activate(const QString& initial)
{
    show();
    raise();
    if (!initial.isEmpty())
        m_edit->setText(initial);
    m_edit->setFocus(Qt::ShortcutFocusReason);
    m_edit->selectAll();
}

void FindBar::setResult(int current, int total)
{
    if (total <= 0) {
        m_status->setText(m_edit->text().isEmpty()
            ? QString()
            : Translation::get(QStringLiteral("Find_NoResult"), QStringLiteral("无结果")));
        return;
    }
    m_status->setText(QStringLiteral("%1/%2").arg(qBound(1, current, total)).arg(total));
}

void FindBar::clearResult()
{
    m_status->clear();
}

void FindBar::clearText()
{
    const QSignalBlocker block(m_edit);
    m_edit->clear();
    m_status->clear();
}

QString FindBar::text() const
{
    return m_edit->text();
}

bool FindBar::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == m_edit && event->type() == QEvent::KeyPress) {
        auto* ke = static_cast<QKeyEvent*>(event);
        if (ke->key() == Qt::Key_Return || ke->key() == Qt::Key_Enter) {
            emit nextRequested((ke->modifiers() & Qt::ShiftModifier) != 0);
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}
