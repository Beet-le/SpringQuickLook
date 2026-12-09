#pragma once

#include "viewers/InfoPanelViewer.h"

#include <QFileInfo>

// Folder preview: reuses the InfoPanel metadata/thumbnail pipeline
// (item counts, modified time, shell folder icon).
class FolderViewer : public InfoPanelViewer
{
public:
    int priority() const override { return 50; }
    bool canHandle(const QString& path) override { return QFileInfo(path).isDir(); }
};