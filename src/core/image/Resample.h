#pragma once

#include <QImage>
#include <QSize>

namespace algo {

// 缩放（重采样）算法：缩小怕锯齿/摩尔纹、放大怕糊与振铃，两方向想要的核不同，故给出选择而非写死。
enum class ScaleAlgo {
    Auto = 0,
    Area,       // 面积平均（Box）：缩小最干净，既无锯齿也无振铃；放大时等于最近邻，别用于放大
    Bicubic,    // 双三次（Catmull-Rom）：放大细节清楚，边缘只有极轻的振铃
    Lanczos,
    Nearest,
};

// 把 src 精确重采样到 target（不做比例保护，调用方算好 target）；先转 ARGB32_Premultiplied 再算。
QImage resampleImage(const QImage &src, const QSize &target, ScaleAlgo algo);

}
