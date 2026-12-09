#include "app/Translation.h"

#include <QDomDocument>
#include <QFile>
#include <QHash>
#include <QLocale>

namespace {

QHash<QString, QHash<QString, QString>> g_langs;

QString lookup(const QString& lang, const QString& id)
{
    const auto it = g_langs.constFind(lang);
    if (it == g_langs.constEnd())
        return {};
    return it->value(id);
}

} // namespace

namespace Translation {

void load(const QString& filePath)
{
    g_langs.clear();

    QFile f(filePath);
    if (!f.open(QIODevice::ReadOnly))
        return;

    QDomDocument doc;
    if (!doc.setContent(&f))
        return;

    const QDomElement root = doc.documentElement();
    for (QDomElement lang = root.firstChildElement(); !lang.isNull(); lang = lang.nextSiblingElement()) {
        QHash<QString, QString> entries;
        for (QDomElement e = lang.firstChildElement(); !e.isNull(); e = e.nextSiblingElement())
            entries.insert(e.tagName(), e.text());
        g_langs.insert(lang.tagName(), entries);
    }
}

QString get(const QString& id, const QString& failsafe)
{
    const QString locale = QLocale::system().bcp47Name(); // e.g. "zh-CN"

    QString s = lookup(locale, id);
    if (!s.isEmpty())
        return s;

    const int dash = locale.indexOf(QLatin1Char('-'));
    if (dash > 0) {
        s = lookup(locale.left(dash), id);
        if (!s.isEmpty())
            return s;
    }

    s = lookup(QStringLiteral("en"), id);
    if (!s.isEmpty())
        return s;

    return failsafe.isEmpty() ? id : failsafe;
}

QString format(const QString& id, const QStringList& args)
{
    QString s = get(id);
    for (int i = 0; i < args.size(); ++i)
        s.replace(QStringLiteral("{%1}").arg(i), args.at(i));
    return s;
}

} // namespace Translation