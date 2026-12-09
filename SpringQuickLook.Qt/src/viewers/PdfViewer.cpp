#include "viewers/PdfViewer.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QPainter>
#include <QScrollArea>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <pdfium/fpdfview.h>

#include <windows.h>

#include <functional>
#include <stdexcept>
#include <utility>

namespace {

struct PdfiumApi
{
    HMODULE lib = nullptr;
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
};

PdfiumApi g_api;

// Loaded on first PDF preview only; kept resident afterwards (re-init is costly).
bool ensureLoaded()
{
    if (g_api.lib)
        return true;

    const QString dll = QCoreApplication::applicationDirPath() + QStringLiteral("/pdfium.dll");
    g_api.lib = LoadLibraryW(dll.toStdWString().c_str());
    if (!g_api.lib)
        return false;

    const auto get = [](const char* name) { return GetProcAddress(g_api.lib, name); };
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

    if (!g_api.InitLibrary || !g_api.LoadDocument || !g_api.CloseDocument || !g_api.GetPageCount
        || !g_api.LoadPage || !g_api.ClosePage || !g_api.GetPageWidth || !g_api.GetPageHeight
        || !g_api.BitmapCreateEx || !g_api.BitmapFillRect || !g_api.RenderPageBitmap || !g_api.BitmapDestroy) {
        FreeLibrary(g_api.lib);
        g_api.lib = nullptr;
        return false;
    }

    g_api.InitLibrary();
    return true;
}

// One page; renders into a cached QImage on first paint.
class PdfPageWidget : public QWidget
{
public:
    PdfPageWidget(std::shared_ptr<void> doc, int index, QSizeF pageSize, double scale,
                  QWidget* parent = nullptr)
        : QWidget(parent), m_doc(std::move(doc)), m_index(index), m_pageSize(pageSize)
    {
        setScale(scale);
    }

    void setScale(double scale)
    {
        m_scale = scale;
        m_cache = QImage();
        setFixedSize((m_pageSize * scale).toSize());
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        if (m_cache.isNull())
            render();
        QPainter p(this);
        if (!m_cache.isNull())
            p.drawImage(0, 0, m_cache);
    }

private:
    void render()
    {
        const int w = width();
        const int h = height();
        if (w <= 0 || h <= 0 || !m_doc)
            return;

        m_cache = QImage(w, h, QImage::Format_ARGB32);
        m_cache.fill(Qt::white);

        FPDF_PAGE page = g_api.LoadPage(static_cast<FPDF_DOCUMENT>(m_doc.get()), m_index);
        if (!page)
            return;

        FPDF_BITMAP bmp = g_api.BitmapCreateEx(w, h, FPDFBitmap_BGRA, m_cache.bits(),
                                               int(m_cache.bytesPerLine()));
        if (bmp) {
            g_api.BitmapFillRect(bmp, 0, 0, w, h, 0xFFFFFFFF);
            g_api.RenderPageBitmap(bmp, page, 0, 0, w, h, 0, FPDF_ANNOT);
            g_api.BitmapDestroy(bmp);
        }
        g_api.ClosePage(page);
    }

    std::shared_ptr<void> m_doc;
    int m_index;
    QSizeF m_pageSize;
    double m_scale = 1.0;
    QImage m_cache;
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
        throw std::runtime_error("pdfium.dll unavailable");

    const QByteArray utf8 = path.toUtf8();
    FPDF_DOCUMENT doc = g_api.LoadDocument(utf8.constData(), nullptr);
    if (!doc)
        throw std::runtime_error("cannot open pdf");
    const auto onReleased = m_onDocumentReleased;
    m_doc = std::shared_ptr<void>(doc, [onReleased](void* d) {
        if (d)
            g_api.CloseDocument(static_cast<FPDF_DOCUMENT>(d));
        if (onReleased)
            onReleased();
    });

    const int count = g_api.GetPageCount(doc);
    m_pageSizes.reserve(count);
    for (int i = 0; i < count; ++i) {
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
    scroll->setWidget(container);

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