#pragma once

// 色板格（对话框）与参数卡色块共用一份外观定义：手写「墨色」行必须和证件照「背景」卡同尺寸同描边。
// ⚠️ QSS 必须写在控件自己身上 —— 全局 QWidget 样式盖不住它的 border。

#include "ui/Theme.h"

#include <QColor>
#include <QRgb>
#include <QSize>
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

// 参数卡里的平铺色块：26×22、4px 圆角、未选中 1px 中性描边 / 选中 2px 强调色描边。
constexpr int kCardSwatchW = 26;
constexpr int kCardSwatchH = 22;

inline QSize cardSwatchSize()
{
    return QSize(kCardSwatchW, kCardSwatchH);
}

inline QString cardSwatchStyle(QRgb fill, bool hasFill, bool selected)
{
    const QString bg = hasFill
        ? QColor(fill).name()
        : QStringLiteral("qconicalgradient(cx:0.5, cy:0.5, angle:0, "
                         "stop:0 #e53935, stop:0.25 #fb8c00, stop:0.5 #43a047, "
                         "stop:0.75 #1e88e5, stop:1 #e53935)");
    return QStringLiteral("QPushButton{background:%1;border:%2px solid %3;border-radius:4px;}")
        .arg(bg,
             QString::number(selected ? 2 : 1),
             QColor(selected ? Theme::kAccent : Theme::kBorderStrong).name());
}
