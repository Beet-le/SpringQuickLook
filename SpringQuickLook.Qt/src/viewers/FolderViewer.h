#pragma once

#include "viewers/IViewer.h"

#include <QDateTime>
#include <QImage>
#include <QVector>

// Folder preview equivalent to the C# SpringQuickLook.Plugin.FolderViewer:
// a tree list of entries (icon + name, size, modified date; folders sort
// first and expand lazily) with recursive folder/file/size totals in the
// footer. Drive roots keep the InfoPanel free-space view.
class FolderViewer : public IViewer
{
public:
    struct Entry {
        QString name;
        QString fullPath;
        bool isFolder = false;
        qint64 size = 0;
        QDateTime modified;
        QImage icon;
    };

    int priority() const override { return 50; }
    bool canHandle(const QString& path) override;
    void prepare(const QString& path, ViewerContext& ctx) override;
    void load(const QString& path) override;
    QWidget* createWidget(const QString& path, ViewerContext& ctx) override;

private:
    QVector<Entry> m_entries;
    qint64 m_totalSize = 0;
    int m_totalFolders = 0;
    int m_totalFiles = 0;
};
