#include "core/image/Filters.h"

#include "core/image/GrayUtils.h"

#include <QTransform>
#include <algorithm>
#include <cmath>

namespace algo {

namespace {
// 下面的滤镜把 scanLine 当 QRgb* 逐像素读，前提是 4 字节/像素；灰度/索引格式
// 深度已是 32 的原样返回（字节级行为不变），只在需要时转换。
QImage ensureArgb(const QImage &src, bool wantAlpha)
{
    if (src.depth() == 32)
        return src;
    return src.convertToFormat(wantAlpha ? QImage::Format_ARGB32 : QImage::Format_RGB32);
}
} // namespace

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
    const QImage rgb = ensureArgb(src, false);
    const float c = delta / 100.f * 127.f;
    const float f = (259.f * (c + 255.f)) / (255.f * (259.f - c));
    QImage out(rgb.size(), QImage::Format_RGB32);
    for (int y = 0; y < rgb.height(); ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(rgb.constScanLine(y));
        QRgb *dst = reinterpret_cast<QRgb *>(out.scanLine(y));
        for (int x = 0; x < rgb.width(); ++x) {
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
    // 百分位黑白场（0.5% / 99.5%）。⚠️ 空图 / 少于 200 像素的小图要兜住：
    if (g.d.empty())
        return src;
    std::vector<float> sorted = g.d;
    std::sort(sorted.begin(), sorted.end());
    const auto cut = std::min<qsizetype>(sorted.size() / 200, sorted.size() / 2);
    const float lo = sorted[cut];
    const float hi = sorted[sorted.size() - 1 - cut];
    const float span = std::max(hi - lo, 1.f);
    for (float &v : g.d)
        v = (v - lo) * 255.f / span;
    return clampToImage(g);
}

QImage adjustGamma(const QImage &src, double gamma)
{
    const QImage rgb = ensureArgb(src, false);
    uchar lut[256];
    for (int i = 0; i < 256; ++i)
        lut[i] = uchar(std::clamp(std::pow(i / 255.0, 1.0 / gamma) * 255.0, 0.0, 255.0) + 0.5);
    QImage out(rgb.size(), QImage::Format_RGB32);
    for (int y = 0; y < rgb.height(); ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(rgb.constScanLine(y));
        QRgb *dst = reinterpret_cast<QRgb *>(out.scanLine(y));
        for (int x = 0; x < rgb.width(); ++x) {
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
    const QImage rgb = ensureArgb(src, false);
    QImage out(rgb.size(), QImage::Format_RGB32);
    for (int y = 0; y < rgb.height(); ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(rgb.constScanLine(y));
        QRgb *dst = reinterpret_cast<QRgb *>(out.scanLine(y));
        for (int x = 0; x < rgb.width(); ++x) {
            const QRgb p = line[x];
            dst[x] = qRgb(255 - qRed(p), 255 - qGreen(p), 255 - qBlue(p));
        }
    }
    return out;
}

QImage grayEnhance(const QImage &src, int strength)
{
    const double s = std::clamp(strength, 0, 100) / 100.0;
    const double k = 1.0 + s * 3.0;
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
            if (median > 140 && curLum < median - 90) {
                const int v = median;
                dst[x] = qRgb(v, v, v);
            }
        }
    }
    return out;
}

QImage makeTransparent(const QImage &src, int threshold)
{
    // 读 qAlpha(p)，必须保住 alpha（ARGB32 原样，其他非 32 位转 ARGB32）
    const QImage argb = ensureArgb(src, true);
    QImage out(argb.size(), QImage::Format_ARGB32);
    for (int y = 0; y < argb.height(); ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(argb.constScanLine(y));
        QRgb *dst = reinterpret_cast<QRgb *>(out.scanLine(y));
        for (int x = 0; x < argb.width(); ++x) {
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
