// 抹除算法之一：**平滑填充**（rdFog）与**边缘填充**（rdFix_Fast）。
// 共享同一个 MSVC 排序复刻（边缘填充按排序键降序遍历环种子）。

#include "features/edit/InpaintInternal.h"

#include <QImage>

#include <algorithm>
#include <vector>

namespace algo {
namespace detail {

// 4 向最近已知像素的逆距离加权（IDW p=1）+ 3×3 盒均值。⚠️ 不是调和解 —— 单点冲激
// 探针证实原版响应只在 ±1 行/列（IDW 的「射线」被盒均值抹成三线），别换成扩散解。
void fillSmooth(QImage &img, const std::vector<quint8> &bits, int w,
                const QRect &bounds)
{
    const int x0 = bounds.left(), y0 = bounds.top();
    const int bw = bounds.width(), bh = bounds.height();
    if (bw <= 0 || bh <= 0)
        return;

    const size_t n = size_t(bw) * bh;
    // 三通道各自求解（拉普拉斯是线性的，通道互不影响）
    std::vector<float> R(n), G(n), B(n), A(n);
    std::vector<quint8> isHole(n, 0);

    for (int y = 0; y < bh; ++y) {
        const QRgb *row = reinterpret_cast<const QRgb *>(img.constScanLine(y0 + y));
        for (int x = 0; x < bw; ++x) {
            const size_t i = size_t(y) * bw + x;
            const QRgb c = row[x0 + x];
            R[i] = qRed(c); G[i] = qGreen(c); B[i] = qBlue(c); A[i] = qAlpha(c);
            isHole[i] = bits[size_t(y0 + y) * w + (x0 + x)];
        }
    }

    std::vector<int> dU(n, 0), dD(n, 0), dL(n, 0), dR(n, 0);
    for (int x = 0; x < bw; ++x) {
        int last = -1;
        for (int y = 0; y < bh; ++y) {
            const size_t i = size_t(y) * bw + x;
            if (!isHole[i])
                last = y;
            else if (last >= 0)
                dU[i] = y - last;
        }
        last = -1;
        for (int y = bh - 1; y >= 0; --y) {
            const size_t i = size_t(y) * bw + x;
            if (!isHole[i])
                last = y;
            else if (last >= 0)
                dD[i] = last - y;
        }
    }
    for (int y = 0; y < bh; ++y) {
        int last = -1;
        for (int x = 0; x < bw; ++x) {
            const size_t i = size_t(y) * bw + x;
            if (!isHole[i])
                last = x;
            else if (last >= 0)
                dL[i] = x - last;
        }
        last = -1;
        for (int x = bw - 1; x >= 0; --x) {
            const size_t i = size_t(y) * bw + x;
            if (!isHole[i])
                last = x;
            else if (last >= 0)
                dR[i] = last - x;
        }
    }

    std::vector<float> rR = R, rG = G, rB = B, rA = A;
    for (int y = 0; y < bh; ++y) {
        for (int x = 0; x < bw; ++x) {
            const size_t i = size_t(y) * bw + x;
            if (!isHole[i])
                continue;
            double wsum = 0, sr = 0, sg = 0, sb = 0, sa = 0;
            auto addDir = [&](int d, size_t j) {
                if (d <= 0)
                    return;
                const double wt = 1.0 / double(d);   // 越近权重越大
                sr += double(R[j]) * wt; sg += double(G[j]) * wt;
                sb += double(B[j]) * wt; sa += double(A[j]) * wt;
                wsum += wt;
            };
            if (dU[i] > 0) addDir(dU[i], size_t(y - dU[i]) * bw + x);
            if (dD[i] > 0) addDir(dD[i], size_t(y + dD[i]) * bw + x);
            if (dL[i] > 0) addDir(dL[i], size_t(y) * bw + (x - dL[i]));
            if (dR[i] > 0) addDir(dR[i], size_t(y) * bw + (x + dR[i]));
            if (wsum > 0) {
                rR[i] = float(sr / wsum); rG[i] = float(sg / wsum);
                rB[i] = float(sb / wsum); rA[i] = float(sa / wsum);
            }
        }
    }

    auto clamped = [&](int x, int y) -> size_t {
        return size_t(std::clamp(y, 0, bh - 1)) * bw + size_t(std::clamp(x, 0, bw - 1));
    };
    for (int y = 0; y < bh; ++y) {
        QRgb *row = reinterpret_cast<QRgb *>(img.scanLine(y0 + y));
        for (int x = 0; x < bw; ++x) {
            const size_t i = size_t(y) * bw + x;
            if (!isHole[i])
                continue;
            double sr = 0, sg = 0, sb = 0, sa = 0;
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    const size_t j = clamped(x + dx, y + dy);
                    sr += rR[j]; sg += rG[j]; sb += rB[j]; sa += rA[j];
                }
            }
            row[x0 + x] = qRgba(std::clamp(int(sr / 9.0 + 0.5), 0, 255),
                                std::clamp(int(sg / 9.0 + 0.5), 0, 255),
                                std::clamp(int(sb / 9.0 + 0.5), 0, 255),
                                std::clamp(int(sa / 9.0 + 0.5), 0, 255));
        }
    }
}

//   「已知邻居」= (s & 0xc0) == 0 || (s & 0x10) != 0（播种判据却用低半字节，别互抄）。
//   播种按行扫 run：先播两端点，纵向邻居有已知时整行再播一遍 —— 行序即 V2 顺序，不能改。

struct V2Elem {
    int x = 0;
    int y = 0;
    int key = 0;
};

void fillEdge(QImage &img, const std::vector<quint8> &bits, int w,
              const QRect &bounds)
{
    const int h = img.height();
    if (w <= 0 || h <= 0 || bounds.isEmpty() || bits.size() < size_t(w) * h)
        return;

    const int sw = w + 2;
    std::vector<quint8> st(size_t(sw) * (h + 2), 0);
    for (int y = 0; y < h; ++y) {
        const quint8 *row = bits.data() + size_t(y) * w;
        quint8 *srow = st.data() + size_t(y + 1) * sw + 1;
        for (int x = 0; x < w; ++x)
            if (row[x])
                srow[x] = 0x40;
    }

    auto stateAt = [&](int x, int y) -> quint8 & {
        return st[size_t(y + 1) * sw + (x + 1)];
    };
    auto isKnown = [&](int x, int y) -> bool {
        if (x < 0 || x >= w || y < 0 || y >= h)
            return false;
        const quint8 s = stateAt(x, y);
        return (s & 0xc0u) == 0u || (s & 0x10u) != 0u;
    };
    auto rgbAt = [&](int x, int y) -> QRgb {
        return reinterpret_cast<const QRgb *>(img.constScanLine(y))[x];
    };

    std::vector<V2Elem> v2;
    v2.reserve(size_t(bounds.width() + bounds.height()) * 2);

    // 已知邻居颜色的四通道平方偏差和；均值整数截断（见文件头）。无已知邻居返回 -1。
    auto ssKey = [&](int x, int y) -> long long {
        int cb[8], cg[8], cr[8], ca[8], n = 0;
        int sb = 0, sg = 0, sr = 0, sa = 0;
        for (int k = 0; k < 8; ++k) {
            const int nx = x + kDir[k][0], ny = y + kDir[k][1];
            if (!isKnown(nx, ny))
                continue;
            const QRgb c = rgbAt(nx, ny);
            cb[n] = qBlue(c);
            cg[n] = qGreen(c);
            cr[n] = qRed(c);
            ca[n] = qAlpha(c);
            sb += cb[n];
            sg += cg[n];
            sr += cr[n];
            sa += ca[n];
            ++n;
        }
        if (n == 0)
            return -1;
        const int mb = sb / n, mg = sg / n, mr = sr / n, ma = sa / n;
        long long ss = 0;
        for (int i = 0; i < n; ++i) {
            const long long db = cb[i] - mb, dg = cg[i] - mg;
            const long long dr = cr[i] - mr, da = ca[i] - ma;
            ss += db * db + dg * dg + dr * dr + da * da;
        }
        return ss;
    };

    auto seed = [&](int x, int y) {
        if (stateAt(x, y) != 0x40u)
            return;
        const long long ss = ssKey(x, y);
        if (ss < 0)
            return;
        stateAt(x, y) |= 0x20u;
        v2.push_back(V2Elem { x, y, int(ss) + 1 });
    };

    const int sx0 = std::max(0, bounds.left()), sx1 = std::min(w - 1, bounds.right());
    const int sy0 = std::max(0, bounds.top()), sy1 = std::min(h - 1, bounds.bottom());
    for (int y = sy0; y <= sy1; ++y) {
        const quint8 *row = bits.data() + size_t(y) * w;
        int x = sx0;
        while (x <= sx1) {
            if (!row[x]) {
                ++x;
                continue;
            }
            const int a = x;
            while (x <= sx1 && row[x])
                ++x;
            const int b = x - 1;
            seed(a, y);
            seed(b, y);
            if (isKnown(a, y - 1) || isKnown(b, y - 1) || isKnown(a, y + 1) || isKnown(b, y + 1))
                for (int xx = a; xx <= b; ++xx)
                    seed(xx, y);
        }
    }

    if (v2.empty())
        return;

    awSort(v2.data(), 0, int(v2.size()), int(v2.size()), KeyDescLess());

    std::vector<int> queue;
    queue.reserve(size_t(v2.size()) * 4);
    size_t qi = 0;

    auto process = [&](int x, int y) {
        int sb = 0, sg = 0, sr = 0, sa = 0, cnt = 0;
        for (int k = 0; k < 8; ++k) {
            const int nx = x + kDir[k][0], ny = y + kDir[k][1];
            if (nx < 0 || nx >= w || ny < 0 || ny >= h)
                continue;
            const quint8 s = stateAt(nx, ny);
            if ((s & 0x4fu) == 0x40u) {
                queue.push_back(nx);
                queue.push_back(ny);
                stateAt(nx, ny) = quint8(s | 0x01u);
            } else if ((s & 0xc0u) == 0u || (s & 0x10u) != 0u) {
                const QRgb c = rgbAt(nx, ny);
                sb += qBlue(c);
                sg += qGreen(c);
                sr += qRed(c);
                sa += qAlpha(c);
                ++cnt;
            }
        }
        stateAt(x, y) |= 0x10u;
        if (cnt == 0)
            return;   // 原版这里会除零崩掉；正常不会发生，防御性跳过
        reinterpret_cast<QRgb *>(img.scanLine(y))[x] =
            qRgba(sr / cnt, sg / cnt, sb / cnt, sa / cnt);
    };

    for (const V2Elem &e : v2)
        process(e.x, e.y);
    while (qi < queue.size()) {
        const int x = queue[qi], y = queue[qi + 1];
        qi += 2;
        process(x, y);
    }
}

} // namespace detail
} // namespace algo
