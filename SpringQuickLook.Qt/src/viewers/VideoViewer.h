#pragma once

#include "viewers/IViewer.h"

// Video/audio viewer using a minimal DirectShow filter graph (system codecs).
// Qt Multimedia is not installed, so DirectShow is the dependency-free path.
// Formats without a system decoder fall back to the InfoPanel.
class VideoViewer : public IViewer
{
public:
    int priority() const override { return 80; }
    bool canHandle(const QString& path) override;
    void prepare(const QString& path, ViewerContext& ctx) override;
    QWidget* createWidget(const QString& path, ViewerContext& ctx) override;
};