#pragma once

#include "viewers/IViewer.h"

// Markdown preview: QTextDocument::setMarkdown renders to styled HTML which
// is then shown in an embedded WebView2 pane (QTextBrowser fallback).
// Registered ahead of TextViewer so .md files get the rendered view.
class MarkdownViewer : public IViewer
{
public:
    int priority() const override { return 65; }
    bool canHandle(const QString& path) override;
    void prepare(const QString& path, ViewerContext& ctx) override;
    void load(const QString& path) override;
    QWidget* createWidget(const QString& path, ViewerContext& ctx) override;

private:
    QString m_html;
};
