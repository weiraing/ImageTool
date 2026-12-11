// 抹除算法之二：纹理修补（AntiWatermark rdFix / mode 2）。
// 种子默认 time(NULL)，IMTOOL_TEXTURE_SEED 可钉死（离线回归用）。

#include "features/edit/InpaintInternal.h"

#include <QImage>
#include <QString>
#include <QtGlobal>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <ctime>
#include <vector>

namespace algo {
namespace detail {

// 算法级复刻 rdFix：A1 掩码→state，A2 边界检测（bit3..7 = blendk），A4 镜像 BFS
// ⚠️ 别按效果自己改算法 —— 一切以原版行为为准（验收：与原版 DLL 逐字节相同）。


constexpr int kM2Inf = 0x7fffffff;

// 8 邻域（下 → 逆时针一圈）—— 对应 FUN_1000e6d0 的表
const int kM2Dir8[8][2] = {
    {0, 1}, {-1, 1}, {-1, 0}, {-1, -1}, {0, -1}, {1, -1}, {1, 0}, {1, 1}};
const int kM2Dir4[4][2] = {{0, 1}, {0, -1}, {-1, 0}, {1, 0}};

// FUN_1000f7d0 造的尺度对象；vec1 = 边界种子，vec2 = 洞（Round C 要原地过滤）。
struct M2Level {
    int L = 1;
    int lw = 0, lh = 0, stride = 0;
    std::vector<quint8> img;
    std::vector<int> v1x, v1y;  // 边界种子 → [7]
    std::vector<int> v2x, v2y;
};

// 对应 FUN_1000e740 造的 0x41c 字节引擎对象（sub = *(int*)(ctx + 4)）
struct M2Eng {
    int w = 0, h = 0;
    int imgstride = 0;
    std::vector<quint8> img;
    int sstride = 0;
    std::vector<quint8> state;
    std::vector<int> mkx, mky;
    std::vector<int> bdx, bdy;  // 边界像素表（+0x36c）
    // a = 新版（MarkEase 10.4.0）才混的第 4 通道（洞内 alpha 会 255→254）；本项目用新版口径。
    struct Rec { int x, y, idx, level, r, g, b, a; };
    std::vector<Rec> recs;
    int lvlFine = 1, lvlCoarse = 1, blendk = 0;

    quint8 *px(int x, int y)
    {
        return img.data() + size_t(y) * imgstride + size_t(x) * 4;
    }
};

// FUN_1000ec90 行 117-150：从图像尺寸推两个尺度的级数
void m2Levels(int w, int h, int &l1, int &l2)
{
    const int a = (h + 0x200) >> 10;
    const int b = (w + 0x200) >> 10;
    l1 = std::max(a, b);
    if (l1 < 2)
        l1 = 1;
    else if (l1 > 7)
        l1 = 8;

    int c = 0, d = 0;
    if (w < 0x400 && h < 0x400) {
        c = (w + 0x40) >> 7;
        d = (h + 0x40) >> 7;
    } else {
        c = (w + 0x80) >> 8;
        d = (h + 0x80) >> 8;
    }
    l2 = std::max(c, d);
    if (l2 < 2)
        l2 = 1;
    else if (l2 > 0xf)
        l2 = 0x10;
}

void m2StageMask(M2Eng &e, const std::vector<quint8> &bits)
{
    // 洞像素表可达数十万条，先数一遍精确 reserve —— 免掉倍增搬移和重分配期间的瞬时双倍驻留
    size_t holeCount = 0;
    for (const quint8 b : bits)
        holeCount += b != 0;
    e.mkx.reserve(holeCount);
    e.mky.reserve(holeCount);
    for (int y = 0; y < e.h; ++y) {
        const quint8 *b = bits.data() + size_t(y) * e.w;
        for (int x = 0; x < e.w; ++x) {
            if (!b[x])
                continue;
            e.state[size_t(y) * e.sstride + x] |= 2;
            e.mkx.push_back(x);
            e.mky.push_back(y);
        }
    }
}

void m2StageBoundary(M2Eng &e)
{
    const int W = e.w, H = e.h;
    const quint8 hi = quint8((e.blendk & 0x1f) << 3);
    for (size_t i = 0; i < e.mkx.size(); ++i) {
        const int mx = e.mkx[i], my = e.mky[i];
        for (int k = 0; k < 8; ++k) {
            const int nx = mx + kM2Dir8[k][0], ny = my + kM2Dir8[k][1];
            if (nx < 0 || ny < 0 || nx >= W || ny >= H)
                continue;
            const size_t o = size_t(ny) * e.sstride + nx;
            const quint8 s = e.state[o];
            if ((s & 6) != 0)
                continue;
            e.state[o] = quint8((s & 3) | hi | 4);
            e.bdx.push_back(nx);
            e.bdy.push_back(ny);
        }
    }
}

void m2StageMirrorFill(M2Eng &e)
{
    const int W = e.w, H = e.h;
    e.recs.clear();
    e.recs.reserve(e.bdx.size() * 4 + 64);
    for (size_t i = 0; i < e.bdx.size(); ++i)
        e.recs.push_back(M2Eng::Rec{e.bdx[i], e.bdy[i], int(i), 0, 0, 0, 0, 0});

    size_t i = 0;
    while (i < e.recs.size()) {
        // ⚠️ 取副本：下面 push_back 可能让 recs 重新分配
        const M2Eng::Rec rec = e.recs[i];
        const int x = rec.x, y = rec.y;
        const quint8 sSelf = e.state[size_t(y) * e.sstride + x];
        if ((sSelf & 0xf8) != 8) {
            const int bx = e.bdx[size_t(rec.idx)], by = e.bdy[size_t(rec.idx)];
            for (int k = 0; k < 4; ++k) {
                const int nx = x + kM2Dir4[k][0], ny = y + kM2Dir4[k][1];
                if (nx < 0 || ny < 0 || nx >= W || ny >= H)
                    continue;
                const size_t o = size_t(ny) * e.sstride + nx;
                const quint8 ns = e.state[o];
                if ((ns & 2) == 0 || (ns & 1) != 0)
                    continue;
                int mx = 2 * bx - nx, my = 2 * by - ny;
                if (mx < 0 || my < 0 || mx >= W || my >= H
                    || (e.state[size_t(my) * e.sstride + mx] & 2) != 0) {
                    mx = x;
                    my = y;
                }
                const quint8 *sp = e.px(mx, my);
                quint8 *dp = e.px(nx, ny);
                dp[0] = sp[0];
                dp[1] = sp[1];
                dp[2] = sp[2];
                const int bv = (sSelf >> 3) - 1;
                e.recs.push_back(M2Eng::Rec{nx, ny, rec.idx, bv & 0x1f, 0, 0, 0, 0});
                e.state[o] = quint8(((bv * 8) & 0xff) | (ns & 5) | 1);
            }
        }
        ++i;
    }
}

void m2StageSmooth(M2Eng &e)
{
    const int W = e.w, H = e.h;
    for (M2Eng::Rec &rec : e.recs) {
        const int x = rec.x, y = rec.y;
        if (x < 1 || y < 1 || x >= W - 2 || y >= H - 2) {
            const quint8 *p = e.px(x, y);
            rec.r = p[0];
            rec.g = p[1];
            rec.b = p[2];
            rec.a = p[3];
            continue;
        }
        const quint8 *rN = e.px(x - 1, y - 1);
        const quint8 *rM = e.px(x - 1, y);
        const quint8 *rS = e.px(x - 1, y + 1);
        int v[4];
        for (int ch = 0; ch < 4; ++ch) {
            const int s8 = rS[8 + ch] + rM[8 + ch] + rN[8 + ch]
                         + rS[4 + ch] + rN[4 + ch]
                         + rS[ch] + rM[ch] + rN[ch];
            v[ch] = ((s8 >> 4) + (rM[4 + ch] >> 1)) & 0xff;
        }
        rec.r = v[0];
        rec.g = v[1];
        rec.b = v[2];
        rec.a = v[3];
    }
}

void m2F7d0(M2Eng &e, M2Level &lv)
{
    const int L = lv.L;
    const int W = e.w, H = e.h;
    const int lw = (W + L - 1) / L;
    const int lh = (H + L - 1) / L;
    lv.lw = lw;
    lv.lh = lh;
    lv.stride = (lw + 1) * 4;
    lv.img.assign(size_t(lv.stride) * size_t(lh + 1), 0);
    lv.v1x.clear();
    lv.v1y.clear();
    lv.v2x.clear();
    lv.v2y.clear();

    // 除数：默认 L*L；最后一行块在 H % L != 0 时换成 (H % L)*L（列方向原版没修正，照抄）。
    const int divFull = L * L;
    const int divLast = (H % L) ? (H % L) * L : divFull;

    // 块求和：3 个颜色通道 + 洞计数（原版把第 4 个累加器当洞计数用）
    std::vector<qint64> sums(size_t(lh) * size_t(lw) * 4, 0);
    for (int y = 0; y < lh * L; ++y) {
        const int yy = std::min(y, H - 1);
        const quint8 *irow = e.img.data() + size_t(yy) * e.imgstride;
        const quint8 *srow = e.state.data() + size_t(yy) * e.sstride;
        qint64 *srowAcc = sums.data() + size_t(y / L) * size_t(lw) * 4;
        for (int x = 0; x < lw * L; ++x) {
            const int xx = std::min(x, W - 1);
            const quint8 *p = irow + size_t(xx) * 4;
            qint64 *acc = srowAcc + size_t(x / L) * 4;
            acc[0] += p[0];
            acc[1] += p[1];
            acc[2] += p[2];
            // 补出来的列**不计**洞（原版那段循环不碰第 4 个累加器）
            if (x < W)
                acc[3] += (srow[x] >> 1) & 1;
        }
    }

    for (int by = 0; by < lh; ++by) {
        const int div = (by == lh - 1) ? divLast : divFull;
        const qint64 *srowAcc = sums.data() + size_t(by) * size_t(lw) * 4;
        for (int bx = 0; bx < lw; ++bx) {
            const qint64 *acc = srowAcc + size_t(bx) * 4;
            quint8 *dst = lv.img.data() + size_t(by) * lv.stride + size_t(bx) * 4;
            dst[0] = quint8((acc[0] / div) & 0xff);
            dst[1] = quint8((acc[1] / div) & 0xff);
            dst[2] = quint8((acc[2] / div) & 0xff);
            if (acc[3] != 0) {
                dst[3] = quint8((dst[3] & 5) | 2);
                lv.v2x.push_back(bx);
                lv.v2y.push_back(by);
            }
        }
    }

    const size_t n2 = lv.v2x.size();
    for (size_t i = 0; i < n2; ++i) {
        const int x = lv.v2x[i], y = lv.v2y[i];
        if (!(x > 0 && x <= lw - 2 && y > 0 && y <= lh - 2))
            continue;
        for (int k = 0; k < 8; ++k) {
            const int nx = x + kM2Dir8[k][0], ny = y + kM2Dir8[k][1];
            quint8 *p = lv.img.data() + size_t(ny) * lv.stride + size_t(nx) * 4 + 3;
            const quint8 s = *p;
            if ((s & 6) != 0)
                continue;
            *p = quint8((L << 3) | (s & 3) | 4);
            lv.v1x.push_back(nx);
            lv.v1y.push_back(ny);
        }
    }
}

void m2Ffb0(M2Eng &e, M2Level &lv, M2Rand &rng)
{
    Q_UNUSED(e);
    const int L = lv.L;
    const int lw = lv.lw, lh = lv.lh, stride = lv.stride;
    std::vector<quint8> &img = lv.img;
    const int n1 = int(lv.v1x.size());
    const int n2 = int(lv.v2x.size());
    // ⚠️ 尺度图上一个边界种子都没有（洞把所有块都盖住了）→ 原版会越界读 vec1[0]。
    if (n1 <= 0)
        return;
    const int cnt = n2 / (L * L * 12);

    std::vector<int> tx, ty;
    tx.reserve(size_t(n1) + size_t(cnt) + 64);
    ty.reserve(size_t(n1) + size_t(cnt) + 64);

    for (int i = 0; i < n1;) {
        tx.push_back(lv.v1x[size_t(i)]);
        ty.push_back(lv.v1y[size_t(i)]);
        // ⚠️ 64 位：`L` 是金字塔尺度，正常情况下很小（1~8），但乘积一旦超过 2^31
        //    就会把 `i` 推成负数 → 下面的 v1x[i] 越界。与 m2Ffb0 同一类坑。
        i += int((qint64(rng.next()) * L * 2) / 0x7fff) + 1;
    }

    for (int k = 0; k < cnt; ++k) {
        // ⚠️ 乘法必须 64 位：0x7fff*(n2-1) 在洞 > 65539 像素时溢出 int32 → 越界崩。
        const int idx2 = (n2 > 1) ? int((qint64(n2 - 1) * rng.next()) / 0x7fff) : 0;
        const int px = lv.v2x[size_t(idx2)], py = lv.v2y[size_t(idx2)];
        int idx1 = (n1 > 1) ? int((qint64(n1 - 1) * rng.next()) / 0x7fff) : 0;
        int qx = lv.v1x[size_t(idx1)], qy = lv.v1y[size_t(idx1)];
        double best = std::sqrt(double((px - qx) * (px - qx) + (py - qy) * (py - qy)));
        for (int j = 0; j < n1; ++j) {
            const int vx = lv.v1x[size_t(j)], vy = lv.v1y[size_t(j)];
            const double d =
                std::sqrt(double((px - vx) * (px - vx) + (py - vy) * (py - vy)));
            if (d < best) {
                best = d;
                idx1 = j;
            }
        }
        int jx = 0, jy = 0;
        for (;;) {
            qx = lv.v1x[size_t(idx1)];
            qy = lv.v1y[size_t(idx1)];
            const int rx = rng.next();
            const int ry = rng.next();
            jx = int(double(qx) + best - (double(rx) * best + double(rx) * best) / 32767.0);
            jy = int(double(qy) + best - (double(ry) * best + double(ry) * best) / 32767.0);
            if (jx < 0)
                continue;
            if (jy < 0 || jx >= lw || jy >= lh)
                continue;
            if (img[size_t(jy) * stride + size_t(jx) * 4 + 3] & 2)
                continue;
            break;
        }
        const quint8 *sp = img.data() + size_t(jy) * stride + size_t(jx) * 4;
        quint8 *dp = img.data() + size_t(py) * stride + size_t(px) * 4;
        dp[0] = sp[0];
        dp[1] = sp[1];
        dp[2] = sp[2];
        dp[3] |= 1;
        tx.push_back(px);
        ty.push_back(py);
    }

    size_t i = 0;
    while (i < tx.size()) {
        const int x = tx[i], y = ty[i];
        ++i;
        const quint8 *sp = img.data() + size_t(y) * stride + size_t(x) * 4;
        for (int k = 0; k < 8; ++k) {
            const int nx = x + kM2Dir8[k][0], ny = y + kM2Dir8[k][1];
            if (nx < 0 || ny < 0 || nx >= lw || ny >= lh)
                continue;
            quint8 *dp = img.data() + size_t(ny) * stride + size_t(nx) * 4;
            const quint8 s = dp[3];
            if (!(s & 2) || (s & 1))
                continue;
            dp[3] = quint8(s | 1);
            dp[0] = sp[0];
            dp[1] = sp[1];
            dp[2] = sp[2];
            const size_t n = tx.size();
            if (n == i) {
                tx.push_back(nx);
                ty.push_back(ny);
            } else {
                // ⚠️ 同 m2Ffb0 的取块：`n`（= tx.size()，会随传播增长到洞的规模）
                const size_t j = i + size_t((qint64(int(n) - int(i)) * rng.next()) / 0x8000);
                tx.push_back(tx[j]);
                ty.push_back(ty[j]);
                tx[j] = nx;
                ty[j] = ny;
            }
        }
    }

    for (size_t k = 0; k < lv.v1x.size(); ++k)
        img[size_t(lv.v1y[k]) * stride + size_t(lv.v1x[k]) * 4 + 3] &= 0xfe;
    for (size_t k = 0; k < lv.v2x.size(); ++k)
        img[size_t(lv.v2y[k]) * stride + size_t(lv.v2x[k]) * 4 + 3] &= 0xfe;
}

void m2Fc30(M2Eng &e, M2Level &lv)
{
    const int L = lv.L;
    const int W = e.w, H = e.h;
    const int stride = lv.stride;
    std::vector<quint8> &limg = lv.img;

    auto buildLut = [L](int n, std::vector<int> &i0, std::vector<int> &wt) {
        const float Lf = float(L);
        i0.resize(size_t(n));
        wt.resize(size_t(n));
        for (int i = 0; i < n; ++i) {
            const float f = (float(i) + 0.5f) / Lf - 0.5f;
            i0[size_t(i)] = int(f);
            if (i == 0 || i == n - 1) {
                wt[size_t(i)] = 0x100;
            } else {
                const float fl = float(std::floor(double(f + 1.0f)));
                wt[size_t(i)] = int((fl - f) * 256.0f);
            }
        }
    };
    std::vector<int> fx, wx, fy, wy;
    buildLut(W, fx, wx);
    buildLut(H, fy, wy);

    for (size_t k = 0; k < e.mkx.size(); ++k) {
        const int x = e.mkx[k], y = e.mky[k];
        if (!(e.state[size_t(y) * e.sstride + x] & 2))
            continue;
        const int x0 = fx[size_t(x)], y0 = fy[size_t(y)];
        const int a = wx[size_t(x)], b = wy[size_t(y)];
        const quint8 *p9 = limg.data() + size_t(y0) * stride + size_t(x0) * 4;
        const quint8 *p8 = limg.data() + size_t(y0 + 1) * stride + size_t(x0) * 4;
        const int w00 = a * b, w01 = (0x100 - a) * b;
        const int w10 = (0x100 - b) * a, w11 = (0x100 - a) * (0x100 - b);
        quint8 *dp = e.px(x, y);
        for (int ch = 0; ch < 3; ++ch)
            dp[ch] = quint8(((p9[ch] * w00 + p9[4 + ch] * w01
                              + p8[ch] * w10 + p8[4 + ch] * w11) >> 16) & 0xff);
    }
}

// ⚠️ 搜索范围 nrow = lh - hh（不是 +1）：尺度图最后一行/列永不当候选 —— 原版行为，别"修正"。
int m2F10740(M2Eng &e, M2Level &lv, int x, int y, int radius)
{
    const int L = lv.L;
    const int lw = lv.lw, lh = lv.lh, stride = lv.stride;
    std::vector<quint8> &img = lv.img;

    const int xs = std::max(x - radius, 0);
    const int ys = std::max(y - radius, 0);
    const int xe = std::min(x + radius, lw - 1);
    const int ye = std::min(y + radius, lh - 1);
    const int ww = xe - xs + 1;
    const int hh = ye - ys + 1;
    const int nrow = lh - hh;
    const int ncol = lw - ww;
    if (nrow <= 0 || ncol <= 0)
        return 0;

    // 用含端前缀和直接四角相减会整体错位一格，代价会算出负数、argmin 退化到同一个错块。
    const int pw = lw + 2;
    std::vector<qint64> c1(size_t(pw) * size_t(lh + 2), 0);
    std::vector<qint64> c2(size_t(pw) * size_t(lh + 2), 0);
    for (int r = 0; r <= lh; ++r) {
        const quint8 *row = img.data() + size_t(r) * stride;
        for (int c = 0; c <= lw; ++c) {
            const quint8 *p = row + size_t(c) * 4;
            const qint64 v =
                qint64(p[0]) * p[0] + qint64(p[1]) * p[1] + qint64(p[2]) * p[2];
            const qint64 hv = (p[3] & 2) ? 1 : 0;
            c1[size_t(r + 1) * pw + size_t(c + 1)] =
                c1[size_t(r) * pw + size_t(c + 1)]
                + c1[size_t(r + 1) * pw + size_t(c)] - c1[size_t(r) * pw + size_t(c)] + v;
            c2[size_t(r + 1) * pw + size_t(c + 1)] =
                c2[size_t(r) * pw + size_t(c + 1)]
                + c2[size_t(r + 1) * pw + size_t(c)] - c2[size_t(r) * pw + size_t(c)] + hv;
        }
    }
    auto boxOf = [&](const std::vector<qint64> &c, int r, int cc) {
        return c[size_t(r + hh) * pw + size_t(cc + ww)]
             - c[size_t(r) * pw + size_t(cc + ww)]
             - c[size_t(r + hh) * pw + size_t(cc)] + c[size_t(r) * pw + size_t(cc)];
    };

    std::vector<qint64> corr(size_t(nrow) * size_t(ncol), 0);
    for (int i = 0; i < hh; ++i) {
        for (int j = 0; j < ww; ++j) {
            const quint8 *q = img.data() + size_t(ys + i) * stride + size_t(xs + j) * 4;
            const int q0 = q[0], q1 = q[1], q2 = q[2];
            for (int r = 0; r < nrow; ++r) {
                const quint8 *p = img.data() + size_t(r + i) * stride + size_t(j) * 4;
                qint64 *cr = corr.data() + size_t(r) * size_t(ncol);
                for (int c = 0; c < ncol; ++c) {
                    cr[c] += qint64(p[size_t(c) * 4]) * q0
                           + qint64(p[size_t(c) * 4 + 1]) * q1
                           + qint64(p[size_t(c) * 4 + 2]) * q2;
                }
            }
        }
    }
    qint64 q2 = 0;
    for (int i = 0; i < hh; ++i) {
        for (int j = 0; j < ww; ++j) {
            const quint8 *p = img.data() + size_t(ys + i) * stride + size_t(xs + j) * 4;
            q2 += qint64(p[0]) * p[0] + qint64(p[1]) * p[1] + qint64(p[2]) * p[2];
        }
    }

    const qint64 area = qint64(ww) * hh;
    qint64 best = kM2Inf;
    int brow = 0, bcol = 0;
    for (int r = 0; r < nrow; ++r) {
        for (int c = 0; c < ncol; ++c) {
            if (boxOf(c2, r, c) != 0)
                continue;
            const qint64 cost =
                (boxOf(c1, r, c) - 2 * corr[size_t(r) * size_t(ncol) + size_t(c)] + q2)
                / area;
            if (cost < best) {   // 严格小于 → 取第一个最小值（行主序）
                best = cost;
                brow = r;
                bcol = c;
            }
        }
    }
    if (best >= kM2Inf)
        return 0;

    //   w = min(row, hh+1-row, col, ww+1-col)；⚠️ 已填像素只有 byte0 走加权混合。
    int filled = 0;
    const size_t sbase = size_t(brow) * stride + size_t(bcol) * 4;
    const size_t dbase = size_t(ys) * stride + size_t(xs) * 4;
    for (int r = 0; r < hh; ++r) {
        const int row1 = r + 1;
        const int wrow = std::min(row1, hh + 1 - row1);
        for (int c = 0; c < ww; ++c) {
            const int w = std::min(std::min(c + 1, wrow), ww - c);
            quint8 *dp = img.data() + dbase + size_t(r) * stride + size_t(c) * 4;
            const quint8 *sp = img.data() + sbase + size_t(r) * stride + size_t(c) * 4;
            const quint8 s = dp[3];
            if ((s & 2) == 0)
                continue;
            if ((s & 1) == 0) {
                dp[0] = sp[0];
                dp[1] = sp[1];
                dp[2] = sp[2];
                dp[3] = quint8(s | 1);
                ++filled;
            } else {
                const int sw = s >> 3;
                dp[0] = quint8(((sp[0] * w + dp[0] * sw) / (w + sw)) & 0xff);
                dp[1] = sp[1];
                dp[2] = sp[2];
            }
            const int sw2 = dp[3] >> 3;
            dp[3] = quint8(((std::max(sw2, w) << 3) | (dp[3] & 7)) & 0xff);
        }
    }

    const int W = e.w, H = e.h;
    const int fw = ww * L, fh = hh * L;
    const int ybase = ys * L;
    for (int r = 0; r < fh; ++r) {
        const int yy = ybase + r;
        if (yy >= H)
            break;
        const int w = std::min(r + 1, fh - r);
        const size_t rowDp = size_t(yy) * e.imgstride;
        const size_t rowSp = size_t(brow * L + r) * e.imgstride;
        const size_t rowOp = size_t(yy) * e.sstride;
        for (int c = 0; c < fw; ++c) {
            int w2 = std::min(std::min(w, c + 1), fw - c);
            if (w2 > 0x1f)
                w2 = 0x1f;
            const int xx = xs * L + c;
            if (xx >= W)   // 原版不检查列边界（会写到下一行开头）；实测不可达，挡住兜底
                continue;
            quint8 *dp = e.img.data() + rowDp + size_t(xx) * 4;
            const quint8 *sp = e.img.data() + rowSp + size_t(bcol * L + c) * 4;
            quint8 *op = e.state.data() + rowOp + size_t(xx);
            const quint8 s = *op;
            if ((s & 2) == 0) {
                const int w3 = w2 / L;
                const int den = w3 + 0x20;
                for (int ch = 0; ch < 4; ++ch)
                    dp[ch] = quint8(((sp[ch] * w3 + dp[ch] * 0x20) / den) & 0xff);
            } else {
                const int sw = s >> 3;
                const int den = w2 + sw;
                for (int ch = 0; ch < 4; ++ch)
                    dp[ch] = quint8(((sp[ch] * w2 + dp[ch] * sw) / den) & 0xff);
                *op = quint8(((std::max(w2, sw) << 3) | (s & 7)) & 0xff);
            }
        }
    }
    return filled;
}

void m2F104a0(M2Eng &e, M2Level &lv, M2Rand &rng)
{
    const int stride = lv.stride;
    auto lstate = [&](int x, int y) {
        return lv.img[size_t(y) * stride + size_t(x) * 4 + 3];
    };

    qint64 total = 0;
    const int n1 = int(lv.v1x.size());
    if ((n1 & ~3) != 0) {
        const int cnt = n1 / 4;
        for (int k = 0; k < cnt; ++k) {
            // ⚠️ 64 位乘法，理由见 m2Ffb0 里的长注释（n1 同样可以超过 65538）。
            const int idx = (n1 > 1) ? int((qint64(n1 - 1) * rng.next()) / 0x7fff) : 0;
            const int x = lv.v1x[size_t(idx)], y = lv.v1y[size_t(idx)];
            if ((lstate(x, y) & 1) == 0)
                total += m2F10740(e, lv, x, y, 2);
        }
    }
    if (total == 0)
        return;

    const int nb = int(lv.v1x.size());
    for (int k = 0; k < nb; ++k) {
        const int x = lv.v1x[size_t(k)], y = lv.v1y[size_t(k)];
        if ((lstate(x, y) & 1) == 0)
            total += m2F10740(e, lv, x, y, 2);
    }

    for (;;) {
        const int n2c = int(lv.v2x.size());
        if (n2c == 0)
            break;
        if (total * 2 < n2c) {
            for (;;) {
                const int idx =
                    (n2c > 1) ? int((qint64(n2c - 1) * rng.next()) / 0x7fff) : 0;
                const int x = lv.v2x[size_t(idx)], y = lv.v2y[size_t(idx)];
                if ((lstate(x, y) & 1) == 0)
                    total += m2F10740(e, lv, x, y, 2);
                if (!(total * 2 < n2c))
                    break;
            }
        }
        int w = 0;
        for (int k = 0; k < n2c; ++k) {
            if ((lstate(lv.v2x[size_t(k)], lv.v2y[size_t(k)]) & 1) == 0) {
                lv.v2x[size_t(w)] = lv.v2x[size_t(k)];
                lv.v2y[size_t(w)] = lv.v2y[size_t(k)];
                ++w;
            }
        }
        lv.v2x.resize(size_t(w));
        lv.v2y.resize(size_t(w));
        total = 0;
    }

    // 全分辨率兜底：state 里「层数 < 9」的掩码像素，按 L 折回尺度坐标再补一次
    for (size_t k = 0; k < e.mkx.size(); ++k) {
        const int x = e.mkx[k], y = e.mky[k];
        if ((e.state[size_t(y) * e.sstride + x] & 0xf8) < 9)
            m2F10740(e, lv, x / lv.L, y / lv.L, 2);
    }
}

void m2StageRehole(M2Eng &e)
{
    for (const M2Eng::Rec &rec : e.recs) {
        const size_t o = size_t(rec.y) * e.sstride + rec.x;
        const quint8 s = e.state[o];
        if ((s & 4) == 0)
            e.state[o] = quint8((s & 0xfe) | 2);
    }
}

// ⚠️ lvl 深层会 > blendk 使分子为负 —— 原版向下取整，不能用 C++ 截断除法。
void m2StageBlend(M2Eng &e)
{
    const int k = e.blendk;
    for (const M2Eng::Rec &rec : e.recs) {
        const int rgba[4] = {rec.r, rec.g, rec.b, rec.a};
        const int lvl = rec.level;
        quint8 *dp = e.px(rec.x, rec.y);
        for (int ch = 0; ch < 4; ++ch) {
            const int num = (k - lvl) * int(dp[ch]) + rgba[ch] * lvl;
            int q = num / k;
            if (num % k != 0 && num < 0)
                --q;   // 截断 → 向下取整
            dp[ch] = quint8(q & 0xff);
        }
    }
}

void fillTexture(QImage &img, const std::vector<quint8> &bits, int w, int h)
{
    // 拷进连续缓冲：保证 stride == w*4，且字节序就是 BGRA（= Format_ARGB32 的内存布局）
    M2Eng e;
    e.w = w;
    e.h = h;
    e.imgstride = w * 4;
    e.img.assign(size_t(e.imgstride) * size_t(h), 0);
    for (int y = 0; y < h; ++y)
        std::memcpy(e.img.data() + size_t(y) * e.imgstride, img.constScanLine(y),
                    size_t(w) * 4);

    e.sstride = w;
    e.state.assign(size_t(e.sstride) * size_t(h), 0);

    m2Levels(w, h, e.lvlFine, e.lvlCoarse);
    e.blendk = std::min(e.lvlCoarse * 2, 0x1f);

    // 种子：原版 srand(time(NULL))；IMTOOL_TEXTURE_SEED 供离线回归钉死
    quint32 seed = quint32(std::time(nullptr));
    {
        bool ok = false;
        const uint v = qEnvironmentVariable("IMTOOL_TEXTURE_SEED").toUInt(&ok);
        if (ok)
            seed = quint32(v);
    }
    M2Rand rng(seed);

    m2StageMask(e, bits);
    if (e.mkx.empty())
        return;
    m2StageBoundary(e);
    // 边界表为空 ⟺ 整幅图都是洞（原版此处越界崩）；无可参考像素，原样返回。
    if (e.bdx.empty())
        return;
    m2StageMirrorFill(e);
    m2StageSmooth(e);

    M2Level fine;
    fine.L = e.lvlFine;
    m2F7d0(e, fine);
    m2Ffb0(e, fine, rng);

    m2StageRehole(e);
    m2Fc30(e, fine);

    M2Level coarse;
    coarse.L = e.lvlCoarse;
    m2F7d0(e, coarse);
    m2F104a0(e, coarse, rng);

    m2StageBlend(e);

    for (int y = 0; y < h; ++y)
        std::memcpy(img.scanLine(y), e.img.data() + size_t(y) * e.imgstride,
                    size_t(w) * 4);
}

} // namespace detail

int textureOutsideBand(int w, int h)
{
    int l1 = 1, l2 = 1;
    detail::m2Levels(w, h, l1, l2);
    return 3 * l2;
}

} // namespace algo
