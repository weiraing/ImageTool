#pragma once

#include "features/idphoto/IdBackset.h"
#include "features/idphoto/IdPipeline.h"

#include <QImage>
#include <QPointF>
#include <QRect>
#include <QRgb>
#include <QSize>
#include <QString>
#include <QVector>

namespace algo {

// 「智能背景替换编辑器」的纯算法层（复刻 TFRM_BACK / 第三方控件 TBackRubber，见 CUT15.md）。原流程：原图 → 魔术擦（Radius=12）涂满粘合区 → 「处 理」转三级蒙版（0xFF 背景/0x80...
// ⚠️ TBackRubber 无源码无文档，本层是按可观测行为+反汇编结构重建的等价实现（非逐字搬迁），取舍出处见 CUT15.md §2。

// 魔术擦半径滚轮步进（复刻 FormMouseWheelUp/Down）：Down = min(100, Radius+1)、Up = max(2, Radius−1)，闭区间 [2,100]。
// 到边界不夹取到边界值而是原地不动 —— 与 BrushCanvas 既有口径一致。
int stepRubberRadius(int radius, int delta);

struct BackEraserStroke {
    QPointF pos;
    int radius = 12;
    bool clear = false;
};

// 蒙版三态值（paintEraserMask 的合成口径；对话框的增量绘制共用同一套常量）
inline constexpr int kEraserBg = 0xFF;
inline constexpr int kEraserSoft = 0x80;
inline constexpr int kEraserFg = 0x00;

void stampDisc(QImage &layer, const QPointF &c, double r, int value);

// 把 paint/clear 两层按「paint 优先于 clear」合成进 out（Grayscale8、与图层同尺寸）。
// region 为空 = 全图；否则只重写该区域（BackEditDialog 笔画增量用）。
void composeEraserMaskInto(QImage &out, const QImage &paintLayer, const QImage &clearLayer,
                           const QRect &region = QRect());

// 笔画序列 → 8 位蒙版（Format_Grayscale8）：涂抹 ⇒ 0xFF（确定背景粘合区）、清除 ⇒ 0x80（过渡带）、其余 0x00（前景）；圆刷按半径整数圆盘光栅化。
// ⚠️ 两级是并列图层、按 0xFF 优先合并、与笔画先后无关（复刻原版 if(m1) else if(m2) else 0x00；先到先得写法结果不同，见 CUT15 §4 M2）。
QImage paintEraserMask(const QSize &size, const QVector<BackEraserStroke> &strokes);

// 「处  理」的蒙版清理步（复刻 Btn_RunClick → BackRubber 处理段，0x541958 的孤点清理）。
QImage processMask(const QImage &mask);

// 蒙版 → ARGB32 抠图（复刻 GetBackgroundColor/GetBackgroundFromFile 的逐通道混合：蒙版值 = 该像素的「背景占比」）。
QImage cutoutFromMask(const QImage &src, const QImage &mask);

// 显示用最近邻放大（复刻 BackRubber 的显示缓冲重建：`out[y][x] = in[y/z][x/z]`，
// 取整除法，非插值）。zoom 夹到 1..4（RG_Zoom 四档 100%/200%/300%/400%）。
QImage zoomNearest(const QImage &src, int zoom);

struct BackEditResult {
    IdBgKind kind = IdBgKind::Color;
    QRgb color = qRgb(255, 255, 255);
    QString imagePath;
};
BackEditResult presetToBackEditResult(const BackgroundPreset &p, const QString &specsDir);

QImage composeBackEdit(const QImage &cutout, const BackEditResult &r);

} // namespace algo
