#include "viewers/MarkdownViewer.h"

#include "viewers/TextUtil.h"
#include "viewers/WebViewHost.h"

#include <QFile>
#include <QFileInfo>
#include <QTextDocument>
#include <QUrl>

#include <stdexcept>

namespace {

constexpr qint64 kMaxReadBytes = 10 * 1024 * 1024; // 10 MB safety cap

// Styling appended to QTextDocument::toHtml() output so the rendered page
// looks like a documentation preview rather than a raw editor dump.
const char* kCss =
    "<style>"
    "html,body{margin:0;padding:0;background:#ffffff;}"
    "body{font-family:'Segoe UI','Microsoft YaHei',sans-serif;font-size:15px;"
    "color:#1f1f1f;line-height:1.6;padding:28px 32px;max-width:1000px;margin:0 auto;}"
    "h1,h2{border-bottom:1px solid #e5e5e5;padding-bottom:.3em;}"
    "pre{background:#f5f5f5;border:1px solid #e8e8e8;border-radius:6px;"
    "padding:12px;overflow:auto;}"
    "code{font-family:Consolas,'Cascadia Mono',monospace;font-size:13px;"
    "background:#f2f2f2;padding:1px 4px;border-radius:4px;}"
    "pre code{background:transparent;padding:0;}"
    "table{border-collapse:collapse;}"
    "th,td{border:1px solid #ddd;padding:6px 10px;}"
    "blockquote{border-left:4px solid #d0d0d0;margin-left:0;"
    "padding-left:14px;color:#555;}"
    "img{max-width:100%;}"
    "a{color:#0b62ce;}"
    "</style>";

QString wrapHtml(const QString& qtHtml, const QString& baseHref)
{
    QString extra;
    if (!baseHref.isEmpty())
        extra += QStringLiteral("<base href=\"%1\">").arg(baseHref);
    extra += QLatin1String(kCss);

    QString html = qtHtml;
    if (html.contains(QLatin1String("</head>")))
        html.replace(QLatin1String("</head>"), extra + QLatin1String("</head>"));
    else
        html.prepend(extra);
    return html;
}

} // namespace

bool MarkdownViewer::canHandle(const QString& path)
{
    const QFileInfo info(path);
    if (!info.isFile())
        return false;
    const QString suffix = info.suffix().toLower();
    return suffix == QLatin1String("md") || suffix == QLatin1String("markdown");
}

void MarkdownViewer::prepare(const QString& path, ViewerContext& ctx)
{
    ctx.title = QFileInfo(path).fileName();
    ctx.preferredSize = QSize(900, 700);
}

void MarkdownViewer::load(const QString& path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        throw std::runtime_error("cannot open markdown file");
    const QByteArray bytes = f.read(kMaxReadBytes);
    const QString text = TextUtil::decode(bytes);

    QTextDocument doc;
    doc.setMarkdown(text);

    const QString dir = QFileInfo(path).absolutePath();
    const QString baseHref = QUrl::fromLocalFile(dir + QLatin1Char('/')).toString();
    m_html = wrapHtml(doc.toHtml(), baseHref);
}

QWidget* MarkdownViewer::createWidget(const QString& path, ViewerContext& ctx)
{
    Q_UNUSED(path);
    Q_UNUSED(ctx);
    return new WebViewHost(m_html);
}
