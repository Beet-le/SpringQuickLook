#include "viewers/OfficeViewer.h"

#include "viewers/PdfViewer.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QSet>
#include <QStandardPaths>
#include <QUrl>
#include <QUuid>

#include <stdexcept>
#include <string>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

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

enum class WaitResult { Finished, TimedOut, Cancelled };

// Conversion can take tens of seconds for large decks; poll instead of waiting
// in one blocking call so a newer selection or a close aborts it promptly.
WaitResult waitForProcess(QProcess& proc, int timeoutMs, const std::function<bool()>& cancelled)
{
    QElapsedTimer timer;
    timer.start();
    while (!proc.waitForFinished(100)) {
        if (proc.state() == QProcess::NotRunning)
            return WaitResult::Finished;
        if (cancelled && cancelled())
            return WaitResult::Cancelled;
        if (timer.elapsed() >= timeoutMs)
            return WaitResult::TimedOut;
    }
    return WaitResult::Finished;
}

#ifdef Q_OS_WIN
// Persistent OfficeBridge server shared across previews. Avoids the ~2s cold
// start (.NET + Syncfusion load/JIT) per document; it exits on its own after
// 20s idle or when this process ends. Managed with plain Win32 pipes so the
// blocking request/response stays predictable on the load thread.

// Request: "<base64(input)> <base64(output)>\n"; response: "OK" or "ERR <b64>".
enum class BridgeResult { Ok, Rejected, Failed, Cancelled, TimedOut };

struct BridgeProcess
{
    HANDLE process = nullptr;
    HANDLE toChild = nullptr;
    HANDLE fromChild = nullptr;
    QByteArray pending;

    void close()
    {
        if (toChild) {
            CloseHandle(toChild);
            toChild = nullptr;
        }
        if (fromChild) {
            CloseHandle(fromChild);
            fromChild = nullptr;
        }
        if (process) {
            if (WaitForSingleObject(process, 0) == WAIT_TIMEOUT) {
                TerminateProcess(process, 1);
                WaitForSingleObject(process, 3000);
            }
            CloseHandle(process);
            process = nullptr;
        }
        pending.clear();
    }

    bool alive() const
    {
        return process && WaitForSingleObject(process, 0) == WAIT_TIMEOUT;
    }

    // Reads whatever is available without blocking; returns false on pipe error.
    bool readAvailable()
    {
        DWORD avail = 0;
        if (!PeekNamedPipe(fromChild, nullptr, 0, nullptr, &avail, nullptr))
            return false;
        if (avail == 0)
            return true;
        char buffer[4096];
        const DWORD want = avail < sizeof(buffer) ? avail : DWORD(sizeof(buffer));
        DWORD got = 0;
        if (!ReadFile(fromChild, buffer, want, &got, nullptr) || got == 0)
            return false;
        pending.append(buffer, int(got));
        return true;
    }

    bool writeAll(const QByteArray& data)
    {
        const char* ptr = data.constData();
        const char* end = ptr + data.size();
        while (ptr < end) {
            DWORD written = 0;
            if (!WriteFile(toChild, ptr, DWORD(end - ptr), &written, nullptr) || written == 0)
                return false;
            ptr += written;
        }
        return true;
    }
};

BridgeProcess g_bridge;

void stopBridge()
{
    g_bridge.close();
}

void ensureBridge(const QString& exe)
{
    if (g_bridge.alive())
        return;
    g_bridge.close();

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE childIn = nullptr;
    HANDLE childOut = nullptr;
    HANDLE nul = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa,
                             OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (nul == INVALID_HANDLE_VALUE || !CreatePipe(&childIn, &g_bridge.toChild, &sa, 0)
        || !CreatePipe(&g_bridge.fromChild, &childOut, &sa, 0)) {
        if (childIn)
            CloseHandle(childIn);
        if (childOut)
            CloseHandle(childOut);
        if (nul != INVALID_HANDLE_VALUE)
            CloseHandle(nul);
        g_bridge.close();
        throw std::runtime_error("OfficeBridge failed to start");
    }
    SetHandleInformation(g_bridge.toChild, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(g_bridge.fromChild, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdInput = childIn;
    si.hStdOutput = childOut;
    si.hStdError = nul;
    PROCESS_INFORMATION pi{};
    const std::wstring exeW = exe.toStdWString();
    std::wstring cmd = L"\"" + exeW + L"\" --server "
        + std::to_wstring(QCoreApplication::applicationPid());
    const std::wstring workDir = QFileInfo(exe).absolutePath().toStdWString();
    const BOOL ok = CreateProcessW(exeW.c_str(), cmd.data(), nullptr, nullptr, TRUE,
                                   CREATE_NO_WINDOW, nullptr, workDir.c_str(), &si, &pi);
    CloseHandle(childIn);
    CloseHandle(childOut);
    CloseHandle(nul);
    if (!ok) {
        g_bridge.close();
        throw std::runtime_error("OfficeBridge failed to start");
    }
    CloseHandle(pi.hThread);
    g_bridge.process = pi.hProcess;
    g_bridge.pending.clear();
}

// Pulls one complete response line out of the buffered output.
bool takeLine(BridgeProcess& bridge, QByteArray& line)
{
    const int nl = bridge.pending.indexOf('\n');
    if (nl < 0)
        return false;
    line = bridge.pending.left(nl);
    if (line.endsWith('\r'))
        line.chop(1);
    bridge.pending.remove(0, nl + 1);
    return true;
}

BridgeResult bridgeConvert(const QString& input, const QString& output,
                           const std::function<bool()>& cancelled, QString* error)
{
    if (!g_bridge.alive()) {
        *error = QStringLiteral("OfficeBridge is not running");
        return BridgeResult::Failed;
    }
    const QByteArray request =
        input.toUtf8().toBase64() + ' ' + output.toUtf8().toBase64() + '\n';
    if (!g_bridge.writeAll(request)) {
        *error = QStringLiteral("OfficeBridge did not accept request");
        return BridgeResult::Failed;
    }

    const auto handleLine = [error](const QByteArray& line) {
        if (line == "OK")
            return BridgeResult::Ok;
        if (line.startsWith("ERR ")) {
            *error = QString::fromUtf8(QByteArray::fromBase64(line.mid(4)));
            return BridgeResult::Rejected;
        }
        *error = QStringLiteral("OfficeBridge protocol error");
        return BridgeResult::Failed;
    };

    QElapsedTimer timer;
    timer.start();
    for (;;) {
        const bool readOk = g_bridge.readAvailable();
        QByteArray line;
        if (takeLine(g_bridge, line))
            return handleLine(line);
        if (!readOk || !g_bridge.alive()) {
            // Drain a last response the dying process may have written.
            g_bridge.readAvailable();
            if (takeLine(g_bridge, line))
                return handleLine(line);
            *error = QStringLiteral("OfficeBridge exited unexpectedly");
            return BridgeResult::Failed;
        }
        if (cancelled && cancelled())
            return BridgeResult::Cancelled;
        if (timer.elapsed() >= 300000)
            return BridgeResult::TimedOut;
        Sleep(20);
    }
}

// Converted PDFs are cached under %TEMP%/SpringQuickLook.Office/cache keyed by
// path/size/mtime, so re-previewing a document skips conversion entirely.
QString cacheDir()
{
    return QDir::tempPath() + QStringLiteral("/SpringQuickLook.Office/cache");
}

// Bump when the bridge's conversion output changes so stale PDFs are not reused.
constexpr const char* kCacheVersion = "v2";

QString cachePathFor(const QString& input)
{
    const QFileInfo fi(input);
    const QByteArray key = fi.absoluteFilePath().toUtf8()
        + '|' + QByteArray::number(fi.size())
        + '|' + QByteArray::number(fi.lastModified().toMSecsSinceEpoch())
        + '|' + QByteArray(kCacheVersion);
    return cacheDir() + QLatin1Char('/')
        + QString::fromLatin1(QCryptographicHash::hash(key, QCryptographicHash::Sha1).toHex())
        + QStringLiteral(".pdf");
}

void pruneCache(const QString& keepPath)
{
    const QDateTime now = QDateTime::currentDateTime();
    // Newest first; keep the entry we just produced and cap the rest.
    const QFileInfoList entries =
        QDir(cacheDir()).entryInfoList({QStringLiteral("*.pdf")}, QDir::Files, QDir::Time);
    qint64 total = 0;
    int count = 0;
    for (const QFileInfo& entry : entries) {
        const bool keep = entry.absoluteFilePath() == keepPath;
        const bool expired = entry.lastModified().daysTo(now) >= 7;
        if (!keep && expired) {
            QFile::remove(entry.absoluteFilePath());
            continue;
        }
        total += entry.size();
        ++count;
        if (!keep && (count > 8 || total > 300LL * 1024 * 1024)) {
            QFile::remove(entry.absoluteFilePath());
            --count;
            total -= entry.size();
        }
    }
}
#endif

#ifndef Q_OS_WIN
// LibreOffice headless is the document->PDF converter on non-Windows builds.
QString findSoffice()
{
    const QString bundled = QCoreApplication::applicationDirPath() + QStringLiteral("/soffice");
    if (QFileInfo(bundled).isExecutable())
        return bundled;
    for (const QString& name : {QStringLiteral("soffice"), QStringLiteral("libreoffice")}) {
        const QString found = QStandardPaths::findExecutable(name);
        if (!found.isEmpty())
            return found;
    }
    for (const QString& path : {QStringLiteral("/usr/bin/soffice"),
                                QStringLiteral("/usr/lib/libreoffice/program/soffice"),
                                QStringLiteral("/opt/libreoffice/program/soffice"),
                                QStringLiteral("/snap/bin/libreoffice")}) {
        if (QFileInfo(path).isExecutable())
            return path;
    }
    return {};
}
#endif

} // namespace

struct OfficeViewer::PdfCleanupState
{
    QString path;
    QString dir; // per-conversion work directory (removed after preview ends)
    bool cacheFile = false; // cached conversion: reuse across previews, don't delete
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
    m_isCancelled = ctx.isCancelled;
}

void OfficeViewer::load(const QString& path)
{
#ifdef Q_OS_WIN
    const QString exe = bridgeExe();
    if (!QFileInfo::exists(exe))
        throw std::runtime_error("OfficeBridge not deployed");

    const QString outDir = QDir::tempPath() + QStringLiteral("/SpringQuickLook.Office");
    if (!QDir().mkpath(outDir) || !QDir().mkpath(cacheDir()))
        throw std::runtime_error("cannot create Office conversion directory");

    m_pdfState = std::make_shared<PdfCleanupState>();
    const QString cached = cachePathFor(path);
    if (QFileInfo(cached).size() > 0) {
        // Converted earlier: reuse as-is, just bump its mtime for LRU pruning.
        QFile f(cached);
        if (f.open(QIODevice::ReadWrite))
            f.setFileTime(QDateTime::currentDateTime(), QFileDevice::FileModificationTime);
        m_pdfState->path = cached;
        m_pdfState->cacheFile = true;
    } else {
        const QString part = outDir + QLatin1Char('/')
            + QUuid::createUuid().toString(QUuid::WithoutBraces) + QStringLiteral(".part");
        m_pdfState->path = part;

        if (m_statusCallback)
            m_statusCallback(QStringLiteral("文档加载中…"));
        ensureBridge(exe);
        QString error;
        const BridgeResult result = bridgeConvert(path, part, m_isCancelled, &error);
        if (result == BridgeResult::Ok) {
            // Publish the finished conversion atomically under its cache key.
            bool stored = QFile::rename(part, cached);
            if (!stored && QFileInfo(cached).size() > 0) {
                QFile::remove(part); // another preview won the race
                stored = true;
            }
            if (!stored) {
                QFile::remove(part);
                stopBridge();
                throw std::runtime_error("cannot store converted pdf");
            }
            m_pdfState->path = cached;
            m_pdfState->cacheFile = true;
            pruneCache(cached);
        } else {
            QFile::remove(part);
            QFile::remove(part + QStringLiteral(".tmp"));
            if (result != BridgeResult::Rejected)
                stopBridge(); // killed or desynced; next preview starts a fresh server
            if (result == BridgeResult::Cancelled)
                throw std::runtime_error("cancelled");
            if (result == BridgeResult::TimedOut)
                throw std::runtime_error("OfficeBridge timed out");
            if (result == BridgeResult::Rejected)
                throw std::runtime_error("OfficeBridge conversion failed: "
                                         + error.left(300).toStdString());
            throw std::runtime_error("OfficeBridge failed: " + error.left(300).toStdString());
        }
    }
#else
    // LibreOffice headless conversion, then the same pdfium pipeline as the
    // Windows OfficeBridge (document -> PDF -> PdfViewer).
    const QString soffice = findSoffice();
    if (soffice.isEmpty()) {
        throw std::runtime_error(
            "LibreOffice is required to preview Office documents on Linux "
            "(install the libreoffice-* package)");
    }

    const QString workDir = QDir::tempPath() + QStringLiteral("/SpringQuickLook.Office/")
        + QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QString profileDir = workDir + QStringLiteral("/lo-profile");
    if (!QDir().mkpath(profileDir))
        throw std::runtime_error("cannot create Office conversion directory");

    m_pdfState = std::make_shared<PdfCleanupState>();
    m_pdfState->dir = workDir;
    // soffice names the output after the input document.
    m_pdfState->path = workDir + QLatin1Char('/')
        + QFileInfo(path).completeBaseName() + QStringLiteral(".pdf");

    if (m_statusCallback)
        m_statusCallback(QStringLiteral("文档加载中…"));
    QProcess proc;
    proc.start(soffice,
               {QStringLiteral("--headless"), QStringLiteral("--norestore"),
                QStringLiteral("--nolockcheck"),
                // Isolated profile so one conversion cannot lock another's.
                QStringLiteral("-env:UserInstallation=")
                    + QUrl::fromLocalFile(profileDir).toString(),
                QStringLiteral("--convert-to"), QStringLiteral("pdf"),
                QStringLiteral("--outdir"), workDir, path});
    if (!proc.waitForStarted(15000)) {
        proc.kill();
        proc.waitForFinished(3000);
        QDir(workDir).removeRecursively();
        throw std::runtime_error("LibreOffice failed to start");
    }
    const WaitResult result = waitForProcess(proc, 300000, m_isCancelled);
    if (result != WaitResult::Finished) {
        proc.kill();
        proc.waitForFinished(3000);
        QDir(workDir).removeRecursively();
        throw std::runtime_error(result == WaitResult::Cancelled
                                     ? "cancelled"
                                     : "LibreOffice conversion timed out");
    }
    if (proc.exitStatus() != QProcess::NormalExit || proc.exitCode() != 0
        || !QFileInfo::exists(m_pdfState->path)) {
        const QByteArray err =
            (proc.readAllStandardError() + proc.readAllStandardOutput()).left(300);
        QDir(workDir).removeRecursively();
        throw std::runtime_error("LibreOffice conversion failed: "
                                 + QString::fromUtf8(err).trimmed().toStdString());
    }
    // Drop the throw-away LibreOffice profile before rendering the PDF.
    QDir(profileDir).removeRecursively();
#endif

    if (m_statusCallback)
        m_statusCallback(QStringLiteral("文档加载中…"));
    const auto cleanupState = m_pdfState;
    m_pdf = std::make_unique<PdfViewer>([cleanupState] {
        if (!cleanupState->cacheFile)
            QFile::remove(cleanupState->path);
        if (!cleanupState->dir.isEmpty())
            QDir(cleanupState->dir).removeRecursively();
    });
    try {
        m_pdf->load(m_pdfState->path);
    } catch (...) {
        // Never keep a cache entry pdfium cannot open.
        if (m_pdfState->cacheFile) {
            QFile::remove(m_pdfState->path);
            m_pdfState->cacheFile = false;
        }
        throw;
    }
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
    if (!m_pdfLoaded && m_pdfState) {
        if (!m_pdfState->cacheFile)
            QFile::remove(m_pdfState->path);
        if (!m_pdfState->dir.isEmpty())
            QDir(m_pdfState->dir).removeRecursively();
    }
    m_pdfLoaded = false;
    m_pdfState.reset();
    m_statusCallback = {};
    m_isCancelled = {};
}