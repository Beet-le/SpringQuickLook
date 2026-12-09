#pragma once

#include "viewers/IViewer.h"

// Plain-text viewer with line numbers and encoding detection
// (BOM / UTF-8 / system ANSI), equivalent to the C# TextViewer basics.
// Syntax highlighting is deferred (KSyntaxHighlighting not installed).
class TextViewer : public IViewer
{
public:
    int priority() const override { return 60; }
    bool canHandle(const QString& path) override;
    void prepare(const QString& path, ViewerContext& ctx) override;
    void load(const QString& path) override;
    QWidget* createWidget(const QString& path, ViewerContext& ctx) override;

private:
    QString m_text;
};