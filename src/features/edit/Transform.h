#pragma once

#include <QImage>

namespace algo {

// 90° 旋转，无损（不做插值），可安全进撤销栈当「参数化操作」。quarter：+1 顺时针 / -1 逆时针。
QImage rotateQuarter(const QImage &src, int quarter);

QImage flipImage(const QImage &src, bool horizontal);

QImage cropTo(const QImage &src, const QRect &rect);

} // namespace algo
