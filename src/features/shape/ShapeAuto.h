#pragma once

// 形状拼图 · 自动参数反解：resolveAuto + 只读图片头三件套（representativePhoto*）+
// 门禁走 shapegate 引擎层 repr/* 键。⚠️ 搬迁为**逐字**，行为不变由 shapegate 引擎层证明。
#include "features/shape/ShapeCollage.h"

#include "features/shape/ShapeMath.h"

#include <cmath>

namespace shapecollage {

int unitToPx(double value, Unit unit);

// 照片的「代表长宽比」= 高 / 宽（同一批照片口径一致，取第一张能读出头的即可）。
// ⚠️ 只读图片头（不解码），可以放心在 UI 的每次参数刷新里调用。
double representativePhotoAspect(const QStringList &paths);

// 照片的「原始最长边」（像素）= 各照片 max(宽,高) 的最大值。「照片尺寸 = 自动」要用它 ——
// 原版从**照片原始像素**出发解缩放，不是从界面 photoSize 出发。只读图片头，读不到返回 0。
double representativePhotoLongEdge(const QStringList &paths);

// 原版「照片尺寸 = 自动」时喂给形状缩放（FUN_0046bf60）的**基准占位框** (A0, B0)：
void representativePhotoBox(const QStringList &paths, int want, bool sameSize,
                            double borderPct, double &A, double &B);

// 把 `p.autoParam` 那一项算出来并**返回**（其余三项视为已知）。纯函数不原地写回 —— 调用方写
// ⚠️ 原版**不**看形状面积，非矩形形状靠排布阶段丢越界照片；⚠️ 每边张数 m = sqrt(N+1)−1，**不是** sqrt(N)。
Params resolveAuto(const Params &p, int imageCount, double photoAspect = 0.0,
                   double photoLongEdgePx = 0.0);

// 自动参数的反解要用**原版口径的正向公式**（计数 = vtable slot 3 = FUN_00467ae0；解算 = FUN_0043f07c）。
// ⚠️ 早期按「腐蚀面积 / 填充率」反解张数是**错的** —— 原版不算形状面积，越界照片靠排布阶段丢掉。

// 照片在画布上的像素尺寸（**不含**边框）。
// 原版口径：`photoSize` 指**最长边**，短边按原图真实长宽比推 ——
// 只知道长宽比（高/宽）时等价于下面两支。
inline void photoPixelSize(double longEdgePx, double aspect, double &wi, double &hi)
{
    const double a = clampd(aspect, 0.02, 50.0);
    if (a <= 1.0) {
        wi = longEdgePx;
        hi = double(roundHalfUp(longEdgePx * a));
    } else {
        hi = longEdgePx;
        wi = double(roundHalfUp(longEdgePx / a));
    }
}

inline double padFromLongEdge(double longEdgePx, double borderPct)
{
    if (borderPct <= 0.0)
        return 0.0;
    return double(qMax(1, roundHalfUp(longEdgePx * borderPct / 100.0)));
}

inline void photoBox(double longEdgePx, double aspect, double borderPct, double &A, double &B)
{
    double wi = 0.0;
    double hi = 0.0;
    photoPixelSize(longEdgePx, aspect, wi, hi);
    const double pad = padFromLongEdge(longEdgePx, borderPct);
    A = wi + 2.0 * pad;
    B = hi + 2.0 * pad;
}

// 正向张数（= 原版 FUN_00467ae0 的字面翻译）。
// `C = spacing/100`；`spacing <= 0` 时原版返回 0，被它的 `if (n < 1) n = 1;` 兜成 1。
inline double countForward(double W, double H, double A, double B, double C)
{
    if (!(A > 0.0 && B > 0.0))
        return 0.0;
    if (C <= 0.0)
        return 0.0;
    const double nx = qMax(1.0, (W - A) / A / C);
    const double ny = qMax(1.0, (H - B) / B / C);
    return std::floor(nx * ny + 0.5);
}

} // namespace shapecollage
