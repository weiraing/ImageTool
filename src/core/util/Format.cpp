#include "core/util/Format.h"

namespace util {

QString humanSize(qint64 bytes)
{
    if (bytes < 0)
        return QStringLiteral("—");
    if (bytes < 1024)
        return QStringLiteral("%1 B").arg(bytes);
    if (bytes < 1024 * 1024)
        return QStringLiteral("%1 KB").arg(bytes / 1024.0, 0, 'f', 1);
    return QStringLiteral("%1 MB").arg(bytes / (1024.0 * 1024.0), 0, 'f', 2);
}

QString sanitizeFileName(const QString &name)
{
    QString s = name;
    const QString bad = QStringLiteral("\\/:*?\"<>|");
    for (const QChar c : bad)
        s.replace(c, QLatin1Char('_'));
    s = s.trimmed();
    while (s.endsWith(QLatin1Char('.')))
        s.chop(1);
    return s;
}

} // namespace util
