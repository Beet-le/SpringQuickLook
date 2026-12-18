#pragma once

#include <QUrl>
#include <QWidget>

#include <memory>

struct WvState;

// Embeds a browser engine into a Qt widget: Microsoft Edge WebView2 through a
// native child HWND on Windows, Qt WebEngine on other platforms (when built
// with it). A Qt-own QTextBrowser renders the same HTML immediately (and
// permanently when the engine is missing), so the preview never shows a blank
// pane.
class WebViewHost : public QWidget
{
public:
    // fallbackHtml is shown instantly by the QTextBrowser fallback; when
    // navigateUrl is valid WebView2 loads that URL, otherwise it renders
    // fallbackHtml through NavigateToString.
    WebViewHost(const QString& fallbackHtml, const QUrl& navigateUrl = QUrl(),
                QWidget* parent = nullptr);
    ~WebViewHost() override;

protected:
    void resizeEvent(QResizeEvent* e) override;

private:
    void startInit();
    void applyBounds();
    void hideFallback();

    QString m_fallbackHtml;
    QUrl m_navigateUrl;
    std::shared_ptr<WvState> m_state;
    QWidget* m_fallback = nullptr;
    void* m_hostHwnd = nullptr;
    bool m_initStarted = false;
};
