#pragma once

#include <QString>

namespace util {

QString humanSize(qint64 bytes);

QString sanitizeFileName(const QString &name);

} // namespace util
