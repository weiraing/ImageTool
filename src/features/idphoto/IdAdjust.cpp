#include "features/idphoto/IdAdjust.h"

#include "core/image/Filters.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace algo {

namespace {

QImage asArgb(const QImage &src)
{
    return src.format() == QImage::Format_ARGB32 ? src : src.convertToFormat(QImage::Format_ARGB32);
}

// 逐像素 LUT：keepOpaque 只处理 alpha>0 的像素（换底后保护纯色背景不被染色）。
template <typename Fn>
QImage mapOpaque(const QImage &src, Fn &&fn)
{
    QImage out = asArgb(src);
    const int w = out.width();
    const int h = out.height();
    for (int y = 0; y < h; ++y) {
        QRgb *row = reinterpret_cast<QRgb *>(out.scanLine(y));
        for (int x = 0; x < w; ++x) {
            if (qAlpha(row[x]) == 0)
                continue;
            row[x] = fn(row[x]);
        }
    }
    return out;
}

} // namespace

QImage adjustBrightnessContrast(const QImage &src, int brightness, int contrast)
{
    if (brightness == 0 && contrast == 0)
        return src;
    // 对比度围绕中灰 128 拉伸，亮度直接加；两条曲线合并进一张表
    const double k = std::tan((std::clamp(contrast, -100, 100) * 0.45 + 45.0) * M_PI / 180.0);
    std::array<uchar, 256> lut{};
    for (int i = 0; i < 256; ++i)
        lut[i] = uchar(std::clamp((i - 128) * k + 128 + brightness * 1.28, 0.0, 255.0) + 0.5);
    return mapOpaque(src, [&lut](QRgb c) {
        return qRgba(lut[qRed(c)], lut[qGreen(c)], lut[qBlue(c)], qAlpha(c));
    });
}

QImage adjustSaturation(const QImage &src, int delta)
{
    if (delta == 0)
        return src;
    const double k = 1.0 + delta / 100.0;   // -100 → 全灰，100 → 双倍饱和
    return mapOpaque(src, [k](QRgb c) {
        const int gray = qRound(qRed(c) * 0.299 + qGreen(c) * 0.587 + qBlue(c) * 0.114);
        const int r = qRound(gray + (qRed(c) - gray) * k);
        const int g = qRound(gray + (qGreen(c) - gray) * k);
        const int b = qRound(gray + (qBlue(c) - gray) * k);
        return qRgba(std::clamp(r, 0, 255), std::clamp(g, 0, 255), std::clamp(b, 0, 255), qAlpha(c));
    });
}

QImage adjustTemperature(const QImage &src, int delta)
{
    if (delta == 0)
        return src;
    const double t = delta / 100.0 * 24.0;   // 正=暖（加红减蓝），负=冷
    return mapOpaque(src, [t](QRgb c) {
        const int r = qRound(qRed(c) + t);
        const int b = qRound(qBlue(c) - t);
        const int g = qRound(qGreen(c) + t * 0.25);
        return qRgba(std::clamp(r, 0, 255), std::clamp(g, 0, 255), std::clamp(b, 0, 255), qAlpha(c));
    });
}

QImage autoWhiteBalance(const QImage &src)
{
    // 灰世界假设：三通道均值拉向同一灰度。增益封顶 1.4，避免极端色调下色彩漂移过大。
    QImage img = asArgb(src);
    qint64 rs = 0, gs = 0, bs = 0;
    qint64 n = 0;
    for (int y = 0; y < img.height(); ++y) {
        const QRgb *row = reinterpret_cast<const QRgb *>(img.constScanLine(y));
        for (int x = 0; x < img.width(); ++x) {
            const QRgb c = row[x];
            if (qAlpha(c) == 0)
                continue;
            rs += qRed(c);
            gs += qGreen(c);
            bs += qBlue(c);
            ++n;
        }
    }
    if (n == 0)
        return src;
    const double avg = (rs + gs + bs) / (3.0 * n);
    const double kr = std::clamp(avg / (rs / double(n)), 0.7, 1.4);
    const double kg = std::clamp(avg / (gs / double(n)), 0.7, 1.4);
    const double kb = std::clamp(avg / (bs / double(n)), 0.7, 1.4);
    if (qFuzzyCompare(kr, 1.0) && qFuzzyCompare(kg, 1.0) && qFuzzyCompare(kb, 1.0))
        return src;
    std::array<uchar, 256> lutR{}, lutG{}, lutB{};
    for (int i = 0; i < 256; ++i) {
        lutR[i] = uchar(std::clamp(i * kr, 0.0, 255.0) + 0.5);
        lutG[i] = uchar(std::clamp(i * kg, 0.0, 255.0) + 0.5);
        lutB[i] = uchar(std::clamp(i * kb, 0.0, 255.0) + 0.5);
    }
    return mapOpaque(img, [&lutR, &lutG, &lutB](QRgb c) {
        return qRgba(lutR[qRed(c)], lutG[qGreen(c)], lutB[qBlue(c)], qAlpha(c));
    });
}

QImage skinSmooth(const QImage &src, int strength)
{
    if (strength <= 0)
        return src;
    QImage img = asArgb(src);
    // 低频版：降采样再放大（相当于大半径低通），比逐点卷积快得多
    const int w = img.width();
    const int h = img.height();
    QImage blur = img.scaled(w / 2, h / 2, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                      .scaled(w, h, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);

    const double mix = strength / 100.0 * 0.85;
    for (int y = 0; y < h; ++y) {
        QRgb *row = reinterpret_cast<QRgb *>(img.scanLine(y));
        const QRgb *brow = reinterpret_cast<const QRgb *>(blur.constScanLine(y));
        for (int x = 0; x < w; ++x) {
            const QRgb c = row[x];
            if (qAlpha(c) == 0)
                continue;
            // 肤色判据（YCbCr 宽域）：只有皮肤区域吃平滑，头发/眼睛/衣服保持锐利
            const int cb = 128 - 0.168736 * qRed(c) - 0.331264 * qGreen(c) + 0.5 * qBlue(c);
            const int cr = 128 + 0.5 * qRed(c) - 0.418688 * qGreen(c) - 0.081312 * qBlue(c);
            const bool skin = cb >= 77 && cb <= 135 && cr >= 133 && cr <= 180;
            if (!skin)
                continue;
            const int r = qRound(qRed(c) * (1 - mix) + qRed(brow[x]) * mix);
            const int g = qRound(qGreen(c) * (1 - mix) + qGreen(brow[x]) * mix);
            const int b = qRound(qBlue(c) * (1 - mix) + qBlue(brow[x]) * mix);
            row[x] = qRgba(r, g, b, qAlpha(c));
        }
    }
    return img;
}

QImage runIdAdjust(const QImage &src, const AdjustParams &p)
{
    QImage out = src;
    if (out.isNull())
        return out;
    if (p.autoWb)
        out = autoWhiteBalance(out);
    out = adjustTemperature(out, p.temperature);
    out = adjustBrightnessContrast(out, p.brightness, p.contrast);
    out = adjustSaturation(out, p.saturation);
    if (p.smooth > 0)
        out = skinSmooth(out, p.smooth);
    if (p.sharpen > 0)
        out = sharpen(out, p.sharpen / 100.0);   // Filters::sharpen，量纲 0..2
    return out;
}

} // namespace algo
