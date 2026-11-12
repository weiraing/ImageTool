#pragma once

#include <QSize>

#include <algorithm>
#include <array>
#include <vector>

namespace superres {

// 「引擎管线」共用的图像数学工具，手写并对齐 OpenCV 参考实现语义，不引入 OpenCV 依赖。
// 平面（plane）指单通道 float 图像，行优先，size = {宽, 高}。

using Plane = std::vector<float>;

Plane resizeBilinear(const Plane &src, QSize from, QSize to);

Plane gaussianBlur(const Plane &src, int width, int height, int ksize, double sigma);

struct Affine {
    double m[6] = {1, 0, 0, 0, 1, 0};
    double &a() { return m[0]; }
    double &b() { return m[1]; }
    double &tx() { return m[2]; }
    double &c() { return m[3]; }
    double &d() { return m[4]; }
    double &ty() { return m[5]; }
    double a() const { return m[0]; }
    double b() const { return m[1]; }
    double tx() const { return m[2]; }
    double c() const { return m[3]; }
    double d() const { return m[4]; }
    double ty() const { return m[5]; }
};

// 最小二乘相似变换：使 M·(src) ≈ dst（对齐 cv2.estimateAffinePartial2D 的 5 点用例）。
bool estimateAffinePartial2D(const std::vector<std::array<double, 2>> &src,
                             const std::vector<std::array<double, 2>> &dst, Affine &out);

Affine invertAffine(const Affine &m);

// 单通道 warpAffine。inverse=true 时采样 M⁻¹(x,y)（对应 cv2 的 WARP_INVERSE_MAP）；否则采样 M(x,y)。
Plane warpAffine(const Plane &src, int srcW, int srcH, const Affine &m,
                 int dstW, int dstH, bool inverse, float borderValue);

// 对三通道图像逐通道 warpAffine（三通道共享同一采样坐标）。
std::vector<Plane> warpAffine3(const std::vector<Plane> &src, int srcW, int srcH,
                               const Affine &m, int dstW, int dstH, bool inverse,
                               const std::array<float, 3> &borderValue);

std::vector<int> nms(const std::vector<std::array<float, 5>> &dets, float iouThreshold);

void rgbToLab(const float *rgb, float *lab);           // 1 像素（3 通道连续）
void labToRgb(const float *lab, float *rgb);

} // namespace superres
