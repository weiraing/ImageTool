#include "features/idphoto/IdSkin.h"

#include <QRect>

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace algo {

namespace {

// sRGB 原值（0..1）→ 线性光。整幅图逐像素跑，故 256 项 LUT 预先算好。
double srgbToLinear(double c)
{
    return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
}

double linearToSrgb(double c)
{
    return c <= 0.0031308 ? 12.92 * c : 1.055 * std::pow(c, 1.0 / 2.4) - 0.055;
}

constexpr double kXn = 0.95047;
constexpr double Yn = 1.00000;
constexpr double kZn = 1.08883;

double labF(double t)
{
    return t > 0.00885645167903571 ? std::cbrt(t) : 7.787037 * t + 16.0 / 116.0;
}

double labFInv(double t)
{
    const double c = t * t * t;
    return c > 0.00885645167903571 ? c : (t - 16.0 / 116.0) / 7.787037;
}

bool skinLike(int r, int g, int b)
{
    const int cb = int(128 - 0.168736 * r - 0.331264 * g + 0.5 * b);
    const int cr = int(128 + 0.5 * r - 0.418688 * g - 0.081312 * b);
    return cb >= 77 && cb <= 135 && cr >= 133 && cr <= 180;
}

struct Region {
    const QPolygonF *poly = nullptr;
    bool whole = false;
};

bool inside(const Region &reg, int x, int y)
{
    if (reg.whole)
        return true;
    return reg.poly && reg.poly->containsPoint(QPointF(x + 0.5, y + 0.5), Qt::OddEvenFill);
}

SkinMeasure measureImpl(const QImage &src, const QVector<QPolygonF> &regions)
{
    SkinMeasure m;
    if (src.isNull() || src.format() != QImage::Format_ARGB32)
        return m;
    const int w = src.width();
    const int h = src.height();
    if (w <= 0 || h <= 0)
        return m;
    QVector<Region> regs;
    bool anyRegion = false;
    for (const QPolygonF &p : regions) {
        if (p.size() >= 3) {
            Region r;
            r.poly = &p;
            regs << r;
            anyRegion = true;
        }
    }
    Region whole;
    whole.whole = !anyRegion;
    double sr = 0.0, sg = 0.0, sb = 0.0;
    qint64 n = 0;
    for (int y = 0; y < h; ++y) {
        const QRgb *row = reinterpret_cast<const QRgb *>(src.constScanLine(y));
        for (int x = 0; x < w; ++x) {
            if (qAlpha(row[x]) == 0)
                continue;
            const QRgb c = row[x];
            if (!skinLike(qRed(c), qGreen(c), qBlue(c)))
                continue;
            bool hit = whole.whole;
            for (const Region &r : regs) {
                if (inside(r, x, y)) {
                    hit = true;
                    break;
                }
            }
            if (!hit)
                continue;
            sr += qRed(c);
            sg += qGreen(c);
            sb += qBlue(c);
            ++n;
        }
    }
    if (n <= 0)
        return m;
    m.ok = true;
    m.pixels = n;
    m.meanR = sr / n;
    m.meanG = sg / n;
    m.meanB = sb / n;
    m.mean = rgbToLab(m.meanR, m.meanG, m.meanB);
    return m;
}

// sRGB → 线性光 的 256 项 LUT（跨调用缓存：polish 时会多次构造同一张图）。
const std::array<double, 256> &linearLut()
{
    static const std::array<double, 256> lut = [] {
        std::array<double, 256> t{};
        for (int i = 0; i < 256; ++i)
            t[size_t(i)] = srgbToLinear(i / 255.0);
        return t;
    }();
    return lut;
}

int roundNearestEven(double v)
{
    return int(std::nearbyint(v));
}

// T>0: A=−d/T², B=−2T·A, C=0；T<255: D=d/((2T−255)·255−T²), E=−2T·D, F=(2T−255)·255·D；性质：v=T 加 d、0/255 端不动、T 处斜率 0、d=0 全...
struct PieceCurve {
    double a = 0.0, b = 0.0, c = 0.0;
    double d = 0.0, e = 0.0, f = 0.0;
};

PieceCurve makeCurve(int t, int m)
{
    PieceCurve q;
    const double d = double(m) - double(t);
    if (t > 0) {
        q.a = -d / (double(t) * double(t));
        q.b = -2.0 * double(t) * q.a;
        q.c = 0.0;
    }
    if (t < 255) {
        const double den = double((2 * t - 255) * 255 - t * t);
        q.d = d / den;
        q.e = -2.0 * double(t) * q.d;
        q.f = double((2 * t - 255) * 255) * q.d;
    }
    return q;
}

// delta 先取整再与 v 相加（原版 fistp 后才做整数加法），最后夹到 0..255。
int evalCurve(const PieceCurve &q, int t, int v)
{
    double delta = 0.0;
    if (t > 0 && v <= t)
        delta = q.a * v * v + q.b * v + q.c;
    else if (t < 255 && v >= t)
        delta = q.d * v * v + q.e * v + q.f;
    const int r = v + roundNearestEven(delta);
    return std::clamp(r, 0, 255);
}

// 256 项查表（逐像素现算与查表逐位等价，只是省掉重复的浮点运算）。
template <typename F>
std::array<uchar, 256> makeLut(F &&f)
{
    std::array<uchar, 256> lut{};
    for (int v = 0; v < 256; ++v)
        lut[size_t(v)] = uchar(f(v));
    return lut;
}

void applyLut(QImage &img, const std::array<uchar, 256> &lr,
              const std::array<uchar, 256> &lg, const std::array<uchar, 256> &lb)
{
    for (int y = 0; y < img.height(); ++y) {
        QRgb *row = reinterpret_cast<QRgb *>(img.scanLine(y));
        for (int x = 0; x < img.width(); ++x) {
            const QRgb c = row[x];
            row[x] = qRgba(lr[size_t(qRed(c))], lg[size_t(qGreen(c))], lb[size_t(qBlue(c))],
                           qAlpha(c));
        }
    }
}

// Tb = 96 − round(delta/2)；曲线在 Tb 处把值抬/降 delta，0/255 两端不动。三通道用同一条曲线。
void applyBrightnessCurve(QImage &img, int delta)
{
    const int tb = 96 - roundNearestEven(double(delta) / 2.0);
    const PieceCurve q = makeCurve(tb, tb + delta);
    const std::array<uchar, 256> lut = makeLut([&q, tb](int v) { return evalCurve(q, tb, v); });
    applyLut(img, lut, lut, lut);
}

// 低点 = 累计 ≥ round(W·H·0.5/256) 的首个灰度（0.195% 分位）、高点 = 自 255 反向同阈值（99.805% 分位）；lo=三低点 Min、hi=三高点 Max、off=255−hi；通道 c 把 [l...
void applyAutoLevels(QImage &img)
{
    const int w = img.width();
    const int h = img.height();
    if (w <= 0 || h <= 0)
        return;

    std::array<int, 256> hr{}, hg{}, hb{};
    for (int y = 0; y < h; ++y) {
        const QRgb *row = reinterpret_cast<const QRgb *>(img.constScanLine(y));
        for (int x = 0; x < w; ++x) {
            ++hr[size_t(qRed(row[x]))];
            ++hg[size_t(qGreen(row[x]))];
            ++hb[size_t(qBlue(row[x]))];
        }
    }

    const int thr = roundNearestEven(double(w) * double(h) * 0.5 / 256.0);
    const auto lowOf = [thr](const std::array<int, 256> &hist) {
        int sum = 0;
        for (int c = 0; c < 256; ++c) {
            sum += hist[size_t(c)];
            if (sum >= thr)
                return c;
        }
        return 255;
    };
    const auto highOf = [thr](const std::array<int, 256> &hist) {
        int sum = 0;
        for (int c = 255; c >= 0; --c) {
            sum += hist[size_t(c)];
            if (sum >= thr)
                return c;
        }
        return 0;
    };

    const int low[3] = {lowOf(hr), lowOf(hg), lowOf(hb)};
    const int high[3] = {highOf(hr), highOf(hg), highOf(hb)};
    const int lo = std::min({low[0], low[1], low[2]});
    const int hi = std::max({high[0], high[1], high[2]});
    const int off = 255 - hi;

    std::array<std::array<uchar, 256>, 3> lut{};
    for (int c = 0; c < 3; ++c) {
        const int newLow = std::max(0, low[c] - lo);
        const int newHigh = std::min(255, high[c] + off);
        const int den = high[c] - low[c];
        for (int v = 0; v < 256; ++v) {
            int out = v;
            if (low[c] != newLow && den != 0) {
                // 原版 idiv：有符号 32 位、向零截断（C++ 的 / 同语义）
                out = newLow + ((v - low[c]) * (newHigh - newLow)) / den;
            }
            lut[size_t(c)][size_t(v)] = uchar(std::clamp(out, 0, 255));
        }
    }
    applyLut(img, lut[0], lut[1], lut[2]);
}

//   把重测到的通道均值 m_c 整体搬到目标 t_c；三通道各一条曲线、各自独立作用于整幅图。
void applyTargetCurves(QImage &img, int tR, int tG, int tB, int mR, int mG, int mB)
{
    const PieceCurve qr = makeCurve(mR, tR);
    const PieceCurve qg = makeCurve(mG, tG);
    const PieceCurve qb = makeCurve(mB, tB);
    applyLut(img,
             makeLut([&qr, mR](int v) { return evalCurve(qr, mR, v); }),
             makeLut([&qg, mG](int v) { return evalCurve(qg, mG, v); }),
             makeLut([&qb, mB](int v) { return evalCurve(qb, mB, v); }));
}

// ⚠️ 与 measureImpl 不同：不筛肤色、不看 alpha（原版遮罩内每个像素都计），要求 count > 500 才认；regions 有效多边形全空 ⇒ 对整图测（为测试留整图口径）。
RegionMean measureMeanImpl(const QImage &src, const QVector<QPolygonF> &regions)
{
    RegionMean r;
    if (src.isNull())
        return r;
    const QImage img = src.format() == QImage::Format_ARGB32
                           ? src
                           : src.convertToFormat(QImage::Format_ARGB32);
    const int w = img.width();
    const int h = src.height();
    if (w <= 0 || h <= 0)
        return r;

    QVector<const QPolygonF *> polys;
    QRect box;
    for (const QPolygonF &p : regions) {
        if (p.size() < 3)
            continue;
        polys << &p;
        const QRect bb = p.boundingRect().toAlignedRect().intersected(QRect(0, 0, w, h));
        box = box.isNull() ? bb : box.united(bb);
    }
    const bool whole = polys.isEmpty();
    if (!whole && box.isEmpty())
        return r;
    const int x0 = whole ? 0 : box.left();
    const int y0 = whole ? 0 : box.top();
    const int x1 = whole ? w - 1 : box.right();
    const int y1 = whole ? h - 1 : box.bottom();

    qint64 n = 0;
    qint64 sr = 0, sg = 0, sb = 0;
    for (int y = y0; y <= y1; ++y) {
        const QRgb *row = reinterpret_cast<const QRgb *>(img.constScanLine(y));
        for (int x = x0; x <= x1; ++x) {
            bool hit = whole;
            if (!hit) {
                const QPointF pt(x + 0.5, y + 0.5);
                for (const QPolygonF *p : polys) {
                    if (p->containsPoint(pt, Qt::OddEvenFill)) {
                        hit = true;
                        break;
                    }
                }
            }
            if (!hit)
                continue;
            const QRgb c = row[x];
            ++n;
            sr += qRed(c);
            sg += qGreen(c);
            sb += qBlue(c);
        }
    }
    // 原版门槛：`cmpl $0x1f4, count / ja` ⇒ 严格大于 500
    if (n <= 500)
        return r;
    r.ok = true;
    r.pixels = n;
    r.r = double(sr) / double(n);
    r.g = double(sg) / double(n);
    r.b = double(sb) / double(n);
    return r;
}

} // namespace

SkinLab rgbToLab(int r, int g, int b)
{
    const auto &lin = linearLut();
    const double R = lin[size_t(std::clamp(r, 0, 255))];
    const double G = lin[size_t(std::clamp(g, 0, 255))];
    const double B = lin[size_t(std::clamp(b, 0, 255))];
    const double X = 0.4124564 * R + 0.3575761 * G + 0.1804375 * B;
    const double Y = 0.2126729 * R + 0.7151522 * G + 0.0721750 * B;
    const double Z = 0.0193339 * R + 0.1191920 * G + 0.9503041 * B;
    SkinLab lab;
    const double fx = labF(X / kXn);
    const double fy = labF(Y / Yn);
    const double fz = labF(Z / kZn);
    lab.l = 116.0 * fy - 16.0;
    lab.a = 500.0 * (fx - fy);
    lab.b = 200.0 * (fy - fz);
    return lab;
}

SkinLab rgbToLab(QRgb c)
{
    return rgbToLab(qRed(c), qGreen(c), qBlue(c));
}

QRgb labToRgb(const SkinLab &lab)
{
    const double fy = (lab.l + 16.0) / 116.0;
    const double fx = fy + lab.a / 500.0;
    const double fz = fy - lab.b / 200.0;
    const double X = kXn * labFInv(fx);
    const double Y = Yn * labFInv(fy);
    const double Z = kZn * labFInv(fz);
    const double R = 3.2404542 * X - 1.5371385 * Y - 0.4985314 * Z;
    const double G = -0.9692660 * X + 1.8760108 * Y + 0.0415560 * Z;
    const double B = 0.0556434 * X - 0.2040259 * Y + 1.0572252 * Z;
    const int r = int(std::lround(std::clamp(linearToSrgb(std::clamp(R, 0.0, 1.0)), 0.0, 1.0) * 255.0));
    const int g = int(std::lround(std::clamp(linearToSrgb(std::clamp(G, 0.0, 1.0)), 0.0, 1.0) * 255.0));
    const int b = int(std::lround(std::clamp(linearToSrgb(std::clamp(B, 0.0, 1.0)), 0.0, 1.0) * 255.0));
    return qRgb(r, g, b);
}

bool isSkinLike(QRgb c)
{
    return skinLike(qRed(c), qGreen(c), qBlue(c));
}

SkinMeasure measureSkin(const QImage &src, const QPolygonF &region)
{
    QVector<QPolygonF> regs;
    if (region.size() >= 3)
        regs << region;
    return measureImpl(src, regs);
}

SkinMeasure measureSkin(const QImage &src, const QVector<QPolygonF> &regions)
{
    return measureImpl(src, regions);
}

RegionMean measureRegionMean(const QImage &src, const QVector<QPolygonF> &regions)
{
    return measureMeanImpl(src, regions);
}

QImage applySkinCorrect(const QImage &src, const SkinParams &target, const QPolygonF &region)
{
    QVector<QPolygonF> regs;
    if (region.size() >= 3)
        regs << region;
    return applySkinCorrect(src, target, regs);
}

QImage applySkinCorrect(const QImage &src, const SkinParams &target,
                        const QVector<QPolygonF> &regions)
{
    if (src.isNull())
        return src;
    const QImage src32 = src.format() == QImage::Format_ARGB32
                             ? src
                             : src.convertToFormat(QImage::Format_ARGB32);
    if (src.width() <= 0 || src.height() <= 0)
        return src;
    // 原版必须先圈出测量区（套索）；没有有效区 ⇒ 不做任何事（恒等）。
    bool anyRegion = false;
    for (const QPolygonF &p : regions) {
        if (p.size() >= 3) {
            anyRegion = true;
            break;
        }
    }
    if (!anyRegion)
        return src;

    //    「选中区域过小，请重新选择!」并中止 ⇒ 此处恒等返回）
    const RegionMean m1 = measureMeanImpl(src32, regions);
    if (!m1.ok)
        return src;

    const int tR = std::clamp(target.r, 0, 255);
    const int tG = std::clamp(target.g, 0, 255);
    const int tB = std::clamp(target.b, 0, 255);

    //    ⚠️ 原版用的是**整数截断后**的通道均值（idiv 结果），不是浮点均值。
    const int yTarget = roundNearestEven(0.299 * tR + 0.587 * tG + 0.114 * tB);
    const int yNow = roundNearestEven(0.299 * double(int(m1.r)) + 0.587 * double(int(m1.g))
                                      + 0.114 * double(int(m1.b)));
    const int delta = std::clamp(yTarget - yNow, -64, 64);

    QImage out = src32.copy();

    applyBrightnessCurve(out, delta);
    applyAutoLevels(out);
    RegionMean m2 = measureMeanImpl(out, regions);
    if (!m2.ok)
        m2 = m1;
    applyTargetCurves(out, tR, tG, tB, int(m2.r), int(m2.g), int(m2.b));

    return out;
}

} // namespace algo
