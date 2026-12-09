#pragma once

#include "viewers/IViewer.h"

#include <QString>
#include <QVector>

// Archive content lister. ZIP is read in-process from the central directory
// (never decompresses or loads the whole archive); other formats (7z/rar/tar/
// gz/xz/...) are listed through the bundled Windows libarchive CLI (bsdtar),
// which is the system's libarchive/KArchive equivalent.
class ArchiveViewer : public IViewer
{
public:
    int priority() const override { return 75; }
    bool canHandle(const QString& path) override;
    void prepare(const QString& path, ViewerContext& ctx) override;
    void load(const QString& path) override;
    QWidget* createWidget(const QString& path, ViewerContext& ctx) override;

private:
    struct Entry {
        QString name;
        quint64 size = 0;
        quint64 compressed = 0;
        bool isDir = false;
        bool hasSizes = false;
    };
    void loadZip(const QString& path);
    void loadWithBsdtar(const QString& path);
    QVector<Entry> m_entries;
};