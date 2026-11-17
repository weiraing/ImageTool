// 掩膜几何：从 ShapeCollage.cpp **逐字**拆出，职责边界见 ShapeMaskGeom.h 头注释；
// 行为不变由 shapegate 引擎层「形状几何直调（ShapeMaskGeom）」段（geomfn/* 20 键）逐字节证明。

#include "features/shape/ShapeMaskGeom.h"

#include <QImage>
#include <QSize>
#include <QVector>

#include <cmath>
#include <limits>
#include <vector>

namespace shapecollage {

// 掩膜几何 —— 原版逆向规格（本文件头与各函数注释即规格本体）
// 原版**不**把形状画满整块画布：形状原图（心形 513×457、圆形 512×512，在 exe qrc 里）

void fillPrefixSum(MaskImg &m)
{
    m.sum.assign(size_t(m.h + 1) * size_t(m.w + 1), 0);
    for (int y = 0; y < m.h; ++y) {
        qint64 row = 0;
        for (int x = 0; x < m.w; ++x) {
            row += m.bits[size_t(y) * size_t(m.w) + size_t(x)];
            m.sum[(size_t(y) + 1) * size_t(m.w + 1) + size_t(x) + 1] =
                m.sum[size_t(y) * size_t(m.w + 1) + size_t(x) + 1] + row;
        }
    }
}

// 复刻原版 FUN_0046a364 + FUN_0046a05c + FUN_00469f10 三个函数的合成体。
void buildMaskImg(const QImage &src, MaskImg &out)
{
    out = MaskImg();
    if (src.isNull())
        return;
    const QImage img = src.convertToFormat(QImage::Format_ARGB32);
    const int w = img.width();
    const int h = img.height();
    out.w = w;
    out.h = h;
    out.bits.resize(size_t(w) * size_t(h));
    int ink = 0;
    for (int y = 0; y < h; ++y) {
        const uchar *s = img.constScanLine(y);
        quint8 *d = out.bits.data() + size_t(y) * size_t(w);
        for (int x = 0; x < w; ++x) {
            const int lum = (5 * s[4 * x + 0] + 16 * s[4 * x + 1] + 11 * s[4 * x + 2]) >> 5;
            const quint8 v = lum < 0x81 ? 1 : 0;
            d[x] = v;
            ink += v;
        }
    }
    out.ink = ink;
    fillPrefixSum(out);
}

// §4 的 QImage::scaled(QSize(tw,th), KeepAspectRatio, SmoothTransformation)；尺寸由 Qt 整数 QSize::scale 决定。
// ⚠️ 两条口径容易搞错（「文字掩膜对不齐」的根因）：① 原版形参 = **1 = SmoothTransformation**
//    **不等价**（放大 2.1× 时前者整块锯齿、后者亚像素边界；心形/圆形墨点 0.19% 的差来自这里）。
MaskImg scaleMaskImg(const QImage &src, int mw, int mh)
{
    MaskImg out;
    if (src.isNull() || mw < 1 || mh < 1)
        return out;
    const QImage s = src.scaled(QSize(mw, mh), Qt::KeepAspectRatio, Qt::SmoothTransformation);
    buildMaskImg(s, out);
    return out;
}

// ⚠️ 文字 base 图 / 形状原图一族已拆到 features/shape/ShapeMask.{h,cpp}（逐字搬迁）。

// FUN_0046abfc：滑窗最大值 + Σ1/max 的修正项 iv
qint64 abfc(const MaskImg &m, int tw, int th)
{
    if (!m.valid() || tw < 1 || th < 1)
        return 0;
    const int W = m.w;
    const int H = m.h;
    const int n = W * H;
    const int hw0 = (tw + 1) / 2;
    const int hh0 = (th + 1) / 2;

    QVector<qint64> bufA(n, 0);
    for (int x = 0; x < W; ++x) {
        int x1 = x - hw0 + tw;
        if (x1 > W - 1)
            x1 = W - 1;
        const int l38 = x - hw0;
        for (int yy = 0; yy < H; ++yy) {
            if (!m.bits[size_t(yy) * size_t(W) + size_t(x)])
                continue;
            const int y = yy - hh0;
            int y2 = yy - hh0 + th;
            if (y2 > H - 1)
                y2 = H - 1;
            qint64 v = m.at(y2, x1);
            if (y >= 0)
                v -= m.at(y, x1);
            if (l38 >= 0) {
                v -= m.at(y2, l38);
                if (y >= 0)
                    v += m.at(y, l38);
            }
            if (v > 0)
                bufA[size_t(yy) * size_t(W) + size_t(x)] = v;
        }
    }

    QVector<qint64> bufB(n, 0);
    std::vector<int> dq;
    const int hw = tw / 2;
    for (int y = 0; y < H; ++y) {
        dq.clear();
        const size_t base = size_t(y) * size_t(W);
        for (int x = 0; x < W + hw; ++x) {
            if (x < W) {
                const qint64 v = bufA[base + size_t(x)];
                while (!dq.empty() && bufA[base + size_t(dq.back())] <= v)
                    dq.pop_back();
                dq.push_back(x);
            }
            while (!dq.empty() && dq.front() <= x - tw)
                dq.erase(dq.begin());
            if (hw <= x)
                bufB[base + size_t(x - hw)] = bufA[base + size_t(dq.front())];
        }
    }

    double acc = 0.0;
    const int hh = th / 2;
    for (int x = 0; x < W; ++x) {
        dq.clear();
        for (int y = 0; y < H + hh; ++y) {
            if (y < H) {
                const qint64 v = bufB[size_t(y) * size_t(W) + size_t(x)];
                while (!dq.empty() && bufB[size_t(dq.back()) * size_t(W) + size_t(x)] <= v)
                    dq.pop_back();
                dq.push_back(y);
            }
            while (!dq.empty() && dq.front() <= y - th)
                dq.erase(dq.begin());
            if (hh <= y && bufA[size_t(y - hh) * size_t(W) + size_t(x)] > 0) {
                const qint64 bv = bufB[size_t(dq.front()) * size_t(W) + size_t(x)];
            if (bv > 0)
                acc += 1.0 / double(bv);
            }
        }
    }
    return qint64(roundHalfUp(acc * double(tw) * double(th)));
}

// FUN_0046bf60：返回照片基准尺寸的放大系数 s
// ⚠️⚠️ `C` **不是常量 0.4，而是 photo_spacing/100**（活体 hook 结案）：spacing=83 需要
double shapeScale(const MaskImg &m, double W, double H, double A, double B, double n, double C)
{
    if (!m.valid() || n < 1.0 || A <= 0.0 || B <= 0.0 || !(C > 0.0))
        return 1.0;
    if (n <= 1.0)
        return qMin(W / A, H / B);
    const double S = double(m.ink);
    double l6 = qMin(W / double(m.w), H / double(m.h));
    const double l4 = std::sqrt((((l6 * S * l6) / n) / C) / C / A / B);
    l6 = qMin((H - l4 * B) / double(m.h), (W - l4 * A) / double(m.w));
    const int tw = roundHalfUp(l4 * A / l6);
    const int th = roundHalfUp(l4 * B / l6);
    if (tw < 1 || th < 1)
        return qMin(W / A, H / B) * 0.5;
    const qint64 iv = abfc(m, tw, th);
    return std::sqrt((((l6 * double(iv) * l6) / n) / C) / C / A / B);
}

// FUN_00469cdc（setCanvas） + FUN_0046a05c 的缩放分支
void shapePlace(const MaskImg &m, double W, double H, double A, double B,
                double &scale, double &ox, double &oy, int &mw, int &mh, double &mapScale)
{
    scale = 1.0;
    ox = 0.0;
    oy = 0.0;
    mw = m.w;
    mh = m.h;
    mapScale = 1.0;
    if (!m.valid())
        return;
    double mx = double(roundHalfUp(0.5 * A));
    double my = double(roundHalfUp(0.5 * B));
    if (mx < 0.0)
        mx = 0.0;
    if (my < 0.0)
        my = 0.0;
    const double kk = -2.0 * my;
    double s = qMin((H + kk) / double(m.h), (W - 2.0 * mx) / double(m.w));
    if (s <= 0.0)
        s = qMin(H / double(m.h), W / double(m.w));
    ox = double(roundHalfUp(0.5 * (W - double(m.w) * s)));
    oy = double(roundHalfUp(0.5 * (H - double(m.h) * s)));
    scale = s;
    if (s > 1.0) {
        double rs = s;
        if (4000000.0 < rs * rs * double(m.w) * double(m.h))
            rs = std::sqrt(4000000.0 / (double(m.w) * double(m.h)));
        const int tw = roundHalfUp(rs * double(m.w));
        const int th = roundHalfUp(rs * double(m.h));
        const int rw = int(qint64(th) * qint64(m.w) / qint64(m.h));
        if (rw <= tw) {
            mw = rw;
            mh = th;
        } else {
            mw = tw;
            mh = int(qint64(tw) * qint64(m.h) / qint64(m.w));
        }
        mapScale = s / rs;
    } else {
        mw = m.w;
        mh = m.h;
        mapScale = s;
    }
    if (mw < 1)
        mw = 1;
    if (mh < 1)
        mh = 1;
}

// 把缩好、摆好的掩膜摊到画布尺寸上（渲染裁剪用）；原版口径 = 画上去再重新二值化 ⇒ 硬边无反锯齿。
QImage maskToCanvas(const MaskImg &m, const QSize &canvas)
{
    QImage img(canvas, QImage::Format_Grayscale8);
    if (img.isNull())
        return img;
    img.fill(0);
    if (!m.valid())
        return img;
    const double sc = qMax(1e-9, m.scale);
    for (int y = 0; y < canvas.height(); ++y) {
        uchar *d = img.scanLine(y);
        const int ly = int(std::floor((double(y) - m.oy) / sc));
        if (ly < 0 || ly >= m.h)
            continue;
        for (int x = 0; x < canvas.width(); ++x) {
            const int lx = int(std::floor((double(x) - m.ox) / sc));
            if (lx < 0 || lx >= m.w)
                continue;
            d[x] = m.bits[size_t(ly) * size_t(m.w) + size_t(lx)] ? 255 : 0;
        }
    }
    return img;
}

// **恒返回 0**，所以引擎「ret>=1 就重置画布中心」的分支从不触发。
void shapeGate(double &px, double &py, double hx, double hy, double A, double B,
               double bx0, double by0, double bx1, double by1, double C, double D,
               double W, double H, double ox, double oy, double scale, const MaskImg &m)
{
    if (!m.valid())
        return;
    const int mw = m.w;
    const int mh = m.h;
    if (W - ox <= A + 2.0 * C)
        return;
    if (H - oy <= B + 2.0 * D)
        return;

    const double xMin = qMin(W, double(roundHalfUp(std::ceil(hx + bx0 + C))));
    const double yMin = qMin(H, double(roundHalfUp(std::ceil(hy + by0 + D))));
    const double xMax = qMax(0.0, double(roundHalfUp(std::floor(bx1 - hx - C))));
    const double yMax = qMax(0.0, double(roundHalfUp(std::floor(by1 - hy - D))));

    px = clampd(px, xMin, xMax);
    py = clampd(py, yMin, yMax);

    double d = (xMin - ox) / scale;
    int ec = d >= 0.0 ? roundHalfUp(d) : 0;
    d = (yMin - oy) / scale;
    int fc = d >= 0.0 ? roundHalfUp(d) : 0;
    d = double(mw) - 1.0;
    const double tx = (xMax - ox) / scale;
    if (tx <= d)
        d = tx;
    int f0 = roundHalfUp(d);
    d = double(mh) - 1.0;
    const double ty = (yMax - oy) / scale;
    if (ty <= d)
        d = ty;
    int g0 = roundHalfUp(d);
    ec = clampi(ec, 0, mw - 1);
    f0 = clampi(f0, 0, mw - 1);
    fc = clampi(fc, 0, mh - 1);
    g0 = clampi(g0, 0, mh - 1);

    // ⚠️ 这里**不能**预夹取：lx/ly 的越界信息是下面 need 判据的唯一来源（与活体 24/24 对表一致）。
    //    一旦预夹取，lx<ec / f0<lx 两条分支即成死代码 ⇒ 圆心留在掩膜矩形外不写回。
    int lx = roundHalfUp(roundHalfUp((px - ox) / scale));
    int ly = roundHalfUp(roundHalfUp((py - oy) / scale));

    bool need = false;
    if (lx < ec) {
        lx = qMin(f0, ec);
        need = true;
    } else if (f0 < lx) {
        lx = f0;
        need = true;
    } else {
        need = !(ly >= fc && ly <= g0);
    }
    if (need) {
        ly = clampi(ly, fc, g0);
        px = clampd(scale * double(lx) + ox, xMin, xMax);
        py = clampd(scale * double(ly) + oy, yMin, yMax);
    }

    if (!m.bits[size_t(ly) * size_t(mw) + size_t(lx)]) {
        const int maxR = qMax(mw, mh);
        int bestX = lx;
        int bestY = ly;
        qint64 bestd2 = std::numeric_limits<qint64>::max();
        int dc = ly - 1;
        int e4 = ly + 1;
        int cc = 1;
        while (cc < maxR) {
            const int d0 = lx - cc;
            const int e0 = lx + cc;
            const int xa = qMax(ec, d0);
            const int xb = qMin(f0, e0);
            if (dc >= fc && dc <= g0) {
                for (int x = xa; x <= xb; ++x) {
                    if (!m.bits[size_t(dc) * size_t(mw) + size_t(x)])
                        continue;
                    const qint64 d2 = qint64(lx - x) * qint64(lx - x) + qint64(cc) * qint64(cc);
                    if (d2 < bestd2) {
                        bestd2 = d2;
                        bestX = x;
                        bestY = dc;
                    }
                }
            }
            if (e4 >= fc && e4 <= g0) {
                for (int x = xa; x <= xb; ++x) {
                    if (!m.bits[size_t(e4) * size_t(mw) + size_t(x)])
                        continue;
                    const qint64 d2 = qint64(lx - x) * qint64(lx - x) + qint64(cc) * qint64(cc);
                    if (d2 < bestd2) {
                        bestd2 = d2;
                        bestX = x;
                        bestY = e4;
                    }
                }
            }
            const int ya = qMax(fc, dc);
            const int yb = qMin(g0, e4);
            if (d0 >= ec && d0 <= f0) {
                for (int y = ya; y <= yb; ++y) {
                    if (!m.bits[size_t(y) * size_t(mw) + size_t(d0)])
                        continue;
                    const qint64 d2 = qint64(ly - y) * qint64(ly - y) + qint64(cc) * qint64(cc);
                    if (d2 < bestd2) {
                        bestd2 = d2;
                        bestX = d0;
                        bestY = y;
                    }
                }
            }
            if (e0 >= ec && e0 <= f0) {
                for (int y = ya; y <= yb; ++y) {
                    if (!m.bits[size_t(y) * size_t(mw) + size_t(e0)])
                        continue;
                    const qint64 d2 = qint64(ly - y) * qint64(ly - y) + qint64(cc) * qint64(cc);
                    if (d2 < bestd2) {
                        bestd2 = d2;
                        bestX = e0;
                        bestY = y;
                    }
                }
            }
            if (bestd2 <= qint64(cc) * qint64(cc))
                break;
            ++cc;
            --dc;
            ++e4;
        }
        lx = bestX;
        ly = bestY;
        px = clampd(scale * double(lx) + ox, xMin, xMax);
        py = clampd(scale * double(ly) + oy, yMin, yMax);
    }

    const int u = (roundHalfUp(std::ceil((A + 2.0 * C) / scale)) - 1) / 2;
    const int v = (roundHalfUp(std::ceil((B + 2.0 * D) / scale)) - 1) / 2;
    if (u > f0 || v > g0)
        return;
    const int i12 = lx - u;
    const int i13 = qMax(0, i12 - 1);
    const int i18 = ly - v;
    const int i17 = qMax(0, i18 - 1);
    const int f0b = qMin(f0, lx + u);
    const int g0b = qMin(g0, ly + v);
    qint64 cur = m.win(g0b, f0b, i17, i13);
    const qint64 full = qint64(2 * v + 1) * qint64(2 * u + 1);
    if (full - cur == 0)
        return;
    const qint64 sB = roundHalfUp(std::ceil(2.0 / 3.0 * B));
    const qint64 sA = roundHalfUp(std::ceil(2.0 / 3.0 * A));
    const qint64 sM = qMax(sA, sB);
    const qint64 steps[8] = {sB, sA, sM, sM, sB, sA, sM, sM};
    static const int kDirs[8][2] = {{1, 0},  {0, 1},  {1, 1},  {1, -1},
                                    {-1, 0}, {0, -1}, {-1, -1}, {-1, 1}};
    const int i16 = qMax(ec, i12);
    const int fc2 = qMax(fc, i18);
    int rx = lx;
    int ry = ly;
    while (true) {
        qint64 best = cur;
        int bx = rx;
        int by = ry;
        for (int k = 0; k < 8; ++k) {
            const int nx = rx + kDirs[k][0];
            const int ny = ry + kDirs[k][1];
            if (nx < i16 || nx > f0b || ny < fc2 || ny > g0b)
                continue;
            const int x0m1 = qMax(0, nx - u - 1);
            const int x1 = qMin(mw - 1, nx + u);
            const int y0m1 = qMax(0, ny - v - 1);
            const int y1 = qMin(mh - 1, ny + v);
            const qint64 s = m.win(y1, x1, y0m1, x0m1);
            if (best <= s && cur + steps[k] <= s) {
                // 平局：原版调 FUN_004684d8() 随机挑，这里取最后一个（与 24/24 一致）
                bx = nx;
                by = ny;
                best = s;
            }
        }
        if (best <= cur)
            break;
        rx = bx;
        ry = by;
        cur = best;
    }
    if (rx != lx || ry != ly) {
        px = clampd(scale * double(rx) + ox, xMin, xMax);
        py = clampd(scale * double(ry) + oy, yMin, yMax);
    }
}

} // namespace shapecollage
