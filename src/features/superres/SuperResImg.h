#pragma once

#include <QRect>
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

// 对三通道图像逐通道 warpAffine（三通道共享同一采样坐标）。inverse=true 时采样 M⁻¹(x,y)
// （对应 cv2 的 WARP_INVERSE_MAP）；否则采样 M(x,y)。
std::vector<Plane> warpAffine3(const std::vector<Plane> &src, int srcW, int srcH,
                               const Affine &m, int dstW, int dstH, bool inverse,
                               const std::array<float, 3> &borderValue);

// —— 限目标子矩形版（返回 rect 大小的平面，矩形外不产出）——
// 采样坐标按**全图坐标**（rect 顶点偏移在内部折算）计算，矩形内逐像素与全图版一致；
// 调用方拿矩形外的恒等性兜底（如人脸贴回：矩形外 soft=0，blend 是精确恒等）。
// 大图小脸时 warp/blend 从 4 遍全图降到 4 遍 bbox，速度与峰值内存都只跟脸走。
Plane warpAffineRect(const Plane &src, int srcW, int srcH, const Affine &m,
                     int dstW, int dstH, bool inverse, float borderValue, const QRect &rect);

std::vector<Plane> warpAffine3Rect(const std::vector<Plane> &src, int srcW, int srcH,
                                   const Affine &m, int dstW, int dstH, bool inverse,
                                   const std::array<float, 3> &borderValue, const QRect &rect);

std::vector<int> nms(const std::vector<std::array<float, 5>> &dets, float iouThreshold);

void rgbToLab(const float *rgb, float *lab);           // 1 像素（3 通道连续）
void labToRgb(const float *lab, float *rgb);

// uchar 三通道（RGB888 行内 3 连字节，按 {R,G,B} 顺序）→ Lab：srgb→linear 走 256 项
// 查表 —— uchar 输入只有 256 种取值，建表公式/中间精度与 rgbToLab 对同值输入完全同源，
// 结果逐位一致，而全图预处理里逐像素 std::pow 的大头（上色整幅 L 通道）就此消失。
void rgbToLabU8(const uchar *rgb, float *lab);

} // namespace superres
