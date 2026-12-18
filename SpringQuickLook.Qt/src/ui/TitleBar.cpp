#include "ui/TitleBar.h"

#include "app/Translation.h"

#include <QAction>
#include <QEnterEvent>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QIcon>
#include <QKeySequence>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPixmap>

namespace {

const QString kGlyphFamily = QStringLiteral("Segoe Fluent Icons");

QIcon glyphIcon(const QString& glyph, const QColor& color)
{
    QPixmap pm(32, 32);
    pm.setDevicePixelRatio(2.0);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    QFont f(kGlyphFamily);
    f.setPixelSize(12);
    p.setFont(f);
    p.setPen(color);
    p.drawText(QRect(0, 0, 16, 16), Qt::AlignCenter, glyph);
    return QIcon(pm);
}

} // namespace

TitleBarButton::TitleBarButton(const QString& glyph, Badge badge, QWidget* parent)
    : QAbstractButton(parent)
    , m_glyph(glyph)
    , m_badge(badge)
{
    setFixedSize(TitleBar::kButtonWidth, TitleBar::kCaptionHeight);
    setFocusPolicy(Qt::NoFocus);
    setCursor(Qt::PointingHandCursor);
    setAttribute(Qt::WA_Hover);
    setDarkTheme(false);
}

void TitleBarButton::setGlyph(const QString& glyph)
{
    m_glyph = glyph;
    update();
}

void TitleBarButton::setDarkTheme(bool dark)
{
    // Values mirror MainWindowStyles.xaml / MainWindowStyles.Dark.xaml.
    if (dark) {
        m_fg = QColor(0xEF, 0xEF, 0xEF, 0xE5);
        m_hoverBg = QColor(0xFF, 0xFF, 0xFF, 0x22);
        m_pressBg = QColor(0xFF, 0xFF, 0xFF, 0x44);
    } else {
        m_fg = QColor(0x0E, 0x0E, 0x0E, 0xE5);
        m_hoverBg = QColor(0xFF, 0xFF, 0xFF, 0x44);
        m_pressBg = QColor(0xFF, 0xFF, 0xFF, 0x88);
    }
    m_closeHoverFg = QColor(0xEF, 0xEF, 0xEF, 0xE5);
    m_closeHoverBg = QColor(0xE8, 0x11, 0x23);
    m_closePressBg = QColor(0xB5, 0x39, 0x4B);
    update();
}

void TitleBarButton::enterEvent(QEnterEvent* e)
{
    m_hover = true;
    update();
    QAbstractButton::enterEvent(e);
}

void TitleBarButton::leaveEvent(QEvent* e)
{
    m_hover = false;
    update();
    QAbstractButton::leaveEvent(e);
}

void TitleBarButton::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    if (isDown())
        p.fillRect(rect(), m_close ? m_closePressBg : m_pressBg);
    else if (m_hover)
        p.fillRect(rect(), m_close ? m_closeHoverBg : m_hoverBg);

    const QColor fg = (m_close && (m_hover || isDown())) ? m_closeHoverFg : m_fg;
    QFont f(kGlyphFamily);
    f.setPixelSize(13);
    p.setFont(f);
    p.setPen(fg);

    const QRect r = rect();
    p.drawText(r, Qt::AlignCenter, m_glyph);

    if (!m_checked)
        return;

    if (m_badge == Badge::Pin) {
        // C# ContentPin: pin glyph with the second glyph layered on top.
        p.drawText(r, Qt::AlignCenter, QStringLiteral("\uE842")); // U+E842
    } else if (m_badge == Badge::Top) {
        // C# ContentTop: small badge glyph at the bottom-right corner.
        QFont badgeFont = f;
        badgeFont.setPixelSize(4);
        p.setFont(badgeFont);
        const QPoint c = r.center();
        p.drawText(QRect(c.x() + 5, c.y() + 4, 8, 8), Qt::AlignCenter,
                   QStringLiteral("\uF83F")); // U+F83F
    }
}

TitleBar::TitleBar(QWidget* parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("titleBar"));
    setFixedHeight(kCaptionHeight);

    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    // Left side: Stay on Top, Prevent Closing, then the elided title.
    m_top = addButton(QStringLiteral("\uE898"), // U+E898
                      Translation::get(QStringLiteral("MW_StayTop"), QStringLiteral("保持最前")),
                      TitleBarButton::Badge::Top);
    m_pin = addButton(QStringLiteral("\uE840"), // U+E840
                      Translation::get(QStringLiteral("MW_PreventClosing"), QStringLiteral("阻止关闭")),
                      TitleBarButton::Badge::Pin);
    layout->addWidget(m_top);
    layout->addWidget(m_pin);

    m_title = new QLabel(this);
    m_title->setObjectName(QStringLiteral("titleLabel"));
    QFont titleFont = m_title->font();
    const QStringList families = Translation::get(QStringLiteral("UI_FontFamily"), QStringLiteral("Segoe UI"))
                                     .split(QLatin1Char(','), Qt::SkipEmptyParts);
    QStringList trimmed;
    for (const QString& f : families)
        trimmed << f.trimmed();
    if (!trimmed.isEmpty())
        titleFont.setFamilies(trimmed);
    titleFont.setPixelSize(12);
    m_title->setFont(titleFont);
    m_title->setContentsMargins(5, 0, 5, 0);
    m_title->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    m_title->setTextFormat(Qt::PlainText);
    m_title->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    layout->addWidget(m_title, 1);

    // Right side, right to left in C# DockPanel order: More, Reload, Open,
    // Open With, Share, Maximize/Restore, Close.
    m_more = addButton(QStringLiteral("\uE712"), // U+E712
                       Translation::get(QStringLiteral("MW_More"), QStringLiteral("更多")));
    m_reload = addButton(QStringLiteral("\uE72C"), // U+E72C
                         Translation::get(QStringLiteral("MW_Reload"), QStringLiteral("重新加载")));
    QString openTip = Translation::get(QStringLiteral("MW_Open"), QStringLiteral("打开 {0}"));
    openTip.remove(QStringLiteral(" {0}"));
    openTip.remove(QStringLiteral("{0}"));
    m_open = addButton(QStringLiteral("\uE8E5"), openTip); // U+E8E5
    m_openWith = addButton(QStringLiteral("\uE7AC"), // U+E7AC
                           Translation::get(QStringLiteral("MW_OpenWithMenu"), QStringLiteral("选择打开方式")));
    m_share = addButton(QStringLiteral("\uE72D"), // U+E72D
                        Translation::get(QStringLiteral("MW_Share"), QStringLiteral("分享")));
    m_windowStatus = addButton(QStringLiteral("\uE740"), // U+E740
                               Translation::get(QStringLiteral("MW_Maximize"), QStringLiteral("最大化")));
    m_close = addButton(QStringLiteral("\uE894"), // U+E894
                        Translation::get(QStringLiteral("MW_Close"), QStringLiteral("关闭")));
    m_close->setCloseButton(true);

    for (TitleBarButton* b : { m_more, m_reload, m_open, m_openWith, m_share,
                               m_windowStatus, m_close })
        layout->addWidget(b);

    // C# hides the reload button unless ShowReload is enabled.
    m_reload->hide();

    connect(m_close, &QAbstractButton::clicked, this, &TitleBar::closeClicked);
    connect(m_open, &QAbstractButton::clicked, this, &TitleBar::openClicked);
    connect(m_openWith, &QAbstractButton::clicked, this, &TitleBar::openWithClicked);
    connect(m_share, &QAbstractButton::clicked, this, &TitleBar::shareClicked);
    connect(m_top, &QAbstractButton::clicked, this, &TitleBar::topClicked);
    connect(m_pin, &QAbstractButton::clicked, this, &TitleBar::pinClicked);
    connect(m_reload, &QAbstractButton::clicked, this, &TitleBar::reloadClicked);
    connect(m_windowStatus, &QAbstractButton::clicked, this, &TitleBar::windowStatusClicked);
    connect(m_more, &QAbstractButton::clicked, this, &TitleBar::showMoreMenu);

    m_moreMenu = new QMenu(this);
    QFont menuFont = m_moreMenu->font();
    menuFont.setPixelSize(12);
    m_moreMenu->setFont(menuFont);

    m_reloadAction = m_moreMenu->addAction(Translation::get(QStringLiteral("MW_Reload"), QStringLiteral("重新加载")));
    m_reloadAction->setShortcut(QKeySequence(Qt::Key_F5));
    m_reloadAction->setShortcutContext(Qt::WidgetShortcut);
    m_copyAction = m_moreMenu->addAction(
        Translation::get(QStringLiteral("InfoPanelMoreItem_CopyAsPath"), QStringLiteral("复制为路径")));
    connect(m_reloadAction, &QAction::triggered, this, &TitleBar::reloadClicked);
    connect(m_copyAction, &QAction::triggered, this, &TitleBar::copyAsPathRequested);

    setDarkTheme(false);
}

TitleBarButton* TitleBar::addButton(const QString& glyph, const QString& tip, TitleBarButton::Badge badge)
{
    auto* btn = new TitleBarButton(glyph, badge, this);
    btn->setToolTip(tip);
    return btn;
}

void TitleBar::setTitle(const QString& title)
{
    m_fullTitle = title;
    elideTitle();
}

void TitleBar::setTopmostChecked(bool on)
{
    m_top->setCheckedState(on);
}

void TitleBar::setPinnedChecked(bool on)
{
    m_pin->setCheckedState(on);
}

void TitleBar::setMaximized(bool on)
{
    m_windowStatus->setGlyph(on ? QStringLiteral("\uE73F") : QStringLiteral("\uE740")); // E73F / E740
    m_windowStatus->setToolTip(on ? Translation::get(QStringLiteral("MW_Restore"), QStringLiteral("还原"))
                                  : Translation::get(QStringLiteral("MW_Maximize"), QStringLiteral("最大化")));
}

void TitleBar::setCanResize(bool canResize)
{
    m_windowStatus->setVisible(canResize);
}

void TitleBar::setShowReload(bool show)
{
    m_reload->setVisible(show);
}

void TitleBar::setShareSupported(bool supported)
{
    m_share->setVisible(supported);
}

void TitleBar::setOpenToolTip(const QString& text)
{
    m_open->setToolTip(text);
}

void TitleBar::setDarkTheme(bool dark)
{
    m_dark = dark;
    for (TitleBarButton* b : { m_top, m_pin, m_more, m_reload, m_open, m_openWith,
                               m_share, m_windowStatus, m_close })
        b->setDarkTheme(dark);

    m_title->setStyleSheet(QStringLiteral("#titleLabel { color: %1; }")
                               .arg(dark ? QStringLiteral("#EFEFEF") : QStringLiteral("#0E0E0E")));

    const QColor iconColor = dark ? QColor(0xEF, 0xEF, 0xEF) : QColor(0x0E, 0x0E, 0x0E);
    m_reloadAction->setIcon(glyphIcon(QStringLiteral("\uE72C"), iconColor)); // U+E72C Refresh
    m_copyAction->setIcon(glyphIcon(QStringLiteral("\uE8C8"), iconColor));   // U+E8C8 Copy

    m_moreMenu->setStyleSheet(dark
        ? QStringLiteral(
              "QMenu { background: #2B2B2B; color: #EFEFEF; border: 1px solid #3D3D3D; padding: 4px 0; }"
              "QMenu::item { padding: 6px 28px 6px 6px; }"
              "QMenu::item:selected { background: #3D3D3D; }"
              "QMenu::separator { height: 1px; background: #3D3D3D; margin: 4px 8px; }")
        : QStringLiteral(
              "QMenu { background: #F9F9F9; color: #0E0E0E; border: 1px solid #DADADA; padding: 4px 0; }"
              "QMenu::item { padding: 6px 28px 6px 6px; }"
              "QMenu::item:selected { background: #E5E5E5; }"
              "QMenu::separator { height: 1px; background: #DADADA; margin: 4px 8px; }"));
}

void TitleBar::showMoreMenu()
{
    const QPoint below = m_more->mapToGlobal(QPoint(0, m_more->height()));
    const QSize hint = m_moreMenu->sizeHint();
    const int x = below.x() + m_more->width() - hint.width();
    m_moreMenu->popup(QPoint(x, below.y() + 2));
}

void TitleBar::elideTitle()
{
    const QFontMetrics fm(m_title->font());
    const int avail = qMax(20, m_title->contentsRect().width());
    m_title->setText(fm.elidedText(m_fullTitle, Qt::ElideRight, avail));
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

void TitleBar::mouseDoubleClickEvent(QMouseEvent* e)
{
    if (e->button() == Qt::LeftButton) {
        m_dragging = false;
        emit titleDoubleClicked();
        return;
    }
    QWidget::mouseDoubleClickEvent(e);
}
