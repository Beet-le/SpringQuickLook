#pragma once

#include "viewers/IViewer.h"

#include <QSizeF>
#include <QVector>

#include <functional>
#include <memory>

// PDF viewer backed by PDFium, loaded dynamically on first use (memory-first).
// Pages render lazily on first paint; Ctrl+wheel zooms.
class PdfViewer : public IViewer
{
public:
    explicit PdfViewer(std::function<void()> onDocumentReleased = {});
    int priority() const override { return 100; }
    bool canHandle(const QString& path) override;
    void prepare(const QString& path, ViewerContext& ctx) override;
    void load(const QString& path) override;
    QWidget* createWidget(const QString& path, ViewerContext& ctx) override;
    void cleanup() override;

private:
    // Shared so page widgets can outlive the viewer's own reference safely.
    std::shared_ptr<void> m_doc;
    QVector<QSizeF> m_pageSizes; // in PDF points (1/72 inch)
    std::function<void()> m_onDocumentReleased;
};