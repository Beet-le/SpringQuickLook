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
    if (it != g_langs.constEnd())
        return it->value(id);
    // Config keys use canonical casing (zh-CN, pt-BR); be lenient anyway.
    for (auto i = g_langs.constBegin(); i != g_langs.constEnd(); ++i) {
        if (i.key().compare(lang, Qt::CaseInsensitive) == 0)
            return i.value().value(id);
    }
    return {};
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
    // QLocale::system().bcp47Name() can drop the region ("zh" instead of
    // "zh-CN" on Chinese Windows in Qt 6.12), so collect every plausible tag
    // from the full locale name and the UI language list first.
    QStringList candidates;
    const auto addCandidate = [&candidates](QString tag) {
        tag.replace(QLatin1Char('_'), QLatin1Char('-'));
        tag = tag.trimmed();
        if (!tag.isEmpty() && !candidates.contains(tag, Qt::CaseInsensitive))
            candidates.append(tag);
    };
    const QLocale sys = QLocale::system();
    addCandidate(sys.name());      // e.g. "zh-CN"
    addCandidate(sys.bcp47Name()); // e.g. "zh"
    for (const QString& tag : sys.uiLanguages())
        addCandidate(tag);         // e.g. "zh-Hans-CN", "zh-CN", "zh"

    for (const QString& tag : candidates) {
        const QString s = lookup(tag, id);
        if (!s.isEmpty())
            return s;
    }

    // Script-qualified tags ("zh-Hans-CN") -> language + region or script.
    for (const QString& tag : candidates) {
        const QStringList parts = tag.split(QLatin1Char('-'), Qt::SkipEmptyParts);
        if (parts.size() >= 2) {
            QString s = lookup(parts.first() + QLatin1Char('-') + parts.last(), id);
            if (!s.isEmpty())
                return s;
            if (parts.size() >= 3) {
                s = lookup(parts.first() + QLatin1Char('-') + parts.at(1), id);
                if (!s.isEmpty())
                    return s;
            }
        }
    }

    // Chinese script without a matching region: map Hans/Hant to zh-CN/zh-TW.
    for (const QString& tag : candidates) {
        if (tag.startsWith(QLatin1String("zh"), Qt::CaseInsensitive)) {
            const bool traditional = tag.contains(QLatin1String("Hant"), Qt::CaseInsensitive)
                || tag.contains(QLatin1String("TW"), Qt::CaseInsensitive)
                || tag.contains(QLatin1String("HK"), Qt::CaseInsensitive)
                || tag.contains(QLatin1String("MO"), Qt::CaseInsensitive);
            const QString s = lookup(traditional ? QStringLiteral("zh-TW") : QStringLiteral("zh-CN"), id);
            if (!s.isEmpty())
                return s;
        }
    }

    QString s = lookup(QStringLiteral("en"), id);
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