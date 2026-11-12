#pragma once

// 色板格的两态样式（BackSetDialog / BackEditDialog 共用一份，曾逐字重复两处）。
// ⚠️ QSS 必须写在控件自己身上 —— 全局 QWidget 样式盖不住它的 border。

#include "ui/Theme.h"

#include <QColor>
#include <QRgb>
#include <QString>

inline QString swatchStyle(QRgb fill, bool hasFill)
{
    return QStringLiteral("QPushButton{border:2px solid %1;%2}"
                          "QPushButton:checked{border:2px solid %3;}")
        .arg(QString::fromLatin1(Theme::kBorderStrong),
             hasFill ? QStringLiteral("background-color:%1;").arg(QColor(fill).name())
                     : QString(),
             QString::fromLatin1(Theme::kAccent));
}
