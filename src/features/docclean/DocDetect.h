#pragma once

#include <QImage>
#include <QPolygonF>

namespace algo {


QImage perspectiveCorrect(const QImage &src, const QPolygonF &srcQuad);

// 选区外补白，输出保持原图尺寸（与 cropRectLeaveBlank 的「尺寸不变」语义一致）。
QImage perspectiveCorrectLeaveBlank(const QImage &src, const QPolygonF &srcQuad,
                                    QRgb bg = qRgb(255, 255, 255));

QImage cropRect(const QImage &src, const QRectF &rect);

QImage cropRectLeaveBlank(const QImage &src, const QRectF &rect, QRgb bg = qRgb(255, 255, 255));

}
