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

// 平滑阶跃：0 → 0，1 → 1，中间 S 形。用于「暗部/亮部调节」关掉时的过渡权重。
double smoothstep01(double t)
{
    t = std::clamp(t, 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

} // namespace

std::array<uchar, 256> toneCurveLut(int brightness, int contrast,
                                    bool darkAdjust, bool lightAdjust)
{
    const double k = std::tan((std::clamp(contrast, -100, 100) * 0.45 + 45.0) * M_PI / 180.0);
    std::array<uchar, 256> lut{};
    for (int i = 0; i < 256; ++i) {
        // 暗部/亮部调节（原 TFRM_ADJUST「选项」里的两个勾选）：关掉哪一端，哪一端就
        // 不参与对比度拉伸，两端用 96 级宽度的 smoothstep 过渡，避免出现硬折点。
        double w = 1.0;
        if (!darkAdjust)
            w *= smoothstep01(i / 96.0);
        if (!lightAdjust)
            w *= smoothstep01((255 - i) / 96.0);
        const double base = (i - 128) * k + 128;
        const double gated = i + (base - i) * w;
        // ⚠️ 两个勾选都打开时 w ≡ 1 ⇒ gated == base ⇒ 与不做限幅的老公式**逐级相同**
        lut[i] = uchar(std::clamp(gated + brightness * 1.28, 0.0, 255.0) + 0.5);
    }
    // 单调修复：加权混合 gated 在 w 随 i 变化时会出现 1 级回折（实测 i=210 的 135 掉到 i=211 的 134）——
    // 真「反相点」，且让「色调曲线恒单调」没法断言；一遍累积取大拉回单调，最多抬 1 级。
    for (int i = 1; i < 256; ++i)
        lut[i] = std::max(lut[i], lut[i - 1]);
    return lut;
}

std::array<uchar, 256> midtoneLut(int midtone)
{
    // 中调 = gamma 曲线：+64 ⇒ gamma 0.5（提亮中间调），-64 ⇒ 2.0（压暗）；0 ⇒ 恒等。
    const double gamma = std::pow(2.0, -std::clamp(midtone, -64, 64) / 64.0);
    std::array<uchar, 256> lut{};
    for (int i = 0; i < 256; ++i)
        lut[i] = uchar(std::clamp(std::pow(i / 255.0, gamma) * 255.0, 0.0, 255.0) + 0.5);
    return lut;
}

std::array<uchar, 256> colorBalanceLut(int balance)
{
    // 单通道偏移（原软件的青←→红 / 洋红←→绿 / 黄←→蓝 三根滑杆就是通道加减）。
    const int d = std::clamp(balance, -50, 50);
    std::array<uchar, 256> lut{};
    for (int i = 0; i < 256; ++i)
        lut[i] = uchar(std::clamp(i + d, 0, 255));
    return lut;
}

QImage adjustMidtone(const QImage &src, int midtone)
{
    if (std::clamp(midtone, -64, 64) == 0)
        return src;
    const std::array<uchar, 256> lut = midtoneLut(midtone);
    return mapOpaque(src, [&lut](QRgb c) {
        return qRgba(lut[qRed(c)], lut[qGreen(c)], lut[qBlue(c)], qAlpha(c));
    });
}

QImage adjustColorBalance(const QImage &src, int r, int g, int b)
{
    if (r == 0 && g == 0 && b == 0)
        return src;
    const std::array<uchar, 256> lr = colorBalanceLut(r);
    const std::array<uchar, 256> lg = colorBalanceLut(g);
    const std::array<uchar, 256> lb = colorBalanceLut(b);
    return mapOpaque(src, [&lr, &lg, &lb](QRgb c) {
        return qRgba(lr[qRed(c)], lg[qGreen(c)], lb[qBlue(c)], qAlpha(c));
    });
}
QImage adjustBrightnessContrast(const QImage &src, int brightness, int contrast,
                                bool darkAdjust, bool lightAdjust)
{
    if (brightness == 0 && contrast == 0)
        return src;
    const std::array<uchar, 256> lut = toneCurveLut(brightness, contrast, darkAdjust, lightAdjust);
    return mapOpaque(src, [&lut](QRgb c) {
        return qRgba(lut[qRed(c)], lut[qGreen(c)], lut[qBlue(c)], qAlpha(c));
    });
}

QImage adjustSaturation(const QImage &src, int delta)
{
    if (delta == 0)
        return src;
    const double k = 1.0 + delta / 100.0;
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
    const double t = delta / 100.0 * 24.0;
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
    // 低频版：降采样再放大（相当于大半径低通），比逐点卷积快得多。
    // ⚠️ 1px 宽/高的退化图 w/2 或 h/2 为 0 → scaled 返回 null 图，后面
    const int w = img.width();
    const int h = img.height();
    QImage blur = img.scaled(std::max(1, w / 2), std::max(1, h / 2), Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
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

// 转黑白（原 Item_RemoveColor）：逐像素 R=G=B=qGray（Qt 口径），alpha 不动。已全灰度的图原样
// 别名返回 —— 连续点两次第二次不产生任何拷贝，页面层的恒等守卫零成本。
QImage toGrayscale(const QImage &src)
{
    if (src.isNull() || src.allGray())
        return src;
    QImage out = src.convertToFormat(QImage::Format_ARGB32);
    for (int y = 0; y < out.height(); ++y) {
        QRgb *row = reinterpret_cast<QRgb *>(out.scanLine(y));
        for (int x = 0; x < out.width(); ++x) {
            const QRgb c = row[x];
            const int g = qGray(c);
            row[x] = qRgba(g, g, g, qAlpha(c));
        }
    }
    return out;
}

QImage runIdAdjust(const QImage &src, const AdjustParams &p)
{
    QImage out = src;
    if (out.isNull())
        return out;
    if (p.autoWb)
        out = autoWhiteBalance(out);
    out = adjustTemperature(out, p.temperature);
    out = adjustMidtone(out, p.midtone);
    out = adjustBrightnessContrast(out, p.brightness, p.contrast, p.darkAdjust, p.lightAdjust);
    out = adjustSaturation(out, p.saturation);
    out = adjustColorBalance(out, p.balanceR, p.balanceG, p.balanceB);
    if (p.smooth > 0)
        out = skinSmooth(out, p.smooth);
    if (p.sharpen > 0)
        out = sharpen(out, p.sharpen / 100.0);
    return out;
}

} // namespace algo
