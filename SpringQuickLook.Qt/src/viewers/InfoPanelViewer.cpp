#include "viewers/InfoPanelViewer.h"

#include "app/Translation.h"

#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QLabel>
#include <QLocale>
#include <QVBoxLayout>

#include <windows.h>
#include <shellapi.h>
#include <shobjidl.h>

namespace {

QString formatSize(qint64 bytes)
{
    constexpr double k = 1024.0;
    if (bytes < k)
        return QStringLiteral("%1 B").arg(bytes);
    double v = bytes / k;
    if (v < k)
        return QStringLiteral("%1 KB").arg(v, 0, 'f', 2);
    v /= k;
    if (v < k)
        return QStringLiteral("%1 MB").arg(v, 0, 'f', 2);
    v /= k;
    return QStringLiteral("%1 GB").arg(v, 0, 'f', 2);
}

QImage shellThumbnail(const QString& path)
{
    IShellItemImageFactory* factory = nullptr;
    HRESULT hr = SHCreateItemFromParsingName(path.toStdWString().c_str(), nullptr,
                                             IID_IShellItemImageFactory, reinterpret_cast<void**>(&factory));
    if (SUCCEEDED(hr) && factory) {
        const SIZE size{256, 256};
        HBITMAP bmp = nullptr;
        hr = factory->GetImage(size, SIIGBF_RESIZETOFIT, &bmp);
        factory->Release();
        if (SUCCEEDED(hr) && bmp) {
            const QImage img = QImage::fromHBITMAP(bmp);
            DeleteObject(bmp);
            if (!img.isNull())
                return img;
        }
    }

    SHFILEINFOW sfi = {};
    if (SHGetFileInfoW(path.toStdWString().c_str(), 0, &sfi, sizeof(sfi), SHGFI_ICON | SHGFI_LARGEICON)) {
        const QImage img = QImage::fromHICON(sfi.hIcon);
        DestroyIcon(sfi.hIcon);
        return img;
    }
    return {};
}

} // namespace

void InfoPanelViewer::prepare(const QString& path, ViewerContext& ctx)
{
    const QFileInfo info(path);
    ctx.title = info.fileName().isEmpty() ? path : info.fileName();
    ctx.preferredSize = QSize(480, 400);
}

void InfoPanelViewer::load(const QString& path)
{
    const QFileInfo info(path);

    SHFILEINFOW sfi = {};
    if (SHGetFileInfoW(path.toStdWString().c_str(), 0, &sfi, sizeof(sfi), SHGFI_TYPENAME))
        m_typeName = QString::fromWCharArray(sfi.szTypeName);

    if (info.isDir()) {
        const QDir dir(path);
        const auto entries = dir.entryList(QDir::AllEntries | QDir::NoDotAndDotDot);
        int files = 0, dirs = 0;
        for (const QString& e : entries) {
            if (QFileInfo(dir.filePath(e)).isDir())
                ++dirs;
            else
                ++files;
        }
        m_extraText = QStringLiteral("%1 / %2")
            .arg(Translation::format(QStringLiteral("InfoPanel_File"), {QString::number(files)}),
                 Translation::format(QStringLiteral("InfoPanel_Folder"), {QString::number(dirs)}));

        // Recursive folder size with a time budget so huge trees don't hang.
        QElapsedTimer timer;
        timer.start();
        quint64 total = 0;
        bool complete = true;
        QDirIterator it(path, QDir::Files | QDir::NoSymLinks, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            it.next();
            total += quint64(it.fileInfo().size());
            if (timer.elapsed() > 3000) {
                complete = false;
                break;
            }
        }
        m_sizeText = (complete ? QString() : QStringLiteral("\u2265 ")) + formatSize(total);
    } else {
        m_sizeText = formatSize(info.size());
    }

    // Drive root: show free space.
    const QString root = info.absolutePath();
    if (info.isRoot() || QFileInfo(root).isRoot()) {
        ULARGE_INTEGER freeBytes{}, totalBytes{};
        const QString drive = info.isRoot() ? path : root;
        if (GetDiskFreeSpaceExW(drive.toStdWString().c_str(), &freeBytes, &totalBytes, nullptr)) {
            m_extraText = Translation::format(QStringLiteral("InfoPanel_DriveSize"),
                {formatSize(totalBytes.QuadPart), formatSize(freeBytes.QuadPart)});
        }
    }

    m_modifiedText = Translation::format(QStringLiteral("InfoPanel_LastModified"),
        {QLocale::system().toString(info.lastModified(), QLocale::ShortFormat)});

    m_thumbnail = shellThumbnail(path);
}

QWidget* InfoPanelViewer::createWidget(const QString& path, ViewerContext& ctx)
{
    Q_UNUSED(path);

    auto* widget = new QWidget;
    auto* layout = new QVBoxLayout(widget);
    layout->setContentsMargins(24, 24, 24, 24);
    layout->setSpacing(10);

    auto* thumb = new QLabel(widget);
    if (!m_thumbnail.isNull())
        thumb->setPixmap(QPixmap::fromImage(m_thumbnail)
            .scaled(128, 128, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    thumb->setAlignment(Qt::AlignCenter);
    layout->addWidget(thumb);

    auto* name = new QLabel(ctx.title, widget);
    QFont nameFont = name->font();
    nameFont.setPointSize(13);
    nameFont.setBold(true);
    name->setFont(nameFont);
    name->setWordWrap(true);
    name->setAlignment(Qt::AlignCenter);
    layout->addWidget(name);

    const auto addRow = [&](const QString& text) {
        if (text.isEmpty())
            return;
        auto* label = new QLabel(text, widget);
        label->setAlignment(Qt::AlignCenter);
        label->setWordWrap(true);
        label->setStyleSheet(QStringLiteral("color: #888888;"));
        layout->addWidget(label);
    };
    addRow(m_typeName);
    addRow(m_sizeText);
    addRow(m_extraText);
    addRow(m_modifiedText);

    layout->addStretch();
    return widget;
}