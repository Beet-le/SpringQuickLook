#include "viewers/CsvViewer.h"

#include "viewers/TextUtil.h"

#include <QFile>
#include <QFileInfo>
#include <QHeaderView>
#include <QStandardItemModel>
#include <QTableView>

#include <stdexcept>

namespace {

constexpr qint64 kMaxReadBytes = 10 * 1024 * 1024;
constexpr int kMaxRows = 2000;
constexpr int kMaxCols = 50;

QChar detectDelimiter(const QString& text)
{
    const QString firstLine = text.left(text.indexOf(QLatin1Char('\n')));
    const QChar candidates[] = {QLatin1Char(','), QLatin1Char(';'), QLatin1Char('\t'), QLatin1Char('|')};
    QChar best = QLatin1Char(',');
    int bestCount = -1;
    for (const QChar c : candidates) {
        const int count = firstLine.count(c);
        if (count > bestCount) {
            bestCount = count;
            best = c;
        }
    }
    return best;
}

QVector<QStringList> parseCsv(const QString& text, QChar delim)
{
    QVector<QStringList> rows;
    QStringList row;
    QString field;
    bool inQuotes = false;

    for (int i = 0; i < text.size(); ++i) {
        const QChar c = text.at(i);
        if (inQuotes) {
            if (c == QLatin1Char('"')) {
                if (i + 1 < text.size() && text.at(i + 1) == QLatin1Char('"')) {
                    field += QLatin1Char('"');
                    ++i;
                } else {
                    inQuotes = false;
                }
            } else {
                field += c;
            }
        } else if (c == QLatin1Char('"')) {
            inQuotes = true;
        } else if (c == delim) {
            row << field;
            field.clear();
            if (row.size() >= kMaxCols)
                break;
        } else if (c == QLatin1Char('\n')) {
            row << field;
            field.clear();
            rows << row;
            row.clear();
            if (rows.size() >= kMaxRows)
                break;
        } else if (c != QLatin1Char('\r')) {
            field += c;
        }
    }
    if (rows.size() < kMaxRows && (!field.isEmpty() || !row.isEmpty())) {
        row << field;
        rows << row;
    }
    return rows;
}

} // namespace

bool CsvViewer::canHandle(const QString& path)
{
    const QFileInfo info(path);
    const QString suffix = info.suffix().toLower();
    return info.isFile() && (suffix == QLatin1String("csv") || suffix == QLatin1String("tsv"));
}

void CsvViewer::prepare(const QString& path, ViewerContext& ctx)
{
    Q_UNUSED(path);
    ctx.preferredSize = QSize(900, 600);
}

void CsvViewer::load(const QString& path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        throw std::runtime_error("cannot open file");
    const QString text = TextUtil::decode(f.read(kMaxReadBytes));
    m_rows = parseCsv(text, detectDelimiter(text));
}

QWidget* CsvViewer::createWidget(const QString& path, ViewerContext& ctx)
{
    Q_UNUSED(path);
    Q_UNUSED(ctx);

    auto* view = new QTableView;
    auto* model = new QStandardItemModel(view);

    if (!m_rows.isEmpty()) {
        const QStringList& header = m_rows.first();
        model->setColumnCount(header.size());
        for (int c = 0; c < header.size(); ++c)
            model->setHeaderData(c, Qt::Horizontal, header.at(c));
        for (int r = 1; r < m_rows.size(); ++r) {
            const QStringList& row = m_rows.at(r);
            for (int c = 0; c < row.size() && c < kMaxCols; ++c)
                model->setItem(r - 1, c, new QStandardItem(row.at(c)));
        }
    }

    view->setModel(model);
    view->setEditTriggers(QAbstractItemView::NoEditTriggers);
    view->setAlternatingRowColors(true);
    view->setSelectionBehavior(QAbstractItemView::SelectRows);
    view->horizontalHeader()->setStretchLastSection(true);
    view->resizeColumnsToContents();
    view->setStyleSheet(QStringLiteral(
        "QTableView { background: #ffffff; border: none; gridline-color: #e0e0e0; }"
        "QHeaderView::section { background: #f0f0f0; border: none; padding: 4px; }"));
    return view;
}