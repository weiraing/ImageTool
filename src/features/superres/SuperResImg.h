#pragma once

#include <QImage>
#include <QSize>
#include <QString>
#include <QVector>

#include <algorithm>
#include <array>

class QSize;

namespace superres {

// 「引擎管线」共用的图像数学工具。全部针对本模块的 needs 手写
// （对齐 OpenCV 参考实现的语义），不引入 OpenCV 依赖。
// 平面（plane）指单通道 float 图像，行优先，size = {宽, 高}。

using Plane = std::vector<float>;   // size().width() * height()
struct Planes {
    int width = 0;
    int height = 0;
    std::vector<float> data;        // channel 依次排布（每通道一整幅）

    int channelCount() const { return width * height > 0 ? int(data.size()) / (width * height) : 0; }
};

// ---- 双线性重采样（对齐 cv2.resize INTER_LINEAR 的采样语义）----
Plane resizeBilinear(const Plane &src, QSize from, QSize to);

// ---- 高斯模糊（对齐 cv2.GaussianBlur：sigma>0 时按公式生成一维核，
//      边界 BORDER_REFLECT_101；separable）----
Plane gaussianBlur(const Plane &src, int width, int height, int ksize, double sigma);

// ---- 2x3 仿射 ----
struct Affine {                     // 行优先: [a b tx; c d ty]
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

// 最小二乘相似变换：使 M·(src) ≈ dst（对齐 cv2.estimateAffinePartial2D 的 5 点用例，
// 参考实现用 LMEDS，人脸检测置信度高时与最小二乘一致）
bool estimateAffinePartial2D(const std::vector<std::array<double, 2>> &src,
                             const std::vector<std::array<double, 2>> &dst, Affine &out);

// 仿射求逆（2x3 闭式解）
Affine invertAffine(const Affine &m);

// 单通道 warpAffine。inverse=true 时对每个目标像素采样 M⁻¹(x,y)
//（对应 cv2 的 flags | WARP_INVERSE_MAP）；否则采样 M(x,y)。
// borderValue 为越界填充值。
Plane warpAffine(const Plane &src, int srcW, int srcH, const Affine &m,
                 int dstW, int dstH, bool inverse, float borderValue);

// ---- 前后向仿射应用（人脸贴回用）：输出与输入同通道数的三通道版本 ----
// 对三通道图像逐通道 warpAffine（三通道共享同一采样坐标）。
std::vector<Plane> warpAffine3(const std::vector<Plane> &src, int srcW, int srcH,
                               const Affine &m, int dstW, int dstH, bool inverse,
                               const std::array<float, 3> &borderValue);

// ---- NMS（IoU 阈值）---- 输入 dets = {x1,y1,x2,y2,score}，返回保留的下标
std::vector<int> nms(const std::vector<std::array<float, 5>> &dets, float iouThreshold);

// ---- sRGB ↔ CIELab（cv2 语义：float 输入 0..1 → L∈[0,100], a/b∈[-127,127]，D65）----
void rgbToLab(const float *rgb, float *lab);           // 1 像素（3 通道连续）
void labToRgb(const float *lab, float *rgb);

// RGB↔BGR 互换（3 通道平面，就地）
void swapRB(Planes &p);

} // namespace superres
