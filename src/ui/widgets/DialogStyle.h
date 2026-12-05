#pragma once

// 证件照各子对话框的统一样式片段。色值只从 Theme 取（与 style.qss 同源），
// 别再在对话框里手抄 #2F6FEB / #D2D4D9 / #E9F0FE —— 以前十几处副本，
// 改一次主题要逐个找，还容易出现「这个窗浅蓝、那个窗灰字」的漂移。
// 门禁按字面量断言，这里输出的正是 Theme 常量展开后的字面色值。

#include "ui/Theme.h"

#include <QString>

namespace ui::dialogStyle {

// ⚠️ selector 留空 = 声明连同调色板漏给所有子孙（悬浮提示 QTipLabel 也算），带 tooltip 的控件必须传。
inline QString scopedDecls(const QString &selector, const QString &decls)
{
    return selector.isEmpty() ? decls
                              : selector + QLatin1Char('{') + decls + QLatin1Char('}');
}

// 顶部引导句：次要文字、无底色。
inline QString guide(const QString &selector = QString())
{
    return scopedDecls(selector,
                       QStringLiteral("color:%1;font-size:12px;background:transparent;")
                           .arg(QLatin1String(theme::kTextSecondary)));
}

// 状态文字：更淡一档的 11px，不带底色。
inline QString status(const QString &selector = QString())
{
    return scopedDecls(selector,
                       QStringLiteral("color:%1;font-size:11px;background:transparent;")
                           .arg(QLatin1String(theme::kTextMuted)));
}

// 分组小标题（「① 原图」「纯色」）：次要色 11px 半粗。
inline QString section(const QString &selector = QString())
{
    return scopedDecls(selector,
                       QStringLiteral("color:%1;font-size:11px;font-weight:600;"
                                      "background:transparent;")
                           .arg(QLatin1String(theme::kTextSecondary)));
}

// 强调徽标（半径读数 / 工具名 /「双击完成」）：浅蓝胶囊 + 强调字。
// 深字压浅蓝看不清，文字一律走 kAccent，不再用 kText。
inline QString badge(const QString &selector = QString())
{
    return scopedDecls(selector,
                       QStringLiteral("background:%1;color:%2;border-radius:4px;"
                                      "padding:2px 8px;font-size:11px;font-weight:600;")
                           .arg(QLatin1String(theme::kAccentSoft), QLatin1String(theme::kAccent)));
}

// 整条提示信息条（对话框唯一主引导，如肩膀矫正）：浅蓝底 + 强调字，
// 比 badge 大一号。深字压浅蓝像报错横幅，文字一律走 kAccent。
inline QString noticeBar(const QString &selector = QString())
{
    return scopedDecls(selector,
                       QStringLiteral("background:%1;color:%2;font-size:12px;font-weight:600;"
                                      "padding:6px 10px;border-radius:5px;")
                           .arg(QLatin1String(theme::kAccentSoft), QLatin1String(theme::kAccent)));
}

// 1px 分隔线（OpsSep / SecSep 通用）。
inline QString separator()
{
    return QStringLiteral("QFrame{background:%1;border:0;min-height:1px;max-height:1px;}")
        .arg(QLatin1String(theme::kBorder));
}

// 白底描边卡（Pnl_Color 等）。⚠️ 必须带选择器：Qt 里无选择器的声明会泄漏给所有子孙控件，
// 面板里的小标题/勾选框会跟着长出同样的 1px 圆角框（用户实测报的就是这个）。
inline QString panel(const QString &selector)
{
    return selector + QStringLiteral("{background:%1;border:1px solid %2;border-radius:6px;}")
                          .arg(QLatin1String(theme::kSurface),
                               QLatin1String(theme::kBorderStrong));
}

// 画布外框：浅灰底 + 1px 描边。selector 由调用方给（如 QScrollArea#ScrollArea_Detail）。
inline QString canvasFrame(const QString &selector)
{
    return selector + QStringLiteral("{border:1px solid %1;border-radius:6px;background:%2;}")
                          .arg(QLatin1String(theme::kBorderStrong),
                               QLatin1String(theme::kWindowBg));
}

// 画布 viewport / 自绘画布底衬。selector 由调用方给（viewport 用 QWidget#qt_scrollarea_viewport）。
inline QString canvasBackdrop(const QString &selector = QString())
{
    return scopedDecls(selector, QStringLiteral("background:%1;")
                                    .arg(QLatin1String(theme::kWindowBg)));
}

// 次级按钮：白底描边，四态写全（属性选择器压过全局 QPushButton 规则）。
inline QString button()
{
    return QStringLiteral(
        "QPushButton{background:%1;border:1px solid %2;border-radius:5px;"
        "padding:3px 10px;min-height:20px;}"
        "QPushButton:hover{border-color:%3;color:%4;}"
        "QPushButton:pressed{background:%5;}"
        "QPushButton:disabled{color:%6;background:%7;border-color:%8;}")
        .arg(QLatin1String(theme::kSurface), QLatin1String(theme::kBorderStrong),
             QLatin1String(theme::kAccent), QLatin1String(theme::kAccentHover),
             QLatin1String(theme::kAccentSoft), QLatin1String(theme::kTextMuted),
             QLatin1String(theme::kWindowBg), QLatin1String(theme::kBorder));
}

// 强调按钮（「处理」等主动作，不带 #Btn_Ok 选择器）：accent 底白字，四态写全。
inline QString accentButton()
{
    return QStringLiteral(
        "QPushButton{background:%1;color:%2;border:1px solid %1;"
        "border-radius:5px;padding:4px 10px;min-height:22px;font-weight:600;}"
        "QPushButton:hover{background:%3;border-color:%3;}"
        "QPushButton:pressed{background:%4;border-color:%4;}"
        "QPushButton:disabled{background:%5;color:%6;border-color:%5;}")
        .arg(QLatin1String(theme::kAccent), QLatin1String(theme::kSurface),
             QLatin1String(theme::kAccentHover), QLatin1String(theme::kAccentPressed),
             QLatin1String(theme::kWindowBg), QLatin1String(theme::kTextMuted));
}

// 强调按钮（确定 / 开始处理）：accent 底白字，四态写全。
inline QString primaryButton()
{
    return QStringLiteral(
        "QPushButton#Btn_Ok{background:%1;color:%2;border:1px solid %1;"
        "border-radius:5px;padding:3px 12px;min-height:20px;font-weight:600;}"
        "QPushButton#Btn_Ok:hover{background:%3;border-color:%3;}"
        "QPushButton#Btn_Ok:pressed{background:%4;border-color:%4;}"
        "QPushButton#Btn_Ok:disabled{background:%5;color:%6;border-color:%5;}")
        .arg(QLatin1String(theme::kAccent), QLatin1String(theme::kSurface),
             QLatin1String(theme::kAccentHover), QLatin1String(theme::kAccentPressed),
             QLatin1String(theme::kBorder), QLatin1String(theme::kTextMuted));
}

// 扁平次级按钮（撤销 / 恢复 / 重载 / 清除区域）：常态无框透明，悬停才浮出描边。
inline QString flatButton(const QString &objectName)
{
    return QStringLiteral(
        "QPushButton#%1{border-color:transparent;background:transparent;color:%2;}"
        "QPushButton#%1:hover{border-color:%3;background:%4;color:%5;}"
        "QPushButton#%1:pressed{background:%6;}"
        "QPushButton#%1:disabled{color:%7;background:transparent;border-color:transparent;}")
        .arg(objectName, QLatin1String(theme::kTextSecondary),
             QLatin1String(theme::kBorderStrong), QLatin1String(theme::kSurface),
             QLatin1String(theme::kAccentHover), QLatin1String(theme::kAccentSoft),
             QLatin1String(theme::kTextMuted));
}

// 卡片式 QGroupBox（工具 / 操作）：白底 1px 描边 6px 圆角，标题次要色。
inline QString card()
{
    return QStringLiteral(
        "QGroupBox{background:%1;border:1px solid %2;border-radius:6px;"
        "margin-top:7px;padding:6px 6px 4px 6px;}"
        "QGroupBox::title{subcontrol-origin:margin;left:8px;padding:0 4px;"
        "color:%3;font-size:11px;}")
        .arg(QLatin1String(theme::kSurface), QLatin1String(theme::kBorderStrong),
             QLatin1String(theme::kTextSecondary));
}

// 软按钮（透明底、悬停浮出）：与扁平次级按钮同一套取色，但保留按钮本身的 padding。
inline QString softButton()
{
    return QStringLiteral(
        "QPushButton{background:transparent;border:1px solid transparent;border-radius:5px;"
        "padding:3px 10px;min-height:20px;color:%1;}"
        "QPushButton:hover{background:%2;}"
        "QPushButton:pressed{background:%3;}"
        "QPushButton:disabled{color:%4;background:transparent;}")
        .arg(QLatin1String(theme::kTextSecondary), QLatin1String(theme::kWindowBg),
             QLatin1String(theme::kAccentSoft), QLatin1String(theme::kTextMuted));
}

// 透明操作组外壳（GB_Operate）：必须显式写 border:0 + background:transparent，
// 全局 QWidget 规则会把裸 QGroupBox 刷成灰块（门禁有像素断言）。
inline QString flatGroup(const QString &objectName)
{
    return QStringLiteral("QGroupBox#%1{border:0;background:transparent;margin:0;padding:0;}")
        .arg(objectName);
}

} // namespace ui::dialogStyle
