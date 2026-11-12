#pragma once

#include "features/shape/ShapeCollage.h"

#include <QColor>
#include <QImage>
#include <QPixmap>
#include <QSize>

namespace shapeui {

// 「外观 · 预览」小样（原版 134×109 物理方框）的**纯绘制**：页面读控件成 spec、贴回 pixmap；
// 绘制口径（小画布 / 留白 / 边框 / 4 层投影环 / 背景三态）全在这里。
struct AppearancePreviewSpec {
    QSize logicalSize;
    qreal dpr = 1.0;
    shapecollage::BgKind bg = shapecollage::BgKind::Color;
    // ⚠️ bg == Color 时必须给**有效**颜色：QColor() 是无效色，fillRect 会当**不透明黑**铺满（探针会踩到）。
    QColor bgColor;
    QImage bgPhoto;
    QColor borderColor;
    double borderFrac = 0.0;                 // 边框厚 = 照片宽 × 本值（= 边界尺寸% / 100）
    bool noShadow = false;
    double shadowXFrac = 0.0;
    double shadowYFrac = 0.0;
    QImage photo;
};

QPixmap renderAppearancePreview(const AppearancePreviewSpec &spec);

} // namespace shapeui
