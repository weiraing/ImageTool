#include "features/improcess/ImProcess.h"

#include "features/improcess/ImProcessInternal.h"

#include <QColor>
#include <QImage>
#include <QPainter>
#include <QPainterPath>
#include <QTransform>

#include <array>
#include <cmath>
#include <cstdint>

namespace algo {

namespace {

QImage rotateFlip(const QImage &src, ImRotate rot, ImFlip flip)
{
    if (rot == ImRotate::None && flip == ImFlip::None)
        return src;
    QTransform t;
    switch (rot) {
    case ImRotate::Cw90: t.rotate(90); break;
    case ImRotate::Ccw90: t.rotate(-90); break;
    case ImRotate::Half: t.rotate(180); break;
    default: break;
    }
    if (flip == ImFlip::Horizontal)
        t.scale(-1, 1);
    else if (flip == ImFlip::Vertical)
        t.scale(1, -1);
    return src.transformed(t, Qt::SmoothTransformation);
}

// 边框：四边可按像素或百分比加宽，空白填指定颜色（原版「边框效果（画布大小）」）。
QImage addBorder(const QImage &src, const ImProcessParams &p)
{
    if (!p.borderEnabled)
        return src;
    const int w = src.width(), h = src.height();
    auto px = [&](int v) {
        return p.borderUnit == ImBorderUnit::Percent ? qRound(v * (w + h) / 200.0) : v;
    };
    const int top = qMax(0, px(p.borderTop));
    const int left = qMax(0, px(p.borderLeft));
    const int right = qMax(0, px(p.borderRight));
    const int bottom = qMax(0, px(p.borderBottom));
    if (top + left + right + bottom <= 0)
        return src;
    QImage out(w + left + right, h + top + bottom, QImage::Format_ARGB32);
    out.fill(QColor(p.borderColor));
    QPainter painter(&out);
    painter.drawImage(left, top, src);
    painter.end();
    return out;
}

// 圆边：按像素把四角裁成透明圆弧（原版「圆边」，对应 ImageEn Rounding）。
QImage roundEdges(const QImage &src, int radius)
{
    if (radius <= 0 || src.isNull())
        return src;
    const int r = qMin(radius, qMin(src.width(), src.height()) / 2);
    if (r <= 0)
        return src;
    QImage out = src.convertToFormat(QImage::Format_ARGB32);
    // 圆角外的像素清成全透明：先把整图 alpha 置 0，再用 SourceOver 把圆角路径内的原图贴回。
    QImage masked(src.size(), QImage::Format_ARGB32);
    masked.fill(Qt::transparent);
    QPainter painter(&masked);
    painter.setRenderHint(QPainter::Antialiasing, true);
    QPainterPath path;
    path.addRoundedRect(QRectF(0, 0, src.width(), src.height()), r, r);
    painter.setClipPath(path);
    painter.drawImage(0, 0, out);
    painter.end();
    return masked;
}

// 颜色效果单遍合成：自动色阶 → 亮度/对比度 → 灰度 → 棕褐 → 反色。alpha 原样保留。
QImage colorEffects(const QImage &src, const ImProcessParams &p)
{
    const bool levels = p.adjustLevels
                        && (p.brightness != 0 || p.contrast != 0);
    const bool any = p.grayscale || p.sepia || p.invert || p.autoEnhance || levels;
    if (!any)
        return src;

    QImage img = src.convertToFormat(QImage::Format_ARGB32);

    // 自动色阶：按亮度 0.5%/99.5% 分位定增益与偏移，三通道同一条曲线（不偏色）。
    double gain = 1.0, offset = 0.0;
    if (p.autoEnhance) {
        std::array<qint64, 256> hist{};
        qint64 total = 0;
        for (int y = 0; y < img.height(); ++y) {
            const QRgb *line = reinterpret_cast<const QRgb *>(img.constScanLine(y));
            for (int x = 0; x < img.width(); ++x) {
                const QRgb c = line[x];
                const int luma = (qRed(c) * 299 + qGreen(c) * 587 + qBlue(c) * 114) / 1000;
                ++hist[size_t(detail::clampInt(luma, 0, 255))];
                ++total;
            }
        }
        if (total > 0) {
            const qint64 lowCut = total / 200, highCut = total - total / 200;
            int lo = 0, hi = 255;
            qint64 acc = 0;
            for (int i = 0; i < 256; ++i) {
                acc += hist[size_t(i)];
                if (acc >= lowCut) {
                    lo = i;
                    break;
                }
            }
            acc = 0;
            for (int i = 255; i >= 0; --i) {
                acc += hist[size_t(i)];
                if (acc >= total - highCut + 1) {
                    hi = i;
                    break;
                }
            }
            if (hi > lo + 8) {
                gain = 255.0 / double(hi - lo);
                offset = -double(lo) * gain;
            }
        }
    }

    const double contrastFactor = levels
                                      ? 1.0 + double(detail::clampInt(p.contrast, -100, 100)) / 100.0
                                      : 1.0;
    const double brightOffset = levels
                                    ? double(detail::clampInt(p.brightness, -100, 100)) * 2.55
                                    : 0.0;
    std::array<uint8_t, 256> lut{};
    for (int i = 0; i < 256; ++i) {
        double v = double(i);
        if (p.autoEnhance)
            v = v * gain + offset;
        v = (v - 128.0) * contrastFactor + 128.0 + brightOffset;
        lut[size_t(i)] = uint8_t(detail::clampInt(int(std::lround(v)), 0, 255));
    }

    for (int y = 0; y < img.height(); ++y) {
        QRgb *line = reinterpret_cast<QRgb *>(img.scanLine(y));
        for (int x = 0; x < img.width(); ++x) {
            const QRgb c = line[x];
            int r = lut[size_t(qRed(c))], g = lut[size_t(qGreen(c))], b = lut[size_t(qBlue(c))];
            if (p.grayscale) {
                const int luma = (r * 299 + g * 587 + b * 114) / 1000;
                r = g = b = luma;
            }
            if (p.sepia) {
                const int nr = detail::clampInt((r * 393 + g * 769 + b * 189) / 1000, 0, 255);
                const int ng = detail::clampInt((r * 349 + g * 686 + b * 168) / 1000, 0, 255);
                const int nb = detail::clampInt((r * 272 + g * 534 + b * 131) / 1000, 0, 255);
                r = nr;
                g = ng;
                b = nb;
            }
            if (p.invert) {
                r = 255 - r;
                g = 255 - g;
                b = 255 - b;
            }
            line[x] = qRgba(r, g, b, qAlpha(c));
        }
    }
    return img;
}

} // namespace

// ---------------------------------------------------------------- 效果

QImage applyEffects(const QImage &src, const ImProcessParams &params,
                    const QString &srcPath, int seq, int total)
{
    if (src.isNull())
        return src;
    // 旋转/翻转仍在最前：planResize 要按转后朝向算目标尺寸（见 processImage）。
    // 其余效果按原版 Advanced 区顺序：水印 → 颜色 → 边框 → 圆边。
    QImage img = rotateFlip(src, params.rotate, params.flip);
    img = detail::applyWatermark(img, params, srcPath, seq, total);
    img = colorEffects(img, params);
    img = addBorder(img, params);
    return roundEdges(img, params.roundEdges);
}

} // namespace algo
