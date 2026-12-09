#pragma once

#include "viewers/IViewer.h"

#include <QUrl>

// HTML preview: hosted in an embedded WebView2 pane navigating to the real
// file:// URL (so relative CSS/images resolve); the QTextBrowser fallback
// shows the raw markup when the runtime is unavailable.
class HtmlViewer : public IViewer
{
public:
    int priority() const override { return 65; }
    bool canHandle(const QString& path) override;
    void prepare(const QString& path, ViewerContext& ctx) override;
    void load(const QString& path) override;
    QWidget* createWidget(const QString& path, ViewerContext& ctx) override;

private:
    QString m_fallbackHtml;
    QUrl m_fileUrl;
};
