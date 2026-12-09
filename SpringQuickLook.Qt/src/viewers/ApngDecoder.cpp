#include "viewers/ApngDecoder.h"

#include <QFile>
#include <QtEndian>

namespace {

quint32 be32(const QByteArray& b, int o)
{
    return (quint32(quint8(b[o])) << 24) | (quint32(quint8(b[o + 1])) << 16)
        | (quint32(quint8(b[o + 2])) << 8) | quint32(quint8(b[o + 3]));
}

quint16 be16(const QByteArray& b, int o)
{
    return quint16((quint16(quint8(b[o])) << 8) | quint8(b[o + 1]));
}

uchar paeth(uchar a, uchar b, uchar c)
{
    const int p = int(a) + int(b) - int(c);
    const int pa = qAbs(p - int(a));
    const int pb = qAbs(p - int(b));
    const int pc = qAbs(p - int(c));
    if (pa <= pb && pa <= pc)
        return a;
    if (pb <= pc)
        return b;
    return c;
}

int channelsFor(int colorType)
{
    switch (colorType) {
    case 0: return 1; // gray
    case 2: return 3; // RGB
    case 3: return 1; // palette index
    case 4: return 2; // gray + alpha
    case 6: return 4; // RGBA
    default: return 0;
    }
}

// Remove PNG scanline filters in place; returns raw pixel bytes.
QByteArray unfilter(const QByteArray& filtered, int height, int rowBytes, int bpp)
{
    QByteArray out(height * rowBytes, Qt::Uninitialized);
    uchar* dstBase = reinterpret_cast<uchar*>(out.data());
    const uchar* srcBase = reinterpret_cast<const uchar*>(filtered.constData());

    for (int y = 0; y < height; ++y) {
        const int filter = srcBase[y * (rowBytes + 1)];
        const uchar* src = srcBase + y * (rowBytes + 1) + 1;
        uchar* dst = dstBase + y * rowBytes;
        const uchar* prev = y > 0 ? dstBase + (y - 1) * rowBytes : nullptr;
        for (int x = 0; x < rowBytes; ++x) {
            const uchar a = x >= bpp ? dst[x - bpp] : 0;
            const uchar b = prev ? prev[x] : 0;
            const uchar c = (prev && x >= bpp) ? prev[x - bpp] : 0;
            uchar val = src[x];
            switch (filter) {
            case 1: val = uchar(val + a); break;
            case 2: val = uchar(val + b); break;
            case 3: val = uchar(val + ((int(a) + int(b)) / 2)); break;
            case 4: val = uchar(val + paeth(a, b, c)); break;
            default: break;
            }
            dst[x] = val;
        }
    }
    return out;
}

QImage toRgba(const QByteArray& raw, int w, int h, int colorType,
              const QByteArray& plte, const QByteArray& trns)
{
    QImage img(w, h, QImage::Format_ARGB32);
    const int ch = channelsFor(colorType);
    const uchar* base = reinterpret_cast<const uchar*>(raw.constData());
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const uchar* px = base + (y * w + x) * ch;
            uchar r = 0, g = 0, b = 0, a = 255;
            switch (colorType) {
            case 0: r = g = b = px[0]; break;
            case 2: r = px[0]; g = px[1]; b = px[2]; break;
            case 3: {
                const int idx = px[0];
                if (idx * 3 + 2 < plte.size()) {
                    r = uchar(plte[idx * 3]);
                    g = uchar(plte[idx * 3 + 1]);
                    b = uchar(plte[idx * 3 + 2]);
                }
                if (idx < trns.size())
                    a = uchar(trns[idx]);
                break;
            }
            case 4: r = g = b = px[0]; a = px[1]; break;
            case 6: r = px[0]; g = px[1]; b = px[2]; a = px[3]; break;
            default: break;
            }
            img.setPixel(x, y, qRgba(r, g, b, a));
        }
    }
    return img;
}

QRgb blendOver(QRgb s, QRgb d)
{
    const int sa = qAlpha(s);
    const int da = qAlpha(d);
    if (sa == 255)
        return s;
    if (sa == 0)
        return d;
    const int outA = sa + da * (255 - sa) / 255;
    if (outA == 0)
        return qRgba(0, 0, 0, 0);
    const auto ch = [&](int sc, int dc) {
        return (sc * sa + dc * da * (255 - sa) / 255) / outA;
    };
    return qRgba(ch(qRed(s), qRed(d)), ch(qGreen(s), qGreen(d)),
                 ch(qBlue(s), qBlue(d)), outA);
}

struct Frame {
    quint32 width = 0, height = 0, xOffset = 0, yOffset = 0;
    quint16 delayNum = 0, delayDen = 100;
    quint8 disposeOp = 0, blendOp = 0;
    QByteArray compressed;
};

struct Chunk {
    QByteArray type;
    QByteArray data;
};

QVector<Chunk> readChunks(const QByteArray& file)
{
    QVector<Chunk> chunks;
    int p = 8; // skip PNG signature
    while (p + 8 <= file.size()) {
        const quint32 len = be32(file, p);
        const QByteArray type = file.mid(p + 4, 4);
        if (p + 12 + int(len) > file.size())
            break;
        chunks.append({type, file.mid(p + 8, int(len))});
        p += 12 + int(len);
        if (type == "IEND")
            break;
    }
    return chunks;
}

} // namespace

bool isApng(const QString& path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return false;
    // acTL must precede the first IDAT, so a bounded header window suffices.
    const QByteArray head = f.read(65536);
    if (head.size() < 8 || be32(head, 0) != 0x89504E47)
        return false;
    int p = 8;
    while (p + 8 <= head.size()) {
        const quint32 len = be32(head, p);
        const QByteArray type = head.mid(p + 4, 4);
        if (type == "acTL")
            return true;
        if (type == "IDAT" || type == "IEND")
            return false;
        if (p + 12 + int(len) > head.size())
            break; // next chunk header lies beyond the probe window
        p += 12 + int(len);
    }
    return false;
}

ApngResult decodeApng(const QString& path)
{
    ApngResult result;

    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return result;
    const QByteArray file = f.readAll();
    if (file.size() < 8 || be32(file, 0) != 0x89504E47)
        return result;

    const QVector<Chunk> chunks = readChunks(file);

    quint32 ihdrW = 0, ihdrH = 0;
    int bitDepth = 8, colorType = 6;
    QByteArray plte, trns, defaultData;
    QVector<Frame> frames;
    bool animated = false;

    for (const Chunk& c : chunks) {
        if (c.type == "IHDR" && c.data.size() >= 13) {
            ihdrW = be32(c.data, 0);
            ihdrH = be32(c.data, 4);
            bitDepth = quint8(c.data[8]);
            colorType = quint8(c.data[9]);
        } else if (c.type == "PLTE") {
            plte = c.data;
        } else if (c.type == "tRNS") {
            trns = c.data;
        } else if (c.type == "acTL") {
            animated = true;
        } else if (c.type == "fcTL" && c.data.size() >= 26) {
            Frame fr;
            fr.width = be32(c.data, 4);
            fr.height = be32(c.data, 8);
            fr.xOffset = be32(c.data, 12);
            fr.yOffset = be32(c.data, 16);
            fr.delayNum = be16(c.data, 20);
            fr.delayDen = be16(c.data, 22);
            fr.disposeOp = quint8(c.data[24]);
            fr.blendOp = quint8(c.data[25]);
            if (fr.delayDen == 0)
                fr.delayDen = 100;
            frames.append(fr);
        } else if (c.type == "IDAT") {
            if (frames.isEmpty())
                defaultData += c.data;
            else
                frames.last().compressed += c.data;
        } else if (c.type == "fdAT" && c.data.size() >= 4 && !frames.isEmpty()) {
            frames.last().compressed += c.data.mid(4); // skip sequence number
        }
    }

    if (!animated || frames.isEmpty() || bitDepth != 8 || ihdrW == 0 || ihdrH == 0)
        return result;
    const int ch = channelsFor(colorType);
    if (ch == 0)
        return result;
    if (frames.first().compressed.isEmpty() && !defaultData.isEmpty())
        frames.first().compressed = defaultData;

    QImage canvas(int(ihdrW), int(ihdrH), QImage::Format_ARGB32);
    canvas.fill(Qt::transparent);

    for (const Frame& fr : frames) {
        if (fr.compressed.isEmpty() || fr.width == 0 || fr.height == 0)
            continue;
        const int rowBytes = int(fr.width) * ch;
        const quint32 expected = fr.height * quint32(1 + rowBytes);

        QByteArray prefixed(4, Qt::Uninitialized);
        qToBigEndian(expected, reinterpret_cast<uchar*>(prefixed.data()));
        prefixed += fr.compressed;
        const QByteArray filtered = qUncompress(prefixed);
        if (filtered.size() < int(expected))
            continue;

        const QByteArray raw = unfilter(filtered, int(fr.height), rowBytes, ch);
        const QImage frameImg = toRgba(raw, int(fr.width), int(fr.height), colorType, plte, trns);

        const QImage previous = canvas.copy(); // for dispose_op == 2

        for (quint32 fy = 0; fy < fr.height; ++fy) {
            const quint32 cy = fr.yOffset + fy;
            if (cy >= ihdrH)
                break;
            for (quint32 fx = 0; fx < fr.width; ++fx) {
                const quint32 cx = fr.xOffset + fx;
                if (cx >= ihdrW)
                    break;
                const QRgb src = frameImg.pixel(int(fx), int(fy));
                if (fr.blendOp == 0)
                    canvas.setPixel(int(cx), int(cy), src);
                else
                    canvas.setPixel(int(cx), int(cy), blendOver(src, canvas.pixel(int(cx), int(cy))));
            }
        }

        result.frames.append(canvas.copy());
        const int delayMs = int(fr.delayNum) * 1000 / int(fr.delayDen);
        result.delaysMs.append(delayMs > 0 ? delayMs : 100);

        // Dispose operation prepares the canvas for the next frame.
        if (fr.disposeOp == 1) {
            for (quint32 fy = 0; fy < fr.height; ++fy) {
                const quint32 cy = fr.yOffset + fy;
                if (cy >= ihdrH)
                    break;
                for (quint32 fx = 0; fx < fr.width; ++fx) {
                    const quint32 cx = fr.xOffset + fx;
                    if (cx >= ihdrW)
                        break;
                    canvas.setPixel(int(cx), int(cy), qRgba(0, 0, 0, 0));
                }
            }
        } else if (fr.disposeOp == 2) {
            canvas = previous;
        }
    }

    result.valid = !result.frames.isEmpty();
    return result;
}