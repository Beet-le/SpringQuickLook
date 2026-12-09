#pragma once

#include "viewers/IViewer.h"

#include <QStringList>
#include <QVector>

// CSV/TSV table viewer with quote-aware parsing and auto delimiter detection.
// Row/column counts are capped to keep memory bounded.
class CsvViewer : public IViewer
{
public:
    int priority() const override { return 70; }
    bool canHandle(const QString& path) override;
    void prepare(const QString& path, ViewerContext& ctx) override;
    void load(const QString& path) override;
    QWidget* createWidget(const QString& path, ViewerContext& ctx) override;

private:
    QVector<QStringList> m_rows;
};