#include "ui/PreviewWindow.h"

#include "app/Settings.h"
#include "app/Translation.h"
#include "ui/BusyIndicator.h"
#include "ui/TitleBar.h"

#include <QApplication>
#include <QClipboard>
#include <QCloseEvent>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QFont>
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
#include <QToolTip>
#include <QVBoxLayout>
#include <QWindow>

#ifdef Q_OS_WIN
#include <windows.h>
#include <windowsx.h>
#endif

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
#ifdef Q_OS_WIN
    QSettings reg(QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize"),
                  QSettings::NativeFormat);
    return reg.value(QStringLiteral("AppsUseLightTheme"), 1).toInt() == 0;
#else
    const QString forced = qEnvironmentVariable("SPRINGQUICKLOOK_THEME");
    if (forced.compare(QLatin1String("light"), Qt::CaseInsensitive) == 0)
        return false;
    if (forced.compare(QLatin1String("dark"), Qt::CaseInsensitive) == 0)
        return true;
    return QGuiApplication::palette().color(QPalette::Window).lightness() < 128;
#endif
}

// C# SetOpenWithButtonAndPath: tooltip names the file, or "Browse" for folders.
QString openButtonToolTip(const QString& path, const QString& fallbackTitle)
{
    const QFileInfo fi(path);
    const QString name = fi.fileName().isEmpty() ? fallbackTitle : fi.fileName();
    QString raw = fi.isDir()
        ? Translation::get(QStringLiteral("MW_BrowseFolder"), QStringLiteral("浏览 {0}"))
        : Translation::get(QStringLiteral("MW_Open"), QStringLiteral("打开 {0}"));
    raw.replace(QStringLiteral("{0}"), name);
    return raw;
}

#ifdef Q_OS_WIN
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
#endif

} // namespace

PreviewWindow::PreviewWindow(QWidget* parent)
    : QWidget(parent)
{
    Qt::WindowFlags flags = Qt::Tool | Qt::FramelessWindowHint;
    const bool startTopmost = Settings::getBool(QStringLiteral("Topmost"), false);
    if (startTopmost)
        flags |= Qt::WindowStaysOnTopHint;
    setWindowFlags(flags);
    setAttribute(Qt::WA_DeleteOnClose, false);
    setAttribute(Qt::WA_TranslucentBackground);
    setMinimumSize(400, 200);

    // C# ViewerWindow.FontFamily = UI_FontFamily (failsafe Segoe UI).
    const QString familyList = Translation::get(QStringLiteral("UI_FontFamily"), QStringLiteral("Segoe UI"));
    QStringList families;
    for (const QString& part : familyList.split(QLatin1Char(','), Qt::SkipEmptyParts))
        families << part.trimmed();
    if (!families.isEmpty()) {
        QFont uiFont = font();
        uiFont.setFamilies(families);
        setFont(uiFont);
    }

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    m_titleBar = new TitleBar(this);
    m_titleBar->setTopmostChecked(startTopmost);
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
    connect(m_titleBar, &TitleBar::openWithClicked, this, [this] { emit openWithRequested(); });
    // No desktop share endpoint on Linux; the button reveals the file's folder.
    connect(m_titleBar, &TitleBar::shareClicked, this, [this] { emit openWithRequested(); });
    connect(m_titleBar, &TitleBar::topClicked, this, &PreviewWindow::toggleTopmost);
    connect(m_titleBar, &TitleBar::pinClicked, this, &PreviewWindow::onPinClicked);
    connect(m_titleBar, &TitleBar::reloadClicked, this, [this] { emit reloadRequested(); });
    connect(m_titleBar, &TitleBar::copyAsPathRequested, this, &PreviewWindow::copyAsPath);
    connect(m_titleBar, &TitleBar::windowStatusClicked, this, [this] {
        if (m_fullscreen)
            return;
        if (isMaximized())
            showNormal();
        else
            showMaximized();
    });
    connect(m_titleBar, &TitleBar::titleDoubleClicked, this, [this] {
        if (m_canResize && !m_fullscreen) {
            if (isMaximized())
                showNormal();
            else
                showMaximized();
        }
    });
    connect(m_titleBar, &TitleBar::dragMove, this, [this](const QPoint& delta) {
        if (!m_fullscreen)
            move(pos() + delta);
    });

    auto* esc = new QShortcut(QKeySequence(Qt::Key_Escape), this);
    connect(esc, &QShortcut::activated, this, &PreviewWindow::close);

#ifndef Q_OS_WIN
    // Frameless windows have no system resize border on X11/Wayland, so the
    // application filter watches child widgets for presses on the window edge
    // and hands them to the window manager (counterpart of WM_NCHITTEST).
    qApp->installEventFilter(this);
#endif

    applyTheme();
}

PreviewWindow::~PreviewWindow()
{
#ifndef Q_OS_WIN
    qApp->removeEventFilter(this);
#endif
}

void PreviewWindow::prepareShow(const ViewerContext& ctx)
{
    applyContext(ctx);
    setBusy(true);

    const bool wasVisible = isVisible();
    show();
    raise();
    activateWindow();
#ifdef Q_OS_WIN
    // C# ViewerWindow.Actions BringToFront(Topmost): a background process may
    // not be allowed to raise/activate above the foreground app, so bump the
    // z-order with the TOPMOST -> NOTOPMOST trick (without activating).
    {
        const bool keep = (windowFlags() & Qt::WindowStaysOnTopHint) != 0;
        HWND hwnd = reinterpret_cast<HWND>(winId());
        SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        if (!keep)
            SetWindowPos(hwnd, HWND_NOTOPMOST, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
#endif
    trace(QStringLiteral("prepareShow title=%1 wasVisible=%2 nowVisible=%3")
              .arg(ctx.title, wasVisible ? QStringLiteral("1") : QStringLiteral("0"),
                   isVisible() ? QStringLiteral("1") : QStringLiteral("0")));

#ifdef Q_OS_WIN
    if (!m_acrylicApplied) {
        const bool acrylic = applyAcrylic(reinterpret_cast<HWND>(winId()), m_dark);
        m_acrylicApplied = true;
        trace(QStringLiteral("acrylic ok=%1")
                  .arg(acrylic ? QStringLiteral("1") : QStringLiteral("0")));
    }
#else
    m_acrylicApplied = true;
#endif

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
    m_path = ctx.path;
    m_canResize = ctx.canResize;
    m_fullDrag = ctx.fullWindowDragging;
    m_titleBar->setTitle(ctx.title);
    m_titleBar->setCanResize(ctx.canResize);
    m_titleBar->setShowReload(Settings::getBool(QStringLiteral("ShowReload"), false));
    m_titleBar->setOpenToolTip(openButtonToolTip(ctx.path, ctx.title));
    setWindowTitle(ctx.title.isEmpty()
        ? QStringLiteral("SpringQuickLook")
        : QStringLiteral("SpringQuickLook - %1").arg(ctx.title));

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
    const QSize client(qMax(400, int(preferred.width() * ratio)),
                       qMax(200, int(preferred.height() * ratio)));
    const QSize size(client.width(), client.height() + frameH);
    resize(size);
    move(avail.center() - QPoint(size.width() / 2, size.height() / 2));
    m_titleBar->setMaximized(isMaximized());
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
    setTopmost(!(windowFlags() & Qt::WindowStaysOnTopHint));
}

void PreviewWindow::setTopmost(bool on)
{
    const bool current = (windowFlags() & Qt::WindowStaysOnTopHint) != 0;
    if (current != on) {
        const bool wasVisible = isVisible();
        setWindowFlag(Qt::WindowStaysOnTopHint, on);
        if (wasVisible)
            show(); // setWindowFlag recreates the native window and hides it
    }
    m_titleBar->setTopmostChecked(on);
    Settings::set(QStringLiteral("Topmost"), on); // C# persists Topmost on toggle
}

void PreviewWindow::setPinned(bool on)
{
    m_pinned = on;
    m_titleBar->setPinnedChecked(on);
}

void PreviewWindow::onPinClicked()
{
    if (m_pinned) {
        // C# InfoPanel_CantPreventClosing: pinning cannot be undone.
        showToast(Translation::get(QStringLiteral("InfoPanel_CantPreventClosing"),
                                   QStringLiteral("不可取消“阻止关闭”哟")));
        return;
    }
    // C# ForgetCurrentWindow: the pinned window leaves the manager and stays
    // up on its own; later previews open a fresh window.
    setPinned(true);
    emit forgetRequested();
}

void PreviewWindow::showToast(const QString& text)
{
    const QPoint pos = mapToGlobal(QPoint((width() - 240) / 2, m_titleBar->height() + 10));
    QToolTip::showText(pos, text, this, QRect(), 1800);
}

void PreviewWindow::copyAsPath()
{
    if (m_path.isEmpty())
        return;
    QString p = m_path;
#ifdef Q_OS_WIN
    if (p.length() >= 260)
        p = QStringLiteral("\\\\?\\") + p; // C# long-path prefix
#endif
    QGuiApplication::clipboard()->setText(QLatin1Char('"') + p + QLatin1Char('"'));
    showToast(Translation::get(QStringLiteral("InfoPanelMoreItem_CopySucc"),
                               QStringLiteral("复制成功")));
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
    if (e->type() == QEvent::WindowStateChange && m_titleBar)
        m_titleBar->setMaximized(isMaximized());
    if (e->type() == QEvent::WindowDeactivate
        && Settings::getBool(QStringLiteral("CloseOnLostFocus"), false)
        && !m_pinned) {
        QTimer::singleShot(150, this, [this] {
            if (!isVisible() || m_pinned)
                return;
#ifdef Q_OS_WIN
            DWORD pid = 0;
            GetWindowThreadProcessId(GetForegroundWindow(), &pid);
            if (pid != GetCurrentProcessId()) {
                trace(QStringLiteral("deactivate -> close"));
                close();
            }
#else
            trace(QStringLiteral("deactivate -> close"));
            close();
#endif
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
    // C# ViewerWindow: Background = MainWindowBackground (#BBFAFAFA, dark
    // #CC292929), BorderBrush = CaptionBackground; the caption GlassLayer
    // overlays CaptionBackground at 0.7 opacity. Semi-transparent so the DWM
    // acrylic still shows through on Windows.
    QPainter p(this);
    const QColor bg = m_dark ? QColor(0x29, 0x29, 0x29, 0xCC) : QColor(0xFA, 0xFA, 0xFA, 0xBB);
    const QColor caption = m_dark ? QColor(0x0E, 0x0E, 0x0E, 0xCC) : QColor(0xDA, 0xDA, 0xDA, 0xBB);
    p.fillRect(rect(), bg);

    QColor overlay = caption;
    overlay.setAlpha(qRound(caption.alpha() * 0.7));
    p.fillRect(QRect(0, 0, width(), m_titleBar->height()), overlay);

    p.setPen(caption);
    p.drawRect(rect().adjusted(0, 0, -1, -1));
}

bool PreviewWindow::nativeEvent(const QByteArray& eventType, void* message, qintptr* result)
{
#ifdef Q_OS_WIN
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
#else
    Q_UNUSED(eventType);
    Q_UNUSED(message);
    Q_UNUSED(result);
#endif
    return QWidget::nativeEvent(eventType, message, result);
}

#ifndef Q_OS_WIN
Qt::Edges PreviewWindow::resizeEdgesAt(const QPoint& globalPos) const
{
    const QRect r = frameGeometry();
    if (!r.contains(globalPos))
        return {};
    constexpr int kBorder = 6;
    Qt::Edges edges;
    if (globalPos.x() - r.left() < kBorder)
        edges |= Qt::LeftEdge;
    if (r.right() - globalPos.x() < kBorder)
        edges |= Qt::RightEdge;
    if (globalPos.y() - r.top() < kBorder)
        edges |= Qt::TopEdge;
    if (r.bottom() - globalPos.y() < kBorder)
        edges |= Qt::BottomEdge;
    return edges;
}

bool PreviewWindow::eventFilter(QObject* watched, QEvent* event)
{
    if ((event->type() == QEvent::MouseButtonPress
         || event->type() == QEvent::MouseButtonDblClick)
        && m_canResize && !m_fullscreen && isVisible()) {
        auto* w = qobject_cast<QWidget*>(watched);
        if (w && (w == this || isAncestorOf(w))) {
            auto* me = static_cast<QMouseEvent*>(event);
            if (me->button() == Qt::LeftButton) {
                const Qt::Edges edges = resizeEdgesAt(me->globalPosition().toPoint());
                if (edges) {
                    if (QWindow* wh = windowHandle())
                        wh->startSystemResize(edges);
                    return true;
                }
            }
        }
    }
    return QWidget::eventFilter(watched, event);
}
#endif

void PreviewWindow::applyTheme()
{
    m_dark = systemUsesDarkTheme();
    const QString fg = m_dark ? QStringLiteral("#EFEFEF") : QStringLiteral("#0E0E0E");
    setStyleSheet(QStringLiteral(
        "#statusLabel { color: %1; font-size: 13px; }"
        "#errorLabel { color: %1; font-size: 13px; }"
    ).arg(fg));
    m_titleBar->setDarkTheme(m_dark);
    update();
}
