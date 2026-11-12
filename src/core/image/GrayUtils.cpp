#include "core/image/GrayUtils.h"

#include <QRandomGenerator>
#include <algorithm>
#include <cmath>

namespace algo {

GrayBuf toGray(const QImage &img)
{
    QImage src = img.convertToFormat(QImage::Format_RGB32);
    GrayBuf g;
    g.w = src.width();
    g.h = src.height();
    g.d.resize(size_t(g.w) * g.h);
    for (int y = 0; y < g.h; ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(src.constScanLine(y));
        float *out = g.d.data() + size_t(y) * g.w;
        for (int x = 0; x < g.w; ++x) {
            const QRgb p = line[x];
            out[x] = 0.299f * qRed(p) + 0.587f * qGreen(p) + 0.114f * qBlue(p);
        }
    }
    return g;
}

QImage fromGray(const GrayBuf &g)
{
    QImage img(g.w, g.h, QImage::Format_RGB32);
    for (int y = 0; y < g.h; ++y) {
        QRgb *line = reinterpret_cast<QRgb *>(img.scanLine(y));
        const float *src = g.d.data() + size_t(y) * g.w;
        for (int x = 0; x < g.w; ++x) {
            const int v = int(std::clamp(src[x], 0.f, 255.f) + 0.5f);
            line[x] = qRgb(v, v, v);
        }
    }
    return img;
}

QImage clampToImage(const GrayBuf &g)
{
    return fromGray(g);
}

void boxBlur(GrayBuf &g, int radius)
{
    if (radius <= 0 || g.w == 0 || g.h == 0)
        return;
    std::vector<float> tmp(g.d.size());

    for (int y = 0; y < g.h; ++y) {
        const float *row = g.d.data() + size_t(y) * g.w;
        float *out = tmp.data() + size_t(y) * g.w;
        float sum = 0;
        for (int x = -radius; x <= radius; ++x)
            sum += row[std::clamp(x, 0, g.w - 1)];
        const int win = 2 * radius + 1;
        for (int x = 0; x < g.w; ++x) {
            out[x] = sum / win;
            sum -= row[std::clamp(x - radius, 0, g.w - 1)];
            sum += row[std::clamp(x + radius + 1, 0, g.w - 1)];
        }
    }
    for (int x = 0; x < g.w; ++x) {
        float sum = 0;
        for (int y = -radius; y <= radius; ++y)
            sum += tmp[size_t(std::clamp(y, 0, g.h - 1)) * g.w + x];
        const int win = 2 * radius + 1;
        for (int y = 0; y < g.h; ++y) {
            g.d[size_t(y) * g.w + x] = sum / win;
            sum -= tmp[size_t(std::clamp(y - radius, 0, g.h - 1)) * g.w + x];
            sum += tmp[size_t(std::clamp(y + radius + 1, 0, g.h - 1)) * g.w + x];
        }
    }
}

GrayBuf downsample(const GrayBuf &g, int factor)
{
    GrayBuf s;
    s.w = std::max(1, g.w / factor);
    s.h = std::max(1, g.h / factor);
    s.d.resize(size_t(s.w) * s.h);
    for (int y = 0; y < s.h; ++y) {
        for (int x = 0; x < s.w; ++x) {
            float sum = 0;
            int cnt = 0;
            for (int dy = 0; dy < factor; ++dy) {
                const int sy = std::min(y * factor + dy, g.h - 1);
                const float *row = g.d.data() + size_t(sy) * g.w;
                for (int dx = 0; dx < factor; ++dx) {
                    sum += row[std::min(x * factor + dx, g.w - 1)];
                    ++cnt;
                }
            }
            s.at(y, x) = sum / cnt;
        }
    }
    return s;
}

GrayBuf upsampleBilinear(const GrayBuf &small_, int dstW, int dstH)
{
    GrayBuf out;
    out.w = dstW;
    out.h = dstH;
    out.d.resize(size_t(dstW) * dstH);
    const float sx = (small_.w > 1) ? float(small_.w - 1) / (dstW - 1) : 0.f;
    const float sy = (small_.h > 1) ? float(small_.h - 1) / (dstH - 1) : 0.f;
    for (int y = 0; y < dstH; ++y) {
        const float fy = y * sy;
        const int y0 = std::min(int(fy), small_.h - 1);
        const int y1 = std::min(y0 + 1, small_.h - 1);
        const float wy = fy - y0;
        for (int x = 0; x < dstW; ++x) {
            const float fx = x * sx;
            const int x0 = std::min(int(fx), small_.w - 1);
            const int x1 = std::min(x0 + 1, small_.w - 1);
            const float wx = fx - x0;
            const float a = small_.at(y0, x0) * (1 - wx) + small_.at(y0, x1) * wx;
            const float b = small_.at(y1, x0) * (1 - wx) + small_.at(y1, x1) * wx;
            out.at(y, x) = a * (1 - wy) + b * wy;
        }
    }
    return out;
}

GrayBuf medianBackground(const GrayBuf &g, int block)
{
    // 分块中值 + 随机采样，兼顾速度与稳健性
    GrayBuf small_;
    small_.w = (g.w + block - 1) / block;
    small_.h = (g.h + block - 1) / block;
    small_.d.resize(size_t(small_.w) * small_.h);
    std::vector<float> samples;
    samples.reserve(64);
    auto *rng = QRandomGenerator::system();
    for (int by = 0; by < small_.h; ++by) {
        for (int bx = 0; bx < small_.w; ++bx) {
            samples.clear();
            for (int i = 0; i < 48; ++i) {
                const int x = std::min(g.w - 1, bx * block + int(rng->bounded(block)));
                const int y = std::min(g.h - 1, by * block + int(rng->bounded(block)));
                samples.push_back(g.at(y, x));
            }
            std::sort(samples.begin(), samples.end());
            small_.at(by, bx) = samples[samples.size() / 2];
        }
    }
    boxBlur(small_, 2);
    return upsampleBilinear(small_, g.w, g.h);
}

}
