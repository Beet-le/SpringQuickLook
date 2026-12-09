#pragma once

#include "viewers/IViewer.h"

#include <QImage>
#include <QVector>

// Image viewer: QImageReader-backed (png/jpg/bmp/gif/ico/svg + installed
// image format plugins), wheel zoom, drag pan, double-click fit/100%.
// Animated GIFs play via QMovie; APNGs are decoded frame-by-frame by the
// built-in ApngDecoder. WebP/AVIF/HEIC fall back to WIC system codecs.
class ImageViewer : public IViewer
{
public:
    int priority() const override { return 90; }
    bool canHandle(const QString& path) override;
    void prepare(const QString& path, ViewerContext& ctx) override;
    void load(const QString& path) override;
    QWidget* createWidget(const QString& path, ViewerContext& ctx) override;

private:
    QImage m_image;
    QByteArray m_movieBytes; // non-empty for animated GIF
    QVector<QImage> m_frames; // non-empty for APNG
    QVector<int> m_delaysMs;
    QSize m_imageSize;
};