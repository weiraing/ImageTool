#pragma once

#include "features/idphoto/IdBackSet.h"
#include "features/idphoto/IdPipeline.h"

#include <QImage>
#include <QPointF>
#include <QRgb>
#include <QSize>
#include <QString>
#include <QVector>

namespace algo {

// 「智能背景替换编辑器」的纯算法层（复刻 TFRM_BACK / 第三方控件 TBackRubber，见 CUT15.md）。
// 原流程：原图 → 魔术擦涂/擦（Radius=12，清除 = 擦掉涂抹过多的部分）→ 「处 理」合成蒙版
//（涂过的 = 0xFF 背景，被清除的 = 0x00 前景；原版另有方向渐变羽化，见 CUT15 §6 待考）。
// ⚠️ TBackRubber 无源码无文档，本层是按可观测行为+反汇编结构重建的等价实现（非逐字搬迁），取舍出处见 CUT15.md §2。
// 半径的滚轮步进/夹取不在这层：归 DetailCanvas（BrushCanvas::radiusMax_）与对话框接线。

struct BackEraserStroke {
    QPointF pos;
    int radius = 12;
    bool clear = false;
};

// 蒙版三态值（paintEraserMask 的合成口径；对话框的增量绘制共用同一套常量）
inline constexpr int kEraserBg = 0xFF;
inline constexpr int kEraserSoft = 0x80;
inline constexpr int kEraserFg = 0x00;

// 魔术擦两层语义（复刻 TBackRubber 0x540C84 实测）：单标记层、**后到优先** ——
// 涂抹 = 置位 0xFF（背景），清除 = 写 0x80（已擦除/恢复人像）。清除只擦涂抹过多的部分。
void stampDisc(QImage &layer, const QPointF &c, double r, int value);

// 笔画序列 → 8 位标记蒙版（Format_Grayscale8），**按时间顺序盖章、后到优先**：
// 涂抹 ⇒ 0xFF（背景），清除 ⇒ 0x80（已擦除/恢复人像），未触 ⇒ 0x00；
// seedPaint（可选）= 预置涂抹层（打开对话框时由既有 matte 边缘生成的绿圈）铺底，同样可被清除。
// 圆刷按半径整数圆盘光栅化。
QImage paintEraserMask(const QSize &size, const QVector<BackEraserStroke> &strokes,
                       const QImage &seedPaint = QImage());

// 从既有抠图 matte 的 alpha 边缘生成预置涂抹带（复刻原版打开对话框即有的人像轮廓绿圈）：
// 内容 = alpha ≥ 8 的像素（AI 仍要渲染的内容，含半透明发丝），band = 距内容 ≤ radius 的
// **背景像素**（alpha < 8）——锚点在内容边界、只向背景侧推进，内容像素一律清 0。
// 返回 Format_Grayscale8（255 = 预置涂抹），尺寸同 matte；matte 为空则返回空图。
QImage matteEdgeBand(const QImage &matte, int radius);

// 处理合成（复刻原版口径：背景在进对话框前已抠好，涂抹/清除只是修边）——
//   逐像素 alpha：标记 0xFF（涂抹/绿圈）⇒ 0（补抠背景，修「抠图不完全」）
//   > 标记 0x80（清除）⇒ 255（恢复人像，修「抠图不完美」）> baseMatte alpha（既有抠图，含发丝半透明）。
// RGB = unmix(原图, alpha, B)：B = baseMatte alpha<8 像素的原图均值（原版 0x541958 的背景色估计），
// 半透明像素按 F=(I−(1−a)B)/a 去污染，贴新底不出光晕。baseMatte 为空 ⇒ 退化为不透明底 + 笔画覆盖。
QImage composeAdjustedCutout(const QImage &src, const QImage &baseMatte, const QImage &strokeMask);

// 「处  理」的蒙版清理步（复刻 Btn_RunClick → BackRubber 处理段，0x541958 的孤点清理）。
QImage processMask(const QImage &mask);

struct BackEditResult {
    IdBgKind kind = IdBgKind::Color;
    QRgb color = qRgb(255, 255, 255);
    QString imagePath;
};
BackEditResult presetToBackEditResult(const BackgroundPreset &p, const QString &specsDir);

QImage composeBackEdit(const QImage &cutout, const BackEditResult &r);

} // namespace algo
