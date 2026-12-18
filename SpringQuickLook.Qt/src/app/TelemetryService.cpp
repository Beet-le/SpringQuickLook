#include "app/TelemetryService.h"

#include <QCoreApplication>
#include <QDate>
#include <QDateTime>
#include <QEventLoop>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkProxyFactory>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUrl>

#include <cmath>

namespace {

// The internal Seq collector (Raw Events Ingestion API, CLEF NDJSON).
// Ported verbatim from the C# TelemetryService: the single sanctioned hard-coded endpoint.
const QString kEndpoint = QStringLiteral("https://desktop.cqczy.cn/seq/api/events/raw?clef");
const QString kAppName = QStringLiteral("SpringQuickLook");

constexpr int kFirstFlushDelayMs = 20 * 1000;
constexpr int kFlushIntervalMs = 60 * 1000;
constexpr int kTransferTimeoutMs = 10 * 1000;
constexpr int kShutdownTimeoutMs = 500;
constexpr int kCapacity = 512;
constexpr int kMaxSamplesPerRequest = 100;

QNetworkRequest makeRequest()
{
    QNetworkRequest req{QUrl(kEndpoint)};
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/vnd.serilog.clef"));
    req.setRawHeader("Accept", "application/json");
    return req;
}

} // namespace

TelemetryService& TelemetryService::instance()
{
    static TelemetryService s_instance;
    return s_instance;
}

TelemetryService::TelemetryService(QObject* parent)
    : QObject(parent)
#ifdef Q_OS_WIN
    , m_userId(qEnvironmentVariable("USERNAME"))
#else
    , m_userId(qEnvironmentVariable("USER"))
#endif
{
    QNetworkProxyFactory::setUseSystemConfiguration(true);
    m_nam.setTransferTimeout(kTransferTimeoutMs);
}

void TelemetryService::start()
{
    if (m_started)
        return;
    m_started = true;

    record(QStringLiteral("session.start"), QString());

    // First flush after 20 s, then every 60 s.
    QTimer::singleShot(kFirstFlushDelayMs, this, [this] {
        flush();
        m_timer.setInterval(kFlushIntervalMs);
        connect(&m_timer, &QTimer::timeout, this, &TelemetryService::flush);
        m_timer.start();
    });
}

void TelemetryService::recordPreview(const QString& path)
{
    record(QStringLiteral("preview.opened"), path);
}

void TelemetryService::stop()
{
    if (!m_started)
        return;
    m_started = false;
    m_timer.stop();

    record(QStringLiteral("session.clean_shutdown"), QString());

    QString body;
    int count = 0;
    buildBody(body, count);
    if (count == 0)
        return;

    // Final delivery within the shutdown budget (spec §1.4).
    QNetworkReply* reply = m_nam.post(makeRequest(), body.toUtf8());
    QEventLoop loop;
    QTimer::singleShot(kShutdownTimeoutMs, &loop, &QEventLoop::quit);
    connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    loop.exec();
    reply->abort();
    reply->deleteLater();
}

void TelemetryService::record(const QString& eventName, const QString& path)
{
    // Never throws, never blocks the caller meaningfully.
    const Sample sample{
        QDateTime::currentMSecsSinceEpoch(),
        eventName,
        path.isEmpty() ? QString() : QFileInfo(path).fileName(),
    };

    QMutexLocker lock(&m_mutex);
    if (m_queue.size() >= kCapacity)
        return; // drop the newest so batches stay time-ordered
    m_queue.enqueue(sample);
}

void TelemetryService::flush()
{
    if (m_inFlight)
        return; // single-flight
    if (QDateTime::currentMSecsSinceEpoch() < m_nextAttemptMs)
        return; // backoff window

    QString body;
    int count = 0;
    buildBody(body, count);
    if (count == 0)
        return;

    m_inFlight = true;
    QNetworkReply* reply = m_nam.post(makeRequest(), body.toUtf8());
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        m_inFlight = false;
        if (reply->error() == QNetworkReply::NoError)
            m_failures = 0;
        else
            applyBackoff(); // batch already dequeued: dropped, never replayed
    });
}

void TelemetryService::buildBody(QString& body, int& count)
{
    const QString localDate = QDate::currentDate().toString(QStringLiteral("yyyy-MM-dd"));
    const QString appVersion = QCoreApplication::applicationVersion();

    QStringList lines;
    count = 0;

    QMutexLocker lock(&m_mutex);
    while (count < kMaxSamplesPerRequest && !m_queue.isEmpty()) {
        const Sample sample = m_queue.dequeue();

        QJsonObject obj{
            {QStringLiteral("@t"), QDateTime::fromMSecsSinceEpoch(sample.epochMs, Qt::UTC)
                                       .toString(QStringLiteral("yyyy-MM-dd'T'HH:mm:ss.zzz'Z'"))},
            {QStringLiteral("@mt"), QStringLiteral("%1 usage {EventName}").arg(kAppName)},
            {QStringLiteral("@l"), QStringLiteral("Information")},
            {QStringLiteral("AppName"), kAppName},
            {QStringLiteral("UserId"), m_userId},
            {QStringLiteral("Date"), localDate},
            {QStringLiteral("EventName"), sample.event},
            {QStringLiteral("Count"), 1},
        };
        if (!appVersion.isEmpty())
            obj.insert(QStringLiteral("AppVersion"), appVersion);
        if (!sample.fileName.isEmpty())
            obj.insert(QStringLiteral("FileName"), sample.fileName);

        lines << QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact));
        ++count;
    }

    body = lines.join(QLatin1Char('\n')); // NDJSON, no trailing newline
}

void TelemetryService::applyBackoff()
{
    const double delayMs = qMin(60000.0 * std::pow(2.0, qMin(m_failures, 5)), 1800000.0);
    m_nextAttemptMs = QDateTime::currentMSecsSinceEpoch() + qint64(delayMs);
    ++m_failures;
}