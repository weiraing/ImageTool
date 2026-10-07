#include "features/docclean/Bleach.h"

#include "core/image/GrayUtils.h"

#include <algorithm>
#include <cmath>

namespace algo {

// 背景归一化：out = (g / bg) * 255，再做黑白场拉伸
static GrayBuf normalizeByBackground(const QImage &src, BleachAlgo algo,
                                     int strength, int depth)
{
    GrayBuf g = toGray(src);

    GrayBuf bg;
    if (algo == BleachAlgo::Fast) {
        const int block = std::max(8, int(g.w * 0.04));
        bg = medianBackground(g, block);
    } else {
        const int factor = 8;
        GrayBuf small_ = downsample(g, factor);
        boxBlur(small_, std::max(2, int(small_.w * 0.03)));
        bg = upsampleBilinear(small_, g.w, g.h);
    }

    // strength: 漂白强度（背景更白，黑白场拉伸更狠）
    // depth: 字迹深度（gamma>1 压暗中间调，字更黑）
    const float floorBg = 60.f;                        // 防止黑背景除零放大
    const float blackCut = 6.f + strength * 0.45f;     // 6..51
    const float whiteCut = 245.f - strength * 0.5f;    // 245..195
    const float gamma = 1.f + depth / 60.f;            // 1..2.67

    // pow 查表加速
    constexpr int kLut = 4096;
    float lut[kLut + 1];
    for (int i = 0; i <= kLut; ++i)
        lut[i] = std::pow(float(i) / kLut, gamma) * 255.f;

    for (size_t i = 0; i < g.d.size(); ++i) {
        const float bgv = std::max(bg.d[i], floorBg);
        float v = g.d[i] / bgv * 255.f;
        const int li = int(std::clamp(v / 255.f, 0.f, 1.f) * kLut);
        v = lut[li];
        v = (v - blackCut) * 255.f / std::max(whiteCut - blackCut, 1.f);
        g.d[i] = v;
    }
    return g;
}

static GrayBuf sauvolaBleach(const QImage &src, int strength, int depth)
{
    GrayBuf g = toGray(src);
    const int w = g.w, h = g.h;

    // 积分图与平方积分图
    std::vector<double> isum(size_t(w + 1) * (h + 1), 0);
    std::vector<double> isq(size_t(w + 1) * (h + 1), 0);
    auto idx = [w](int y, int x) { return size_t(y) * (w + 1) + x; };
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const double v = g.at(y, x);
            isum[idx(y + 1, x + 1)] = v + isum[idx(y, x + 1)]
                                    + isum[idx(y + 1, x)] - isum[idx(y, x)];
            isq[idx(y + 1, x + 1)] = v * v + isq[idx(y, x + 1)]
                                    + isq[idx(y + 1, x)] - isq[idx(y, x)];
        }
    }
    const int r = std::max(8, int(w * 0.02f));
    // strength 控制 k（阈值偏移），depth 控制输出对比
    const double k = 0.34 - strength * 0.0024; // 0.1..0.34
    const double R = 128.0;

    for (int y = 0; y < h; ++y) {
        const int y0 = std::max(0, y - r), y1 = std::min(h - 1, y + r);
        for (int x = 0; x < w; ++x) {
            const int x0 = std::max(0, x - r), x1 = std::min(w - 1, x + r);
            const double area = (y1 - y0 + 1.0) * (x1 - x0 + 1.0);
            const double sum = isum[idx(y1 + 1, x1 + 1)] - isum[idx(y0, x1 + 1)]
                             - isum[idx(y1 + 1, x0)] + isum[idx(y0, x0)];
            const double sq = isq[idx(y1 + 1, x1 + 1)] - isq[idx(y0, x1 + 1)]
                            - isq[idx(y1 + 1, x0)] + isq[idx(y0, x0)];
            const double mean = sum / area;
            const double var = std::max(sq / area - mean * mean, 0.0);
            const double stdv = std::sqrt(var);
            const double t = mean * (1.0 + k * (stdv / R - 1.0));
            g.at(y, x) = g.at(y, x) > t ? 255.f : (depth > 50 ? 0.f : 40.f);
        }
    }
    return g;
}

QImage bleach(const QImage &src, BleachMode mode, BleachAlgo algo,
              int strength, int depth, int colorThreshold)
{
    QImage rgb = src.convertToFormat(QImage::Format_RGB32);
    const int w = rgb.width(), h = rgb.height();

    GrayBuf out;
    if (algo == BleachAlgo::Adaptive)
        out = sauvolaBleach(rgb, strength, depth);
    else
        out = normalizeByBackground(rgb, algo, strength, depth);

    QImage result(w, h, QImage::Format_RGB32);
    for (int y = 0; y < h; ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(rgb.constScanLine(y));
        QRgb *dst = reinterpret_cast<QRgb *>(result.scanLine(y));
        const float *bleached = out.d.data() + size_t(y) * w;
        for (int x = 0; x < w; ++x) {
            const QRgb p = line[x];
            if (mode == BleachMode::Color) {
                // 饱和度高的像素（红/蓝笔、公章）保留原色并提亮
                const int mx = std::max({qRed(p), qGreen(p), qBlue(p)});
                const int mn = std::min({qRed(p), qGreen(p), qBlue(p)});
                const int sat = mx == 0 ? 0 : (mx - mn) * 100 / mx;
                if (sat > colorThreshold && mx < 245) {
                    const float lift = 0.35f; // 向白色提亮，保留色相
                    dst[x] = qRgb(int(qRed(p) + (255 - qRed(p)) * lift),
                                  int(qGreen(p) + (255 - qGreen(p)) * lift),
                                  int(qBlue(p) + (255 - qBlue(p)) * lift));
                    continue;
                }
            }
            const int v = int(std::clamp(bleached[x], 0.f, 255.f) + 0.5f);
            dst[x] = qRgb(v, v, v);
        }
    }
    return result;
}

}
