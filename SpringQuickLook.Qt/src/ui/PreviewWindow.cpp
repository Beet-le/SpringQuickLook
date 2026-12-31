#include "ui/PreviewWindow.h"

#include "app/Settings.h"
#include "app/Translation.h"
#include "ui/BusyIndicator.h"
#include "ui/FindBar.h"
#include "ui/TitleBar.h"
#include "viewers/SearchableWidget.h"

#include <QAbstractItemModel>
#include <QAbstractItemView>
#include <QApplication>
#include <QClipboard>
#include <QCloseEvent>
#include <QCursor>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QGuiApplication>
#include <QHideEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPropertyAnimation>
#include <QScreen>
#include <QScrollArea>
#include <QSettings>
#include <QShortcut>
#include <QTextDocument>
#include <QTextEdit>
#include <QTimer>
#include <QToolTip>
#include <QVBoxLayout>
#include <QWindow>

#ifdef SQR_HAS_WEBENGINE
#include <QWebEngineFindTextResult>
#include <QWebEnginePage>
#include <QWebEngineView>
#endif

#include <algorithm>
#include <functional>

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

// Ctrl+F prefill: selected text of the visible text viewer, if any.
QString selectedTextSeed(QWidget* root)
{
    for (QPlainTextEdit* plain : root->findChildren<QPlainTextEdit*>()) {
        if (!plain->isVisibleTo(root))
            continue;
        QString t = plain->textCursor().selectedText();
        if (!t.isEmpty())
            return t.replace(QChar(QChar::ParagraphSeparator), QLatin1Char(' ')).left(200);
    }
    for (QTextEdit* edit : root->findChildren<QTextEdit*>()) {
        if (!edit->isVisibleTo(root))
            continue;
        QString t = edit->textCursor().selectedText();
        if (!t.isEmpty())
            return t.replace(QChar(QChar::ParagraphSeparator), QLatin1Char(' ')).left(200);
    }
    return {};
}

constexpr int kMaxFindMatches = 5000;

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
    connect(m_titleBar, &TitleBar::windowStatusClicked, this, &PreviewWindow::toggleMaximized);
    connect(m_titleBar, &TitleBar::titleDoubleClicked, this, [this] {
        if (m_canResize && !m_fullscreen)
            toggleMaximized();
    });
    connect(m_titleBar, &TitleBar::dragMove, this, [this](const QPoint& delta) {
        if (!m_fullscreen && !maximizedState())
            move(pos() + delta);
    });

    auto* esc = new QShortcut(QKeySequence(Qt::Key_Escape), this);
    connect(esc, &QShortcut::activated, this, [this] {
        if (!dismissFindBar())
            close();
    });

    m_findBar = new FindBar(this);
    m_findBar->hide();
    connect(m_findBar, &FindBar::queryChanged, this, &PreviewWindow::onFindQueryChanged);
    connect(m_findBar, &FindBar::nextRequested, this, &PreviewWindow::findStep);
    connect(m_findBar, &FindBar::closed, this, &PreviewWindow::closeFind);
    auto* findShortcut = new QShortcut(QKeySequence::Find, this);
    connect(findShortcut, &QShortcut::activated, this, &PreviewWindow::openFind);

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
#ifndef Q_OS_WIN
    // Keep an emulated-maximized window covering the screen when the previewed
    // file changes.
    if (m_maximized) {
        QScreen* maxScreen = QGuiApplication::screenAt(frameGeometry().center());
        if (!maxScreen)
            maxScreen = QGuiApplication::primaryScreen();
        if (maxScreen)
            setGeometry(maxScreen->availableGeometry());
        m_titleBar->setMaximized(true);
        return;
    }
#endif
    const QSize size(client.width(), client.height() + frameH);
    resize(size);
    move(avail.center() - QPoint(size.width() / 2, size.height() / 2));
    m_titleBar->setMaximized(maximizedState());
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
    closeFind();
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

void PreviewWindow::hideEvent(QHideEvent* e)
{
#ifndef Q_OS_WIN
    clearResizeCursor();
#endif
    QWidget::hideEvent(e);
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
        m_titleBar->setMaximized(maximizedState());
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
        if (!dismissFindBar())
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
    positionFindBar();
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

void PreviewWindow::toggleMaximized()
{
    if (m_fullscreen)
        return;
#ifdef Q_OS_WIN
    if (isMaximized())
        showNormal();
    else
        showMaximized();
#else
    // Qt::Tool frameless windows are typed as UTILITY windows on X11 and most
    // window managers refuse to maximize those, so emulate it by saving the
    // normal geometry and filling the screen's available area.
    if (m_maximized) {
        m_maximized = false;
        if (m_normalGeometry.isValid())
            setGeometry(m_normalGeometry);
    } else {
        m_normalGeometry = geometry();
        QScreen* screen = QGuiApplication::screenAt(frameGeometry().center());
        if (!screen)
            screen = QGuiApplication::primaryScreen();
        if (screen)
            setGeometry(screen->availableGeometry());
        m_maximized = true;
    }
    m_titleBar->setMaximized(m_maximized);
#endif
}

bool PreviewWindow::maximizedState() const
{
#ifdef Q_OS_WIN
    return isMaximized();
#else
    return m_maximized;
#endif
}

// ---------------------------------------------------------------------------
// Ctrl+F find bar
// ---------------------------------------------------------------------------

void PreviewWindow::positionFindBar()
{
    if (!m_findBar)
        return;
    m_findBar->move(qMax(8, width() - m_findBar->width() - 12), m_titleBar->height() + 8);
    if (m_findBar->isVisible())
        m_findBar->raise();
}

void PreviewWindow::openFind()
{
    if (!m_findBar)
        return;
    positionFindBar();
    if (m_findBar->isVisible()) {
        m_findBar->activate();
        return;
    }
    // Prefill from the current text selection, like a browser's Ctrl+F.
    const QString seed = m_contentHost ? selectedTextSeed(m_contentHost) : QString();
    m_findBar->activate(seed);
}

void PreviewWindow::closeFind()
{
    resetFind();
    if (m_findBar) {
        m_findBar->clearText();
        m_findBar->hide();
    }
}

bool PreviewWindow::isFindBarFocused() const
{
    if (!m_findBar || !m_findBar->isVisible())
        return false;
    const QWidget* focus = QApplication::focusWidget();
    return focus && (focus == m_findBar || m_findBar->isAncestorOf(focus));
}

bool PreviewWindow::dismissFindBar()
{
    if (!m_findBar || !m_findBar->isVisible())
        return false;
    closeFind();
    m_findDismissTimer.start();
    return true;
}

bool PreviewWindow::consumeRecentFindDismiss()
{
    if (m_findDismissTimer.isValid() && m_findDismissTimer.elapsed() < 700) {
        m_findDismissTimer.invalidate();
        return true;
    }
    return false;
}

void PreviewWindow::onFindQueryChanged(const QString& query)
{
    dropFindState();
    m_findQuery = query;
    if (query.isEmpty()) {
        m_findBar->clearResult();
        return;
    }
    locateFindTarget();
    if (m_findKind == FindKind::None) {
        m_findBar->setResult(0, 0);
        return;
    }
    runFind();
}

void PreviewWindow::runFind()
{
    switch (m_findKind) {
    case FindKind::Text: {
        QTextDocument* doc = nullptr;
        if (auto* plain = qobject_cast<QPlainTextEdit*>(m_findTargetWidget.data()))
            doc = plain->document();
        else if (auto* edit = qobject_cast<QTextEdit*>(m_findTargetWidget.data()))
            doc = edit->document();
        m_textMatches.clear();
        if (doc) {
            QTextCursor cursor(doc);
            while (m_textMatches.size() < kMaxFindMatches) {
                const QTextCursor found = doc->find(m_findQuery, cursor);
                if (found.isNull() || !found.hasSelection())
                    break;
                const int start = found.selectionStart();
                const int end = found.selectionEnd();
                if (end <= start)
                    break;
                m_textMatches.append(FindRange{start, end - start});
                cursor.setPosition(end);
            }
        }
        m_findTotal = int(m_textMatches.size());
        if (m_findTotal > 0) {
            m_findCurrent = 0;
            applyTextFind();
            m_findBar->setResult(1, m_findTotal);
        } else {
            m_findBar->setResult(0, 0);
        }
        break;
    }
    case FindKind::Items: {
        m_findModelIndexes.clear();
        auto* view = qobject_cast<QAbstractItemView*>(m_findTargetWidget.data());
        QAbstractItemModel* model = view ? view->model() : nullptr;
        if (model) {
            std::function<void(const QModelIndex&)> walk = [&](const QModelIndex& parent) {
                const int rows = model->rowCount(parent);
                const int cols = model->columnCount(parent);
                for (int r = 0; r < rows && m_findModelIndexes.size() < kMaxFindMatches; ++r) {
                    for (int c = 0; c < cols; ++c) {
                        const QModelIndex idx = model->index(r, c, parent);
                        const QString text = model->data(idx, Qt::DisplayRole).toString();
                        if (!text.isEmpty() && text.contains(m_findQuery, Qt::CaseInsensitive)) {
                            m_findModelIndexes.append(QPersistentModelIndex(idx));
                            if (m_findModelIndexes.size() >= kMaxFindMatches)
                                break;
                        }
                    }
                    const QModelIndex first = model->index(r, 0, parent);
                    if (first.isValid() && model->hasChildren(first))
                        walk(first);
                }
            };
            walk(QModelIndex());
        }
        m_findTotal = int(m_findModelIndexes.size());
        if (m_findTotal > 0) {
            m_findCurrent = 0;
            showItemFindMatch();
            m_findBar->setResult(1, m_findTotal);
        } else {
            m_findBar->setResult(0, 0);
        }
        break;
    }
    case FindKind::Searchable: {
        m_findSearchableCounts.clear();
        int total = 0;
        for (QWidget* w : m_findSearchables) {
            auto* s = dynamic_cast<SearchableWidget*>(w);
            const int n = s ? s->countMatches(m_findQuery) : 0;
            m_findSearchableCounts.append(n);
            total += n;
        }
        m_findTotal = total;
        if (total > 0) {
            m_findCurrent = 0;
            showSearchableMatch();
            m_findBar->setResult(1, total);
        } else {
            m_findBar->setResult(0, 0);
        }
        break;
    }
    case FindKind::Web: {
#ifdef SQR_HAS_WEBENGINE
        auto* view = qobject_cast<QWebEngineView*>(m_findTargetWidget.data());
        QWebEnginePage* page = view ? view->page() : nullptr;
        if (!page) {
            m_findTotal = 0;
            m_findBar->setResult(0, 0);
            break;
        }
        m_findTotal = 0;
        m_findWebCurrent = 0;
        m_findBar->clearResult(); // resolved asynchronously below
        const QString query = m_findQuery;
        page->findText(query, QWebEnginePage::FindFlags(),
                       [this, query](const QWebEngineFindTextResult& result) {
            if (query != m_findQuery || m_findKind != FindKind::Web)
                return;
            m_findTotal = result.numberOfMatches();
            if (m_findTotal > 0) {
                m_findWebCurrent = qMax(0, result.activeMatch() - 1);
                m_findBar->setResult(result.activeMatch(), m_findTotal);
            } else {
                m_findWebCurrent = -1;
                m_findBar->setResult(0, 0);
            }
        });
#endif
        break;
    }
    default:
        break;
    }
}

void PreviewWindow::findStep(bool backward)
{
    if (m_findQuery.isEmpty()) {
        if (m_findBar)
            m_findBar->activate();
        return;
    }
    if (m_findKind == FindKind::None) {
        // The viewer content may have finished loading since the query.
        onFindQueryChanged(m_findQuery);
        return;
    }
    if (m_findTotal <= 0)
        return;
    switch (m_findKind) {
    case FindKind::Text:
        m_findCurrent = (m_findCurrent + (backward ? -1 : 1) + m_findTotal) % m_findTotal;
        applyTextFind();
        m_findBar->setResult(m_findCurrent + 1, m_findTotal);
        break;
    case FindKind::Items:
        m_findCurrent = (m_findCurrent + (backward ? -1 : 1) + m_findTotal) % m_findTotal;
        showItemFindMatch();
        m_findBar->setResult(m_findCurrent + 1, m_findTotal);
        break;
    case FindKind::Searchable:
        m_findCurrent = (m_findCurrent + (backward ? -1 : 1) + m_findTotal) % m_findTotal;
        showSearchableMatch();
        m_findBar->setResult(m_findCurrent + 1, m_findTotal);
        break;
    case FindKind::Web:
        stepWebFind(backward);
        break;
    default:
        break;
    }
}

void PreviewWindow::stepWebFind(bool backward)
{
#ifdef SQR_HAS_WEBENGINE
    auto* view = qobject_cast<QWebEngineView*>(m_findTargetWidget.data());
    QWebEnginePage* page = view ? view->page() : nullptr;
    if (!page)
        return;
    const QString query = m_findQuery;
    QWebEnginePage::FindFlags flags;
    if (backward)
        flags |= QWebEnginePage::FindBackward;
    page->findText(query, flags, [this, query](const QWebEngineFindTextResult& result) {
        if (query != m_findQuery || m_findKind != FindKind::Web)
            return;
        m_findTotal = result.numberOfMatches();
        if (m_findTotal > 0) {
            m_findWebCurrent = qMax(0, result.activeMatch() - 1);
            m_findBar->setResult(result.activeMatch(), m_findTotal);
        } else {
            m_findWebCurrent = -1;
            m_findBar->setResult(0, 0);
        }
    });
#else
    Q_UNUSED(backward);
#endif
}

void PreviewWindow::applyTextFind()
{
    if (m_findKind != FindKind::Text || m_findCurrent < 0 || m_findCurrent >= m_textMatches.size())
        return;
    QWidget* widget = m_findTargetWidget.data();
    QTextDocument* doc = nullptr;
    if (auto* plain = qobject_cast<QPlainTextEdit*>(widget))
        doc = plain->document();
    else if (auto* edit = qobject_cast<QTextEdit*>(widget))
        doc = edit->document();
    if (!doc)
        return;

    QList<QTextEdit::ExtraSelection> selections;
    selections.reserve(m_textMatches.size());
    for (int i = 0; i < m_textMatches.size(); ++i) {
        const FindRange& range = m_textMatches.at(i);
        QTextCursor c(doc);
        c.setPosition(range.start);
        c.setPosition(range.start + range.len, QTextCursor::KeepAnchor);
        QTextEdit::ExtraSelection sel;
        sel.cursor = c;
        sel.format.setBackground(i == m_findCurrent ? QColor(255, 140, 0, 160)
                                                    : QColor(255, 235, 59, 140));
        selections.append(sel);
    }

    QTextCursor current(doc);
    const FindRange& range = m_textMatches.at(m_findCurrent);
    current.setPosition(range.start);
    current.setPosition(range.start + range.len, QTextCursor::KeepAnchor);
    if (auto* plain = qobject_cast<QPlainTextEdit*>(widget)) {
        plain->setExtraSelections(selections);
        plain->setTextCursor(current);
        plain->ensureCursorVisible();
    } else if (auto* edit = qobject_cast<QTextEdit*>(widget)) {
        edit->setExtraSelections(selections);
        edit->setTextCursor(current);
        edit->ensureCursorVisible();
    }
}

void PreviewWindow::showItemFindMatch()
{
    auto* view = qobject_cast<QAbstractItemView*>(m_findTargetWidget.data());
    if (!view || m_findCurrent < 0 || m_findCurrent >= m_findModelIndexes.size())
        return;
    const QModelIndex idx(m_findModelIndexes.at(m_findCurrent));
    if (!idx.isValid())
        return;
    view->setCurrentIndex(idx);
    view->scrollTo(idx, QAbstractItemView::PositionAtCenter);
}

void PreviewWindow::showSearchableMatch()
{
    if (m_findCurrent < 0 || m_findCurrent >= m_findTotal)
        return;
    int remaining = m_findCurrent;
    for (int p = 0; p < m_findSearchables.size(); ++p) {
        const int count = m_findSearchableCounts.value(p);
        if (remaining >= count) {
            remaining -= count;
            continue;
        }
        QWidget* page = m_findSearchables.at(p);
        auto* searchable = dynamic_cast<SearchableWidget*>(page);
        if (!searchable)
            return;
        searchable->showMatch(remaining);
        // Bring the match into view when the pages live in a scroll area.
        const QRect rect = searchable->matchRect(remaining);
        if (rect.isValid()) {
            if (auto* area = m_contentHost->findChild<QScrollArea*>()) {
                if (QWidget* content = area->widget()) {
                    const QPoint center = page->mapTo(content, rect.center());
                    area->ensureVisible(center.x(), center.y(), 60, 120);
                }
            }
        }
        return;
    }
}

void PreviewWindow::dropFindState()
{
    if (m_findKind == FindKind::Text && m_findTargetWidget) {
        if (auto* plain = qobject_cast<QPlainTextEdit*>(m_findTargetWidget.data()))
            plain->setExtraSelections({});
        else if (auto* edit = qobject_cast<QTextEdit*>(m_findTargetWidget.data()))
            edit->setExtraSelections({});
    } else if (m_findKind == FindKind::Searchable) {
        for (QWidget* w : m_findSearchables) {
            if (auto* s = dynamic_cast<SearchableWidget*>(w))
                s->clearMatches();
        }
    }
    m_findKind = FindKind::None;
    m_findTargetWidget.clear();
    m_findTotal = 0;
    m_findCurrent = -1;
    m_findWebCurrent = 0;
    m_textMatches.clear();
    m_findModelIndexes.clear();
    m_findSearchables.clear();
    m_findSearchableCounts.clear();
}

void PreviewWindow::resetFind()
{
    dropFindState();
    m_findQuery.clear();
    if (m_findBar)
        m_findBar->clearResult();
}

void PreviewWindow::locateFindTarget()
{
    m_findKind = FindKind::None;
    m_findTargetWidget.clear();
    m_findSearchables.clear();
    if (!m_contentHost)
        return;

#ifdef SQR_HAS_WEBENGINE
    for (QWebEngineView* view : m_contentHost->findChildren<QWebEngineView*>()) {
        if (view->isVisibleTo(m_contentHost)) {
            m_findKind = FindKind::Web;
            m_findTargetWidget = view;
            return;
        }
    }
#endif
    for (QPlainTextEdit* plain : m_contentHost->findChildren<QPlainTextEdit*>()) {
        if (plain->isVisibleTo(m_contentHost)) {
            m_findKind = FindKind::Text;
            m_findTargetWidget = plain;
            return;
        }
    }
    for (QTextEdit* edit : m_contentHost->findChildren<QTextEdit*>()) {
        if (edit->isVisibleTo(m_contentHost)) {
            m_findKind = FindKind::Text;
            m_findTargetWidget = edit;
            return;
        }
    }
    for (QAbstractItemView* view : m_contentHost->findChildren<QAbstractItemView*>()) {
        if (view->isVisibleTo(m_contentHost)) {
            m_findKind = FindKind::Items;
            m_findTargetWidget = view;
            return;
        }
    }
    // Custom-painted searchable pages (PDF), ordered top to bottom.
    QList<QWidget*> pages;
    for (QWidget* w : m_contentHost->findChildren<QWidget*>()) {
        if (w->isVisibleTo(m_contentHost) && dynamic_cast<SearchableWidget*>(w))
            pages.append(w);
    }
    std::sort(pages.begin(), pages.end(), [this](QWidget* a, QWidget* b) {
        return a->mapTo(m_contentHost, QPoint(0, 0)).y()
            < b->mapTo(m_contentHost, QPoint(0, 0)).y();
    });
    if (!pages.isEmpty()) {
        m_findKind = FindKind::Searchable;
        m_findSearchables = pages;
    }
}

#ifndef Q_OS_WIN
Qt::Edges PreviewWindow::resizeEdgesAt(const QPoint& globalPos) const
{
    const QRect r = frameGeometry();
    if (!r.contains(globalPos))
        return {};
    constexpr int kBorder = 8;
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

// Frameless windows have no system resize border on X11/Wayland, so the
// resize cursor is applied manually while the pointer is over the border.
void PreviewWindow::updateResizeCursor(const QPoint& globalPos)
{
    Qt::Edges edges;
    if (m_canResize)
        edges = resizeEdgesAt(globalPos);
    Qt::CursorShape shape = Qt::ArrowCursor;
    if (edges == (Qt::LeftEdge | Qt::TopEdge) || edges == (Qt::RightEdge | Qt::BottomEdge))
        shape = Qt::SizeFDiagCursor;
    else if (edges == (Qt::RightEdge | Qt::TopEdge) || edges == (Qt::LeftEdge | Qt::BottomEdge))
        shape = Qt::SizeBDiagCursor;
    else if (edges & (Qt::LeftEdge | Qt::RightEdge))
        shape = Qt::SizeHorCursor;
    else if (edges & (Qt::TopEdge | Qt::BottomEdge))
        shape = Qt::SizeVerCursor;

    if (shape == Qt::ArrowCursor) {
        clearResizeCursor();
        return;
    }
    const QCursor cursor(shape);
    if (m_edgeCursorActive)
        QGuiApplication::changeOverrideCursor(cursor);
    else {
        QGuiApplication::setOverrideCursor(cursor);
        m_edgeCursorActive = true;
    }
}

void PreviewWindow::clearResizeCursor()
{
    if (!m_edgeCursorActive)
        return;
    QGuiApplication::restoreOverrideCursor();
    m_edgeCursorActive = false;
}

bool PreviewWindow::eventFilter(QObject* watched, QEvent* event)
{
    if (!isVisible())
        return QWidget::eventFilter(watched, event);

    const bool resizable = m_canResize && !m_fullscreen && !maximizedState();
    if (resizable) {
        if (event->type() == QEvent::MouseButtonPress
            || event->type() == QEvent::MouseButtonDblClick) {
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
        } else if (event->type() == QEvent::MouseMove && watched == windowHandle()) {
            auto* me = static_cast<QMouseEvent*>(event);
            updateResizeCursor(me->globalPosition().toPoint());
        } else if (event->type() == QEvent::Leave && watched == windowHandle()) {
            clearResizeCursor();
        }
    } else if (m_edgeCursorActive) {
        clearResizeCursor();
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
    m_findBar->setDarkTheme(m_dark);
    update();
}
