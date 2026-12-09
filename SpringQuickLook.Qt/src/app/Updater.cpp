#include "app/Updater.h"

#include "app/TrayIcon.h"
#include "app/Translation.h"

#include <QCoreApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkProxyFactory>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUrl>
#include <QVersionNumber>

namespace {

// Ported verbatim from the C# Updater (GitHub releases API).
const QString kLatestUrl = QStringLiteral("https://api.github.com/repos/QL-Win/QuickLook/releases/latest");

} // namespace

namespace Updater {

void checkForUpdates(TrayIcon* tray, bool silent)
{
    QNetworkProxyFactory::setUseSystemConfiguration(true);

    auto* nam = new QNetworkAccessManager;
    nam->setTransferTimeout(15 * 1000);

    QNetworkRequest req{QUrl(kLatestUrl)};
    req.setRawHeader("User-Agent", "curl/8.20.0");

    QNetworkReply* reply = nam->get(req);
    QObject::connect(reply, &QNetworkReply::finished, tray, [reply, nam, tray, silent] {
        reply->deleteLater();
        nam->deleteLater();

        if (reply->error() != QNetworkReply::NoError) {
            if (!silent)
                tray->showNotification(QString(),
                    Translation::format(QStringLiteral("Update_Error"), {reply->errorString()}));
            return;
        }

        const QJsonObject obj = QJsonDocument::fromJson(reply->readAll()).object();
        const QString tag = obj.value(QStringLiteral("tag_name")).toString();
        const QVersionNumber remote = QVersionNumber::fromString(tag);
        const QVersionNumber local = QVersionNumber::fromString(QCoreApplication::applicationVersion());

        if (remote.isNull() || remote <= local) {
            if (!silent)
                tray->showNotification(QString(), Translation::get(QStringLiteral("Update_NoUpdate")));
            return;
        }

        tray->showNotification(QString(),
            Translation::format(QStringLiteral("Update_Found"), {tag}));
    });
}

} // namespace Updater