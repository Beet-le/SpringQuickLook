#include <QtGlobal>

#ifdef Q_OS_WIN

#include "viewers/VideoViewer.h"

#include "app/Settings.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QImage>
#include <QLabel>
#include <QPainter>
#include <QResizeEvent>
#include <QSet>
#include <QSlider>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <windows.h>
#include <dshow.h>
#include <dvdmedia.h>

#include <atomic>
#include <stdexcept>
#include <thread>
#include <vector>

namespace {

// Append-only trace for diagnosing the DirectShow graph build.
void vlog(const QString& msg)
{
    QFile f(Settings::localDataPath() + QStringLiteral("video.log"));
    if (!f.open(QIODevice::WriteOnly | QIODevice::Append))
        return;
    f.write(QDateTime::currentDateTime().toString(Qt::ISODateWithMs).toUtf8());
    f.write(" ");
    f.write(msg.toUtf8());
    f.write("\n");
}

constexpr UINT WM_GRAPHNOTIFY = WM_APP + 1;

// qedit.h is no longer shipped with the SDK, so declare the grabber here.
// GUIDs come from the DirectShow sample grabber documentation.
DEFINE_GUID(CLSID_SampleGrabber, 0xC1F400A0, 0x3F08, 0x11d3, 0x9f, 0x0b, 0x00, 0x60, 0x08, 0x03,
            0x9e, 0x37);
DEFINE_GUID(CLSID_NullRenderer, 0xC1F400A4, 0x3F08, 0x11d3, 0x9f, 0x0b, 0x00, 0x60, 0x08, 0x03,
            0x9e, 0x37);
DEFINE_GUID(IID_ISampleGrabber, 0x6B652FFF, 0x11FE, 0x4fce, 0x92, 0xAD, 0x02, 0x66, 0xB5, 0xD7,
            0xB0, 0x76);

interface ISampleGrabber : public IUnknown
{
    virtual HRESULT STDMETHODCALLTYPE SetOneShot(BOOL oneShot) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetMediaType(const AM_MEDIA_TYPE* type) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetConnectedMediaType(AM_MEDIA_TYPE* type) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetBufferSamples(BOOL buffer) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetCurrentBuffer(long* size, long* buffer) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetCurrentSample(IMediaSample** sample) = 0;
    // Real signature takes ISampleGrabberCB*; unused here, the slot only
    // needs to exist so the vtable stays aligned with qedit.h.
    virtual HRESULT STDMETHODCALLTYPE SetCallback(IUnknown* callback, long method) = 0;
};

// LAV Filters CLSIDs (private deployment, same binaries as the C# plugin).
// {B98D13E7-...} is the LAV Splitter proper (IFileSourceFilter); the
// "LAV Splitter Source" variant does not expose that interface.
static const GUID kClsidLavSplitter = {0xB98D13E7, 0x55DB, 0x4385,
                                       {0xA3, 0x3D, 0x09, 0xFD, 0x1B, 0xA2, 0x63, 0x38}};
static const GUID kClsidLavVideo = {0xEE30215D, 0x164F, 0x4A92,
                                    {0xA4, 0xEB, 0x9D, 0x4C, 0x13, 0x39, 0x0F, 0x9F}};
static const GUID kClsidLavAudio = {0xE8E73B6B, 0x4CB3, 0x44A4,
                                    {0xBE, 0x99, 0x4F, 0x7B, 0xCB, 0x96, 0xE4, 0x91}};
static const GUID kIidClassFactory = {0x00000001, 0x0000, 0x0000,
                                      {0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};

// Windows ships no DirectShow H.264/HEVC decoder, so RenderFile alone fails
// with VFW_E_CANNOT_RENDER. Instantiate the bundled LAV filters through
// DllGetClassObject so no system registration is required.
IBaseFilter* createLavFilter(const wchar_t* file, const GUID& clsid)
{
    const QString path = QCoreApplication::applicationDirPath()
        + QStringLiteral("/LAVFilters-x64/") + QString::fromWCharArray(file);
    // Modules stay loaded for the process lifetime: filter COM objects can
    // outlive the graph, and unloading the .ax would pull their code away.
    static std::vector<HMODULE> modules;
    HMODULE mod = LoadLibraryExW(path.toStdWString().c_str(), nullptr,
                                 LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!mod)
        return nullptr;
    modules.push_back(mod);
    using GetClassObjectFn = HRESULT(STDAPICALLTYPE*)(REFCLSID, REFIID, LPVOID*);
    auto* getClassObject =
        reinterpret_cast<GetClassObjectFn>(GetProcAddress(mod, "DllGetClassObject"));
    if (!getClassObject)
        return nullptr;
    IClassFactory* factory = nullptr;
    if (FAILED(getClassObject(clsid, kIidClassFactory, reinterpret_cast<void**>(&factory)))
        || !factory)
        return nullptr;
    IBaseFilter* filter = nullptr;
    factory->CreateInstance(nullptr, IID_IBaseFilter, reinterpret_cast<void**>(&filter));
    factory->Release();
    return filter;
}

const QSet<QString>& mediaExtensions()
{
    static const QSet<QString> exts = {
        QStringLiteral("mp4"), QStringLiteral("mkv"), QStringLiteral("avi"),
        QStringLiteral("mov"), QStringLiteral("wmv"), QStringLiteral("flv"),
        QStringLiteral("webm"), QStringLiteral("m4v"), QStringLiteral("mpg"),
        QStringLiteral("mpeg"), QStringLiteral("ts"), QStringLiteral("m2ts"),
        QStringLiteral("mp3"), QStringLiteral("wav"), QStringLiteral("flac"),
        QStringLiteral("m4a"), QStringLiteral("aac"), QStringLiteral("ogg"),
        QStringLiteral("wma"),
    };
    return exts;
}

QString formatTime(LONGLONG hundredNs)
{
    const qint64 totalSec = hundredNs / 10000000;
    return QStringLiteral("%1:%2")
        .arg(totalSec / 60, 2, 10, QLatin1Char('0'))
        .arg(totalSec % 60, 2, 10, QLatin1Char('0'));
}

inline int clamp8(int v)
{
    return v < 0 ? 0 : (v > 255 ? 255 : v);
}

IPin* firstPin(IBaseFilter* filter, PIN_DIRECTION want)
{
    IPin* result = nullptr;
    if (IEnumPins* ep = nullptr; SUCCEEDED(filter->EnumPins(&ep)) && ep) {
        IPin* p = nullptr;
        while (ep->Next(1, &p, nullptr) == S_OK && p) {
            PIN_DIRECTION dir{};
            if (SUCCEEDED(p->QueryDirection(&dir)) && dir == want) {
                result = p;
                break;
            }
            p->Release();
        }
        ep->Release();
    }
    return result;
}

// Converts one raw decoder frame into an RGB image. Returns a null image for
// pixel formats this build does not understand.
QImage frameToImage(const BYTE* data, long length, int width, int height, int stride,
                    const GUID& subtype)
{
    if (!data || width <= 0 || height <= 0)
        return {};
    const qsizetype need = qsizetype(stride) * height;
    if (length < need || stride <= 0)
        return {};

    if (subtype == MEDIASUBTYPE_RGB32 || subtype == MEDIASUBTYPE_ARGB32) {
        QImage img(width, height, QImage::Format_RGB32);
        for (int y = 0; y < height; ++y) {
            memcpy(img.scanLine(y), data + qsizetype(y) * stride, qsizetype(width) * 4);
            // Decoders leave the 4th byte at zero; when Qt blits to the layered
            // window's premultiplied backing store an opaque alpha is required
            // or the frame composites at ~18 % over the acrylic background.
            auto* line = img.scanLine(y);
            for (int x = 0; x < width; ++x)
                line[x * 4 + 3] = 0xFF;
        }
        return img;
    }
    if (subtype == MEDIASUBTYPE_RGB24) {
        QImage img(width, height, QImage::Format_RGB888);
        for (int y = 0; y < height; ++y)
            memcpy(img.scanLine(y), data + qsizetype(y) * stride, qsizetype(width) * 3);
        return img;
    }
    if (subtype == MEDIASUBTYPE_YUY2) {
        QImage img(width, height, QImage::Format_RGB32);
        for (int y = 0; y < height; ++y) {
            const BYTE* row = data + qsizetype(y) * stride;
            auto* out = reinterpret_cast<QRgb*>(img.scanLine(y));
            for (int x = 0; x + 1 < width; x += 2) {
                const int y0 = row[0], u = row[1], y1 = row[2], v = row[3];
                row += 4;
                const int c0 = y0 - 16, c1 = y1 - 16, d = u - 128, e = v - 128;
                out[x] = qRgb(clamp8((298 * c0 + 409 * e + 128) >> 8),
                              clamp8((298 * c0 - 100 * d - 208 * e + 128) >> 8),
                              clamp8((298 * c0 + 516 * d + 128) >> 8));
                out[x + 1] = qRgb(clamp8((298 * c1 + 409 * e + 128) >> 8),
                                  clamp8((298 * c1 - 100 * d - 208 * e + 128) >> 8),
                                  clamp8((298 * c1 + 516 * d + 128) >> 8));
            }
        }
        return img;
    }
    if (subtype == MEDIASUBTYPE_NV12) {
        QImage img(width, height, QImage::Format_RGB32);
        const BYTE* yPlane = data;
        const BYTE* uvPlane = data + qsizetype(stride) * height;
        for (int y = 0; y < height; ++y) {
            const BYTE* yRow = yPlane + qsizetype(y) * stride;
            const BYTE* uvRow = uvPlane + qsizetype(y / 2) * stride;
            auto* out = reinterpret_cast<QRgb*>(img.scanLine(y));
            for (int x = 0; x < width; ++x) {
                const int c = int(yRow[x]) - 16;
                const int d = int(uvRow[(x / 2) * 2]) - 128;
                const int e = int(uvRow[(x / 2) * 2 + 1]) - 128;
                out[x] = qRgb(clamp8((298 * c + 409 * e + 128) >> 8),
                              clamp8((298 * c - 100 * d - 208 * e + 128) >> 8),
                              clamp8((298 * c + 516 * d + 128) >> 8));
            }
        }
        return img;
    }
    return {};
}

class VideoSurface : public QWidget
{
public:
    explicit VideoSurface(QWidget* parent = nullptr)
        : QWidget(parent)
    {
        setAutoFillBackground(false);
    }

    void setFrame(QImage frame)
    {
        m_frame = std::move(frame);
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.fillRect(rect(), Qt::black);
        if (m_frame.isNull())
            return;
        const QSize scaled = m_frame.size().scaled(size(), Qt::KeepAspectRatio);
        const QRect target(QPoint((width() - scaled.width()) / 2,
                                  (height() - scaled.height()) / 2),
                           scaled);
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        p.drawImage(target, m_frame);
    }

private:
    QImage m_frame;
};

class VideoPlayerWidget : public QWidget
{
public:
    explicit VideoPlayerWidget(const QString& path, QWidget* parent = nullptr)
        : QWidget(parent)
    {
        auto* layout = new QVBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(0);

        m_surface = new VideoSurface(this);
        m_surface->setMinimumHeight(120);
        layout->addWidget(m_surface, 1);

        auto* bar = new QWidget(this);
        bar->setFixedHeight(40);
        bar->setStyleSheet(QStringLiteral("background: #2b2b2b;"));
        auto* barLayout = new QHBoxLayout(bar);
        barLayout->setContentsMargins(8, 0, 8, 0);
        barLayout->setSpacing(8);

        QFont glyphFont(QStringLiteral("Segoe MDL2 Assets"));
        glyphFont.setPixelSize(14);

        m_playBtn = new QToolButton(bar);
        m_playBtn->setFont(glyphFont);
        m_playBtn->setText(glyphPlay());
        m_playBtn->setFixedSize(32, 28);
        m_playBtn->setStyleSheet(QStringLiteral(
            "QToolButton { color: #f0f0f0; background: transparent; border: none; }"));
        barLayout->addWidget(m_playBtn);

        m_slider = new QSlider(Qt::Horizontal, bar);
        m_slider->setRange(0, 1000);
        barLayout->addWidget(m_slider, 1);

        m_time = new QLabel(QStringLiteral("00:00 / 00:00"), bar);
        m_time->setStyleSheet(QStringLiteral("color: #d0d0d0;"));
        barLayout->addWidget(m_time);

        m_volume = new QSlider(Qt::Horizontal, bar);
        m_volume->setFixedWidth(80);
        m_volume->setRange(0, 100);
        m_volume->setValue(80);
        barLayout->addWidget(m_volume);

        layout->addWidget(bar);

        connect(m_playBtn, &QToolButton::clicked, this, [this] { togglePlay(); });
        connect(m_slider, &QSlider::sliderPressed, this, [this] { m_userSeeking = true; });
        connect(m_slider, &QSlider::sliderReleased, this, [this] {
            m_userSeeking = false;
            if (auto* seeking = m_seeking.load()) {
                const LONGLONG dur = m_duration.load();
                if (dur > 0) {
                    LONGLONG pos = LONGLONG(m_slider->value()) * dur / 1000;
                    seeking->SetPositions(&pos, AM_SEEKING_AbsolutePositioning,
                                          nullptr, AM_SEEKING_NoPositioning);
                }
            }
        });
        connect(m_volume, &QSlider::valueChanged, this, [this](int v) {
            if (auto* audio = m_audio.load())
                audio->put_Volume((v - 100) * 100);
        });

        m_timer.setInterval(100);
        connect(&m_timer, &QTimer::timeout, this, [this] {
            tickPlayback();
            updatePosition();
        });
        m_timer.start();

        m_renderTimer.setInterval(33);
        connect(&m_renderTimer, &QTimer::timeout, this, [this] { pumpFrame(); });
        m_renderTimer.start();

        // The graph must be built on an MTA thread: RenderFile talks to the
        // renderer through COM and deadlocks on a non-pumping GUI STA.
        m_notifyHwnd = reinterpret_cast<HWND>(winId());
        m_pendingPath = path;
        m_worker = std::thread([this] { graphThread(); });
    }

    ~VideoPlayerWidget() override { teardown(); }

protected:
    bool nativeEvent(const QByteArray& type, void* message, qintptr* result) override
    {
        if (type == "windows") {
            const MSG* msg = static_cast<MSG*>(message);
            if (msg->message == WM_GRAPHNOTIFY) {
                if (auto* ev = m_event.load()) {
                    long code = 0;
                    LONG_PTR p1 = 0, p2 = 0;
                    while (SUCCEEDED(ev->GetEvent(&code, &p1, &p2, 0))) {
                        ev->FreeEventParams(code, p1, p2);
                        if (code == EC_COMPLETE || code == EC_ERRORABORT) {
                            if (auto* control = m_control.load())
                                control->Pause();
                            m_playing.store(false);
                            m_playBtn->setText(glyphPlay());
                        }
                    }
                }
                *result = 0;
                return true;
            }
        }
        return QWidget::nativeEvent(type, message, result);
    }

private:
    static QString glyphPlay() { return QStringLiteral(""); }
    static QString glyphPause() { return QStringLiteral(""); }

    void graphThread()
    {
        const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        vlog(QStringLiteral("worker co hr=0x%1").arg(quint32(co), 8, 16, QLatin1Char('0')));
        const QString path = m_pendingPath;
        m_pendingPath.clear();
        if (!path.isEmpty()) {
            try {
                buildGraph(path);
            } catch (const std::exception& e) {
                vlog(QStringLiteral("build failed: %1").arg(QString::fromUtf8(e.what())));
                teardown();
                QMetaObject::invokeMethod(this, [this] { showPlaybackError(); },
                                          Qt::QueuedConnection);
            }
        }
        if (SUCCEEDED(co))
            CoUninitialize();
    }

    void showPlaybackError()
    {
        if (m_error)
            return;
        m_surface->hide();
        m_error = new QLabel(QStringLiteral("无法播放此文件"), this);
        m_error->setAlignment(Qt::AlignCenter);
        m_error->setStyleSheet(QStringLiteral("color: #d0d0d0; background: #000000;"));
        static_cast<QVBoxLayout*>(layout())->insertWidget(0, m_error, 1);
        m_playBtn->setEnabled(false);
        m_slider->setEnabled(false);
    }

    void buildGraph(const QString& path)
    {
        IGraphBuilder* graph = nullptr;
        HRESULT hr = CoCreateInstance(CLSID_FilterGraph, nullptr, CLSCTX_INPROC_SERVER,
                                      IID_IGraphBuilder, reinterpret_cast<void**>(&graph));
        vlog(QStringLiteral("graph hr=0x%1").arg(quint32(hr), 8, 16, QLatin1Char('0')));
        if (FAILED(hr) || !graph)
            throw std::runtime_error("DirectShow unavailable");

        // Video goes decoder -> sample grabber -> null renderer. Frames are
        // converted to QImage and painted by Qt, which avoids embedding native
        // renderer windows inside the layered preview window.
        IBaseFilter* grabberFilter = nullptr;
        hr = CoCreateInstance(CLSID_SampleGrabber, nullptr, CLSCTX_INPROC_SERVER,
                              IID_IBaseFilter, reinterpret_cast<void**>(&grabberFilter));
        if (FAILED(hr) || !grabberFilter) {
            graph->Release();
            throw std::runtime_error("sample grabber unavailable");
        }
        vlog(QStringLiteral("add grabber hr=0x%1")
                 .arg(quint32(graph->AddFilter(grabberFilter, L"SampleGrabber")), 8, 16,
                      QLatin1Char('0')));

        ISampleGrabber* grabber = nullptr;
        grabberFilter->QueryInterface(IID_ISampleGrabber, reinterpret_cast<void**>(&grabber));
        if (!grabber) {
            grabberFilter->Release();
            graph->Release();
            throw std::runtime_error("ISampleGrabber unavailable");
        }

        // Force RGB32 through the grabber so the graph builder must route
        // video through it; without a preferred type RenderFile can bypass it.
        AM_MEDIA_TYPE want{};
        want.majortype = MEDIATYPE_Video;
        want.subtype = MEDIASUBTYPE_RGB32;
        want.formattype = FORMAT_VideoInfo;
        grabber->SetMediaType(&want);

        // Prefer the bundled LAV splitter + decoders; fall back to whatever
        // system filters exist when LAV is missing or cannot open the file.
        HRESULT renderHr = E_FAIL;
        IBaseFilter* lavSource = createLavFilter(L"LAVSplitter.ax", kClsidLavSplitter);
        if (lavSource) {
            IFileSourceFilter* fileSource = nullptr;
            lavSource->QueryInterface(IID_IFileSourceFilter,
                                      reinterpret_cast<void**>(&fileSource));
            HRESULT loadHr = E_FAIL;
            if (fileSource) {
                loadHr = fileSource->Load(path.toStdWString().c_str(), nullptr);
                fileSource->Release();
            }
            vlog(QStringLiteral("lav load hr=0x%1")
                     .arg(quint32(loadHr), 8, 16, QLatin1Char('0')));
            if (SUCCEEDED(loadHr)) {
                graph->AddFilter(lavSource, L"LAVSplitter");
                if (IBaseFilter* v = createLavFilter(L"LAVVideo.ax", kClsidLavVideo)) {
                    graph->AddFilter(v, L"LAVVideo");
                    v->Release();
                }
                if (IBaseFilter* a = createLavFilter(L"LAVAudio.ax", kClsidLavAudio)) {
                    graph->AddFilter(a, L"LAVAudio");
                    a->Release();
                }
                // Render each splitter output pin (video/audio). Subtitle pins
                // may legitimately fail and must not abort the whole graph.
                if (IEnumPins* ep = nullptr; SUCCEEDED(lavSource->EnumPins(&ep)) && ep) {
                    IPin* p = nullptr;
                    while (ep->Next(1, &p, nullptr) == S_OK && p) {
                        PIN_DIRECTION dir{};
                        if (SUCCEEDED(p->QueryDirection(&dir)) && dir == PINDIR_OUTPUT) {
                            const HRESULT rh = graph->Render(p);
                            vlog(QStringLiteral("lav render pin hr=0x%1")
                                     .arg(quint32(rh), 8, 16, QLatin1Char('0')));
                            if (SUCCEEDED(rh))
                                renderHr = S_OK;
                        }
                        p->Release();
                    }
                    ep->Release();
                }
            }
            lavSource->Release();
        }
        if (FAILED(renderHr)) {
            renderHr = graph->RenderFile(path.toStdWString().c_str(), nullptr);
            vlog(QStringLiteral("renderfile hr=0x%1")
                     .arg(quint32(renderHr), 8, 16, QLatin1Char('0')));
        }
        if (FAILED(renderHr)) {
            grabber->Release();
            grabberFilter->Release();
            graph->Release();
            throw std::runtime_error("no decoder for this file (LAV and system filters failed)");
        }

        // Inspect the negotiated format to drive the conversion.
        AM_MEDIA_TYPE mt{};
        const HRESULT fmtHr = grabber->GetConnectedMediaType(&mt);
        vlog(QStringLiteral("media hr=0x%1 ftype=%2")
                 .arg(quint32(fmtHr), 8, 16, QLatin1Char('0'))
                 .arg(QString::number(mt.formattype.Data1, 16)));

        // Hide the default video renderer but keep it connected: it drives the
        // streaming clock. Preview frames come out of the sample grabber.
        if (IEnumFilters* ef = nullptr; SUCCEEDED(graph->EnumFilters(&ef)) && ef) {
            IBaseFilter* f = nullptr;
            IBaseFilter* videoRenderer = nullptr;
            while (ef->Next(1, &f, nullptr) == S_OK && f) {
                FILTER_INFO fi{};
                f->QueryFilterInfo(&fi);
                vlog(QStringLiteral("filter: %1").arg(QString::fromWCharArray(fi.achName)));
                if (fi.pGraph)
                    fi.pGraph->Release();
                bool hasVideoIn = false;
                bool hasOut = false;
                if (f != grabberFilter) {
                    if (IEnumPins* ep = nullptr; SUCCEEDED(f->EnumPins(&ep)) && ep) {
                        IPin* p = nullptr;
                        while (ep->Next(1, &p, nullptr) == S_OK && p) {
                            PIN_DIRECTION dir{};
                            if (SUCCEEDED(p->QueryDirection(&dir))) {
                                if (dir == PINDIR_OUTPUT) {
                                    hasOut = true;
                                } else {
                                    AM_MEDIA_TYPE cm{};
                                    if (SUCCEEDED(p->ConnectionMediaType(&cm))) {
                                        if (cm.majortype == MEDIATYPE_Video)
                                            hasVideoIn = true;
                                        if (cm.pbFormat)
                                            CoTaskMemFree(cm.pbFormat);
                                    }
                                }
                            }
                            p->Release();
                        }
                        ep->Release();
                    }
                }
                if (hasVideoIn && !hasOut) {
                    videoRenderer = f; // keep the reference for removal
                    break;
                }
                f->Release();
            }
            ef->Release();
            if (videoRenderer) {
                // Swap the DirectDraw-based "Video Renderer" (which cannot
                // start in this environment) for a null renderer, connected
                // with the explicit negotiated type (pin type enumeration of
                // the grabber output is empty, so plain Connect cannot work).
                IPin* gOut = firstPin(grabberFilter, PINDIR_OUTPUT);
                if (gOut) {
                    IPin* peer = nullptr;
                    if (SUCCEEDED(gOut->ConnectedTo(&peer)) && peer) {
                        vlog(QStringLiteral("grabberout disconnect hr=0x%1")
                                 .arg(quint32(gOut->Disconnect()), 8, 16,
                                      QLatin1Char('0')));
                        peer->Release();
                    }
                    vlog(QStringLiteral("removerenderer hr=0x%1")
                             .arg(quint32(graph->RemoveFilter(videoRenderer)), 8, 16,
                                  QLatin1Char('0')));
                    IBaseFilter* nullFilter = nullptr;
                    HRESULT coHr = CoCreateInstance(CLSID_NullRenderer, nullptr,
                                                    CLSCTX_INPROC_SERVER, IID_IBaseFilter,
                                                    reinterpret_cast<void**>(&nullFilter));
                    if (SUCCEEDED(coHr) && nullFilter) {
                        graph->AddFilter(nullFilter, L"NullRenderer");
                        IPin* nIn = firstPin(nullFilter, PINDIR_INPUT);
                        HRESULT ch = E_FAIL;
                        if (nIn && SUCCEEDED(fmtHr))
                            ch = graph->ConnectDirect(gOut, nIn, &mt);
                        vlog(QStringLiteral("connect null typed hr=0x%1")
                                 .arg(quint32(ch), 8, 16, QLatin1Char('0')));
                        if (nIn)
                            nIn->Release();
                        nullFilter->Release();
                    }
                    gOut->Release();
                }
                videoRenderer->Release();
            }
        }
        grabberFilter->Release();
        if (SUCCEEDED(fmtHr) && mt.pbFormat
            && (mt.formattype == FORMAT_VideoInfo || mt.formattype == FORMAT_VideoInfo2)) {
            BITMAPINFOHEADER bmi{};
            GUID subtype{};
            if (mt.formattype == FORMAT_VideoInfo) {
                const auto* vih = reinterpret_cast<VIDEOINFOHEADER*>(mt.pbFormat);
                bmi = vih->bmiHeader;
            } else {
                const auto* vih2 = reinterpret_cast<VIDEOINFOHEADER2*>(mt.pbFormat);
                bmi = vih2->bmiHeader;
            }
            subtype = mt.subtype;
            const int width = bmi.biWidth;
            const int height = qAbs(bmi.biHeight);
            m_width = width;
            m_height = height;
            m_stride = ((width * bmi.biBitCount + 31) / 32) * 4;
            m_subtype = subtype;
            vlog(QStringLiteral("format %1x%2 bits=%3 subtype=%4")
                     .arg(width)
                     .arg(height)
                     .arg(bmi.biBitCount)
                     .arg(QString::number(subtype.Data1, 16)));
        }
        if (mt.pbFormat)
            CoTaskMemFree(mt.pbFormat);

        // Keep a copy of the latest sample so pumpFrame can poll it: the
        // grabber callback is unreliable inside this capture-only chain.
        grabber->SetBufferSamples(TRUE);

        m_graph.store(graph);
        IMediaControl* control = nullptr;
        IMediaSeeking* seeking = nullptr;
        IBasicAudio* audio = nullptr;
        IMediaEventEx* ev = nullptr;
        IVideoWindow* vw = nullptr;
        graph->QueryInterface(IID_IMediaControl, reinterpret_cast<void**>(&control));
        graph->QueryInterface(IID_IMediaSeeking, reinterpret_cast<void**>(&seeking));
        graph->QueryInterface(IID_IBasicAudio, reinterpret_cast<void**>(&audio));
        graph->QueryInterface(IID_IMediaEventEx, reinterpret_cast<void**>(&ev));
        graph->QueryInterface(IID_IVideoWindow, reinterpret_cast<void**>(&vw));
        m_control.store(control);
        m_seeking.store(seeking);
        m_audio.store(audio);
        m_event.store(ev);
        m_grabber.store(grabber);
        if (vw) {
            vw->put_Visible(OAFALSE);
            vw->Release();
        }

        if (seeking) {
            seeking->SetTimeFormat(&TIME_FORMAT_MEDIA_TIME);
            LONGLONG dur = 0;
            seeking->GetDuration(&dur);
            m_duration.store(dur);
        }
        if (audio)
            audio->put_Volume(-2000); // 80 %
        if (ev)
            ev->SetNotifyWindow((OAHWND)m_notifyHwnd, WM_GRAPHNOTIFY, 0);

        // The filter graph normally picks the system clock implicitly, but a
        // capture-only chain can stall without an explicit sync source.
        if (IMediaFilter* mf = nullptr;
            SUCCEEDED(graph->QueryInterface(IID_IMediaFilter,
                                            reinterpret_cast<void**>(&mf)))
            && mf) {
            IReferenceClock* clock = nullptr;
            if (SUCCEEDED(CoCreateInstance(CLSID_SystemClock, nullptr, CLSCTX_INPROC_SERVER,
                                           IID_IReferenceClock,
                                           reinterpret_cast<void**>(&clock)))
                && clock) {
                vlog(QStringLiteral("setsync hr=0x%1")
                         .arg(quint32(mf->SetSyncSource(clock)), 8, 16, QLatin1Char('0')));
                clock->Release();
            }
            mf->Release();
        }

        if (control) {
            // A pull-mode source feeds a null renderer at full speed, so
            // running the graph drains the whole clip in milliseconds and
            // leaves the grabber with a blank buffer. Keep the graph paused
            // and advance it via seeking at a human rate instead.
            const HRESULT pauseHr = control->Pause();
            OAFilterState state = State_Stopped;
            const HRESULT stHr = control->GetState(2000, &state);
            vlog(QStringLiteral("pause hr=0x%1 state hr=0x%2 st=%3")
                     .arg(quint32(pauseHr), 8, 16, QLatin1Char('0'))
                     .arg(quint32(stHr), 8, 16, QLatin1Char('0'))
                     .arg(int(state)));
            m_playing.store(false);
            // Preview semantics: start playing as soon as the first frame exists.
            QMetaObject::invokeMethod(
                this,
                [this] {
                    m_playing.store(true);
                    m_playBtn->setText(glyphPause());
                },
                Qt::QueuedConnection);
        }
    }

    void tickPlayback()
    {
        if (!m_playing.load())
            return;
        auto* seeking = m_seeking.load();
        const LONGLONG dur = m_duration.load();
        if (!seeking || dur <= 0)
            return;
        LONGLONG pos = 0;
        if (FAILED(seeking->GetPositions(&pos, nullptr)))
            return;
        pos += 1000000; // one 100 ms tick in reference-time units
        if (pos >= dur)
            pos = 0; // loop the preview
        const HRESULT seekHr = seeking->SetPositions(&pos, AM_SEEKING_AbsolutePositioning, nullptr,
                                                     AM_SEEKING_NoPositioning);
        Q_UNUSED(seekHr);
    }

    void pumpFrame()
    {
        // The sample grabber's callback is never invoked in this environment,
        // but with SetBufferSamples(TRUE) GetCurrentBuffer always holds the
        // latest decoded frame, so poll it at display rate.
        auto* grabber = m_grabber.load();
        if (!grabber || m_width <= 0 || m_height <= 0)
            return;
        long size = 0;
        if (FAILED(grabber->GetCurrentBuffer(&size, nullptr)) || size <= 0)
            return;
        if (long(m_buf.size()) < size)
            m_buf.resize(size_t(size));
        if (FAILED(grabber->GetCurrentBuffer(&size, reinterpret_cast<long*>(m_buf.data()))))
            return;
        QImage img = frameToImage(m_buf.data(), size, m_width, m_height, m_stride, m_subtype);
        if (img.isNull())
            return;
        if (!m_loggedFrame) {
            m_loggedFrame = true;
            vlog(QStringLiteral("first frame %1 bytes %2x%3").arg(size).arg(m_width).arg(m_height));
        }
        m_surface->setFrame(std::move(img));
    }

    void teardown()
    {
        m_pendingPath.clear();
        if (m_worker.joinable() && m_worker.get_id() != std::this_thread::get_id())
            m_worker.join();
        m_timer.stop();
        m_renderTimer.stop();
        if (auto* grabber = m_grabber.exchange(nullptr))
            grabber->Release();
        if (auto* ev = m_event.exchange(nullptr)) {
            ev->SetNotifyWindow(0, 0, 0);
            ev->Release();
        }
        if (auto* control = m_control.exchange(nullptr)) {
            control->Stop();
            control->Release();
        }
        if (auto* audio = m_audio.exchange(nullptr))
            audio->Release();
        if (auto* seeking = m_seeking.exchange(nullptr))
            seeking->Release();
        if (auto* graph = m_graph.exchange(nullptr))
            graph->Release();
        m_buf.clear();
        m_duration.store(0);
        m_playing.store(false);
    }

    void togglePlay()
    {
        auto* control = m_control.load();
        auto* seeking = m_seeking.load();
        if (!control || !seeking)
            return;
        if (m_playing.load()) {
            m_playing.store(false);
            m_playBtn->setText(glyphPlay());
        } else {
            // Restart from the beginning when playback already reached the end.
            const LONGLONG dur = m_duration.load();
            LONGLONG pos = 0;
            if (dur > 0 && SUCCEEDED(seeking->GetPositions(&pos, nullptr))
                && pos >= dur - 1000000) {
                LONGLONG start = 0;
                seeking->SetPositions(&start, AM_SEEKING_AbsolutePositioning, nullptr,
                                      AM_SEEKING_NoPositioning);
            }
            m_playing.store(true);
            m_playBtn->setText(glyphPause());
        }
    }

    void updatePosition()
    {
        auto* seeking = m_seeking.load();
        const LONGLONG dur = m_duration.load();
        if (!seeking || m_userSeeking || dur <= 0)
            return;
        LONGLONG pos = 0;
        seeking->GetPositions(&pos, nullptr);
        m_slider->blockSignals(true);
        m_slider->setValue(int(pos * 1000 / dur));
        m_slider->blockSignals(false);
        m_time->setText(formatTime(pos) + QStringLiteral(" / ") + formatTime(dur));
    }

    VideoSurface* m_surface = nullptr;
    QLabel* m_error = nullptr;
    QToolButton* m_playBtn = nullptr;
    QSlider* m_slider = nullptr;
    QSlider* m_volume = nullptr;
    QLabel* m_time = nullptr;
    QTimer m_timer;
    QTimer m_renderTimer;

    HWND m_notifyHwnd = nullptr;
    QString m_pendingPath;
    std::thread m_worker;

    std::vector<unsigned char> m_buf;
    int m_width = 0;
    int m_height = 0;
    int m_stride = 0;
    GUID m_subtype{};

    std::atomic<IGraphBuilder*> m_graph{nullptr};
    std::atomic<IMediaControl*> m_control{nullptr};
    std::atomic<IMediaSeeking*> m_seeking{nullptr};
    std::atomic<IBasicAudio*> m_audio{nullptr};
    std::atomic<ISampleGrabber*> m_grabber{nullptr};
    std::atomic<IMediaEventEx*> m_event{nullptr};
    std::atomic<LONGLONG> m_duration{0};
    std::atomic<bool> m_playing{false};
    bool m_userSeeking = false;
    bool m_loggedFrame = false;
};

} // namespace

bool VideoViewer::canHandle(const QString& path)
{
    const QFileInfo info(path);
    return info.isFile() && mediaExtensions().contains(info.suffix().toLower());
}

void VideoViewer::prepare(const QString& path, ViewerContext& ctx)
{
    Q_UNUSED(path);
    ctx.preferredSize = QSize(900, 600);
}

QWidget* VideoViewer::createWidget(const QString& path, ViewerContext& ctx)
{
    Q_UNUSED(ctx);
    return new VideoPlayerWidget(path);
}

#else // !Q_OS_WIN

#include "viewers/VideoViewer.h"

#include <QAudioOutput>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QMediaPlayer>
#include <QSet>
#include <QSlider>
#include <QStyle>
#include <QToolButton>
#include <QUrl>
#include <QVideoWidget>
#include <QVBoxLayout>

namespace {

const QSet<QString>& mediaExtensions()
{
    static const QSet<QString> exts = {
        QStringLiteral("mp4"), QStringLiteral("mkv"), QStringLiteral("avi"),
        QStringLiteral("mov"), QStringLiteral("wmv"), QStringLiteral("flv"),
        QStringLiteral("webm"), QStringLiteral("m4v"), QStringLiteral("mpg"),
        QStringLiteral("mpeg"), QStringLiteral("ts"), QStringLiteral("m2ts"),
        QStringLiteral("mp3"), QStringLiteral("wav"), QStringLiteral("flac"),
        QStringLiteral("m4a"), QStringLiteral("aac"), QStringLiteral("ogg"),
        QStringLiteral("wma"),
    };
    return exts;
}

QString formatTime(qint64 ms)
{
    const qint64 totalSec = qMax<qint64>(0, ms) / 1000;
    return QStringLiteral("%1:%2")
        .arg(totalSec / 60, 2, 10, QLatin1Char('0'))
        .arg(totalSec % 60, 2, 10, QLatin1Char('0'));
}

// Qt Multimedia player mirroring the Windows DirectShow preview: autoplay
// loop, play/pause button, seek bar, volume and time readout.
class VideoPlayerWidget : public QWidget
{
public:
    explicit VideoPlayerWidget(const QString& path, QWidget* parent = nullptr)
        : QWidget(parent)
    {
        auto* layout = new QVBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(0);

        m_video = new QVideoWidget(this);
        m_video->setMinimumHeight(120);
        m_video->setStyleSheet(QStringLiteral("background: #000000;"));
        layout->addWidget(m_video, 1);

        auto* bar = new QWidget(this);
        bar->setObjectName(QStringLiteral("videoBar"));
        bar->setAttribute(Qt::WA_StyledBackground, true);
        bar->setFixedHeight(40);
        bar->setStyleSheet(QStringLiteral("QWidget#videoBar { background: #2b2b2b; }"));
        auto* barLayout = new QHBoxLayout(bar);
        barLayout->setContentsMargins(8, 0, 8, 0);
        barLayout->setSpacing(8);

        m_playBtn = new QToolButton(bar);
        m_playBtn->setIcon(style()->standardIcon(QStyle::SP_MediaPlay));
        m_playBtn->setFixedSize(32, 28);
        m_playBtn->setStyleSheet(QStringLiteral(
            "QToolButton { color: #f0f0f0; background: transparent; border: none; }"));
        barLayout->addWidget(m_playBtn);

        m_slider = new QSlider(Qt::Horizontal, bar);
        m_slider->setRange(0, 1000);
        barLayout->addWidget(m_slider, 1);

        m_time = new QLabel(QStringLiteral("00:00 / 00:00"), bar);
        m_time->setStyleSheet(QStringLiteral("color: #d0d0d0; background: transparent;"));
        barLayout->addWidget(m_time);

        m_volume = new QSlider(Qt::Horizontal, bar);
        m_volume->setFixedWidth(80);
        m_volume->setRange(0, 100);
        m_volume->setValue(80);
        barLayout->addWidget(m_volume);

        layout->addWidget(bar);

        m_player = new QMediaPlayer(this);
        m_audio = new QAudioOutput(this);
        m_player->setAudioOutput(m_audio);
        m_player->setVideoOutput(m_video);
        m_audio->setVolume(0.8f);

        connect(m_playBtn, &QToolButton::clicked, this, [this] { togglePlay(); });
        connect(m_slider, &QSlider::sliderPressed, this, [this] { m_userSeeking = true; });
        connect(m_slider, &QSlider::sliderReleased, this, [this] {
            m_userSeeking = false;
            if (m_duration > 0)
                m_player->setPosition(m_duration * m_slider->value() / 1000);
        });
        connect(m_volume, &QSlider::valueChanged, this, [this](int v) {
            m_audio->setVolume(v / 100.0f);
        });
        connect(m_player, &QMediaPlayer::durationChanged, this, [this](qint64 duration) {
            m_duration = duration;
            updateTimeLabel();
        });
        connect(m_player, &QMediaPlayer::positionChanged, this, [this](qint64 position) {
            m_position = position;
            if (!m_userSeeking && m_duration > 0) {
                m_slider->blockSignals(true);
                m_slider->setValue(int(position * 1000 / m_duration));
                m_slider->blockSignals(false);
            }
            updateTimeLabel();
        });
        connect(m_player, &QMediaPlayer::playbackStateChanged, this,
                [this](QMediaPlayer::PlaybackState state) {
                    m_playBtn->setIcon(style()->standardIcon(
                        state == QMediaPlayer::PlayingState ? QStyle::SP_MediaPause
                                                            : QStyle::SP_MediaPlay));
                });
        connect(m_player, &QMediaPlayer::errorOccurred, this,
                [this](QMediaPlayer::Error, const QString&) { showPlaybackError(); });

        m_player->setLoops(QMediaPlayer::Infinite);
        m_player->setSource(QUrl::fromLocalFile(path));
        // Preview semantics: start playing as soon as the first frame exists.
        m_player->play();
    }

    ~VideoPlayerWidget() override
    {
        m_player->stop();
    }

private:
    void updateTimeLabel()
    {
        m_time->setText(formatTime(m_position) + QStringLiteral(" / ")
                        + formatTime(m_duration));
    }

    void togglePlay()
    {
        if (m_player->playbackState() == QMediaPlayer::PlayingState) {
            m_player->pause();
        } else {
            m_player->play();
        }
    }

    void showPlaybackError()
    {
        if (m_error)
            return;
        m_video->hide();
        m_error = new QLabel(QStringLiteral("无法播放此文件"), this);
        m_error->setAlignment(Qt::AlignCenter);
        m_error->setStyleSheet(QStringLiteral("color: #d0d0d0; background: #000000;"));
        static_cast<QVBoxLayout*>(layout())->insertWidget(0, m_error, 1);
        m_playBtn->setEnabled(false);
        m_slider->setEnabled(false);
    }

    QVideoWidget* m_video = nullptr;
    QLabel* m_error = nullptr;
    QToolButton* m_playBtn = nullptr;
    QSlider* m_slider = nullptr;
    QSlider* m_volume = nullptr;
    QLabel* m_time = nullptr;
    QMediaPlayer* m_player = nullptr;
    QAudioOutput* m_audio = nullptr;
    qint64 m_duration = 0;
    qint64 m_position = 0;
    bool m_userSeeking = false;
};

} // namespace

bool VideoViewer::canHandle(const QString& path)
{
    const QFileInfo info(path);
    return info.isFile() && mediaExtensions().contains(info.suffix().toLower());
}

void VideoViewer::prepare(const QString& path, ViewerContext& ctx)
{
    Q_UNUSED(path);
    ctx.preferredSize = QSize(900, 600);
}

QWidget* VideoViewer::createWidget(const QString& path, ViewerContext& ctx)
{
    Q_UNUSED(ctx);
    return new VideoPlayerWidget(path);
}

#endif // Q_OS_WIN
