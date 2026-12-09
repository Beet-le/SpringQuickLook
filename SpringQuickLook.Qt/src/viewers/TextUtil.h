#pragma once

#include <QByteArray>
#include <QString>
#include <QStringDecoder>

#include <utility>

namespace TextUtil {

// BOM-aware decoding: UTF-8 / UTF-16 LE/BE, then strict UTF-8, then system ANSI.
inline QString decode(const QByteArray& bytes)
{
    if (bytes.startsWith("\xEF\xBB\xBF"))
        return QString::fromUtf8(bytes.mid(3));
    if (bytes.startsWith("\xFF\xFE"))
        return QString::fromUtf16(reinterpret_cast<const char16_t*>(bytes.constData() + 2),
                                  (bytes.size() - 2) / 2);
    if (bytes.startsWith("\xFE\xFF")) {
        QByteArray swapped = bytes.mid(2);
        for (int i = 0; i + 1 < swapped.size(); i += 2)
            std::swap(swapped[i], swapped[i + 1]);
        return QString::fromUtf16(reinterpret_cast<const char16_t*>(swapped.constData()),
                                  swapped.size() / 2);
    }

    QStringDecoder utf8(QStringDecoder::Utf8);
    const QString s = utf8.decode(bytes);
    if (!utf8.hasError())
        return s;

    QStringDecoder local(QStringDecoder::System);
    return local.decode(bytes);
}

} // namespace TextUtil