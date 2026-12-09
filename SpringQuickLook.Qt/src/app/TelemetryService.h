#pragma once

#include <QMutex>
#include <QNetworkAccessManager>
#include <QObject>
#include <QQueue>
#include <QTimer>

// Usage telemetry ported from the C# TelemetryService: batches preview events and
// uploads them to Seq as CLEF (NDJSON). Best-effort, never blocks/breaks the caller,
// drop-on-failure with exponential backoff, single-flight uploader.
class TelemetryService : public QObject
{
    Q_OBJECT
public:
    static TelemetryService& instance();

    void start();
    void stop();
    void recordPreview(const QString& path);

private:
    explicit TelemetryService(QObject* parent = nullptr);
    void record(const QString& eventName, const QString& path);
    void flush();
    void buildBody(QString& body, int& count);
    void applyBackoff();

    struct Sample {
        qint64 epochMs;
        QString event;
        QString fileName; // empty for session events; field omitted in CLEF
    };

    QQueue<Sample> m_queue;
    QMutex m_mutex;
    QNetworkAccessManager m_nam;
    QTimer m_timer;
    QString m_userId;
    bool m_started = false;
    bool m_inFlight = false;
    int m_failures = 0;
    qint64 m_nextAttemptMs = 0;
};