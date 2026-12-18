#pragma once

#include "viewers/IViewer.h"

// Video/audio viewer. Windows builds a minimal DirectShow filter graph with
// bundled LAV filters; other platforms use Qt Multimedia (FFmpeg backend).
// Playback errors are reported inside the player pane.
class VideoViewer : public IViewer
{
public:
    int priority() const override { return 80; }
    bool canHandle(const QString& path) override;
    void prepare(const QString& path, ViewerContext& ctx) override;
    QWidget* createWidget(const QString& path, ViewerContext& ctx) override;
};