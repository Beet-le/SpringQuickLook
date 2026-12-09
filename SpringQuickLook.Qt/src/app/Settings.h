#pragma once

#include <QString>
#include <QVariant>

// Compatible with the C# SettingHelper: <Settings><Key>Value</Key></Settings>
// stored in %APPDATA%\pooi.moe\SpringQuickLook\<domain>.config,
// or <exeDir>\UserData\ when <exeDir>\portable.lock exists.
namespace Settings {

QString localDataPath();
bool isPortable();

QVariant get(const QString& id, const QVariant& failsafe = {},
             const QString& domain = QStringLiteral("SpringQuickLook"));
void set(const QString& id, const QVariant& value,
         const QString& domain = QStringLiteral("SpringQuickLook"));

inline bool getBool(const QString& id, bool failsafe = false)
{
    return get(id, failsafe).toBool();
}

} // namespace Settings