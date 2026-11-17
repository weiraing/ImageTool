#pragma once

// EditCanvas 各实现分片共用的常量与公共前置头（每个分片 .cpp 只需一行 include）。

#include "features/edit/ui/EditCanvas.h"

#include "features/edit/Inpaint.h"
#include "ui/Theme.h"
#include "ui/widgets/CanvasDropZone.h"

#include <QDragEnterEvent>
#include <QDropEvent>
#include <QKeyEvent>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QResizeEvent>
#include <QShowEvent>
#include <QUrl>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

namespace editcanvas {

inline constexpr double kHandleTol = 10.0;
// 命中测试的「虚拟手柄」编号：点在框内但不在缩放手柄上 = 整框平移。
// 用 8 让 cropHandle_ 一个变量表达三种状态（-1 / 0..7 / 8），applyCropDrag 用同一个 switch 分发。
inline constexpr int kCropHandleMove = 8;
inline constexpr double kMaskOverlayAlpha = 0.42;
// 多边形/套索起点圆盘的半径（视口逻辑像素，浅灰盘）：光标入圈即自动确认选区。
inline constexpr double kSnapClosePx = 12.0;

} // namespace editcanvas
