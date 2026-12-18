#include "viewers/WebViewHost.h"

#include <QDir>
#include <QFileInfo>
#include <QResizeEvent>
#include <QStandardPaths>
#include <QTextBrowser>
#include <QVBoxLayout>

#ifdef Q_OS_WIN
#include <windows.h>
#include <wrl/client.h>

#include <WebView2.h>

#include <functional>
#include <string>

using Microsoft::WRL::ComPtr;
#else
#ifdef SQR_HAS_WEBENGINE
#include <QWebEngineSettings>
#include <QWebEngineView>
#endif
#endif

#ifdef Q_OS_WIN

struct WvState {
    bool alive = true;
    HWND hostHwnd = nullptr;
    ComPtr<ICoreWebView2Environment> env;
    ComPtr<ICoreWebView2Controller> controller;
    ComPtr<ICoreWebView2> webview;
};

namespace {

using EnvCallback = std::function<void(HRESULT, ICoreWebView2Environment*)>;
using CtrlCallback = std::function<void(HRESULT, ICoreWebView2Controller*)>;

class EnvHandler : public ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler
{
public:
    explicit EnvHandler(EnvCallback cb) : m_cb(std::move(cb)) {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override
    {
        if (!ppv)
            return E_POINTER;
        if (riid == IID_IUnknown
            || riid == IID_ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler) {
            *ppv = this;
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&m_ref); }
    ULONG STDMETHODCALLTYPE Release() override
    {
        const ULONG refs = InterlockedDecrement(&m_ref);
        if (refs == 0)
            delete this;
        return refs;
    }
    HRESULT STDMETHODCALLTYPE Invoke(HRESULT result, ICoreWebView2Environment* env) override
    {
        if (m_cb) {
            auto cb = std::move(m_cb);
            m_cb = nullptr;
            cb(result, env);
        }
        return S_OK;
    }

private:
    LONG m_ref = 1;
    EnvCallback m_cb;
};

class CtrlHandler : public ICoreWebView2CreateCoreWebView2ControllerCompletedHandler
{
public:
    explicit CtrlHandler(CtrlCallback cb) : m_cb(std::move(cb)) {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override
    {
        if (!ppv)
            return E_POINTER;
        if (riid == IID_IUnknown
            || riid == IID_ICoreWebView2CreateCoreWebView2ControllerCompletedHandler) {
            *ppv = this;
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&m_ref); }
    ULONG STDMETHODCALLTYPE Release() override
    {
        const ULONG refs = InterlockedDecrement(&m_ref);
        if (refs == 0)
            delete this;
        return refs;
    }
    HRESULT STDMETHODCALLTYPE Invoke(HRESULT result, ICoreWebView2Controller* controller) override
    {
        if (m_cb) {
            auto cb = std::move(m_cb);
            m_cb = nullptr;
            cb(result, controller);
        }
        return S_OK;
    }

private:
    LONG m_ref = 1;
    CtrlCallback m_cb;
};

using CreateEnvFn = HRESULT(STDMETHODCALLTYPE*)(PCWSTR, PCWSTR,
    ICoreWebView2EnvironmentOptions*,
    ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler*);

CreateEnvFn resolveCreateEnv()
{
    static CreateEnvFn fn = []() -> CreateEnvFn {
        if (!LoadLibraryW(L"WebView2Loader.dll"))
            return nullptr;
        return reinterpret_cast<CreateEnvFn>(
            GetProcAddress(GetModuleHandleW(L"WebView2Loader.dll"),
                           "CreateCoreWebView2EnvironmentWithOptions"));
    }();
    return fn;
}

QString userDataFolder()
{
    QString base = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if (base.isEmpty())
        base = QDir::tempPath() + QStringLiteral("/SpringQuickLook.Qt");
    return base + QStringLiteral("/WebView2");
}

} // namespace
#else
// Other platforms embed Qt WebEngine when the build provides it; the
// QTextBrowser fallback stays behind it and is hidden once loading succeeds.
struct WvState {};
#endif

WebViewHost::WebViewHost(const QString& fallbackHtml, const QUrl& navigateUrl, QWidget* parent)
    : QWidget(parent), m_fallbackHtml(fallbackHtml), m_navigateUrl(navigateUrl)
{
#ifdef Q_OS_WIN
    setAttribute(Qt::WA_NativeWindow);
    setAttribute(Qt::WA_DontCreateNativeAncestors);
#endif

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    m_fallback = new QTextBrowser(this);
    auto* browser = qobject_cast<QTextBrowser*>(m_fallback);
    browser->setOpenExternalLinks(true);
    browser->setFrameShape(QFrame::NoFrame);
    if (navigateUrl.isValid())
        browser->setSearchPaths({QFileInfo(navigateUrl.toLocalFile()).absolutePath()});
    browser->setHtml(m_fallbackHtml);
    layout->addWidget(m_fallback);

    m_state = std::make_shared<WvState>();
    startInit();
}

WebViewHost::~WebViewHost()
{
#ifdef Q_OS_WIN
    if (m_state) {
        m_state->alive = false;
        if (m_state->controller)
            m_state->controller->Close();
        if (m_state->webview)
            m_state->webview.Reset();
        if (m_state->controller)
            m_state->controller.Reset();
        m_state->env.Reset();
    }
    if (m_hostHwnd) {
        DestroyWindow(reinterpret_cast<HWND>(m_hostHwnd));
        m_hostHwnd = nullptr;
    }
#endif
}

void WebViewHost::resizeEvent(QResizeEvent* e)
{
    QWidget::resizeEvent(e);
    applyBounds();
}

void WebViewHost::startInit()
{
#ifdef Q_OS_WIN
    if (m_initStarted)
        return;
    m_initStarted = true;

    CreateEnvFn createEnv = resolveCreateEnv();
    if (!createEnv) {
        // WebView2 runtime absent: the QTextBrowser fallback stays visible.
        return;
    }

    QDir().mkpath(userDataFolder());
    const std::wstring userData = QDir::toNativeSeparators(userDataFolder()).toStdWString();

    auto state = m_state;
    EnvHandler* handler = new EnvHandler([this, state](HRESULT hr, ICoreWebView2Environment* env) {
        if (!state->alive)
            return;
        if (FAILED(hr) || !env)
            return;
        state->env = env;

        const HWND parent = reinterpret_cast<HWND>(winId());
        const qreal dpr = devicePixelRatioF();
        const int pw = qMax(1, int(width() * dpr));
        const int ph = qMax(1, int(height() * dpr));
        state->hostHwnd = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE, 0, 0,
                                          pw, ph, parent, nullptr,
                                          GetModuleHandleW(nullptr), nullptr);
        if (!state->hostHwnd)
            return;
        m_hostHwnd = state->hostHwnd;

        env->CreateCoreWebView2Controller(
            state->hostHwnd,
            new CtrlHandler([this, state](HRESULT hr2, ICoreWebView2Controller* controller) {
                if (!state->alive) {
                    if (controller)
                        controller->Close();
                    return;
                }
                if (FAILED(hr2) || !controller)
                    return;
                state->controller = controller;
                controller->get_CoreWebView2(&state->webview);
                applyBounds();
                controller->put_IsVisible(TRUE);
                if (state->webview) {
                    if (m_navigateUrl.isValid()) {
                        state->webview->Navigate(m_navigateUrl.toString().toStdWString().c_str());
                    } else {
                        state->webview->NavigateToString(m_fallbackHtml.toStdWString().c_str());
                    }
                }
                hideFallback();
            }));
    });

    const HRESULT hr = createEnv(nullptr, userData.c_str(), nullptr, handler);
    if (FAILED(hr))
        handler->Release();
#else
#ifdef SQR_HAS_WEBENGINE
    if (m_initStarted)
        return;
    m_initStarted = true;

    auto* layout = static_cast<QVBoxLayout*>(this->layout());
    auto* view = new QWebEngineView(this);
    // Local HTML must be able to load sibling resources (css/img/js) and
    // remote assets (mirrors WebView2's local-file behaviour).
    view->settings()->setAttribute(QWebEngineSettings::LocalContentCanAccessFileUrls, true);
    view->settings()->setAttribute(QWebEngineSettings::LocalContentCanAccessRemoteUrls, true);
    // Keep the QTextBrowser fallback visible until the page really renders:
    // a failed load or missing renderer process then leaves a readable page.
    view->hide();
    layout->addWidget(view);

    connect(view, &QWebEngineView::loadFinished, this, [this, view](bool ok) {
        if (ok) {
            view->show();
            hideFallback();
        } else {
            view->hide();
            view->deleteLater();
        }
    });
    if (m_navigateUrl.isValid())
        view->load(m_navigateUrl);
    else
        view->setHtml(m_fallbackHtml);
#endif // SQR_HAS_WEBENGINE
#endif
}

void WebViewHost::applyBounds()
{
#ifdef Q_OS_WIN
    if (!m_hostHwnd)
        return;
    const qreal dpr = devicePixelRatioF();
    const int pw = qMax(1, int(width() * dpr));
    const int ph = qMax(1, int(height() * dpr));
    MoveWindow(reinterpret_cast<HWND>(m_hostHwnd), 0, 0, pw, ph, TRUE);
    if (m_state && m_state->controller) {
        RECT rc{0, 0, pw, ph};
        m_state->controller->put_Bounds(rc);
    }
#endif
}

void WebViewHost::hideFallback()
{
    if (m_fallback)
        m_fallback->hide();
}
