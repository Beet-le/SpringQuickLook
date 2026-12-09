#pragma once

#include "viewers/IViewer.h"

#include <QImage>

#include <climits>

// Default fallback viewer: shell thumbnail + file metadata,
// equivalent to the C# Plugin.InfoPanel.
class InfoPanelViewer : public IViewer
{
public:
    int priority() const override { return INT_MIN; }
    bool canHandle(const QString& path) override { Q_UNUSED(path); return true; }
    void prepare(const QString& path, ViewerContext& ctx) override;
    void load(const QString& path) override;
    QWidget* createWidget(const QString& path, ViewerContext& ctx) override;

private:
    QImage m_thumbnail;
    QString m_typeName;
    QString m_sizeText;
    QString m_modifiedText;
    QString m_extraText;
};