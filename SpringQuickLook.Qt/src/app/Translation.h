#pragma once

#include <QString>
#include <QStringList>

// Reads the same Translations.config XML as the C# TranslationHelper:
// <Translations><zh-CN><KEY>text</KEY>...</zh-CN>...</Translations>
namespace Translation {

void load(const QString& filePath = QStringLiteral(":/Translations.config"));
QString get(const QString& id, const QString& failsafe = QString());

// Substitutes C#-style {0},{1},... placeholders used in Translations.config.
QString format(const QString& id, const QStringList& args);

} // namespace Translation