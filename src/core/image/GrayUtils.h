#pragma once

#include <QImage>
#include <vector>

namespace algo {

// 单通道 float 缓冲（通常存 0..255 灰度值）
struct GrayBuf {
    int w = 0, h = 0;
    std::vector<float> d;

    float at(int y, int x) const { return d[size_t(y) * w + x]; }
    float &at(int y, int x) { return d[size_t(y) * w + x]; }
};

GrayBuf toGray(const QImage &img);
QImage fromGray(const GrayBuf &g);

// 大半径快速模糊（可分离滑窗，近似高斯），用于背景估计
void boxBlur(GrayBuf &g, int radius);
// 下采样 / 双线性上采样
GrayBuf downsample(const GrayBuf &g, int factor);
GrayBuf upsampleBilinear(const GrayBuf &small_, int dstW, int dstH);
// 分块中值背景估计：block 为块半径（像素），对每个 block 取中值后双线性铺开
GrayBuf medianBackground(const GrayBuf &g, int block);
// Otsu 自动阈值
float otsuThreshold(const GrayBuf &g);

QImage clampToImage(const GrayBuf &g);

}
