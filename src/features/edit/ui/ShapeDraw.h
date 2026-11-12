#pragma once

// 箭头（及后续形状）绘制在画布预览（EditCanvasPaint 的两处）与落图合成

#include <QPainter>
#include <QPointF>

#include <cmath>

namespace editshape {

// 画一支箭头：主线 a→b + 以 b 为尖的两翼。坐标系随意（调用方先把点转到目标坐标系）。
inline void drawArrow(QPainter &p, const QPointF &a, const QPointF &b)
{
    p.drawLine(a, b);
    const QPointF d = b - a;
    const double len = std::hypot(d.x(), d.y());
    if (len <= 1.0)
        return;
    const double head = qBound(6.0, len * 0.22, 28.0);
    const double ang = std::atan2(d.y(), d.x());
    constexpr double kSpread = 0.45;
    const QPointF w1(b.x() - head * std::cos(ang - kSpread),
                     b.y() - head * std::sin(ang - kSpread));
    const QPointF w2(b.x() - head * std::cos(ang + kSpread),
                     b.y() - head * std::sin(ang + kSpread));
    p.drawLine(b, w1);
    p.drawLine(b, w2);
}

} // namespace editshape
