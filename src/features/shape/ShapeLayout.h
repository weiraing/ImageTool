#pragma once

// 形状拼图 · 排布内核（源码级复刻原版 FUN_00447e28）：KernGeo（每张照片几何量）/
// ⚠️ 本头只暴露 layoutItems 一条公开面（shapeprobe 11 键）；KernGeo / gaussSample / kMaxFrames
#include "features/shape/ShapeCollage.h"
#include "features/shape/ShapeMaskGeom.h"

#include <QSize>
#include <QVector>

#include <atomic>

namespace shapecollage {

// 排布内核（原版源码级复刻，见 .cpp 顶部与 ENGINE_SPEC.md §3–§5）。items 进出两用
void layoutItems(QVector<Placement> &items, const MaskImg &geom,
                 const Params &p, const QSize &canvas, quint64 seed,
                 QVector<QVector<QPointF>> *frames, QVector<QVector<double>> *angFrames,
                 QVector<int> *pctFrames, const std::atomic_bool *cancel,
                 const FrameSink *onFrame = nullptr);

} // namespace shapecollage
