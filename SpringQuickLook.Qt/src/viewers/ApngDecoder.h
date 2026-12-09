#pragma once

#include <QImage>
#include <QString>
#include <QVector>

// Animated PNG result: decoded RGBA frames plus per-frame delays.
struct ApngResult {
    QVector<QImage> frames;
    QVector<int> delaysMs;
    bool valid = false;
};

// Dependency-free APNG decoder (stands in for libapng). Uses Qt's public
// qUncompress (zlib) for inflation. Supports 8-bit gray/RGB/palette/alpha
// color types with full scanline unfiltering and frame composition.
ApngResult decodeApng(const QString& path);

// Returns true if the PNG file contains an acTL chunk (i.e. is animated).
bool isApng(const QString& path);