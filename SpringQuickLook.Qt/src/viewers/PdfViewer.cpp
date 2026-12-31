#include "viewers/PdfViewer.h"

#include "app/Translation.h"
#include "viewers/SearchableWidget.h"

#include <QAction>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QKeySequence>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollArea>
#include <QScrollBar>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <pdfium/fpdf_text.h>
#include <pdfium/fpdfview.h>

#ifdef Q_OS_WIN
#include <windows.h>
#else
#include <dlfcn.h>
#endif

#include <cstring>
#include <functional>
#include <limits>
#include <stdexcept>
#include <utility>
#include <vector>

namespace {

#ifdef Q_OS_WIN
using PdfLibHandle = HMODULE;
#else
using PdfLibHandle = void*;
#endif

struct PdfiumApi
{
    PdfLibHandle lib = nullptr;
    decltype(&FPDF_InitLibrary) InitLibrary = nullptr;
    decltype(&FPDF_LoadDocument) LoadDocument = nullptr;
    decltype(&FPDF_CloseDocument) CloseDocument = nullptr;
    decltype(&FPDF_GetPageCount) GetPageCount = nullptr;
    decltype(&FPDF_LoadPage) LoadPage = nullptr;
    decltype(&FPDF_ClosePage) ClosePage = nullptr;
    decltype(&FPDF_GetPageWidth) GetPageWidth = nullptr;
    decltype(&FPDF_GetPageHeight) GetPageHeight = nullptr;
    decltype(&FPDFBitmap_CreateEx) BitmapCreateEx = nullptr;
    decltype(&FPDFBitmap_FillRect) BitmapFillRect = nullptr;
    decltype(&FPDF_RenderPageBitmap) RenderPageBitmap = nullptr;
    decltype(&FPDFBitmap_Destroy) BitmapDestroy = nullptr;
    // Optional at runtime: zero-copy file mapping + fast page-size lookup.
    decltype(&FPDF_LoadCustomDocument) LoadCustomDocument = nullptr;
    decltype(&FPDF_GetPageSizeByIndexF) GetPageSizeByIndexF = nullptr;
    // Text layer (selection/copy); optional at runtime.
    decltype(&FPDFText_LoadPage) TextLoadPage = nullptr;
    decltype(&FPDFText_ClosePage) TextClosePage = nullptr;
    decltype(&FPDFText_CountChars) TextCountChars = nullptr;
    decltype(&FPDFText_GetCharBox) TextGetCharBox = nullptr;
    decltype(&FPDFText_GetCharIndexAtPos) TextGetCharIndexAtPos = nullptr;
    decltype(&FPDFText_GetText) TextGetText = nullptr;
    decltype(&FPDFText_CountRects) TextCountRects = nullptr;
    decltype(&FPDFText_GetRect) TextGetRect = nullptr;
    // Text search; optional at runtime.
    decltype(&FPDFText_FindStart) TextFindStart = nullptr;
    decltype(&FPDFText_FindNext) TextFindNext = nullptr;
    decltype(&FPDFText_GetSchResultIndex) TextGetSchResultIndex = nullptr;
    decltype(&FPDFText_GetSchCount) TextGetSchCount = nullptr;
    decltype(&FPDFText_FindClose) TextFindClose = nullptr;
};

PdfiumApi g_api;

// Loaded on first PDF preview only; kept resident afterwards (re-init is costly).
bool ensureLoaded()
{
    if (g_api.lib)
        return true;

#ifdef Q_OS_WIN
    const QString dll = QCoreApplication::applicationDirPath() + QStringLiteral("/pdfium.dll");
    g_api.lib = LoadLibraryW(dll.toStdWString().c_str());
    if (!g_api.lib)
        return false;

    const auto get = [](const char* name) { return GetProcAddress(g_api.lib, name); };
#else
    // Shipping layout mirrors Windows: libpdfium.so next to the executable;
    // a system-installed library is an acceptable fallback.
    const QString so = QCoreApplication::applicationDirPath() + QStringLiteral("/libpdfium.so");
    g_api.lib = dlopen(QFile::encodeName(so).constData(), RTLD_NOW | RTLD_LOCAL);
    if (!g_api.lib)
        g_api.lib = dlopen("libpdfium.so", RTLD_NOW | RTLD_LOCAL);
    if (!g_api.lib)
        return false;

    const auto get = [](const char* name) { return dlsym(g_api.lib, name); };
#endif
    g_api.InitLibrary = reinterpret_cast<decltype(&FPDF_InitLibrary)>(get("FPDF_InitLibrary"));
    g_api.LoadDocument = reinterpret_cast<decltype(&FPDF_LoadDocument)>(get("FPDF_LoadDocument"));
    g_api.CloseDocument = reinterpret_cast<decltype(&FPDF_CloseDocument)>(get("FPDF_CloseDocument"));
    g_api.GetPageCount = reinterpret_cast<decltype(&FPDF_GetPageCount)>(get("FPDF_GetPageCount"));
    g_api.LoadPage = reinterpret_cast<decltype(&FPDF_LoadPage)>(get("FPDF_LoadPage"));
    g_api.ClosePage = reinterpret_cast<decltype(&FPDF_ClosePage)>(get("FPDF_ClosePage"));
    g_api.GetPageWidth = reinterpret_cast<decltype(&FPDF_GetPageWidth)>(get("FPDF_GetPageWidth"));
    g_api.GetPageHeight = reinterpret_cast<decltype(&FPDF_GetPageHeight)>(get("FPDF_GetPageHeight"));
    g_api.BitmapCreateEx = reinterpret_cast<decltype(&FPDFBitmap_CreateEx)>(get("FPDFBitmap_CreateEx"));
    g_api.BitmapFillRect = reinterpret_cast<decltype(&FPDFBitmap_FillRect)>(get("FPDFBitmap_FillRect"));
    g_api.RenderPageBitmap = reinterpret_cast<decltype(&FPDF_RenderPageBitmap)>(get("FPDF_RenderPageBitmap"));
    g_api.BitmapDestroy = reinterpret_cast<decltype(&FPDFBitmap_Destroy)>(get("FPDFBitmap_Destroy"));
    g_api.LoadCustomDocument =
        reinterpret_cast<decltype(&FPDF_LoadCustomDocument)>(get("FPDF_LoadCustomDocument"));
    g_api.GetPageSizeByIndexF =
        reinterpret_cast<decltype(&FPDF_GetPageSizeByIndexF)>(get("FPDF_GetPageSizeByIndexF"));
    g_api.TextLoadPage = reinterpret_cast<decltype(&FPDFText_LoadPage)>(get("FPDFText_LoadPage"));
    g_api.TextClosePage = reinterpret_cast<decltype(&FPDFText_ClosePage)>(get("FPDFText_ClosePage"));
    g_api.TextCountChars = reinterpret_cast<decltype(&FPDFText_CountChars)>(get("FPDFText_CountChars"));
    g_api.TextGetCharBox = reinterpret_cast<decltype(&FPDFText_GetCharBox)>(get("FPDFText_GetCharBox"));
    g_api.TextGetCharIndexAtPos =
        reinterpret_cast<decltype(&FPDFText_GetCharIndexAtPos)>(get("FPDFText_GetCharIndexAtPos"));
    g_api.TextGetText = reinterpret_cast<decltype(&FPDFText_GetText)>(get("FPDFText_GetText"));
    g_api.TextCountRects = reinterpret_cast<decltype(&FPDFText_CountRects)>(get("FPDFText_CountRects"));
    g_api.TextGetRect = reinterpret_cast<decltype(&FPDFText_GetRect)>(get("FPDFText_GetRect"));
    g_api.TextFindStart = reinterpret_cast<decltype(&FPDFText_FindStart)>(get("FPDFText_FindStart"));
    g_api.TextFindNext = reinterpret_cast<decltype(&FPDFText_FindNext)>(get("FPDFText_FindNext"));
    g_api.TextGetSchResultIndex =
        reinterpret_cast<decltype(&FPDFText_GetSchResultIndex)>(get("FPDFText_GetSchResultIndex"));
    g_api.TextGetSchCount = reinterpret_cast<decltype(&FPDFText_GetSchCount)>(get("FPDFText_GetSchCount"));
    g_api.TextFindClose = reinterpret_cast<decltype(&FPDFText_FindClose)>(get("FPDFText_FindClose"));

    if (!g_api.InitLibrary || !g_api.LoadDocument || !g_api.CloseDocument || !g_api.GetPageCount
        || !g_api.LoadPage || !g_api.ClosePage || !g_api.GetPageWidth || !g_api.GetPageHeight
        || !g_api.BitmapCreateEx || !g_api.BitmapFillRect || !g_api.RenderPageBitmap || !g_api.BitmapDestroy) {
#ifdef Q_OS_WIN
        FreeLibrary(g_api.lib);
#else
        dlclose(g_api.lib);
#endif
        g_api.lib = nullptr;
        return false;
    }

    g_api.InitLibrary();
    return true;
}

// Feeds PDFium directly from a memory-mapped file. FPDF_LoadDocument() copies
// the whole file into the private heap (tens of MB for converted decks).
struct MappedPdfFile
{
    QFile file;
    uchar* data = nullptr;
    qint64 size = 0;
    FPDF_FILEACCESS access{};

    static int getBlock(void* param, unsigned long position, unsigned char* buffer,
                        unsigned long size)
    {
        auto* self = static_cast<MappedPdfFile*>(param);
        if (!self->data || position >= static_cast<unsigned long>(self->size))
            return 0;
        const qint64 avail = self->size - static_cast<qint64>(position);
        const unsigned long n = static_cast<unsigned long>(qMin<qint64>(size, avail));
        if (n == 0)
            return 0;
        std::memcpy(buffer, self->data + position, n);
        return 1;
    }

    bool open(const QString& path)
    {
        file.setFileName(path);
        if (!file.open(QIODevice::ReadOnly))
            return false;
        size = file.size();
        if (size <= 0 || size > 0xFFFFFFFFLL)
            return false;
        data = file.map(0, size);
        if (!data)
            return false;
        access.m_FileLen = static_cast<unsigned long>(size);
        access.m_GetBlock = &MappedPdfFile::getBlock;
        access.m_Param = this;
        return true;
    }
};

// One page; renders lazily into a DPI-aware cached bitmap and supports text
// selection (drag / Ctrl+A) + copy (Ctrl+C or context menu) via PDFium's text
// layer, plus Ctrl+F search through SearchableWidget.
class PdfPageWidget : public QWidget, public SearchableWidget
{
public:
    PdfPageWidget(std::shared_ptr<void> doc, int index, QSizeF pageSize, double scale,
                  QWidget* parent = nullptr)
        : QWidget(parent), m_doc(std::move(doc)), m_index(index), m_pageSize(pageSize)
    {
        // Selection needs keyboard focus for Ctrl+C / Ctrl+A; the I-beam cursor
        // signals the page text is selectable like a regular document.
        setFocusPolicy(Qt::ClickFocus);
        setCursor(Qt::IBeamCursor);
        setScale(scale);
    }

    ~PdfPageWidget() override
    {
        releaseTextPage();
    }

    // Invoked before a selection is started so other pages drop theirs.
    std::function<void(PdfPageWidget*)> onSelectionStarted;

    void setScale(double scale)
    {
        m_scale = scale;
        m_cache = QImage();
        setFixedSize((m_pageSize * scale).toSize());
        update();
    }

    void clearSelection()
    {
        if (m_anchor < 0 && m_cursor < 0)
            return;
        m_anchor = m_cursor = -1;
        m_selecting = false;
        update();
    }

    // Drops the rendered page bitmap; it is re-rendered on the next paint.
    void dropCache() { m_cache = QImage(); }

    // --- SearchableWidget (Ctrl+F) ---
    int countMatches(const QString& query) override
    {
        m_findMatches.clear();
        if (query.isEmpty() || !g_api.TextFindStart || !g_api.TextFindNext
            || !g_api.TextGetSchResultIndex || !g_api.TextGetSchCount || !g_api.TextFindClose)
            return 0;
        FPDF_TEXTPAGE tp = textPage();
        if (!tp)
            return 0;
        // PDFium's search pattern is a UTF-16LE string, not NUL-terminated
        // (the length is part of the API contract), so pass the string data.
        const std::u16string wide = query.toStdU16String();
        FPDF_SCHHANDLE search = g_api.TextFindStart(
            tp, reinterpret_cast<FPDF_WIDESTRING>(wide.c_str()), 0, 0);
        if (!search)
            return 0;
        while (g_api.TextFindNext(search)) {
            const int start = g_api.TextGetSchResultIndex(search);
            const int count = g_api.TextGetSchCount(search);
            if (start < 0 || count <= 0)
                break; // safety: never spin on a broken result
            m_findMatches.emplace_back(start, count);
            if (m_findMatches.size() >= 10000)
                break;
        }
        g_api.TextFindClose(search);
        return int(m_findMatches.size());
    }

    void showMatch(int index) override
    {
        if (index < 0 || index >= int(m_findMatches.size()))
            return;
        const auto& match = m_findMatches[size_t(index)];
        m_selecting = false;
        m_anchor = match.first;
        m_cursor = match.first + match.second - 1;
        update();
    }

    QRect matchRect(int index) const override
    {
        if (index < 0 || index >= int(m_findMatches.size()) || !m_textPage
            || !g_api.TextCountRects || !g_api.TextGetRect)
            return {};
        const auto& match = m_findMatches[size_t(index)];
        const int rects = g_api.TextCountRects(m_textPage, match.first, match.second);
        QRectF bounds;
        for (int i = 0; i < rects; ++i) {
            double l = 0, t = 0, r = 0, b = 0;
            if (!g_api.TextGetRect(m_textPage, i, &l, &t, &r, &b))
                continue;
            const QRectF rc(l * m_scale, (m_pageSize.height() - t) * m_scale,
                            (r - l) * m_scale, (t - b) * m_scale);
            bounds = bounds.isNull() ? rc : bounds.united(rc);
        }
        return bounds.toAlignedRect();
    }

    void clearMatches() override
    {
        m_findMatches.clear();
        if (m_anchor >= 0 || m_cursor >= 0) {
            m_anchor = m_cursor = -1;
            m_selecting = false;
            update();
        }
    }

protected:
    bool event(QEvent* e) override
    {
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
        // Moving the window to a screen with another scale factor must
        // re-render at the new physical resolution instead of resampling the
        // cached bitmap.
        if (e->type() == QEvent::DevicePixelRatioChange) {
            m_cache = QImage();
            update();
        }
#endif
        return QWidget::event(e);
    }

    void paintEvent(QPaintEvent*) override
    {
        const qreal dpr = devicePixelRatioF();
        if (m_cache.isNull() || m_cache.devicePixelRatio() != dpr)
            render(dpr);
        QPainter p(this);
        if (!m_cache.isNull())
            p.drawImage(0, 0, m_cache);
        paintSelection(&p);
    }

    void mousePressEvent(QMouseEvent* e) override
    {
        if (e->button() != Qt::LeftButton) {
            QWidget::mousePressEvent(e);
            return;
        }
        setFocus(Qt::MouseFocusReason);
        const int idx = textCharIndexAt(e->position(), true);
        if (idx < 0) {
            if (onSelectionStarted)
                onSelectionStarted(this);
            clearSelection();
            e->accept();
            return;
        }
        if (onSelectionStarted)
            onSelectionStarted(this);
        m_selecting = true;
        m_anchor = idx;
        m_cursor = idx;
        update();
        e->accept();
    }

    void mouseMoveEvent(QMouseEvent* e) override
    {
        if (!m_selecting) {
            QWidget::mouseMoveEvent(e);
            return;
        }
        const int idx = textCharIndexAt(e->position(), false);
        if (idx >= 0 && idx != m_cursor) {
            m_cursor = idx;
            update();
        }
        e->accept();
    }

    void mouseReleaseEvent(QMouseEvent* e) override
    {
        if (e->button() != Qt::LeftButton || !m_selecting) {
            QWidget::mouseReleaseEvent(e);
            return;
        }
        m_selecting = false;
        if (m_anchor == m_cursor) {
            // A plain click without dragging collapses the selection.
            m_anchor = m_cursor = -1;
            update();
        }
        e->accept();
    }

    void keyPressEvent(QKeyEvent* e) override
    {
        if (e->matches(QKeySequence::Copy)) {
            copySelection();
            e->accept();
            return;
        }
        if (e->matches(QKeySequence::SelectAll)) {
            selectAll();
            e->accept();
            return;
        }
        QWidget::keyPressEvent(e);
    }

    void contextMenuEvent(QContextMenuEvent* e) override
    {
        QMenu menu(this);
        QAction* copy = menu.addAction(
            Translation::get(QStringLiteral("ViewerText_Copy"), QStringLiteral("复制")));
        copy->setEnabled(hasSelection());
        QAction* selectAllAction = menu.addAction(
            Translation::get(QStringLiteral("ViewerText_SelectAll"), QStringLiteral("全选")));
        QAction* chosen = menu.exec(e->globalPos());
        if (chosen == copy)
            copySelection();
        else if (chosen == selectAllAction)
            selectAll();
    }

private:
    void render(qreal dpr)
    {
        const int lw = width();
        const int lh = height();
        if (lw <= 0 || lh <= 0 || !m_doc)
            return;

        // Render at device-pixel resolution and tag the image with the DPR so
        // it maps 1:1 to physical pixels on scaled displays (125%/150%);
        // rendering at logical size and letting Qt upscale looks blurry.
        const int pw = qMax(1, qRound(lw * dpr));
        const int ph = qMax(1, qRound(lh * dpr));
        QImage image(pw, ph, QImage::Format_ARGB32);
        image.setDevicePixelRatio(dpr);
        image.fill(Qt::white);

        FPDF_PAGE page = g_api.LoadPage(static_cast<FPDF_DOCUMENT>(m_doc.get()), m_index);
        if (!page) {
            m_cache = image;
            return;
        }

        FPDF_BITMAP bmp = g_api.BitmapCreateEx(pw, ph, FPDFBitmap_BGRA, image.bits(),
                                               int(image.bytesPerLine()));
        if (bmp) {
            g_api.BitmapFillRect(bmp, 0, 0, pw, ph, 0xFFFFFFFF);
            g_api.RenderPageBitmap(bmp, page, 0, 0, pw, ph, 0, FPDF_ANNOT);
            g_api.BitmapDestroy(bmp);
        }
        g_api.ClosePage(page);
        m_cache = image;
    }

    // Loads the FPDF_PAGE + FPDF_TEXTPAGE pair lazily on first selection use;
    // they stay alive until the widget is destroyed (before m_doc releases).
    FPDF_TEXTPAGE textPage()
    {
        if (m_textLoaded)
            return m_textPage;
        m_textLoaded = true;
        if (!g_api.TextLoadPage || !g_api.TextClosePage || !m_doc)
            return nullptr;
        m_page = g_api.LoadPage(static_cast<FPDF_DOCUMENT>(m_doc.get()), m_index);
        if (!m_page)
            return nullptr;
        m_textPage = g_api.TextLoadPage(m_page);
        if (!m_textPage) {
            g_api.ClosePage(m_page);
            m_page = nullptr;
        }
        return m_textPage;
    }

    void releaseTextPage()
    {
        if (m_textPage && g_api.TextClosePage)
            g_api.TextClosePage(m_textPage);
        if (m_page)
            g_api.ClosePage(m_page);
        m_textPage = nullptr;
        m_page = nullptr;
    }

    QPointF toPage(const QPointF& widgetPos) const
    {
        // PDF user space has its origin at the bottom-left, y pointing up.
        return QPointF(widgetPos.x() / m_scale, m_pageSize.height() - widgetPos.y() / m_scale);
    }

    // Nearest character to pos; *dist2 receives the squared distance in points.
    int nearestCharIndex(FPDF_TEXTPAGE tp, const QPointF& pos, qreal* dist2) const
    {
        const int count = g_api.TextCountChars(tp);
        int best = -1;
        qreal bestDist = std::numeric_limits<qreal>::max();
        for (int i = 0; i < count; ++i) {
            double l = 0, r = 0, b = 0, t = 0;
            if (!g_api.TextGetCharBox(tp, i, &l, &r, &b, &t))
                continue;
            if (!(r > l) || !(t > b))
                continue;
            const qreal dx = pos.x() < l ? l - pos.x() : (pos.x() > r ? pos.x() - r : 0);
            const qreal dy = pos.y() < b ? b - pos.y() : (pos.y() > t ? pos.y() - t : 0);
            const qreal d = dx * dx + dy * dy;
            if (d < bestDist) {
                bestDist = d;
                best = i;
            }
        }
        if (dist2)
            *dist2 = bestDist;
        return best;
    }

    int textCharIndexAt(const QPointF& widgetPos, bool press)
    {
        FPDF_TEXTPAGE tp = textPage();
        if (!tp || !g_api.TextGetCharIndexAtPos)
            return -1;
        if (g_api.TextCountChars(tp) <= 0)
            return -1;
        const QPointF pos = toPage(widgetPos);
        const qreal tol = qMax(2.0, 3.0 / qMax(0.01, m_scale));
        const int idx = g_api.TextGetCharIndexAtPos(tp, pos.x(), pos.y(), tol, tol);
        if (idx >= 0)
            return idx;
        // Fall back to the closest glyph so drags between lines keep working;
        // a press only snaps when it is close to actual text (clicks on blank
        // areas or images collapse the selection instead).
        qreal dist2 = 0;
        const int nearest = nearestCharIndex(tp, pos, &dist2);
        if (nearest < 0)
            return -1;
        if (press) {
            const qreal maxDist = 24.0 / qMax(0.01, m_scale);
            if (dist2 > maxDist * maxDist)
                return -1;
        }
        return nearest;
    }

    bool hasSelection() const
    {
        return m_anchor >= 0 && m_cursor >= 0 && m_anchor != m_cursor;
    }

    int selectionStart() const { return qMin(m_anchor, m_cursor); }
    int selectionEnd() const { return qMax(m_anchor, m_cursor); }

    QString selectedText() const
    {
        if (!hasSelection() || !m_textPage || !g_api.TextGetText)
            return {};
        const int start = selectionStart();
        const int count = selectionEnd() - start + 1;
        std::vector<unsigned short> buf(size_t(count) + 1, 0);
        const int written = g_api.TextGetText(m_textPage, start, count, buf.data());
        if (written <= 1)
            return {};
        qsizetype len = written - 1; // count includes the trailing NUL
        while (len > 0 && buf[size_t(len) - 1] == 0)
            --len;
        return QString::fromUtf16(reinterpret_cast<const char16_t*>(buf.data()), len);
    }

    void copySelection()
    {
        const QString text = selectedText();
        if (!text.isEmpty())
            QGuiApplication::clipboard()->setText(text);
    }

    void selectAll()
    {
        FPDF_TEXTPAGE tp = textPage();
        if (!tp)
            return;
        const int count = g_api.TextCountChars(tp);
        if (count <= 0)
            return;
        if (onSelectionStarted)
            onSelectionStarted(this);
        m_selecting = false;
        m_anchor = 0;
        m_cursor = count - 1;
        update();
    }

    void paintSelection(QPainter* p)
    {
        if (!hasSelection() || !m_textPage || !g_api.TextCountRects || !g_api.TextGetRect)
            return;
        const int start = selectionStart();
        const int rects = g_api.TextCountRects(m_textPage, start, selectionEnd() - start + 1);
        if (rects <= 0)
            return;
        p->save();
        p->setPen(Qt::NoPen);
        p->setBrush(QColor(0, 120, 215, 90));
        for (int i = 0; i < rects; ++i) {
            double l = 0, t = 0, r = 0, b = 0;
            if (!g_api.TextGetRect(m_textPage, i, &l, &t, &r, &b))
                continue;
            const QRectF rect(l * m_scale, (m_pageSize.height() - t) * m_scale,
                              (r - l) * m_scale, (t - b) * m_scale);
            if (rect.isValid())
                p->drawRect(rect);
        }
        p->restore();
    }

    std::shared_ptr<void> m_doc;
    int m_index;
    QSizeF m_pageSize;
    double m_scale = 1.0;
    QImage m_cache;

    FPDF_PAGE m_page = nullptr;
    FPDF_TEXTPAGE m_textPage = nullptr;
    bool m_textLoaded = false;
    bool m_selecting = false;
    int m_anchor = -1;
    int m_cursor = -1;
    std::vector<std::pair<int, int>> m_findMatches; // (char index, length)
};

class ZoomScrollArea : public QScrollArea
{
public:
    std::function<void(double)> onZoom;

protected:
    void wheelEvent(QWheelEvent* e) override
    {
        if ((e->modifiers() & Qt::ControlModifier) && onZoom) {
            onZoom(e->angleDelta().y() > 0 ? 1.2 : 1.0 / 1.2);
            e->accept();
            return;
        }
        QScrollArea::wheelEvent(e);
    }
};

} // namespace

PdfViewer::PdfViewer(std::function<void()> onDocumentReleased)
    : m_onDocumentReleased(std::move(onDocumentReleased))
{
}

bool PdfViewer::canHandle(const QString& path)
{
    const QFileInfo info(path);
    return info.isFile() && info.suffix().compare(QLatin1String("pdf"), Qt::CaseInsensitive) == 0;
}

void PdfViewer::prepare(const QString& path, ViewerContext& ctx)
{
    Q_UNUSED(path);
    ctx.preferredSize = QSize(900, 700);
}

void PdfViewer::load(const QString& path)
{
    if (!ensureLoaded())
        throw std::runtime_error("pdfium library unavailable");

    // Map the file instead of FPDF_LoadDocument(), which copies the whole
    // file (tens of MB for converted decks) into the private heap.
    auto mapped = std::make_shared<MappedPdfFile>();
    FPDF_DOCUMENT doc = nullptr;
    if (g_api.LoadCustomDocument && mapped->open(path))
        doc = g_api.LoadCustomDocument(&mapped->access, nullptr);
    if (!doc) {
        mapped.reset();
        const QByteArray utf8 = path.toUtf8();
        doc = g_api.LoadDocument(utf8.constData(), nullptr);
    }
    if (!doc)
        throw std::runtime_error("cannot open pdf");
    const auto onReleased = m_onDocumentReleased;
    // The mapping must outlive the document, so the deleter keeps it alive
    // until after FPDF_CloseDocument().
    m_doc = std::shared_ptr<void>(doc, [onReleased, mapped](void* d) {
        if (d)
            g_api.CloseDocument(static_cast<FPDF_DOCUMENT>(d));
        if (onReleased)
            onReleased();
    });

    const int count = g_api.GetPageCount(doc);
    m_pageSizes.reserve(count);
    for (int i = 0; i < count; ++i) {
        // Page-size lookup without instantiating every page keeps large decks fast.
        if (g_api.GetPageSizeByIndexF) {
            FS_SIZEF size{};
            if (g_api.GetPageSizeByIndexF(doc, i, &size) && size.width > 0 && size.height > 0) {
                m_pageSizes.append(QSizeF(size.width, size.height));
                continue;
            }
        }
        FPDF_PAGE page = g_api.LoadPage(doc, i);
        if (page) {
            m_pageSizes.append(QSizeF(g_api.GetPageWidth(page), g_api.GetPageHeight(page)));
            g_api.ClosePage(page);
        } else {
            m_pageSizes.append(QSizeF(612, 792)); // US Letter fallback
        }
    }
}

QWidget* PdfViewer::createWidget(const QString& path, ViewerContext& ctx)
{
    Q_UNUSED(path);

    auto* scroll = new ZoomScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setStyleSheet(QStringLiteral("QScrollArea { border: none; background: #404040; }"));

    auto* container = new QWidget;
    auto* layout = new QVBoxLayout(container);
    layout->setContentsMargins(12, 12, 12, 12);
    layout->setSpacing(8);
    layout->setAlignment(Qt::AlignHCenter | Qt::AlignTop);

    double maxWidth = 1;
    for (const QSizeF& s : m_pageSizes)
        maxWidth = qMax(maxWidth, s.width());
    auto scale = std::make_shared<double>(qMax(0.1, (ctx.preferredSize.width() - 36) / maxWidth));

    QVector<PdfPageWidget*> pages;
    pages.reserve(m_pageSizes.size());
    for (int i = 0; i < m_pageSizes.size(); ++i) {
        auto* page = new PdfPageWidget(m_doc, i, m_pageSizes[i], *scale);
        layout->addWidget(page);
        pages.append(page);
    }
    // Only one page keeps a selection at a time.
    for (PdfPageWidget* p : pages) {
        p->onSelectionStarted = [pages](PdfPageWidget* who) {
            for (PdfPageWidget* q : pages) {
                if (q != who)
                    q->clearSelection();
            }
        };
    }
    scroll->setWidget(container);

    // Keep rendered bitmaps only for pages near the viewport; a long deck
    // scrolled end-to-end would otherwise retain tens of MB of stale images.
    QObject::connect(scroll->verticalScrollBar(), &QScrollBar::valueChanged, scroll,
                     [scroll, pages](int) {
                         const QRect viewport = scroll->viewport()->rect();
                         const QRect keep =
                             viewport.adjusted(0, -viewport.height(), 0, viewport.height());
                         for (PdfPageWidget* p : pages) {
                             const QRect r(p->mapTo(scroll->viewport(), QPoint(0, 0)), p->size());
                             if (!keep.intersects(r))
                                 p->dropCache();
                         }
                     });

    scroll->onZoom = [pages, scale](double factor) {
        *scale = qBound(0.1, *scale * factor, 8.0);
        for (PdfPageWidget* p : pages)
            p->setScale(*scale);
    };

    return scroll;
}

void PdfViewer::cleanup()
{
    // Page widgets hold their own shared reference; the document closes when
    // the last page widget is destroyed.
    m_doc.reset();
    m_pageSizes.clear();
}
