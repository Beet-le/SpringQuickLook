#include <QtGlobal>

#include "viewers/FolderViewer.h"

#include <QDesktopServices>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFileIconProvider>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLocale>
#include <QPixmap>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>

#ifdef Q_OS_WIN
#include <windows.h>
#include <shellapi.h>
#endif

#include <algorithm>
#include <cmath>
#include <string>

namespace {

// C# FileExtensions.ToPrettySize(2): unit switches once the rounded value
// exceeds 1, two decimal places, "bytes" as the base unit.
QString prettySize(qint64 value)
{
    constexpr double kKb = 1024.0;
    constexpr double kMb = kKb * 1024.0;
    constexpr double kGb = kMb * 1024.0;
    constexpr double kTb = kGb * 1024.0;
    const auto round2 = [](double v) { return std::round(v * 100.0) / 100.0; };
    const auto num = [](double v) { return QString::number(v, 'g', 10); };

    const double v = double(value);
    const double asTb = round2(v / kTb);
    if (asTb > 1.0)
        return num(asTb) + QStringLiteral(" TB");
    const double asGb = round2(v / kGb);
    if (asGb > 1.0)
        return num(asGb) + QStringLiteral(" GB");
    const double asMb = round2(v / kMb);
    if (asMb > 1.0)
        return num(asMb) + QStringLiteral(" MB");
    const double asKb = round2(v / kKb);
    if (asKb > 1.0)
        return num(asKb) + QStringLiteral(" KB");
    return num(round2(v)) + QStringLiteral(" bytes");
}

QImage shellSmallIcon(const QString& path)
{
#ifdef Q_OS_WIN
    SHFILEINFOW sfi = {};
    // Shell APIs reject forward-slash paths; QFileInfo yields Qt paths.
    const std::wstring native = QDir::toNativeSeparators(path).toStdWString();
    if (SHGetFileInfoW(native.c_str(), 0, &sfi, sizeof(sfi),
                       SHGFI_ICON | SHGFI_SMALLICON)) {
        const QImage img = QImage::fromHICON(sfi.hIcon);
        DestroyIcon(sfi.hIcon);
        if (!img.isNull())
            return img;
    }
#else
    Q_UNUSED(path);
#endif
    return {};
}

// One directory level (no recursion): entries sorted like the C# FileEntry
// comparer (folders first, then locale-aware by name).
QVector<FolderViewer::Entry> scanDirectory(const QString& dirPath)
{
    const QDir dir(dirPath);
    const QFileInfoList infos = dir.entryInfoList(
        QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden, QDir::NoSort);
    QVector<FolderViewer::Entry> entries;
    entries.reserve(infos.size());
    for (const QFileInfo& fi : infos) {
        FolderViewer::Entry entry;
        entry.name = fi.fileName();
        entry.fullPath = fi.absoluteFilePath();
        entry.isFolder = fi.isDir();
        if (!entry.isFolder)
            entry.size = fi.size();
        entry.modified = fi.lastModified();
        entry.icon = shellSmallIcon(entry.fullPath);
        entries.append(entry);
    }
    std::sort(entries.begin(), entries.end(), [](const FolderViewer::Entry& a,
                                                 const FolderViewer::Entry& b) {
        if (a.isFolder != b.isFolder)
            return a.isFolder;
        return QString::localeAwareCompare(a.name, b.name) < 0;
    });
    return entries;
}

// Item data roles: path / isFolder / placeholder marker.
constexpr int kPathRole = Qt::UserRole;
constexpr int kFolderRole = Qt::UserRole + 1;
constexpr int kPlaceholderRole = Qt::UserRole + 2;

void fillLevel(QTreeWidget* tree, QTreeWidgetItem* parent,
               const QVector<FolderViewer::Entry>& entries, const QLocale& locale)
{
#ifndef Q_OS_WIN
    QFileIconProvider iconProvider;
#endif
    for (const FolderViewer::Entry& entry : entries) {
        QTreeWidgetItem* node = parent ? new QTreeWidgetItem(parent)
                                       : new QTreeWidgetItem(tree);
        node->setText(0, entry.name);
        if (!entry.isFolder) {
            node->setText(1, prettySize(entry.size));
            node->setText(2, locale.toString(entry.modified, QLocale::ShortFormat));
        }
        node->setData(0, kPathRole, entry.fullPath);
        node->setData(0, kFolderRole, entry.isFolder);
        if (!entry.icon.isNull()) {
            node->setIcon(0, QIcon(QPixmap::fromImage(entry.icon)));
        }
#ifndef Q_OS_WIN
        else {
            node->setIcon(0, iconProvider.icon(QFileInfo(entry.fullPath)));
        }
#endif
        if (entry.isFolder) {
            // Placeholder child renders the expander arrow; real children are
            // loaded on first expand.
            auto* placeholder = new QTreeWidgetItem(node);
            placeholder->setData(0, kPlaceholderRole, true);
        }
    }
}

} // namespace

bool FolderViewer::canHandle(const QString& path)
{
    if (path.startsWith(QLatin1String("::")))
        return false;
    const QFileInfo info(path);
    return info.isDir() && !info.isRoot();
}

void FolderViewer::prepare(const QString& path, ViewerContext& ctx)
{
    const QFileInfo info(path);
    ctx.title = info.fileName().isEmpty() ? path : info.fileName();
    ctx.preferredSize = QSize(800, 400);
}

void FolderViewer::load(const QString& path)
{
    m_entries = scanDirectory(path);

    // Recursive totals (C# FolderInfoPanel.LoadItemsFromFolder), budgeted so
    // very large trees cannot stall the preview.
    m_totalSize = 0;
    m_totalFolders = 0;
    m_totalFiles = 0;
    QElapsedTimer timer;
    timer.start();
    QDirIterator fileIt(path, QDir::Files | QDir::Hidden | QDir::NoSymLinks,
                        QDirIterator::Subdirectories);
    while (fileIt.hasNext()) {
        fileIt.next();
        ++m_totalFiles;
        m_totalSize += fileIt.fileInfo().size();
        if (timer.elapsed() > 4000)
            break;
    }
    QDirIterator dirIt(path,
                       QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot | QDir::NoSymLinks,
                       QDirIterator::Subdirectories);
    while (dirIt.hasNext()) {
        dirIt.next();
        ++m_totalFolders;
        if (timer.elapsed() > 6000)
            break;
    }
}

QWidget* FolderViewer::createWidget(const QString& path, ViewerContext& ctx)
{
    Q_UNUSED(path);
    Q_UNUSED(ctx);

    auto* page = new QWidget;
    auto* outer = new QVBoxLayout(page);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    auto* tree = new QTreeWidget(page);
    tree->setColumnCount(3);
    tree->setHeaderLabels({ QString(), QStringLiteral("Original Size"),
                            QStringLiteral("Modified Date") });
    tree->setRootIsDecorated(true);
    tree->setUniformRowHeights(true);
    tree->setEditTriggers(QAbstractItemView::NoEditTriggers);
    tree->setSelectionBehavior(QAbstractItemView::SelectRows);
    tree->setFocusPolicy(Qt::NoFocus);
    tree->setAlternatingRowColors(true);
    tree->setStyleSheet(QStringLiteral(
        "QTreeWidget { background: #ffffff; alternate-background-color: #f7f7f7; border: none; }"
        "QHeaderView::section { background: #f0f0f0; border: none; padding: 4px; }"));
    QHeaderView* header = tree->header();
    header->setStretchLastSection(false);
    header->setSectionResizeMode(0, QHeaderView::Stretch);
    header->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    header->setSectionResizeMode(2, QHeaderView::ResizeToContents);

    const QLocale locale = QLocale::system();
    fillLevel(tree, nullptr, m_entries, locale);

    QObject::connect(tree, &QTreeWidget::itemExpanded, tree,
                     [tree, locale](QTreeWidgetItem* node) {
        if (!node || node->childCount() != 1)
            return;
        QTreeWidgetItem* first = node->child(0);
        if (!first->data(0, kPlaceholderRole).toBool())
            return;
        delete first;
        const QString dirPath = node->data(0, kPathRole).toString();
        fillLevel(tree, node, scanDirectory(dirPath), locale);
    });
    QObject::connect(tree, &QTreeWidget::itemDoubleClicked, tree,
                     [](QTreeWidgetItem* node, int) {
        if (!node)
            return;
        const QString fullPath = node->data(0, kPathRole).toString();
        if (!fullPath.isEmpty())
            QDesktopServices::openUrl(QUrl::fromLocalFile(fullPath));
    });

    auto* footer = new QWidget(page);
    footer->setFixedHeight(30);
    auto* footerLayout = new QHBoxLayout(footer);
    footerLayout->setContentsMargins(0, 0, 0, 0);
    const auto addStat = [&](const QString& text, int stretch) {
        auto* label = new QLabel(text, footer);
        label->setAlignment(Qt::AlignCenter);
        label->setStyleSheet(QStringLiteral("color: #666666;"));
        footerLayout->addWidget(label, stretch);
    };
    addStat(QStringLiteral("Total size: %1").arg(prettySize(m_totalSize)), 40);
    addStat(QStringLiteral("Folders: %1").arg(m_totalFolders), 30);
    addStat(QStringLiteral("Files: %1").arg(m_totalFiles), 30);

    outer->addWidget(tree, 1);
    outer->addWidget(footer);
    return page;
}
