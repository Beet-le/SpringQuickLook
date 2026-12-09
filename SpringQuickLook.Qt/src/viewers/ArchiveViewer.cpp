#include "viewers/ArchiveViewer.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHeaderView>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>
#include <QStyle>
#include <QTreeWidget>

#include <functional>
#include <stdexcept>

namespace {

quint16 rd16(const QByteArray& b, int o)
{
    return quint16(quint8(b[o])) | (quint16(quint8(b[o + 1])) << 8);
}

quint32 rd32(const QByteArray& b, int o)
{
    return quint32(quint8(b[o])) | (quint32(quint8(b[o + 1])) << 8)
        | (quint32(quint8(b[o + 2])) << 16) | (quint32(quint8(b[o + 3])) << 24);
}

quint64 rd64(const QByteArray& b, int o)
{
    return quint64(rd32(b, o)) | (quint64(rd32(b, o + 4)) << 32);
}

QString formatSize(quint64 bytes)
{
    constexpr double k = 1024.0;
    if (bytes < k)
        return QStringLiteral("%1 B").arg(bytes);
    double v = bytes / k;
    if (v < k)
        return QStringLiteral("%1 KB").arg(v, 0, 'f', 1);
    v /= k;
    if (v < k)
        return QStringLiteral("%1 MB").arg(v, 0, 'f', 1);
    v /= k;
    return QStringLiteral("%1 GB").arg(v, 0, 'f', 2);
}

// Handled by the in-process central-directory parser.
const QSet<QString>& zipExtensions()
{
    static const QSet<QString> exts = {
        QStringLiteral("zip"), QStringLiteral("jar"), QStringLiteral("apk"),
        QStringLiteral("nupkg"), QStringLiteral("vsix"), QStringLiteral("epub"),
    };
    return exts;
}

// Delegated to the Windows libarchive CLI (bsdtar in System32).
const QSet<QString>& bsdtarExtensions()
{
    static const QSet<QString> exts = {
        QStringLiteral("7z"), QStringLiteral("rar"), QStringLiteral("tar"),
        QStringLiteral("gz"), QStringLiteral("tgz"), QStringLiteral("xz"),
        QStringLiteral("txz"), QStringLiteral("bz2"), QStringLiteral("tbz2"),
        QStringLiteral("zst"), QStringLiteral("tzst"), QStringLiteral("cab"),
        QStringLiteral("lzh"), QStringLiteral("lha"),
    };
    return exts;
}

} // namespace

bool ArchiveViewer::canHandle(const QString& path)
{
    const QFileInfo info(path);
    if (!info.isFile())
        return false;
    const QString suffix = info.suffix().toLower();
    return zipExtensions().contains(suffix) || bsdtarExtensions().contains(suffix);
}

void ArchiveViewer::prepare(const QString& path, ViewerContext& ctx)
{
    Q_UNUSED(path);
    ctx.preferredSize = QSize(800, 600);
}

void ArchiveViewer::load(const QString& path)
{
    m_entries.clear();
    if (zipExtensions().contains(QFileInfo(path).suffix().toLower()))
        loadZip(path);
    else
        loadWithBsdtar(path);
}

void ArchiveViewer::loadZip(const QString& path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        throw std::runtime_error("cannot open archive");

    const qint64 fileSize = f.size();
    const qint64 tailSize = qMin(fileSize, qint64(65557));
    f.seek(fileSize - tailSize);
    const QByteArray tail = f.read(tailSize);

    // Locate the End Of Central Directory record (scan backwards).
    int eocd = -1;
    for (int i = tail.size() - 22; i >= 0; --i) {
        if (rd32(tail, i) == 0x06054b50) {
            eocd = i;
            break;
        }
    }
    if (eocd < 0)
        throw std::runtime_error("not a zip archive");

    const quint16 entryCount = rd16(tail, eocd + 10);
    const quint32 cdSize = rd32(tail, eocd + 12);
    const quint32 cdOffset = rd32(tail, eocd + 16);

    f.seek(cdOffset);
    const QByteArray cd = f.read(cdSize);

    int p = 0;
    for (int n = 0; n < entryCount && p + 46 <= cd.size(); ++n) {
        if (rd32(cd, p) != 0x02014b50)
            break;

        const quint16 flags = rd16(cd, p + 8);
        const quint16 nameLen = rd16(cd, p + 28);
        const quint16 extraLen = rd16(cd, p + 30);
        const quint16 commentLen = rd16(cd, p + 32);
        quint64 compSize = rd32(cd, p + 20);
        quint64 uncompSize = rd32(cd, p + 24);
        const QByteArray rawName = cd.mid(p + 46, nameLen);
        // Bit 11 = UTF-8 names; legacy archives use the ANSI code page.
        const QString name = (flags & 0x800) ? QString::fromUtf8(rawName)
                                             : QString::fromLocal8Bit(rawName);

        // ZIP64 extended sizes live in the 0x0001 extra field.
        if (uncompSize == 0xFFFFFFFFull || compSize == 0xFFFFFFFFull) {
            int e = p + 46 + nameLen;
            const int extraEnd = e + extraLen;
            while (e + 4 <= extraEnd) {
                const quint16 hid = rd16(cd, e);
                const quint16 dsz = rd16(cd, e + 2);
                if (hid == 0x0001) {
                    int q = e + 4;
                    if (uncompSize == 0xFFFFFFFFull && q + 8 <= extraEnd) {
                        uncompSize = rd64(cd, q);
                        q += 8;
                    }
                    if (compSize == 0xFFFFFFFFull && q + 8 <= extraEnd)
                        compSize = rd64(cd, q);
                    break;
                }
                e += 4 + dsz;
            }
        }

        Entry entry;
        entry.name = name;
        entry.size = uncompSize;
        entry.compressed = compSize;
        entry.hasSizes = true;
        entry.isDir = name.endsWith(QLatin1Char('/'));
        m_entries.append(entry);

        p += 46 + nameLen + extraLen + commentLen;
    }
}

void ArchiveViewer::loadWithBsdtar(const QString& path)
{
    // bsdtar (libarchive) understands 7z/rar/tar/gz/xz/zstd/cab listings.
    QProcess tar;
    tar.setProgram(QStringLiteral("tar"));
    tar.setArguments({QStringLiteral("-tvf"), QDir::toNativeSeparators(path)});
    tar.start();
    if (!tar.waitForStarted(3000) || !tar.waitForFinished(20000) || tar.exitCode() != 0)
        throw std::runtime_error("cannot list archive");

    const QByteArray raw = tar.readAllStandardOutput();
    QString text = QString::fromUtf8(raw);
    if (text.contains(QChar(0xFFFD)))
        text = QString::fromLocal8Bit(raw);

    // "-tvf" rows look like: "-rw-rw-rw- 0 0 0 7 Nov 13 16:05 name"
    // (mode links user group size date date date name; date is 3 tokens in
    // both C and localized formats).
    static const QRegularExpression row(
        QStringLiteral(R"(^(\S+)\s+\d+\s+\S+\s+\S+\s+(\d+)\s+\S+\s+\S+\s+\S+\s+(.*)$)"));

    const QStringList lines = text.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    for (const QString& line : lines) {
        const QString r = line.trimmed();
        if (r.isEmpty())
            continue;

        Entry entry;
        const QRegularExpressionMatch m = row.match(r);
        if (m.hasMatch()) {
            entry.size = m.captured(2).toULongLong();
            entry.hasSizes = true;
            entry.name = m.captured(3);
            entry.isDir = m.captured(1).startsWith(QLatin1Char('d'));
        } else {
            entry.name = r;
        }

        const int arrow = entry.name.indexOf(QStringLiteral(" -> "));
        if (arrow > 0)
            entry.name.truncate(arrow);
        if (entry.name.endsWith(QLatin1Char('/')) || entry.name.endsWith(QLatin1Char('\\')))
            entry.isDir = true;
        m_entries.append(entry);
    }

    if (m_entries.isEmpty())
        throw std::runtime_error("empty archive listing");
}

QWidget* ArchiveViewer::createWidget(const QString& path, ViewerContext& ctx)
{
    Q_UNUSED(path);
    Q_UNUSED(ctx);

    auto* tree = new QTreeWidget;
    tree->setHeaderLabels({QStringLiteral("名称"), QStringLiteral("大小"), QStringLiteral("压缩后")});
    tree->setAlternatingRowColors(true);
    tree->setUniformRowHeights(true);
    tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    tree->setStyleSheet(QStringLiteral(
        "QTreeWidget { background: #ffffff; border: none; }"
        "QHeaderView::section { background: #f0f0f0; border: none; padding: 4px; }"));

    QHash<QString, QTreeWidgetItem*> dirNodes;
    std::function<QTreeWidgetItem*(const QString&)> ensureDir;
    ensureDir = [&](const QString& dirPath) -> QTreeWidgetItem* {
        if (dirPath.isEmpty())
            return nullptr;
        if (dirNodes.contains(dirPath))
            return dirNodes.value(dirPath);

        const int slash = dirPath.lastIndexOf(QLatin1Char('/'));
        const QString parentPath = slash > 0 ? dirPath.left(slash) : QString();
        const QString folderName = slash > 0 ? dirPath.mid(slash + 1) : dirPath;
        QTreeWidgetItem* parent = ensureDir(parentPath);
        auto* node = new QTreeWidgetItem(parent ? parent : tree->invisibleRootItem());
        node->setText(0, folderName);
        node->setIcon(0, tree->style()->standardIcon(QStyle::SP_DirIcon));
        dirNodes.insert(dirPath, node);
        return node;
    };

    for (const Entry& entry : m_entries) {
        QString normalized = entry.name;
        normalized.replace(QLatin1Char('\\'), QLatin1Char('/'));
        if (entry.isDir) {
            QString dirPath = normalized;
            while (dirPath.endsWith(QLatin1Char('/')))
                dirPath.chop(1);
            ensureDir(dirPath);
            continue;
        }
        const int slash = normalized.lastIndexOf(QLatin1Char('/'));
        const QString parentPath = slash > 0 ? normalized.left(slash) : QString();
        const QString fileName = slash > 0 ? normalized.mid(slash + 1) : normalized;
        QTreeWidgetItem* parent = ensureDir(parentPath);
        auto* item = new QTreeWidgetItem(parent ? parent : tree->invisibleRootItem());
        item->setText(0, fileName);
        if (entry.hasSizes)
            item->setText(1, formatSize(entry.size));
        if (entry.hasSizes && entry.compressed > 0)
            item->setText(2, formatSize(entry.compressed));
        item->setIcon(0, tree->style()->standardIcon(QStyle::SP_FileIcon));
    }

    tree->expandToDepth(0);
    return tree;
}
