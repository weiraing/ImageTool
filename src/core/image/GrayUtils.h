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

void boxBlur(GrayBuf &g, int radius);
// 下采样 / 双线性上采样
GrayBuf downsample(const GrayBuf &g, int factor);
GrayBuf upsampleBilinear(const GrayBuf &small_, int dstW, int dstH);
GrayBuf medianBackground(const GrayBuf &g, int block);

QImage clampToImage(const GrayBuf &g);

}
