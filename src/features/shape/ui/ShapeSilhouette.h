#pragma once

#include "features/shape/ShapeCollage.h"

#include <QImage>

namespace shapeui {

// 「形状剪影」的**纯绘制**：把 8% 黑的形状轮廓压到**已拍平的成品**的背景像素上 ——
// ⚠️ **纯函数**（不碰控件/配置）⇒ 可被 tools/silhouettegate.cpp 逐像素门禁；唯一磁盘读是
//    bgPhotoPath 底图（调用方只在需要时给路径）。与 ShapeAnimPlayback::prepare 的剪影
QImage applySilhouette(const QImage &base, const QImage &mask,
                       const shapecollage::Params &p, bool on);

} // namespace shapeui
