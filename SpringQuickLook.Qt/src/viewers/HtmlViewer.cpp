#include "viewers/HtmlViewer.h"

#include "viewers/TextUtil.h"
#include "viewers/WebViewHost.h"

#include <QFile>
#include <QFileInfo>

#include <stdexcept>

namespace {

constexpr qint64 kMaxReadBytes = 10 * 1024 * 1024; // fallback rendering cap

} // namespace

bool HtmlViewer::canHandle(const QString& path)
{
    const QFileInfo info(path);
    if (!info.isFile())
        return false;
    const QString suffix = info.suffix().toLower();
    return suffix == QLatin1String("html") || suffix == QLatin1String("htm")
        || suffix == QLatin1String("xhtml");
}

void HtmlViewer::prepare(const QString& path, ViewerContext& ctx)
{
    ctx.title = QFileInfo(path).fileName();
    ctx.preferredSize = QSize(960, 720);
}

void HtmlViewer::load(const QString& path)
{
    m_fileUrl = QUrl::fromLocalFile(path);

    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        throw std::runtime_error("cannot open html file");
    const QByteArray bytes = f.read(kMaxReadBytes);
    m_fallbackHtml = TextUtil::decode(bytes);

    if (f.size() > kMaxReadBytes) {
        m_fallbackHtml = QStringLiteral(
            "<html><body style=\"font-family:'Segoe UI','Microsoft YaHei';padding:24px\">"
            "<p>The document is too large for the built-in fallback renderer.</p>"
            "<p><a href=\"%1\">Open in the default browser</a></p></body></html>")
            .arg(m_fileUrl.toString());
    }
}

QWidget* HtmlViewer::createWidget(const QString& path, ViewerContext& ctx)
{
    Q_UNUSED(path);
    Q_UNUSED(ctx);
    return new WebViewHost(m_fallbackHtml, m_fileUrl);
}
