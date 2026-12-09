#include "ui/PreviewWindow.h"

#include "app/Settings.h"
#include "ui/BusyIndicator.h"
#include "ui/TitleBar.h"

#include <QCloseEvent>
#include <QDateTime>
#include <QFile>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPropertyAnimation>
#include <QScreen>
#include <QSettings>
#include <QShortcut>
#include <QTimer>
#include <QVBoxLayout>

#include <windows.h>
#include <windowsx.h>

namespace {

void trace(const QString& msg)
{
    QFile f(Settings::localDataPath() + QStringLiteral("window.log"));
    if (!f.open(QIODevice::WriteOnly | QIODevice::Append))
        return;
    f.write((QDateTime::currentDateTime().toString(Qt::ISODateWithMs) + QLatin1Char(' ')
             + msg + QLatin1Char('\n')).toUtf8());
}

bool systemUsesDarkTheme()
{
    QSettings reg(QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize"),
                  QSettings::NativeFormat);
    return reg.value(QStringLiteral("AppsUseLightTheme"), 1).toInt() == 0;
}

struct AccentPolicy { DWORD state; DWORD flags; DWORD gradientColor; DWORD animationId; };
struct WinCompAttrData { DWORD attrib; PVOID data; SIZE_T size; };
using SetWinCompAttrFn = BOOL(WINAPI*)(HWND, WinCompAttrData*);

// DWM acrylic blur-behind (Win10 1803+). Undocumented but stable user32 export.
bool applyAcrylic(HWND hwnd, bool dark)
{
    static SetWinCompAttrFn fn = reinterpret_cast<SetWinCompAttrFn>(
        GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetWindowCompositionAttribute"));
    if (!fn)
        return false;
    // ACCENT_ENABLE_ACRYLICBLURBEHIND = 4; WCA_ACCENT_POLICY = 19; gradient = AABBGGRR.
    AccentPolicy accent{4, 0x20, dark ? 0xCC202020u : 0xCCF3F3F3u, 0};
    WinCompAttrData data{19, &accent, sizeof(accent)};
    return fn(hwnd, &data) != FALSE;
}

} // namespace

PreviewWindow::PreviewWindow(QWidget* parent)
    : QWidget(parent)
{
    setWindowFlags(Qt::Tool | Qt::FramelessWindowHint);
    setAttribute(Qt::WA_DeleteOnClose, false);
    setAttribute(Qt::WA_TranslucentBackground);
    setMinimumSize(320, 200);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

        m_titleBar = new TitleBar(this);
    layout->addWidget(m_titleBar);

    m_contentHost = new QWidget(this);
    m_contentLayout = new QVBoxLayout(m_contentHost);
    m_contentLayout->setContentsMargins(0, 0, 0, 0);
    m_contentLayout->setSpacing(0);
    layout->addWidget(m_contentHost, 1);

    m_busy = new BusyIndicator(this);
    m_statusLabel = new QLabel(this);
    m_statusLabel->setObjectName(QStringLiteral("statusLabel"));
    m_statusLabel->setAlignment(Qt::AlignCenter);
    m_statusLabel->setTextFormat(Qt::PlainText);
    m_statusLabel->setWordWrap(true);
    m_statusLabel->hide();

    connect(m_titleBar, &TitleBar::closeClicked, this, &PreviewWindow::close);
    connect(m_titleBar, &TitleBar::openClicked, this, [this] { emit openRequested(); });
    connect(m_titleBar, &TitleBar::topClicked, this, &PreviewWindow::toggleTopmost);
    connect(m_titleBar, &TitleBar::dragMove, this, [this](const QPoint& delta) {
        if (!m_fullscreen)
            move(pos() + delta);
    });

    auto* esc = new QShortcut(QKeySequence(Qt::Key_Escape), this);
    connect(esc, &QShortcut::activated, this, &PreviewWindow::close);

    applyTheme();
}

void PreviewWindow::prepareShow(const ViewerContext& ctx)
{
    applyContext(ctx);
    setBusy(true);

    const bool wasVisible = isVisible();
    show();
    raise();
    activateWindow();
    trace(QStringLiteral("prepareShow title=%1 wasVisible=%2 nowVisible=%3")
              .arg(ctx.title, wasVisible ? QStringLiteral("1") : QStringLiteral("0"),
                   isVisible() ? QStringLiteral("1") : QStringLiteral("0")));

    if (!m_acrylicApplied) {
        const bool acrylic = applyAcrylic(reinterpret_cast<HWND>(winId()), m_dark);
        m_acrylicApplied = true;
        trace(QStringLiteral("acrylic ok=%1")
                  .arg(acrylic ? QStringLiteral("1") : QStringLiteral("0")));
    }

    if (!wasVisible) {
        setWindowOpacity(0.0);
        auto* anim = new QPropertyAnimation(this, "windowOpacity", this);
        anim->setDuration(150);
        anim->setStartValue(0.0);
        anim->setEndValue(1.0);
        anim->start(QAbstractAnimation::DeleteWhenStopped);
    }
}

void PreviewWindow::applyContext(const ViewerContext& ctx)
{
    m_canResize = ctx.canResize;
    m_fullDrag = ctx.fullWindowDragging;
    m_titleBar->setTitle(ctx.title);
    setWindowTitle(ctx.title);

    QSize preferred = ctx.preferredSize;
    if (preferred.width() <= 0 || preferred.height() <= 0)
        preferred = QSize(800, 600);

    QScreen* screen = QGuiApplication::screenAt(QCursor::pos());
    if (!screen)
        screen = QGuiApplication::primaryScreen();
    const QRect avail = screen->availableGeometry();

    // Client area should match the preferred size; the title bar is extra.
    const int frameH = m_titleBar->height();
    const double ratio = qMin(1.0, qMin(avail.width() * 0.9 / preferred.width(),
                                        qMax(1, avail.height() - frameH) * 0.9 / preferred.height()));
    const QSize client(qMax(320, int(preferred.width() * ratio)),
                       qMax(200, int(preferred.height() * ratio)));
    const QSize size(client.width(), client.height() + frameH);
    resize(size);
    move(avail.center() - QPoint(size.width() / 2, size.height() / 2));
}

void PreviewWindow::setContent(QWidget* content)
{
    clearContent();
    m_contentLayout->addWidget(content);
    content->show();
    setBusy(false);
}

void PreviewWindow::clearContent()
{
    while (QLayoutItem* item = m_contentLayout->takeAt(0)) {
        if (QWidget* w = item->widget())
            w->deleteLater();
        delete item;
    }
}

void PreviewWindow::setBusy(bool busy, const QString& message)
{
    m_busy->setVisible(busy);
    m_statusLabel->setText(message.isEmpty() ? QStringLiteral("正在加载…") : message);
    m_statusLabel->setVisible(busy);
    if (busy) {
        m_busy->raise();
        m_statusLabel->raise();
    }
}

void PreviewWindow::showError(const QString& message)
{
    setBusy(false);
    clearContent();

    auto* label = new QLabel(m_contentHost);
    label->setObjectName(QStringLiteral("errorLabel"));
    label->setText(message.isEmpty() ? QStringLiteral("预览失败") : message);
    label->setAlignment(Qt::AlignCenter);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    m_contentLayout->addWidget(label);
    label->show();
}

void PreviewWindow::toggleFullscreen()
{
    m_fullscreen = !m_fullscreen;
    if (m_fullscreen)
        showFullScreen();
    else
        showNormal();
}

void PreviewWindow::toggleTopmost()
{
    const bool on = !(windowFlags() & Qt::WindowStaysOnTopHint);
    setWindowFlag(Qt::WindowStaysOnTopHint, on);
    m_titleBar->setTopmostChecked(on);
    show(); // setWindowFlag recreates the native window and hides it
}

void PreviewWindow::closeEvent(QCloseEvent* e)
{
    trace(QStringLiteral("PreviewWindow::closeEvent"));
    emit closed();
    e->accept();
}

void PreviewWindow::changeEvent(QEvent* e)
{
    if (e->type() == QEvent::WindowActivate || e->type() == QEvent::WindowDeactivate) {
        trace(QStringLiteral("changeEvent %1 closeOnLost=%2 visible=%3")
                  .arg(e->type() == QEvent::WindowActivate ? QStringLiteral("activate")
                                                           : QStringLiteral("deactivate"),
                       Settings::getBool(QStringLiteral("CloseOnLostFocus"), false)
                           ? QStringLiteral("1") : QStringLiteral("0"),
                       isVisible() ? QStringLiteral("1") : QStringLiteral("0")));
    }
    if (e->type() == QEvent::WindowDeactivate
        && Settings::getBool(QStringLiteral("CloseOnLostFocus"), false)) {
        QTimer::singleShot(150, this, [this] {
            if (!isVisible())
                return;
            DWORD pid = 0;
            GetWindowThreadProcessId(GetForegroundWindow(), &pid);
            if (pid != GetCurrentProcessId()) {
                trace(QStringLiteral("deactivate -> close"));
                close();
            }
        });
    }
    QWidget::changeEvent(e);
}

void PreviewWindow::keyPressEvent(QKeyEvent* e)
{
    if (e->key() == Qt::Key_Escape) {
        close();
        return;
    }
    QWidget::keyPressEvent(e);
}

void PreviewWindow::mousePressEvent(QMouseEvent* e)
{
    if (m_fullDrag && e->button() == Qt::LeftButton && !m_fullscreen) {
        m_dragging = true;
        m_dragOffset = e->globalPosition().toPoint() - frameGeometry().topLeft();
    }
    QWidget::mousePressEvent(e);
}

void PreviewWindow::mouseMoveEvent(QMouseEvent* e)
{
    if (m_dragging)
        move(e->globalPosition().toPoint() - m_dragOffset);
    QWidget::mouseMoveEvent(e);
}

void PreviewWindow::mouseReleaseEvent(QMouseEvent* e)
{
    m_dragging = false;
    QWidget::mouseReleaseEvent(e);
}

void PreviewWindow::resizeEvent(QResizeEvent* e)
{
    QWidget::resizeEvent(e);
    const int busyY = (height() - m_busy->height()) / 2 + 18;
    m_busy->move((width() - m_busy->width()) / 2, busyY);
    m_statusLabel->setFixedWidth(qMax(1, qMin(480, width() - 80)));
    m_statusLabel->adjustSize();
    m_statusLabel->move((width() - m_statusLabel->width()) / 2,
                        busyY + m_busy->height() + 12);
}

void PreviewWindow::paintEvent(QPaintEvent*)
{
    // Semi-transparent fill so the DWM acrylic shows through the window body.
    QPainter p(this);
    p.fillRect(rect(), m_dark ? QColor(32, 32, 32, 200) : QColor(243, 243, 243, 200));
}

bool PreviewWindow::nativeEvent(const QByteArray& eventType, void* message, qintptr* result)
{
    if (eventType == "windows" && m_canResize && !m_fullscreen) {
        const MSG* msg = static_cast<MSG*>(message);
        if (msg->message == WM_NCHITTEST) {
            const QPoint local = mapFromGlobal(QPoint(GET_X_LPARAM(msg->lParam), GET_Y_LPARAM(msg->lParam)));
            constexpr int b = 6;
            const bool left = local.x() < b;
            const bool right = local.x() >= width() - b;
            const bool top = local.y() < b;
            const bool bottom = local.y() >= height() - b;

            if (top && left) { *result = HTTOPLEFT; return true; }
            if (top && right) { *result = HTTOPRIGHT; return true; }
            if (bottom && left) { *result = HTBOTTOMLEFT; return true; }
            if (bottom && right) { *result = HTBOTTOMRIGHT; return true; }
            if (left) { *result = HTLEFT; return true; }
            if (right) { *result = HTRIGHT; return true; }
            if (top) { *result = HTTOP; return true; }
            if (bottom) { *result = HTBOTTOM; return true; }
        }
    }
    return QWidget::nativeEvent(eventType, message, result);
}

void PreviewWindow::applyTheme()
{
    m_dark = systemUsesDarkTheme();
    const QString bar = m_dark ? QStringLiteral("rgba(43,43,43,150)") : QStringLiteral("rgba(233,233,233,150)");
    const QString fg = m_dark ? QStringLiteral("#f0f0f0") : QStringLiteral("#1a1a1a");
    const QString btn = m_dark ? QStringLiteral("#d0d0d0") : QStringLiteral("#444444");
    const QString hover = m_dark ? QStringLiteral("#3d3d3d") : QStringLiteral("#dcdcdc");

    setStyleSheet(QStringLiteral(
        "#titleBar { background: %1; }"
        "#titleLabel { color: %2; font-size: 12px; }"
        "#statusLabel { color: %2; font-size: 13px; }"
        "#errorLabel { color: %2; font-size: 13px; }"
        "#titleBar QToolButton { background: transparent; border: none; color: %3; border-radius: 4px; }"
        "#titleBar QToolButton:hover { background: %4; }"
        "#titleBar QToolButton[pinned=\"true\"] { color: #4cc2ff; }"
    ).arg(bar, fg, btn, hover));
}