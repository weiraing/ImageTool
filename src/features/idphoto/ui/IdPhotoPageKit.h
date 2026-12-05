#pragma once

// 证件照页的「常量契约表 + 底色预设表 + 小帮手」：卡片装配（IdPhotoPageCards.cpp）与
// 页面主干（IdPhotoPage.cpp）共用，单独一个头文件（SealPageKit 同款范式）。

#include "features/idphoto/ui/IdPhotoPage.h"

#include "ui/Theme.h"

namespace idphotoui {


constexpr int kToneRange = 100;

// 抠图参数不曝光给界面（抠图入口只有 一键完成 与 智能背景替换编辑器）；值为出厂默认。
constexpr int kMattingTolerance = 40;
constexpr int kMattingFeather = 2;
constexpr int kMattingShift = 0;

inline QRect pixelRect(const QRectF &r)
{
    return QRect(qRound(r.left()), qRound(r.top()), qRound(r.width()), qRound(r.height()));
}

// 底色快捷色板（与国内证件照常用底色对齐）；⚠️ name 存中文原文：它是显示名 + 底色按钮无障碍名；规格自带的底色枚举走 algo::bgColorByName()。
struct BgPreset {
    const char *name;
    QRgb rgb;
};

const BgPreset kBgPresets[] = {
    {"白",   qRgb(255, 255, 255)},
    {"蓝",   qRgb(0x43, 0x8E, 0xDB)},
    {"红",   qRgb(0xBE, 0x00, 0x11)},
    {"深蓝", qRgb(0x2C, 0x4A, 0x80)},
    {"灰",   qRgb(0xDC, 0xDC, 0xDC)},
};

inline QString bgPresetDisplayName(const BgPreset &p)
{
    return IdPhotoPage::tr(p.name);
}

inline QString bgHintChips(const QString &enumText)
{
    const QStringList names = algo::bgColorNames(enumText);
    if (names.isEmpty())
        return IdPhotoPage::tr("不限");
    QStringList chips;
    for (const QString &n : names) {
        const QRgb rgb = algo::bgColorByName(n);
        const QString color = rgb != 0 ? QColor(rgb).name()
                                       : QColor(theme::kTextMuted).name();
        chips << QStringLiteral("<span style='color:%1'>■</span>%2").arg(color, n);
    }
    return chips.join(u' ');
}


} // namespace idphotoui
