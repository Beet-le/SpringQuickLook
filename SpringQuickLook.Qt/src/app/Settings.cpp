#include "app/Settings.h"

#include <QCoreApplication>
#include <QDir>
#include <QDomDocument>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QStandardPaths>
#include <QTextStream>

namespace {

QHash<QString, QDomDocument> g_cache;

QString configPath(const QString& domain)
{
    return Settings::localDataPath() + domain + QStringLiteral(".config");
}

QDomDocument createConfig(const QString& file)
{
    QDomDocument doc;
    doc.appendChild(doc.createElement(QStringLiteral("Settings")));
    QFile f(file);
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        QTextStream out(&f);
        doc.save(out, 2);
    }
    return doc;
}

QDomDocument& configFile(const QString& file)
{
    auto it = g_cache.find(file);
    if (it != g_cache.end())
        return it.value();

    QDir().mkpath(QFileInfo(file).absolutePath());

    QDomDocument doc;
    bool loaded = false;
    if (QFile::exists(file)) {
        QFile f(file);
        if (f.open(QIODevice::ReadOnly))
            loaded = static_cast<bool>(doc.setContent(&f));
    }
    if (!loaded || doc.documentElement().tagName() != QLatin1String("Settings"))
        doc = createConfig(file);

    return g_cache.insert(file, doc).value();
}

} // namespace

namespace Settings {

bool isPortable()
{
    return QFileInfo::exists(QCoreApplication::applicationDirPath() + QStringLiteral("/portable.lock"));
}

QString localDataPath()
{
    if (isPortable())
        return QCoreApplication::applicationDirPath() + QStringLiteral("/UserData/");
#ifdef Q_OS_WIN
    return qEnvironmentVariable("APPDATA") + QStringLiteral("/pooi.moe/SpringQuickLook/");
#else
    // Follow the XDG base directory spec (~/.local/share by default).
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)
        + QStringLiteral("/pooi.moe/SpringQuickLook/");
#endif
}

QVariant get(const QString& id, const QVariant& failsafe, const QString& domain)
{
    QDomDocument& doc = configFile(configPath(domain));
    const QDomElement e = doc.documentElement().firstChildElement(id);
    if (e.isNull())
        return failsafe;

    const QString text = e.text();
    switch (failsafe.typeId()) {
    case QMetaType::Bool:
        return text.compare(QLatin1String("true"), Qt::CaseInsensitive) == 0
            || text == QLatin1String("1");
    case QMetaType::Int:
    case QMetaType::LongLong: {
        bool ok = false;
        const qlonglong v = text.toLongLong(&ok);
        return ok ? QVariant(v) : failsafe;
    }
    case QMetaType::Double: {
        bool ok = false;
        const double v = text.toDouble(&ok);
        return ok ? QVariant(v) : failsafe;
    }
    default:
        return text;
    }
}

void set(const QString& id, const QVariant& value, const QString& domain)
{
    const QString file = configPath(domain);
    QDomDocument& doc = configFile(file);

    QString text;
    if (value.typeId() == QMetaType::Bool)
        text = value.toBool() ? QStringLiteral("True") : QStringLiteral("False"); // match .NET bool.ToString()
    else
        text = value.toString();

    QDomElement e = doc.documentElement().firstChildElement(id);
    if (e.isNull()) {
        e = doc.createElement(id);
        doc.documentElement().appendChild(e);
    }
    // Replace existing text node(s)
    while (!e.firstChild().isNull())
        e.removeChild(e.firstChild());
    e.appendChild(doc.createTextNode(text));

    QFile f(file);
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        QTextStream out(&f);
        doc.save(out, 2);
    }
}

} // namespace Settings