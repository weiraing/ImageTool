#pragma once

// 形状拼图 · 渲染：drawSilhouette（只被 drawPhoto 调）/ drawPhoto（阴影+边框+本体，
// ⚠️ 搬迁为**逐字**，行为不变由 shapedrawgate / animgate / silhouettegate / previewgate 逐字节证明。
#include "features/shape/ShapeCollage.h"

#include <QImage>
#include <QSize>
#include <QSizeF>
#include <QString>
#include <QVector>

QT_BEGIN_NAMESPACE
class QPainter;
QT_END_NAMESPACE

namespace shapecollage {

// 从前引擎与界面各写一遍绘制与参数换算、靠注释维持差异 ⇒ 收敛后「同一套口径」由**编译器**保证。

// 把一张照片（阴影 + 边框 + 本体）画到 painter 上；绘制前 setTransform、返回前复位恒等。
void drawPhoto(QPainter &pt, const QPointF &center, double angle, const QSizeF &bodySize,
               const QImage &image, double photoPx, const Params &params, int shadowLayers);

QImage renderFrame(const QImage &base, const QVector<Placement> &placements,
                   const QVector<QImage> &thumbs, const Params &params,
                   double photoPx, double scale);

QImage renderCollage(const QVector<Placement> &placements, const QVector<QImage> &thumbs,
                     const Params &params, const QSize &canvas, int photoPx);

// 把**整页背景**画到 painter 上（照片支 = 等比放大盖住 canvas 再居中裁）。「照片底图铺满」的
// **唯一实现**：成品 / 回放备底 / 剪影判据层三处统一（回放那份曾有意用另一套口径，动画末帧
bool paintBackgroundPhoto(QPainter &pt, const QSize &canvas, const QString &path);

} // namespace shapecollage
