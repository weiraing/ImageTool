#pragma once

// 形状拼图 · 形状掩膜与形状原图：heartMaskPath / paintTextMask / paintCustomMask（内部）、
//    搬迁为**逐字**，行为不变由 shapegate 引擎层证明。
#include "features/shape/ShapeCollage.h"

#include <QPainterPath>
#include <QSize>

namespace shapecollage {

QImage buildShapeMask(const Params &p, const QSize &size);

// 心形的**规范几何**：三段圆弧 + 45° 直边，按原版 513×457 位图最小二乘逆出（参数见 .cpp 顶部）；传矩形线性归一化。
// ⚠️ 心形**唯一**几何真源：Heart 掩膜与编辑器兜底手绘都调它 —— 别再各写一条贝塞尔近似（会「看到的心 ≠ 拼出的心」）。
QPainterPath heartShapePath(const QRectF &r);

// 文字 base 图（原版 `FUN_0046ca24` 的**横排分支**）：字形紧包围盒尺寸的「白底黑字」
// ARGB32 图。竖排仍是旧口径（走 paintTextMask），不经过本函数。
QImage textBaseImage(const Params &p);

// 形状原图（原版在 qrc：心形 513×457、圆形 512×512）；定制 = 用户那张图本身；长方形/格返回空图。
// ⚠️ 明暗方向与 buildShapeMask() **相反**：原版掩膜取暗区，这里一律「白底 + 黑形状」。
QImage baseShapeImage(const Params &p, const QSize &canvas);

} // namespace shapecollage
