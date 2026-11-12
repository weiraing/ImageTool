#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

#include "features/idphoto/IdLayout.h"

namespace algo {

// 冲印设置里自建的纸张（mm，竖向基准 宽×高；与 SheetPaper 内置纸同口径）。
struct CustomPaper {
    QString name;
    double wmm = 102.0;
    double hmm = 152.0;
};

QVector<CustomPaper> customPapers(const QString &moduleDataDir);
bool saveCustomPapers(const QString &moduleDataDir, const QVector<CustomPaper> &papers);

QStringList printSetNames(const QString &moduleDataDir, const QString &specId);
bool savePrintSet(const QString &moduleDataDir, const QString &specId,
                  const QString &name, const SheetParams &p);
bool loadPrintSet(const QString &moduleDataDir, const QString &specId,
                  const QString &name, SheetParams *out);
bool removePrintSet(const QString &moduleDataDir, const QString &specId,
                    const QString &name);

} // namespace algo
