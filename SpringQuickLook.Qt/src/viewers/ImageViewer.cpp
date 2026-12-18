#include "viewers/ImageViewer.h"

#include "viewers/ApngDecoder.h"

#include <QBuffer>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QLabel>
#include <QMouseEvent>
#include <QMovie>
#include <QPainter>
#include <QSet>
#include <QSvgRenderer>
#include <QTimer>
#include <QTransform>
#include <QWheelEvent>

#ifdef Q_OS_WIN
#include <windows.h>
#include <wincodec.h>
#include <propvarutil.h>
#endif

#include <stdexcept>
#include <utility>

namespace {

const QSet<QString>& imageExtensions()
{
    static const QSet<QString> exts = {
        QStringLiteral("png"), QStringLiteral("jpg"), QStringLiteral("jpeg"),
        QStringLiteral("bmp"), QStringLiteral("gif"), QStringLiteral("ico"),
        QStringLiteral("svg"), QStringLiteral("webp"), QStringLiteral("tif"),
        QStringLiteral("tiff"), QStringLiteral("avif"), QStringLiteral("jfif"),
        QStringLiteral("apng"), QStringLiteral("cur"), QStringLiteral("heic"),
        QStringLiteral("heif"),
    };
    return exts;
}

// Windows Imaging Component fallback for formats Qt lacks plugins for
// (webp/avif/heic via installed system codecs). Dependency-free.
QImage wicDecode(const QString& path)
{
#ifdef Q_OS_WIN
    IWICImagingFactory* factory = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_IWICImagingFactory, reinterpret_cast<void**>(&factory));
    if (FAILED(hr) || !factory)
        return {};

    QImage result;
    IWICBitmapDecoder* decoder = nullptr;
    hr = factory->CreateDecoderFromFilename(path.toStdWString().c_str(), nullptr, GENERIC_READ,
                                            WICDecodeMetadataCacheOnLoad, &decoder);
    if (SUCCEEDED(hr) && decoder) {
        IWICBitmapFrameDecode* frame = nullptr;
        if (SUCCEEDED(decoder->GetFrame(0, &frame)) && frame) {
            // WIC decoders ignore EXIF orientation; QImageReader applies it via
            // setAutoTransform, so the fallback path must apply it explicitly.
            UINT exifOrientation = 1;
            IWICMetadataQueryReader* query = nullptr;
            if (SUCCEEDED(frame->GetMetadataQueryReader(&query)) && query) {
                static const wchar_t* const kOrientationPaths[] = {
                    L"/app1/ifd/{ushort=274}",
                    L"/ifd/{ushort=274}",
                    L"/{ushort=274}",
                };
                for (const wchar_t* prop : kOrientationPaths) {
                    PROPVARIANT var;
                    PropVariantInit(&var);
                    const HRESULT qhr = query->GetMetadataByName(prop, &var);
                    if (SUCCEEDED(qhr) && var.vt == VT_UI2) {
                        exifOrientation = var.uiVal;
                        PropVariantClear(&var);
                        break;
                    }
                    PropVariantClear(&var);
                }
                query->Release();
            }

            IWICFormatConverter* converter = nullptr;
            if (SUCCEEDED(factory->CreateFormatConverter(&converter)) && converter) {
                if (SUCCEEDED(converter->Initialize(frame, GUID_WICPixelFormat32bppBGRA,
                                                    WICBitmapDitherTypeNone, nullptr, 0.0,
                                                    WICBitmapPaletteTypeCustom))) {
                    UINT w = 0, h = 0;
                    converter->GetSize(&w, &h);
                    if (w > 0 && h > 0) {
                        QImage img(int(w), int(h), QImage::Format_ARGB32);
                        if (SUCCEEDED(converter->CopyPixels(nullptr, w * 4, w * h * 4, img.bits()))) {
                            switch (exifOrientation) {
                            case 2: result = img.mirrored(true, false); break;
                            case 3: result = img.transformed(QTransform().rotate(180)); break;
                            case 4: result = img.mirrored(false, true); break;
                            case 5: result = img.transformed(QTransform().rotate(90)).mirrored(true, false); break;
                            case 6: result = img.transformed(QTransform().rotate(90)); break;
                            case 7: result = img.transformed(QTransform().rotate(270)).mirrored(true, false); break;
                            case 8: result = img.transformed(QTransform().rotate(270)); break;
                            default: result = img; break;
                            }
                        }
                    }
                }
                converter->Release();
            }
            frame->Release();
        }
        decoder->Release();
    }
    factory->Release();
    return result;
#else
    Q_UNUSED(path);
    return {};
#endif
}

// Zoomable / pannable image canvas. Supports multi-frame APNG playback on a
// single widget so zoom/pan state survives animation.
class ImageCanvas : public QWidget
{
public:
    ImageCanvas(QVector<QImage> frames, QVector<int> delaysMs, QWidget* parent = nullptr)
        : QWidget(parent), m_frames(std::move(frames)), m_delaysMs(std::move(delaysMs))
    {
        if (m_frames.isEmpty())
            m_frames.append(QImage());
        if (m_delaysMs.size() != m_frames.size())
            m_delaysMs = QVector<int>(m_frames.size(), 0);
        m_imageSize = m_frames.first().size();

        setCursor(Qt::OpenHandCursor);
        setFocusPolicy(Qt::StrongFocus);

        if (m_frames.size() > 1) {
            m_timer = new QTimer(this);
            m_timer->setSingleShot(true);
            connect(m_timer, &QTimer::timeout, this, [this] {
                m_frameIndex = (m_frameIndex + 1) % m_frames.size();
                update();
                const int delay = m_delaysMs.value(m_frameIndex, 100);
                m_timer->start(qMax(10, delay));
            });
            m_timer->start(qMax(10, m_delaysMs.value(0, 100)));
        }
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.fillRect(rect(), QColor(0x20, 0x20, 0x20));
        p.setRenderHint(QPainter::SmoothPixmapTransform);

        const QImage& img = m_frames[m_frameIndex];
        const double scale = currentScale();
        const QSizeF drawSize(m_imageSize.width() * scale, m_imageSize.height() * scale);
        const QPointF topLeft((width() - drawSize.width()) / 2 + m_offset.x(),
                              (height() - drawSize.height()) / 2 + m_offset.y());
        p.drawImage(QRectF(topLeft, drawSize), img);
    }

    void wheelEvent(QWheelEvent* e) override
    {
        const double oldScale = currentScale();
        const double factor = e->angleDelta().y() > 0 ? 1.25 : 0.8;
        const double newScale = qBound(0.02, oldScale * factor, 60.0);

        // Keep the point under the cursor stationary while zooming.
        const QPointF center(width() / 2.0, height() / 2.0);
        const QPointF cursor = e->position();
        m_offset = cursor - center - (cursor - center - m_offset) * (newScale / oldScale);
        m_scale = newScale;
        m_fit = false;
        update();
    }

    void mousePressEvent(QMouseEvent* e) override
    {
        if (e->button() == Qt::LeftButton) {
            m_panning = true;
            m_lastPos = e->position().toPoint();
            setCursor(Qt::ClosedHandCursor);
        }
    }

    void mouseMoveEvent(QMouseEvent* e) override
    {
        if (m_panning) {
            const QPoint now = e->position().toPoint();
            m_offset += now - m_lastPos;
            m_lastPos = now;
            m_fit = false;
            update();
        }
    }

    void mouseReleaseEvent(QMouseEvent*) override
    {
        m_panning = false;
        setCursor(Qt::OpenHandCursor);
    }

    void mouseDoubleClickEvent(QMouseEvent*) override
    {
        m_fit = !m_fit;
        if (!m_fit)
            m_scale = 1.0;
        m_offset = QPointF(0, 0);
        update();
    }

private:
    double currentScale() const
    {
        if (m_fit)
            return qMin(double(width()) / m_imageSize.width(),
                        double(height()) / m_imageSize.height());
        return m_scale;
    }

    QVector<QImage> m_frames;
    QVector<int> m_delaysMs;
    int m_frameIndex = 0;
    QSize m_imageSize;
    QTimer* m_timer = nullptr;
    double m_scale = 1.0;
    QPointF m_offset{0, 0};
    bool m_fit = true;
    bool m_panning = false;
    QPoint m_lastPos;
};

} // namespace

bool ImageViewer::canHandle(const QString& path)
{
    const QFileInfo info(path);
    return info.isFile() && imageExtensions().contains(info.suffix().toLower());
}

void ImageViewer::prepare(const QString& path, ViewerContext& ctx)
{
    // Header-only size read: cheap enough for the GUI thread.
    QImageReader reader(path);
    const QSize size = reader.size();
    if (size.isValid())
        ctx.preferredSize = size;
    ctx.fullWindowDragging = true;
}

void ImageViewer::load(const QString& path)
{
    const QString suffix = QFileInfo(path).suffix().toLower();

    // Animated PNG: decode all frames up front (apng extension or animated
    // png). Static PNGs skip this path cheaply via the header-only probe.
    if (suffix == QLatin1String("gif") || suffix == QLatin1String("png")
        || suffix == QLatin1String("apng")) {
        if (isApng(path)) {
            ApngResult apng = decodeApng(path);
            if (apng.valid && !apng.frames.isEmpty()) {
                m_frames = std::move(apng.frames);
                m_delaysMs = std::move(apng.delaysMs);
                m_image = m_frames.first();
                m_imageSize = m_image.size();
                return;
            }
        }
    }

    if (suffix == QLatin1String("gif")) {
        QFile f(path);
        if (f.open(QIODevice::ReadOnly))
            m_movieBytes = f.readAll();
    }

    if (suffix == QLatin1String("svg")) {
        QSvgRenderer renderer(path);
        if (!renderer.isValid())
            throw std::runtime_error("invalid svg");
        QSize size = renderer.defaultSize();
        if (size.isEmpty())
            size = QSize(800, 600);
        m_image = QImage(size * 2, QImage::Format_ARGB32);
        m_image.fill(Qt::transparent);
        QPainter p(&m_image);
        renderer.render(&p);
    } else {
        QImageReader reader(path);
        reader.setAutoTransform(true);
        m_image = reader.read();
        if (m_image.isNull())
            m_image = wicDecode(path); // system codec fallback (webp/avif/heic)
        if (m_image.isNull())
            throw std::runtime_error("unsupported image format");
    }
    m_imageSize = m_image.size();
}

QWidget* ImageViewer::createWidget(const QString& path, ViewerContext& ctx)
{
    Q_UNUSED(path);
    ctx.preferredSize = m_imageSize;

    if (!m_movieBytes.isEmpty()) {
        auto* label = new QLabel;
        label->setAlignment(Qt::AlignCenter);
        label->setStyleSheet(QStringLiteral("background: #202020;"));
        auto* buffer = new QBuffer(label);
        buffer->setData(m_movieBytes);
        buffer->open(QIODevice::ReadOnly);
        auto* movie = new QMovie(buffer);
        movie->setCacheMode(QMovie::CacheAll);
        label->setMovie(movie);
        movie->start();
        return label;
    }

    QVector<QImage> frames = m_frames;
    if (frames.isEmpty())
        frames.append(m_image);
    return new ImageCanvas(std::move(frames), m_delaysMs);
}