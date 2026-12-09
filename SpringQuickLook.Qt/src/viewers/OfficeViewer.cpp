#include "viewers/OfficeViewer.h"

#include "viewers/PdfViewer.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QSet>
#include <QUuid>

#include <stdexcept>

namespace {

const QSet<QString>& officeExtensions()
{
    static const QSet<QString> exts = {
        QStringLiteral("doc"), QStringLiteral("docm"), QStringLiteral("docx"),
        QStringLiteral("rtf"), QStringLiteral("xls"), QStringLiteral("xlsx"),
        QStringLiteral("xlsm"), QStringLiteral("pptx"), QStringLiteral("pptm"),
        QStringLiteral("potx"), QStringLiteral("potm"),
    };
    return exts;
}

QString bridgeExe()
{
    return QCoreApplication::applicationDirPath()
        + QStringLiteral("/OfficeBridge/SpringQuickLook.OfficeBridge.exe");
}

} // namespace

struct OfficeViewer::PdfCleanupState
{
    QString path;
};

bool OfficeViewer::canHandle(const QString& path)
{
    const QFileInfo info(path);
    return info.isFile() && officeExtensions().contains(info.suffix().toLower());
}

void OfficeViewer::prepare(const QString& path, ViewerContext& ctx)
{
    Q_UNUSED(path);
    ctx.preferredSize = QSize(900, 700);
    m_statusCallback = ctx.onStatus;
}

void OfficeViewer::load(const QString& path)
{
    const QString exe = bridgeExe();
    if (!QFileInfo::exists(exe))
        throw std::runtime_error("OfficeBridge not deployed");

    const QString outDir = QDir::tempPath() + QStringLiteral("/SpringQuickLook.Office");
    QDir().mkpath(outDir);
    m_pdfState = std::make_shared<PdfCleanupState>();
    m_pdfState->path = outDir + QLatin1Char('/')
        + QUuid::createUuid().toString(QUuid::WithoutBraces) + QStringLiteral(".pdf");

    if (m_statusCallback)
        m_statusCallback(QStringLiteral("正在转换文档…"));
    QProcess proc;
    proc.setWorkingDirectory(QFileInfo(exe).absolutePath());
    proc.start(exe, {path, m_pdfState->path});
    if (!proc.waitForStarted(10000) || !proc.waitForFinished(120000)) {
        proc.kill();
        throw std::runtime_error("OfficeBridge timed out");
    }
    if (proc.exitStatus() != QProcess::NormalExit || proc.exitCode() != 0
        || !QFileInfo::exists(m_pdfState->path)) {
        throw std::runtime_error("OfficeBridge conversion failed: "
                                 + QString::fromUtf8(proc.readAllStandardError()).left(300).toStdString());
    }

    if (m_statusCallback)
        m_statusCallback(QStringLiteral("正在打开 PDF…"));
    const auto cleanupState = m_pdfState;
    m_pdf = std::make_unique<PdfViewer>([cleanupState] {
        QFile::remove(cleanupState->path);
    });
    m_pdf->load(m_pdfState->path);
    m_pdfLoaded = true;
}

QWidget* OfficeViewer::createWidget(const QString& path, ViewerContext& ctx)
{
    Q_UNUSED(path);
    return m_pdf->createWidget(m_pdfState->path, ctx);
}

void OfficeViewer::cleanup()
{
    if (m_pdf) {
        m_pdf->cleanup();
        m_pdf.reset();
    }
    if (!m_pdfLoaded && m_pdfState)
        QFile::remove(m_pdfState->path);
    m_pdfLoaded = false;
    m_pdfState.reset();
    m_statusCallback = {};
}