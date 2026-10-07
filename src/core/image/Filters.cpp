#include "core/image/Filters.h"

#include "core/image/GrayUtils.h"

#include <QTransform>
#include <algorithm>
#include <cmath>

namespace algo {

QImage rotateLeft(const QImage &src)
{
    return src.transformed(QTransform().rotate(-90), Qt::SmoothTransformation);
}

QImage rotateRight(const QImage &src)
{
    return src.transformed(QTransform().rotate(90), Qt::SmoothTransformation);
}

QImage adjustContrast(const QImage &src, int delta)
{
    const float c = delta / 100.f * 127.f;
    const float f = (259.f * (c + 255.f)) / (255.f * (259.f - c));
    QImage out(src.size(), QImage::Format_RGB32);
    for (int y = 0; y < src.height(); ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(src.constScanLine(y));
        QRgb *dst = reinterpret_cast<QRgb *>(out.scanLine(y));
        for (int x = 0; x < src.width(); ++x) {
            const QRgb p = line[x];
            dst[x] = qRgb(
                int(std::clamp(f * (qRed(p) - 128) + 128.f, 0.f, 255.f)),
                int(std::clamp(f * (qGreen(p) - 128) + 128.f, 0.f, 255.f)),
                int(std::clamp(f * (qBlue(p) - 128) + 128.f, 0.f, 255.f)));
        }
    }
    return out;
}

QImage autoQuantize(const QImage &src)
{
    GrayBuf g = toGray(src);
    // 百分位黑白场（0.5% / 99.5%）
    std::vector<float> sorted = g.d;
    std::sort(sorted.begin(), sorted.end());
    const float lo = sorted[sorted.size() / 200];
    const float hi = sorted[sorted.size() - sorted.size() / 200];
    const float span = std::max(hi - lo, 1.f);
    for (float &v : g.d)
        v = (v - lo) * 255.f / span;
    return clampToImage(g);
}

QImage adjustGamma(const QImage &src, double gamma)
{
    uchar lut[256];
    for (int i = 0; i < 256; ++i)
        lut[i] = uchar(std::clamp(std::pow(i / 255.0, 1.0 / gamma) * 255.0, 0.0, 255.0) + 0.5);
    QImage out(src.size(), QImage::Format_RGB32);
    for (int y = 0; y < src.height(); ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(src.constScanLine(y));
        QRgb *dst = reinterpret_cast<QRgb *>(out.scanLine(y));
        for (int x = 0; x < src.width(); ++x) {
            const QRgb p = line[x];
            dst[x] = qRgb(lut[qRed(p)], lut[qGreen(p)], lut[qBlue(p)]);
        }
    }
    return out;
}

QImage sharpen(const QImage &src, double amount)
{
    QImage rgb = src.convertToFormat(QImage::Format_RGB32);
    const int w = rgb.width(), h = rgb.height();
    QImage out(w, h, QImage::Format_RGB32);
    const double a = amount;
    const int center = int(1 + 4 * a);
    for (int y = 0; y < h; ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(rgb.constScanLine(y));
        const QRgb *up = reinterpret_cast<const QRgb *>(rgb.constScanLine(std::max(y - 1, 0)));
        const QRgb *dn = reinterpret_cast<const QRgb *>(rgb.constScanLine(std::min(y + 1, h - 1)));
        QRgb *dst = reinterpret_cast<QRgb *>(out.scanLine(y));
        for (int x = 0; x < w; ++x) {
            if (x == 0 || y == 0 || x == w - 1 || y == h - 1) {
                dst[x] = line[x];
                continue;
            }
            // 三通道一次算完：原来每通道各扫一遍、每个邻居重新 constScanLine，约 3 倍冗余
            const QRgb c = line[x], l = line[x - 1], r = line[x + 1];
            const QRgb u = up[x], d = dn[x];
            const int vR = int(std::clamp(center * qRed(c) - a * (qRed(l) + qRed(r) + qRed(u) + qRed(d)), 0.0, 255.0) + 0.5);
            const int vG = int(std::clamp(center * qGreen(c) - a * (qGreen(l) + qGreen(r) + qGreen(u) + qGreen(d)), 0.0, 255.0) + 0.5);
            const int vB = int(std::clamp(center * qBlue(c) - a * (qBlue(l) + qBlue(r) + qBlue(u) + qBlue(d)), 0.0, 255.0) + 0.5);
            dst[x] = qRgb(vR, vG, vB);
        }
    }
    return out;
}

QImage invert(const QImage &src)
{
    QImage out(src.size(), QImage::Format_RGB32);
    for (int y = 0; y < src.height(); ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(src.constScanLine(y));
        QRgb *dst = reinterpret_cast<QRgb *>(out.scanLine(y));
        for (int x = 0; x < src.width(); ++x) {
            const QRgb p = line[x];
            dst[x] = qRgb(255 - qRed(p), 255 - qGreen(p), 255 - qBlue(p));
        }
    }
    return out;
}

QImage grayEnhance(const QImage &src, int strength)
{
    // 灰度增强：先转灰，再按强度做 S 形对比拉伸，让灰字更实、底色更净
    const double s = std::clamp(strength, 0, 100) / 100.0;
    const double k = 1.0 + s * 3.0; // 1..4 对比系数
    uchar lut[256];
    for (int i = 0; i < 256; ++i) {
        const double v = std::clamp(0.5 + (i / 255.0 - 0.5) * k, 0.0, 1.0);
        lut[i] = uchar(v * 255.0 + 0.5);
    }
    GrayBuf g = toGray(src);
    for (float &v : g.d)
        v = lut[int(std::clamp(v, 0.f, 255.f) + 0.5f)];
    return clampToImage(g);
}

QImage reduceNoise(const QImage &src, int strength)
{
    // 降噪：3x3 中值滤波，强度决定迭代次数（1..3 次）
    const int passes = std::clamp(1 + strength / 34, 1, 3);
    QImage img = src.convertToFormat(QImage::Format_RGB32);
    for (int p = 0; p < passes; ++p) {
        const int w = img.width(), h = img.height();
        QImage out = img;
        for (int y = 1; y < h - 1; ++y) {
            QRgb *dst = reinterpret_cast<QRgb *>(out.scanLine(y));
            for (int x = 1; x < w - 1; ++x) {
                int r[9], g[9], b[9];
                int n = 0;
                for (int dy = -1; dy <= 1; ++dy) {
                    const QRgb *line = reinterpret_cast<const QRgb *>(img.constScanLine(y + dy));
                    for (int dx = -1; dx <= 1; ++dx) {
                        const QRgb q = line[x + dx];
                        r[n] = qRed(q);
                        g[n] = qGreen(q);
                        b[n] = qBlue(q);
                        ++n;
                    }
                }
                std::sort(r, r + 9);
                std::sort(g, g + 9);
                std::sort(b, b + 9);
                dst[x] = qRgb(r[4], g[4], b[4]);
            }
        }
        img = out;
    }
    return img;
}

QImage despeckle(const QImage &src, int maxRadius)
{
    // 3x3 中值滤波，仅替换“孤立深色点”（与邻域中值差异大且周围为亮区）
    QImage rgb = src.convertToFormat(QImage::Format_RGB32);
    const int w = rgb.width(), h = rgb.height();
    QImage out = rgb;
    const int r = std::clamp(maxRadius, 1, 4);
    std::vector<int> window;
    for (int y = r; y < h - r; ++y) {
        QRgb *dst = reinterpret_cast<QRgb *>(out.scanLine(y));
        for (int x = r; x < w - r; ++x) {
            window.clear();
            for (int dy = -r; dy <= r; ++dy) {
                const QRgb *line = reinterpret_cast<const QRgb *>(rgb.constScanLine(y + dy));
                for (int dx = -r; dx <= r; ++dx) {
                    const QRgb p = line[x + dx];
                    window.push_back((qRed(p) * 3 + qGreen(p) * 6 + qBlue(p)) / 10);
                }
            }
            std::sort(window.begin(), window.end());
            const int median = window[window.size() / 2];
            const QRgb cur = dst[x];
            const int curLum = (qRed(cur) * 3 + qGreen(cur) * 6 + qBlue(cur)) / 10;
            // 仅处理明显暗于中值、且中值处于亮区（背景）的麻点
            if (median > 140 && curLum < median - 90) {
                const int v = median;
                dst[x] = qRgb(v, v, v);
            }
        }
    }
    return out;
}

QImage darkenGrayText(const QImage &src, int strength)
{
    // 灰度加黑：以 gamma<1 反相曲线压暗中间调，strength 越大字越黑
    const double gamma = 1.0 / (1.0 + strength / 25.0); // 0.2..1
    QImage out(src.size(), QImage::Format_RGB32);
    uchar lut[256];
    for (int i = 0; i < 256; ++i) {
        double v = i / 255.0;
        v = std::pow(v, 1.0 / gamma); // 中间调压暗
        lut[i] = uchar(std::clamp(v * 255.0, 0.0, 255.0) + 0.5);
    }
    for (int y = 0; y < src.height(); ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(src.constScanLine(y));
        QRgb *dst = reinterpret_cast<QRgb *>(out.scanLine(y));
        for (int x = 0; x < src.width(); ++x) {
            const QRgb p = line[x];
            dst[x] = qRgb(lut[qRed(p)], lut[qGreen(p)], lut[qBlue(p)]);
        }
    }
    return out;
}

QImage replaceBackground(const QImage &src, QRgb color, int tolerance)
{
    QImage out(src.size(), QImage::Format_ARGB32);
    const int tol = tolerance;
    for (int y = 0; y < src.height(); ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(src.constScanLine(y));
        QRgb *dst = reinterpret_cast<QRgb *>(out.scanLine(y));
        for (int x = 0; x < src.width(); ++x) {
            const QRgb p = line[x];
            const int mx = std::max({qRed(p), qGreen(p), qBlue(p)});
            const int mn = std::min({qRed(p), qGreen(p), qBlue(p)});
            const int sat = mx == 0 ? 0 : (mx - mn) * 255 / mx;
            if (mn >= 255 - tol * 2 && sat < tol) {
                dst[x] = color;
            } else {
                dst[x] = p;
            }
        }
    }
    return out;
}

QImage makeTransparent(const QImage &src, int threshold)
{
    QImage out(src.size(), QImage::Format_ARGB32);
    for (int y = 0; y < src.height(); ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(src.constScanLine(y));
        QRgb *dst = reinterpret_cast<QRgb *>(out.scanLine(y));
        for (int x = 0; x < src.width(); ++x) {
            const QRgb p = line[x];
            const int mn = std::min({qRed(p), qGreen(p), qBlue(p)});
            if (mn >= threshold) {
                dst[x] = qAlpha(p) ? qRgba(qRed(p), qGreen(p), qBlue(p), 0) : 0;
            } else {
                dst[x] = p;
            }
        }
    }
    return out;
}

}
