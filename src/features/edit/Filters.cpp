#include "features/edit/Filters.h"

#include <QColor>
#include <QPainter>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>

namespace algo {
namespace {

// 逐像素调色：给一个 lambda(QRgb, x, y) -> QRgb，统一处理「只处理不透明像素」。
template <typename Fn>
QImage mapPixels(const QImage &src, Fn fn)
{
    QImage out = src.convertToFormat(QImage::Format_ARGB32);
    const int w = out.width(), h = out.height();
    for (int y = 0; y < h; ++y) {
        QRgb *line = reinterpret_cast<QRgb *>(out.scanLine(y));
        for (int x = 0; x < w; ++x) {
            const QRgb c = line[x];
            if (qAlpha(c) == 0)
                continue;   // 全透明像素不参与调色，避免把透明区染出色块
            line[x] = fn(c, x, y);
        }
    }
    return out;
}

QRgb mix(QRgb a, QRgb b, int intensity)
{
    const double t = std::clamp(intensity, 0, 100) / 100.0;
    return qRgba(int(qRed(a) * (1 - t) + qRed(b) * t + 0.5),
                 int(qGreen(a) * (1 - t) + qGreen(b) * t + 0.5),
                 int(qBlue(a) * (1 - t) + qBlue(b) * t + 0.5),
                 qAlpha(a));
}

inline int luma(QRgb c)
{
    return (qRed(c) * 299 + qGreen(c) * 587 + qBlue(c) * 114) / 1000;
}

QImage convolve3x3(const QImage &src, const int k[9])
{
    QImage in = src.convertToFormat(QImage::Format_ARGB32);
    QImage out = in;
    const int w = in.width(), h = in.height();
    for (int y = 0; y < h; ++y) {
        QRgb *line = reinterpret_cast<QRgb *>(out.scanLine(y));
        for (int x = 0; x < w; ++x) {
            int sr = 0, sg = 0, sb = 0;
            for (int j = -1; j <= 1; ++j) {
                const int yy = std::clamp(y + j, 0, h - 1);
                const QRgb *r = reinterpret_cast<const QRgb *>(in.constScanLine(yy));
                for (int i = -1; i <= 1; ++i) {
                    const int xx = std::clamp(x + i, 0, w - 1);
                    const QRgb c = r[xx];
                    const int kk = k[(j + 1) * 3 + (i + 1)];
                    sr += qRed(c) * kk;
                    sg += qGreen(c) * kk;
                    sb += qBlue(c) * kk;
                }
            }
            const QRgb c = line[x];
            line[x] = qRgba(std::clamp(sr / 256, 0, 255), std::clamp(sg / 256, 0, 255),
                            std::clamp(sb / 256, 0, 255), qAlpha(c));
        }
    }
    return out;
}

QRgb saturate(QRgb c, double factor)
{
    const int l = luma(c);
    auto ch = [&](int v) {
        return std::clamp(int(l + (v - l) * factor + 0.5), 0, 255);
    };
    return qRgba(ch(qRed(c)), ch(qGreen(c)), ch(qBlue(c)), qAlpha(c));
}

QRgb tint(QRgb c, int warm)
{
    auto ch = [](int v) { return std::clamp(v, 0, 255); };
    return qRgba(ch(qRed(c) + warm), qGreen(c), ch(qBlue(c) - warm), qAlpha(c));
}

// 曲线：把亮度通道按一张 256 项 LUT 重映射（保持色相：按亮度比例缩 RGB）
QImage mapLumaCurve(const QImage &src, const std::array<quint8, 256> &lut)
{
    return mapPixels(src, [&](QRgb c, int, int) {
        const int l = luma(c);
        const int nl = lut[size_t(l)];
        if (l <= 0)
            return qRgba(nl, nl, nl, qAlpha(c));
        const double s = double(nl) / double(l);
        auto ch = [&](int v) { return std::clamp(int(v * s + 0.5), 0, 255); };
        return qRgba(ch(qRed(c)), ch(qGreen(c)), ch(qBlue(c)), qAlpha(c));
    });
}

std::array<quint8, 256> makeLut(const std::function<double(double)> &f)
{
    std::array<quint8, 256> lut{};
    for (int i = 0; i < 256; ++i)
        lut[size_t(i)] = quint8(std::clamp(f(i / 255.0) * 255.0 + 0.5, 0.0, 255.0));
    return lut;
}

} // namespace

namespace {
// 滤镜显示名登记表：算法层不依赖 tr()，这里用 QT_TRANSLATE_NOOP 登记原文（lupdate 能扫到），
const char *const kFilterIds[] = {
    "none", "bright", "fresh", "warm", "cool", "vintage", "bw",
    "film", "soft", "vivid", "fade", "sharp", "sketch",
};
const char *const kFilterNames[] = {
    QT_TRANSLATE_NOOP("EditPage", "无滤镜"),
    QT_TRANSLATE_NOOP("EditPage", "明亮"),
    QT_TRANSLATE_NOOP("EditPage", "清新"),
    QT_TRANSLATE_NOOP("EditPage", "暖阳"),
    QT_TRANSLATE_NOOP("EditPage", "冷调"),
    QT_TRANSLATE_NOOP("EditPage", "复古"),
    QT_TRANSLATE_NOOP("EditPage", "黑白"),
    QT_TRANSLATE_NOOP("EditPage", "胶片"),
    QT_TRANSLATE_NOOP("EditPage", "柔焦"),
    QT_TRANSLATE_NOOP("EditPage", "鲜艳"),
    QT_TRANSLATE_NOOP("EditPage", "褪色"),
    QT_TRANSLATE_NOOP("EditPage", "锐化"),
    QT_TRANSLATE_NOOP("EditPage", "素描"),
};
constexpr int kFilterCount = int(sizeof(kFilterIds) / sizeof(kFilterIds[0]));
} // namespace

const QVector<FilterInfo> &filters()
{
    // 顺序即界面顺序。id 用小写英文（存 ini），name 是原文 —— 界面层用 tr() 显示。
    static const QVector<FilterInfo> kList = [] {
        QVector<FilterInfo> v;
        v.reserve(kFilterCount);
        for (int i = 0; i < kFilterCount; ++i)
            v.append({QString::fromLatin1(kFilterIds[i]), QString::fromUtf8(kFilterNames[i])});
        return v;
    }();
    return kList;
}

QString filterName(const QString &id)
{
    for (int i = 0; i < kFilterCount; ++i)
        if (id == QLatin1String(kFilterIds[i]))
            return QString::fromUtf8(kFilterNames[i]);
    return QString::fromUtf8(kFilterNames[0]);
}

QImage applyFilter(const QImage &src, const QString &id, int intensity)
{
    if (src.isNull() || id.isEmpty() || id == QLatin1String("none"))
        return src;
    const int t = std::clamp(intensity, 0, 100);
    if (t == 0)
        return src;

    if (id == QLatin1String("bright")) {
        const auto lut = makeLut([](double v) { return std::pow(v, 0.88); });
        return mapLumaCurve(src, lut);

    } else if (id == QLatin1String("fresh")) {
        return mapPixels(src, [&](QRgb c, int, int) {
            const int l = luma(c);
            const double lift = 0.10 * (1.0 - l / 255.0);
            QRgb b = qRgba(std::clamp(int(qRed(c) * (1 - lift * 0.4)), 0, 255),
                           std::clamp(int(qGreen(c) * (1 + lift * 0.5)), 0, 255),
                           std::clamp(int(qBlue(c) * (1 + lift * 0.2)), 0, 255), qAlpha(c));
            return mix(c, b, t);
        });

    } else if (id == QLatin1String("warm")) {
        return mapPixels(src, [&](QRgb c, int, int) { return mix(c, tint(c, 18), t); });

    } else if (id == QLatin1String("cool")) {
        return mapPixels(src, [&](QRgb c, int, int) { return mix(c, tint(c, -18), t); });

    } else if (id == QLatin1String("vintage")) {
        return mapPixels(src, [&](QRgb c, int, int) {
            const int l = luma(c);
            const double s = 0.62;
            QRgb b = saturate(c, s);
            b = qRgba(std::clamp(qRed(b) + 16 - (255 - l) / 16, 0, 255),
                      std::clamp(qGreen(b) + 8 - (255 - l) / 24, 0, 255),
                      std::clamp(qBlue(b) - 12 + l / 12, 0, 255), qAlpha(c));
            return mix(c, b, t);
        });

    } else if (id == QLatin1String("bw")) {
        return mapPixels(src, [&](QRgb c, int, int) {
            const int l = std::clamp(int((luma(c) - 128) * 1.12 + 128), 0, 255);
            return mix(c, qRgba(l, l, l, qAlpha(c)), t);
        });

    } else if (id == QLatin1String("film")) {
        const auto lut = makeLut([](double v) {
            const double lifted = v * 0.92 + 0.06;
            return std::clamp(lifted, 0.0, 1.0);
        });
        QImage b = mapLumaCurve(src, lut);
        b = mapPixels(b, [](QRgb c, int, int) {
            const QRgb s = saturate(c, 0.82);
            return qRgba(std::clamp(qRed(s) - 4, 0, 255), qGreen(s),
                         std::clamp(qBlue(s) + 8, 0, 255), qAlpha(c));
        });
        if (t >= 100)
            return b;
        return mapPixels(src, [&](QRgb c, int x, int y) { return mix(c, b.pixel(x, y), t); });

    } else if (id == QLatin1String("soft")) {
        const int k[9] = {1, 2, 1, 2, 4, 2, 1, 2, 1};
        const QImage blurred = convolve3x3(src, k);
        return mapPixels(src, [&](QRgb c, int x, int y) {
            const QRgb b = blurred.pixel(x, y);
            const double l = luma(c) / 255.0;
            const double wgt = 0.35 + 0.65 * l;   // 亮部权重高
            const QRgb m = qRgba(int(qRed(c) * (1 - wgt) + qRed(b) * wgt),
                                 int(qGreen(c) * (1 - wgt) + qGreen(b) * wgt),
                                 int(qBlue(c) * (1 - wgt) + qBlue(b) * wgt), qAlpha(c));
            return mix(c, m, t);
        });

    } else if (id == QLatin1String("vivid")) {
        return mapPixels(src, [&](QRgb c, int, int) { return mix(c, saturate(c, 1.45), t); });

    } else if (id == QLatin1String("fade")) {
        const auto lut = makeLut([](double v) { return v * 0.82 + 0.13; });
        QImage b = mapLumaCurve(src, lut);
        b = mapPixels(b, [](QRgb c, int, int) { return saturate(c, 0.78); });
        return mapPixels(src, [&](QRgb c, int x, int y) { return mix(c, b.pixel(x, y), t); });

    } else if (id == QLatin1String("sharp")) {
        const int k[9] = {0, -32, 0, -32, 384, -32, 0, -32, 0};
        const QImage b = convolve3x3(src, k);
        return mapPixels(src, [&](QRgb c, int x, int y) { return mix(c, b.pixel(x, y), t); });

    } else if (id == QLatin1String("sketch")) {
        const int k[9] = {0, -32, 0, -32, 288, -32, 0, -32, 0};
        const QImage edges = convolve3x3(src, k);
        QImage b = mapPixels(src, [&](QRgb c, int x, int y) {
            const int e = std::abs(luma(c) - luma(edges.pixel(x, y)));
            const int v = std::clamp(255 - e * 3, 0, 255);
            return qRgba(v, v, v, qAlpha(c));
        });
        return mapPixels(src, [&](QRgb c, int x, int y) { return mix(c, b.pixel(x, y), t); });
    }
    return src;
}

QImage autoEnhance(const QImage &src)
{
    if (src.isNull())
        return src;
    QImage in = src.convertToFormat(QImage::Format_ARGB32);

    //    用分位点而不是 min/max —— 单个噪点不该决定整张图的动态范围。
    std::array<int, 256> histR{}, histG{}, histB{};
    histR.fill(0); histG.fill(0); histB.fill(0);
    long total = 0;
    const int w = in.width(), h = in.height();
    for (int y = 0; y < h; ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(in.constScanLine(y));
        for (int x = 0; x < w; ++x) {
            if (qAlpha(line[x]) == 0)
                continue;
            ++histR[size_t(qRed(line[x]))];
            ++histG[size_t(qGreen(line[x]))];
            ++histB[size_t(qBlue(line[x]))];
            ++total;
        }
    }
    if (total == 0)
        return src;

    auto quantile = [&](const std::array<int, 256> &hist, double q) {
        const long target = long(total * q);
        long acc = 0;
        for (int i = 0; i < 256; ++i) {
            acc += hist[size_t(i)];
            if (acc >= target)
                return i;
        }
        return 255;
    };
    const int loR = quantile(histR, 0.005), hiR = quantile(histR, 0.995);
    const int loG = quantile(histG, 0.005), hiG = quantile(histG, 0.995);
    const int loB = quantile(histB, 0.005), hiB = quantile(histB, 0.995);

    auto stretch = [](int v, int lo, int hi) {
        if (hi <= lo)
            return v;
        return std::clamp(int(double(v - lo) * 255.0 / double(hi - lo) + 0.5), 0, 255);
    };

    QImage out = mapPixels(in, [&](QRgb c, int, int) {
        return qRgba(stretch(qRed(c), loR, hiR), stretch(qGreen(c), loG, hiG),
                     stretch(qBlue(c), loB, hiB), qAlpha(c));
    });

    out = mapPixels(out, [](QRgb c, int, int) { return saturate(c, 1.12); });

    const int k[9] = {0, -8, 0, -8, 288, -8, 0, -8, 0};
    const QImage sharpened = convolve3x3(out, k);
    out = mapPixels(out, [&](QRgb c, int x, int y) { return mix(c, sharpened.pixel(x, y), 55); });

    return out;
}

} // namespace algo
