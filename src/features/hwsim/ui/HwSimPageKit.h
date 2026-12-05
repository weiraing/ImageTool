#pragma once

// 手写模拟页的「常量契约表 + 参数换算 + 控件小工具」：卡片装配（HwSimPageCards.cpp）与
// 页面主干（HwSimPage.cpp）共用，单独一个头文件，函数一律 inline（SealPageKit 同款范式）。

#include "features/hwsim/ui/HwSimPage.h"
#include "features/hwsim/HwSim.h"

#include <QAbstractSpinBox>
#include <QString>

namespace hwsimui {


// 成对行中缝：与 ParamCard::addPairRow 的等分半栏口径一致（marginwidthgate D 段同值）。
constexpr int kPairGap = 16;

// 裸值数字框转「最小宽贴合取值域极值、等分半栏内撑满」：px 数值框不带单位后缀
// （半栏里放不下，单位写进 tooltip）。
inline void stretchBare(QAbstractSpinBox *spin)
{
    const int fit = spin->minimumWidth();   // hugSpinBare 钉过的贴合宽
    spin->setMaximumWidth(QWIDGETSIZE_MAX);
    spin->setMinimumWidth(fit);
    spin->setSizePolicy(QSizePolicy::Expanding, spin->sizePolicy().verticalPolicy());
}

// px 数值框（成对行）：裸值、最小宽贴合极值，实际宽在等分半栏里吃掉标签后的余量。
inline QSpinBox *makePxSpin(int min, int max, int value, const QString &tip)
{
    auto *spin = new QSpinBox;
    spin->setRange(min, max);
    spin->setValue(value);
    spin->setToolTip(tip);
    ParamCard::hugSpinBare(spin);
    stretchBare(spin);
    return spin;
}

constexpr const char *kModule = "hwsim";

// 素材根 = <exe>/data/hwsim（分发素材与用户数据同在 data 树里，靠目录名分开；presets/user 是「另存为…」写的）。
// ⚠️ 路径解析已搬到 features/hwsim/HwSimPaths.{h,cpp}（hwsim::，有 hwsimpathgate 门禁）。
inline QString assetRoot()
{
    return appconfig::moduleDataDir(QString::fromUtf8(kModule));
}

// 参数预设 = 参考软件的 18 行纯文本，顺序**不能改**（两边预设可互相直接用）；字段序表与解析/序列化/列表装配
// 已搬到 features/hwsim/HwSimPreset.{h,cpp}（hwsimprestgate 门禁）。

constexpr int kDefFontSize = 100;
constexpr int kDefLineGap = 50;
constexpr int kDefWordSpacing = 0;
constexpr int kDefMarginUp = 200;
constexpr int kDefMarginDown = 500;
constexpr int kDefMarginLeft = 250;
constexpr int kDefMarginRight = 20;
// 边距 UI 单位毫米，按纸张资产 20 px/mm 换算（A4 = 210×297 mm = 4200×5940 px）；ini 与 18 行预设仍存像素
// （参考软件契约 + 老配置不动），换算只发生在界面两端（见 binder 边距四键）。
constexpr double kPxPerMm = 20.0;
// 导出清晰度的基准密度：本模块毫米⇄像素的唯一换算口径 kPxPerMm（20 px/mm ≈ 508 dpi）。
// 预览页按底图分辨率渲染；导出按所选 DPI 把「物理页尺寸 = 像素 ÷ 20mm」重新栅格化——
// A4 底图在 150/300/600 DPI 下分别出 1240×1754 / 2480×3508 / 4961×7016 px，物理页都是 210×297mm。
constexpr double kBaseDpi = kPxPerMm * 25.4;
// 段落缩进出厂默认 0（= 参考软件行为，不加缩进）——保证老用户的输出逐字节不变。
constexpr int kDefParagraphIndent = 0;
constexpr int kDefPerturbX = 4;
constexpr int kDefPerturbY = 4;
constexpr double kDefPerturbTheta = 0.05;          // 弧度口径（引擎/预设/ini 契约），勿动
// 界面出厂值（度）= 0.05 rad ≈ 2.86°；spin 2 位小数，写回预设 'f',2 仍是 "0.05"，老预设逐字节不变
constexpr double kDefPerturbThetaDeg = qRadiansToDegrees(kDefPerturbTheta);
// 笔迹深浅出厂 10%；⚠️ HwSim.h 引擎默认仍是 0 —— 直接调引擎的调用方与旧版逐字节兼容的口径不动，只改界面出厂值。
constexpr int kDefInkJitter = 10;
constexpr const char *kDefFontFile = "华阳手写体.ttf";
constexpr const char *kDefBgFile = "A4本子.jpg";

// 自动重绘防抖间隔
constexpr int kAutoPreviewMs = 500;

const QString kSampleText = QStringLiteral(
    "今天翻开笔记本，随手写下一些想法。\n\n"
    "有些字写得轻快，有些字却匆匆带过。看着这些不太工整的笔画，反而让人觉得亲切。\n\n"
    "不一定每一行都得整齐划一，写得自然一点，留住纸面上真实的温度。");

struct InkPreset
{
    const char *name;
    int r, g, b;
};

// 常用墨色取自参考站 ommcmm「手写文字生成器」的墨水色块（5 色）；行内平铺展示，末尾另有「自定义」色块开取色器。
const InkPreset kInkPresets[] = {
    {"深黑色",   0x26, 0x31, 0x41},
    {"蓝黑色",   0x24, 0x3b, 0x72},
    {"圆珠笔蓝", 0x31, 0x5b, 0xb7},
    {"墨灰色",   0x55, 0x53, 0x5b},
    {"朱砂色",   0xa0, 0x48, 0x45},
};
constexpr int kInkPresetCount = int(sizeof(kInkPresets) / sizeof(kInkPresets[0]));

// 一行两个参数：两半栏严格等分，中间留这段空白；定宽时代两组只隔 6px，视觉上黏在一起。
constexpr int kShortLabelWidth = 28;

// 导出重渲染的参数换算：全部像素量纲（字号/间距/边距/抖动幅度/段落缩进）按 s 倍整体放大，
// 角度与百分比量纲不动。排版逐项等比 ⇒ 同一 seed 出同一版面，笔画按目标密度重新落墨。
inline hwsim::Params scaledExportParams(const hwsim::Params &p, double s)
{
    hwsim::Params q = p;
    q.fontSize = qRound(p.fontSize * s);
    q.fontSizeSigma = qRound(p.fontSizeSigma * s);
    q.lineGap = qRound(p.lineGap * s);
    q.lineGapSigma = qRound(p.lineGapSigma * s);
    q.wordSpacing = qRound(p.wordSpacing * s);
    q.wordSpacingSigma = qRound(p.wordSpacingSigma * s);
    q.marginUp = qRound(p.marginUp * s);
    q.marginDown = qRound(p.marginDown * s);
    q.marginLeft = qRound(p.marginLeft * s);
    q.marginRight = qRound(p.marginRight * s);
    q.paragraphIndent = qRound(p.paragraphIndent * s);
    q.perturbXSigma = qRound(p.perturbXSigma * s);
    q.perturbYSigma = qRound(p.perturbYSigma * s);
    return q;
}


} // namespace hwsimui
