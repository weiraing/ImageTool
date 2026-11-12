// 抹除算法之四：**纹理修补(2)**（HitPaw Watermark Remover 的「纹理修补」）。
//    不能互相替代。这是对 HitPaw `Axe::` 引擎 mode ≥ 2 的逐函数复刻

#include "features/edit/InpaintInternal.h"

#include <QImage>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <utility>
#include <vector>

namespace algo {
namespace detail {

// 流程：prep（候选注册）→ flood（距离场 7..1）→ 每种子 grow/行程扫描/边界扩散
// → synth（半径 7→3→1 块匹配）。与 fillTexture 不是同一个算法，不能互相替代。

struct HpRect {
    int x0 = 0;
    int y0 = 0;
    int x1 = -1;
    int y1 = -1;
};

inline bool hpRectEmpty(const HpRect &r) { return r.x1 == r.x0 - 1 && r.y1 == r.y0 - 1; }

inline HpRect hpRectUnion(const HpRect &a, const HpRect &b)
{
    if (hpRectEmpty(a))
        return b;
    if (hpRectEmpty(b))
        return a;
    HpRect u;
    u.x0 = std::min(std::min(a.x0, a.x1), std::min(b.x0, b.x1));
    u.y0 = std::min(std::min(a.y0, a.y1), std::min(b.y0, b.y1));
    u.x1 = std::max(std::max(a.x0, a.x1), std::max(b.x0, b.x1));
    u.y1 = std::max(std::max(a.y0, a.y1), std::max(b.y0, b.y1));
    return u;
}

inline HpRect hpRectIntersect(const HpRect &a, const HpRect &b)
{
    HpRect e;
    if (hpRectEmpty(a) || hpRectEmpty(b))
        return e;
    const int ax0 = std::min(a.x0, a.x1), ax1 = std::max(a.x0, a.x1);
    const int ay0 = std::min(a.y0, a.y1), ay1 = std::max(a.y0, a.y1);
    const int bx0 = std::min(b.x0, b.x1), bx1 = std::max(b.x0, b.x1);
    const int by0 = std::min(b.y0, b.y1), by1 = std::max(b.y0, b.y1);
    if (!(ax0 <= bx1 && bx0 <= ax1))
        return e;
    if (!(ay0 <= by1 && by0 <= ay1))
        return e;
    HpRect r;
    r.x0 = std::max(ax0, bx0);
    r.y0 = std::max(ay0, by0);
    r.x1 = std::min(ax1, bx1);
    r.y1 = std::min(ay1, by1);
    return r;
}

inline bool hpPointInRect(const HpRect &r, int x, int y)
{
    if (hpRectEmpty(r))
        return false;
    const int x0 = std::min(r.x0, r.x1), x1 = std::max(r.x0, r.x1);
    const int y0 = std::min(r.y0, r.y1), y1 = std::max(r.y0, r.y1);
    return x0 <= x && x <= x1 && y0 <= y && y <= y1;
}

struct HpCand {
    int x = 0;
    int y = 0;
    int key = 0;
    int dx = 0;
    int dy = 0;
};

struct HpPt {
    int x = 0;
    int y = 0;
};

struct HpCandLess {
    bool operator()(const HpCand &a, const HpCand &b) const { return a.key > b.key; }
};
struct HpPtYxLess {
    bool operator()(const HpPt &a, const HpPt &b) const
    {
        return a.y != b.y ? a.y < b.y : a.x < b.x;
    }
};
struct HpPtXyLess {
    bool operator()(const HpPt &a, const HpPt &b) const
    {
        return a.x != b.x ? a.x < b.x : a.y < b.y;
    }
};

std::vector<HpRect> hpMaskToHoleRects(const std::vector<quint8> &bits, int w, int h)
{
    struct Open {
        int x0 = 0;
        int x1 = 0;
        int y0 = 0;
        bool matched = false;
    };
    std::vector<HpRect> out;
    std::vector<Open> open;
    std::vector<Open> cur;
    for (int y = 0; y < h; ++y) {
        cur.clear();
        for (int x = 0; x < w;) {
            if (!bits[size_t(y) * size_t(w) + size_t(x)]) {
                ++x;
                continue;
            }
            const int x0 = x;
            while (x < w && bits[size_t(y) * size_t(w) + size_t(x)])
                ++x;
            Open o;
            o.x0 = x0;
            o.x1 = x - 1;
            o.y0 = y;
            cur.push_back(o);
        }
        for (Open &c : cur) {
            for (Open &o : open) {
                if (!o.matched && o.x0 == c.x0 && o.x1 == c.x1) {
                    c.y0 = o.y0;
                    o.matched = true;
                    break;
                }
            }
        }
        for (const Open &o : open) {
            if (!o.matched) {
                HpRect r;
                r.x0 = o.x0;
                r.y0 = o.y0;
                r.x1 = o.x1;
                r.y1 = y - 1;
                out.push_back(r);
            }
        }
        open.swap(cur);
    }
    for (const Open &o : open) {
        HpRect r;
        r.x0 = o.x0;
        r.y0 = o.y0;
        r.x1 = o.x1;
        r.y1 = h - 1;
        out.push_back(r);
    }
    return out;
}

// (double)(p.y - q.y) / (double)(p.x - q.x)，保留 IEEE 语义（±inf / NaN）
inline double hpSlope(const HpPt &p, const HpPt &q)
{
    const int den = p.x - q.x;
    const int num = p.y - q.y;
    if (den == 0) {
        if (num > 0)
            return std::numeric_limits<double>::infinity();
        if (num < 0)
            return -std::numeric_limits<double>::infinity();
        return std::numeric_limits<double>::quiet_NaN();
    }
    return double(num) / double(den);
}

struct HpEng {
    static constexpr quint8 kHole = 0x40;
    static constexpr quint8 kVisited = 0x20;
    static constexpr quint8 kPad = 8;

    int w = 0;
    int h = 0;

    std::vector<quint8> stp;
    int stpStride = 0;
    std::vector<quint8> imgp;
    int imgStride = 0;

    std::vector<HpRect> holeRects;
    std::vector<HpRect> safeRects;   // 本移植恒空（见文件头「掩码 → 洞」）
    std::vector<HpCand> cands;
    std::vector<HpPt> seeds;
    HpRect bbox;
    HpRect safe1;

    struct HpRun {
        int x = 0;
        int y = 0;
        int n = 0;
        int len = 0;
        int dir = 0;
        quint8 c0[4] = { 0, 0, 0, 0 };
        quint8 c1[4] = { 0, 0, 0, 0 };
        quint8 c2[4] = { 0, 0, 0, 0 };
    };
    std::vector<HpRun> runs;
    int runCount = 0;

    quint32 rnd = 1;   // MSVC CRT rand() 状态；原版这条路径不调 srand

    quint8 st(int x, int y) const
    {
        return stp[size_t(y + kPad + 1) * size_t(stpStride) + size_t(x + kPad + 1)];
    }
    void orst(int x, int y, quint8 v)
    {
        quint8 &s = stp[size_t(y + kPad + 1) * size_t(stpStride) + size_t(x + kPad + 1)];
        s |= v;
    }
    void setst(int x, int y, quint8 v)
    {
        stp[size_t(y + kPad + 1) * size_t(stpStride) + size_t(x + kPad + 1)] = v;
    }
    quint8 *pxAt(int x, int y)
    {
        return imgp.data() + size_t(y + kPad) * size_t(imgStride) + size_t(x + kPad) * 4;
    }
    const quint8 *pxAt(int x, int y) const
    {
        return imgp.data() + size_t(y + kPad) * size_t(imgStride) + size_t(x + kPad) * 4;
    }
    int imgIdx(int x, int y) const
    {
        int v = 0;
        std::memcpy(&v, pxAt(x, y), sizeof(v));
        return v;
    }
    void setImgIdx(int x, int y, int v) { std::memcpy(pxAt(x, y), &v, sizeof(v)); }

    int rand15()
    {
        rnd = rnd * 214013u + 2531011u;
        return int((rnd >> 16) & 0x7FFFu);
    }

    void init(const QImage &img, const std::vector<HpRect> &rects)
    {
        stpStride = w + 2 + 2 * int(kPad);
        stp.assign(size_t(stpStride) * size_t(h + 2 + 2 * int(kPad)), 0x80);
        for (int y = 1; y <= h; ++y)
            std::memset(stp.data() + size_t(kPad + y) * size_t(stpStride) + kPad + 1, 0,
                        size_t(w));
        imgStride = (w + 2 * int(kPad)) * 4;
        imgp.assign(size_t(imgStride) * size_t(h + 2 * int(kPad)), 0);
        for (int y = 0; y < h; ++y)
            std::memcpy(pxAt(0, y), img.constScanLine(y), size_t(w) * 4);
        holeRects = rects;
        bbox = HpRect();
        for (const HpRect &r : holeRects)
            bbox = hpRectUnion(bbox, r);
    }

    void store(QImage &img)
    {
        for (int y = 0; y < h; ++y)
            std::memcpy(img.scanLine(y), pxAt(0, y), size_t(w) * 4);
    }

    int reg(int x, int y, int level)
    {
        if (!(0 <= x && x < w && 0 <= y && y < h))
            return 0;
        const int s = st(x, y);
        if ((s & 0x60) != kHole || (s & 0x0f) == level)
            return 0;
        int n = 0;
        int sum[4] = { 0, 0, 0, 0 };
        quint8 smp[8][4] = {};
        for (int k = 0; k < 8; ++k) {
            const int nx = x + kDir[k][0], ny = y + kDir[k][1];
            if (!(0 <= nx && nx < w && 0 <= ny && ny < h))
                continue;
            const int t = st(nx, ny);
            if ((t & 0xc0) == 0 || (t & 0x0f) != 0) {
                const quint8 *p = pxAt(nx, ny);
                for (int c = 0; c < 4; ++c) {
                    sum[c] += p[c];
                    smp[n][c] = p[c];
                }
                ++n;
            }
        }
        if (n == 0)
            return 0;
        int avg[4];
        for (int c = 0; c < 4; ++c)
            avg[c] = sum[c] / n;
        int var = 0;
        for (int i = 0; i < n; ++i)
            for (int c = 0; c < 4; ++c) {
                const int d = avg[c] - int(smp[i][c]);
                var += d * d;
            }
        orst(x, y, kVisited);
        HpCand cd;
        cd.x = x;
        cd.y = y;
        cd.key = var + 1;
        cands.push_back(cd);
        return 1;
    }

    int prep()
    {
        cands.clear();
        seeds.clear();

        for (const HpRect &hr : holeRects) {
            const int x0 = std::min(hr.x0, hr.x1), x1 = std::max(hr.x0, hr.x1);
            const int y0 = std::min(hr.y0, hr.y1), y1 = std::max(hr.y0, hr.y1);
            for (int y = y0; y <= y1; ++y)
                std::memset(stp.data() + size_t(kPad + y + 1) * size_t(stpStride) + kPad + 1 + x0,
                            kHole, size_t(x1 - x0 + 1));
            bool found = false;
            for (int y = y0; y <= y1; ++y) {
                reg(x0, y, 0x0f);
                reg(x1, y, 0x0f);
                if (!found) {
                    for (int k = 0; k < 8; ++k) {
                        const int nx = x0 + kDir[k][0], ny = y + kDir[k][1];
                        if (st(nx, ny) == 0) {
                            found = true;
                            HpPt p;
                            p.x = nx;
                            p.y = ny;
                            seeds.push_back(p);
                            break;
                        }
                    }
                }
            }
            for (int x = x0 + 1; x < x1; ++x) {
                reg(x, y0, 0x0f);
                reg(x, y1, 0x0f);
            }
        }

        std::vector<HpRect> local;
        for (const HpRect &sr : safeRects) {
            const int rx0 = std::min(sr.x0, sr.x1), rx1 = std::max(sr.x0, sr.x1);
            const int ry0 = std::min(sr.y0, sr.y1), ry1 = std::max(sr.y0, sr.y1);
            bool seedDone = false;
            for (int y = ry0; y <= ry1; ++y) {
                bool inrun = false;
                int runstart = 0;
                for (int x = rx0; x <= rx1 + 1; ++x) {
                    const int s = x <= rx1 ? st(x, y) : 0;
                    if (s == 0) {
                        if (inrun) {
                            const int runlen = x - runstart;
                            if (runlen > 0)
                                std::memset(stp.data()
                                                + size_t(kPad + y + 1) * size_t(stpStride)
                                                + kPad + 1 + runstart,
                                            kHole, size_t(runlen));
                            HpRect lr;
                            lr.x0 = runstart;
                            lr.y0 = y;
                            lr.x1 = x - 1;
                            lr.y1 = y;
                            local.push_back(lr);
                            inrun = false;
                            if (!seedDone) {
                                for (int k = 0; k < 8; ++k) {
                                    const int nx = runstart + kDir[k][0], ny = y + kDir[k][1];
                                    if (st(nx, ny) == 0) {
                                        seedDone = true;
                                        HpPt p;
                                        p.x = nx;
                                        p.y = ny;
                                        seeds.push_back(p);
                                        break;
                                    }
                                }
                            }
                        }
                    } else if (!inrun) {
                        inrun = true;
                        runstart = x;
                    }
                }
            }
        }
        for (const HpRect &lr : local) {
            reg(lr.x0, lr.y0, 0x0f);
            reg(lr.x1, lr.y1, 0x0f);
            auto known = [this](int x, int y) {
                const int s = st(x, y);
                return (s & 0xc0) == 0 || (s & 0x0f) != 0;
            };
            const bool fill = known(lr.x0, lr.y0 - 1) || known(lr.x1, lr.y1 - 1)
                              || known(lr.x0, lr.y0 + 1) || known(lr.x1, lr.y1 + 1);
            if (fill)
                for (int x = lr.x0; x <= lr.x1; ++x)
                    reg(x, lr.y0, 0x0f);
        }
        return int(cands.size());
    }

    void flood()
    {
        const size_t n = cands.size();
        const size_t cap = n * 8;
        std::vector<HpPt> ring(cap);
        size_t wr = 0;
        for (const HpCand &c : cands) {
            stp[size_t(c.y + kPad + 1) * size_t(stpStride) + size_t(c.x + kPad + 1)] &= 0xdf;
            for (int k = 0; k < 8; ++k) {
                const int nx = c.x + kDir[k][0], ny = c.y + kDir[k][1];
                const int s = st(nx, ny);
                if ((s & 0xcf) == 0) {
                    ring[wr % cap].x = nx;
                    ring[wr % cap].y = ny;
                    ++wr;
                    orst(nx, ny, 7);
                }
            }
        }
        size_t rd = 0;
        while (rd < wr) {
            const HpPt p = ring[rd % cap];
            ++rd;
            const int lvl = (st(p.x, p.y) & 0x0f) - 1;
            for (int k = 0; k < 8; ++k) {
                const int nx = p.x + kDir[k][0], ny = p.y + kDir[k][1];
                const int s = st(nx, ny);
                if ((s & 0xcf) == 0) {
                    if (lvl > 1) {
                        ring[wr % cap].x = nx;
                        ring[wr % cap].y = ny;
                        ++wr;
                    }
                    orst(nx, ny, quint8(lvl));
                }
            }
        }
        const HpRect bx{ bbox.x0 - 0x32, bbox.y0 - 0x32, bbox.x1 + 0x32, bbox.y1 + 0x32 };
        safe1 = hpRectIntersect(HpRect{ 7, 7, w - 9, h - 9 }, bx);
        const HpRect b2{ bbox.x0 - 7, bbox.y0 - 7, bbox.x1 + 7, bbox.y1 + 7 };
        bbox = hpRectIntersect(HpRect{ 0, 0, w - 1, h - 1 }, b2);
    }

    struct HpNode {
        std::vector<HpPt> pts;
        int sum[4] = { 0, 0, 0, 0 };
        int cnt = 0;
        int xmin = 0;
        int ymin = 0;
        int xmax = 0;
        int ymax = 0;
    };

    std::vector<HpNode> grow(int px, int py)
    {
        const int IMIN = std::numeric_limits<int>::min();
        const int IMAX = std::numeric_limits<int>::max();
        std::vector<HpNode> nodes;
        for (;;) {
            if (!(0 <= px && px < w && 0 <= py && py < h))
                break;
            const int s = st(px, py);
            if ((s & 0xc0) != 0 || (s & 0x20) != 0)
                break;
            HpNode nd;
            HpPt first;
            first.x = px;
            first.y = py;
            nd.pts.push_back(first);
            {
                const quint8 *p0 = pxAt(px, py);
                for (int c = 0; c < 4; ++c)
                    nd.sum[c] = p0[c];
            }
            nd.cnt = 1;
            nd.xmin = IMAX;
            nd.ymin = IMAX;
            nd.xmax = IMIN;
            nd.ymax = IMIN;
            orst(px, py, kVisited);
            int nxtx = -1, nxty = -1;
            for (size_t i = 0; i < nd.pts.size(); ++i) {
                const int x = nd.pts[i].x, y = nd.pts[i].y;
                const quint8 *cp = pxAt(x, y);
                for (int k = 0; k < 8; ++k) {
                    const int nx = x + kDir[k][0], ny = y + kDir[k][1];
                    if (!(0 <= nx && nx < w && 0 <= ny && ny < h))
                        continue;
                    const int t = st(nx, ny);
                    int newx = nxtx, newy = nxty;
                    if ((t & 0xe0) == 0 && (t & 0x0f) == 7) {
                        const quint8 *p = pxAt(nx, ny);
                        newx = nx;
                        newy = ny;
                        int d = 0;
                        for (int c = 0; c < 4; ++c) {
                            const int dd = int(p[c]) - int(cp[c]);
                            d += dd * dd;
                        }
                        if (d < 0x30) {
                            for (int c = 0; c < 4; ++c)
                                nd.sum[c] += p[c];
                            ++nd.cnt;
                            HpPt np;
                            np.x = nx;
                            np.y = ny;
                            orst(nx, ny, kVisited);
                            nd.pts.push_back(np);
                            // ⚠️⚠️ 包围盒是 `if / else if`（见文件头 ②）
                            if (ny < nd.ymin)
                                nd.ymin = ny;
                            else if (ny > nd.ymax)
                                nd.ymax = ny;
                            if (nx < nd.xmin)
                                nd.xmin = nx;
                            else if (nx > nd.xmax)
                                nd.xmax = nx;
                            newx = nxtx;
                            newy = nxty;
                        }
                    }
                    nxtx = newx;
                    nxty = newy;
                }
            }
            if (nd.cnt >= 5)
                nodes.push_back(std::move(nd));
            if (nxtx < 1 || nxty < 1)
                break;
            px = nxtx;
            py = nxty;
        }
        return nodes;
    }

    int allocRun(int x, int y)
    {
        if ((st(x, y) & 0x60) != kHole)
            return -1;
        int n = 0;
        int sum[4] = { 0, 0, 0, 0 };
        for (int k = 0; k < 8; ++k) {
            const int nx = x + kDir[k][0], ny = y + kDir[k][1];
            const int t = st(nx, ny);
            if ((t & 0xc0) == 0 || (t & 0x10) != 0) {
                const quint8 *p = pxAt(nx, ny);
                for (int c = 0; c < 4; ++c)
                    sum[c] += p[c];
                ++n;
            }
        }
        if (n == 0)
            return -1;
        HpRun rec;
        rec.x = x;
        rec.y = y;
        rec.n = n;
        rec.len = 1;
        rec.dir = 1;
        for (int c = 0; c < 4; ++c) {
            rec.c0[c] = quint8(sum[c] / n);
            rec.c1[c] = rec.c0[c];
            rec.c2[c] = rec.c0[c];
        }
        if (runCount < int(runs.size()))
            runs[size_t(runCount)] = rec;
        else
            runs.push_back(rec);
        ++runCount;
        orst(x, y, kVisited);
        return runCount - 1;
    }

    void scan1(HpNode &node)
    {
        std::vector<HpPt> &pts = node.pts;
        const int n = int(pts.size());
        const int n1 = n - 1;
        if (n1 <= 0)
            return;
        int cnt = 0;
        for (int i = 0; i < n1;) {
            const int xstart = pts[size_t(i)].x;
            if (cnt < n1) {
                while (i < n1 && pts[size_t(i + 1)].y == pts[size_t(i)].y) {
                    ++cnt;
                    ++i;
                }
            }
            const int yI = pts[size_t(i)].y;
            const int xI = pts[size_t(i)].x;
            bool bRun = false;
            int runstart = 0;
            for (int x = xstart; x <= xI + 1; ++x) {
                if ((st(x, yI) & 0x50) == kHole && x <= xI) {
                    if (!bRun) {
                        bRun = true;
                        runstart = x;
                    }
                } else if (bRun) {
                    bRun = false;
                    const int runlen = x - runstart;
                    const int r0 = allocRun(runstart, yI);
                    if (0 <= r0 && r0 < runCount) {
                        runs[size_t(r0)].len = runlen;
                        for (int k = 0; k < runlen - 1; ++k)
                            setImgIdx(runstart + k, yI, r0);
                        int r1 = r0;
                        if (runlen > 1)
                            r1 = allocRun(x - 1, yI);
                        if (0 <= r1 && r1 < runCount) {
                            std::memcpy(runs[size_t(r0)].c1, runs[size_t(r1)].c0, 4);
                            setImgIdx(runstart + runlen - 1, yI, r1);
                        }
                    }
                }
            }
            ++cnt;
            ++i;
        }
    }

    void scan2(HpNode &node)
    {
        std::vector<HpPt> &pts = node.pts;
        const int n = int(pts.size());
        const int n1 = n - 1;
        if (n1 <= 0)
            return;
        int cnt = 0;
        for (int i = 0; i < n1;) {
            const int yPre = pts[size_t(i)].y;
            if (cnt < n1) {
                while (i < n1 && pts[size_t(i + 1)].x == pts[size_t(i)].x) {
                    ++cnt;
                    ++i;
                }
            }
            const int xI = pts[size_t(i)].x;
            const int yI = pts[size_t(i)].y;
            bool bRun = false;
            int y0 = 0;
            for (int y = yPre; y <= yI + 1; ++y) {
                if ((st(xI, y) & 0x50) == kHole && y <= yI) {
                    if (!bRun) {
                        bRun = true;
                        y0 = y;
                    }
                } else if (bRun) {
                    bRun = false;
                    const int k = imgIdx(xI, y0);
                    if (0 <= k && k < runCount) {
                        const int r0 = allocRun(xI, y0);
                        if (0 <= r0 && r0 < runCount) {
                            const int r1 = allocRun(xI, y - 1);
                            if (0 <= r1 && r1 < runCount) {
                                if (y0 == 0 || y0 == h - 1)
                                    setImgIdx(xI, y0, r0);
                                const int runlen = y - y0;
                                runs[size_t(r0)].dir = runlen;
                                runs[size_t(r1)].dir = -runlen;
                                std::memcpy(runs[size_t(r0)].c2, runs[size_t(r1)].c0, 4);
                                if (y == h)
                                    setImgIdx(xI, h - 1, r1);
                            }
                        }
                    }
                }
            }
            ++cnt;
            ++i;
        }
    }

    int simplify(HpNode &node)
    {
        std::vector<HpPt> &pts = node.pts;
        const int n = int(pts.size());
        if (n <= 2)
            return 0;
        const int n1 = n - 1;
        hpSort(pts.data(), 0, n, n, HpPtXyLess());
        std::vector<HpPt> key;
        key.push_back(pts[0]);
        int anchor = 0;
        for (int k = 0; k < n1;) {
            if (pts[size_t(k)].x != pts[size_t(k + 1)].x)
                break;
            ++anchor;
            ++k;
        }
        if (anchor != 0)
            key.push_back(pts[size_t(anchor)]);
        auto push = [&key](const HpPt &p) {
            if (key.size() < 3) {
                key.push_back(p);
            } else if (p.y != key[key.size() - 1].y || p.y != key[key.size() - 2].y) {
                key.push_back(p);
            } else {
                key.back() = p;
            }
        };
        int B = anchor;
        while (B < n1) {
            int best = 0;
            double bestslope = -1e18;
            for (int idx = B + 1; idx < n; ++idx) {
                if (idx >= n1 || pts[size_t(idx)].x != pts[size_t(idx + 1)].x) {
                    const double sl = hpSlope(pts[size_t(idx)], pts[size_t(B)]);
                    if (sl > bestslope) {
                        best = idx;
                        bestslope = sl;
                    }
                }
            }
            push(pts[size_t(best)]);
            B = best;
        }
        anchor = B;
        for (int k = anchor; 0 < k;) {
            if (pts[size_t(k)].x != pts[size_t(k - 1)].x)
                break;
            --anchor;
            --k;
        }
        if (anchor != n1)
            push(pts[size_t(anchor)]);
        B = anchor;
        while (0 < B) {
            int best = 0;
            double bestslope = -1e18;
            for (int idx = B - 1; idx >= 0; --idx) {
                if (idx == 0 || pts[size_t(idx)].x != pts[size_t(idx - 1)].x) {
                    const double sl = hpSlope(pts[size_t(idx)], pts[size_t(B)]);
                    if (sl > bestslope) {
                        best = idx;
                        bestslope = sl;
                    }
                }
            }
            push(pts[size_t(best)]);
            B = best;
        }
        if (key.size() < 4)
            return 0;
        // ⚠️ 是 len-1 段（不是 len-2）：反汇编里 `local_b0 = puVar22 - 1` 看着像
        //    12 个点 = 3 段全走。**别按字面改**。
        node.pts.clear();
        for (size_t i = 0; i + 1 < key.size(); ++i) {
            const int x0 = key[i].x, y0 = key[i].y;
            const int x1 = key[i + 1].x, y1 = key[i + 1].y;
            const int dx = x1 - x0, dy = y1 - y0;
            const int mx = std::max(std::abs(dx), std::abs(dy));
            if (mx == 0)
                continue;
            int ci0[4], ci1[4];
            {
                const quint8 *c0 = pxAt(x0, y0);
                const quint8 *c1 = pxAt(x1, y1);
                for (int c = 0; c < 4; ++c) {
                    ci0[c] = c0[c];
                    ci1[c] = c1[c];
                }
            }
            float fx = float(x0), fy = float(y0);
            const float sx = float(dx) / float(mx);
            const float sy = float(dy) / float(mx);
            for (int j = 0; j <= mx; ++j) {
                const int xi = int(fx), yi = int(fy);
                int s = st(xi, yi);
                if ((s & 0xe0) == 0 && (s & 0x0f) == 7) {
                    growRegion(xi, yi);          // 递归 FUN_140024530
                    s = st(xi, yi);
                }
                if ((s & 0x50) == kHole) {
                    const int w1 = mx - j;
                    quint8 *dst = pxAt(xi, yi);
                    for (int c = 0; c < 4; ++c)
                        dst[c] = quint8((ci0[c] * w1 + ci1[c] * j) / mx);
                    orst(xi, yi, 0x30);
                }
                HpPt p;
                p.x = xi;
                p.y = yi;
                node.pts.push_back(p);
                fx = float(fx + sx);
                fy = float(fy + sy);
            }
        }
        return 1;
    }

    void edgeProbe(int x, int y)
    {
        if ((st(x, y) & 0x40) == 0)
            return;
        int best = -1;
        quint32 bestd = 0xFFFFFFFFu;
        for (int k = 0; k < runCount; ++k) {
            const HpRun &r = runs[size_t(k)];
            if (r.n != 0) {
                const quint32 ddx = quint32(x - r.x);
                const quint32 ddy = quint32(y - r.y);
                const quint32 d = ddx * ddx + ddy * ddy;
                if (d < bestd) {
                    best = k;
                    bestd = d;
                }
            }
        }
        const int idx = imgIdx(x, y);
        if (0 <= idx && idx < runCount && best >= 0)
            std::memcpy(runs[size_t(idx)].c0, runs[size_t(best)].c0, 4);
    }

    bool spreadRun(int param3, int param4, int runstart, int j, int uVar6, int local80)
    {
        int ax, ay, bx, by;
        if (param4 == 0) {
            ax = uVar6;
            ay = runstart;
            bx = local80;
            by = param3 - 1;
        } else {
            ax = runstart;
            ay = param3;
            bx = local80 - 1;
            by = param3;
        }
        const int iA = imgIdx(ax, ay);
        if (!(0 <= iA && iA < runCount))
            return false;
        quint8 colA[4];
        std::memcpy(colA, runs[size_t(iA)].c0, 4);
        const int iB = imgIdx(bx, by);
        if (!(0 <= iB && iB < runCount))
            return false;
        quint8 colB[4];
        std::memcpy(colB, runs[size_t(iB)].c0, 4);

        const int runlen = j - runstart;
        int sx = ax, sy = ay;
        int iVar12 = 0;
        int iVar9c = runlen;
        while (iVar12 < runlen) {
            const int iVar1 = imgIdx(sx, sy);
            if (0 <= iVar1 && iVar1 < runCount) {
                HpRun &rec = runs[size_t(iVar1)];
                for (int c = 0; c < 4; ++c)
                    rec.c0[c] = quint8((int(colA[c]) * iVar9c + int(colB[c]) * iVar12) / runlen);
                if ((st(sx - 1, sy) & 0x50) == kHole) {
                    const int iVar1b = imgIdx(sx - 1, sy);
                    if (!(0 <= iVar1b && iVar1b < runCount)) {
                        ++iVar12;
                        --iVar9c;
                        continue;
                    }
                    std::memcpy(runs[size_t(iVar1b)].c1, rec.c0, 4);
                    std::memcpy(rec.c1, rec.c0, 4);
                }
                if (param4 == 0)
                    ++sy;
                else
                    ++sx;
            }
            ++iVar12;
            --iVar9c;
        }
        return true;
    }

    void spread(int param2, int param3, int param4)
    {
        int uVar6 = param2;
        int local80 = param2;
        int localRes10 = param2;
        int limit = 0, stepx = 0, stepy = 0;
        if (param4 == 0) {
            limit = h;
            stepx = 0;
            stepy = 1;
        } else {
            limit = w;
            stepx = 1;
            stepy = 0;
        }
        int cx = param2, cy = param3;
        int j = 0;
        int runstart = 0;
        bool bVar2 = false;
        while (j <= limit) {
            int uVar5 = uVar6;
            bool advance = false;
            if ((st(cx, cy) & 0x50) == kHole && j < limit) {
                if (!bVar2) {
                    bVar2 = true;
                    runstart = j;
                }
                advance = true;
            } else if (!bVar2) {
                advance = true;
            } else {
                const bool ok = spreadRun(param3, param4, runstart, j, uVar6, local80);
                if (ok) {
                    bVar2 = false;
                    uVar5 = localRes10;
                    advance = true;
                } else {
                    bVar2 = false;
                    uVar5 = param3;
                }
            }
            if (advance) {
                cx += stepx;
                cy += stepy;
                localRes10 = uVar5 + 1;
                uVar6 = local80 + 1;
                if (param4 == 0) {
                    localRes10 = uVar5;
                    uVar6 = local80;
                }
                local80 = uVar6;
                uVar6 = localRes10;
                uVar5 = param3 + 1;
                if (param4 != 0)
                    uVar5 = param3;
            }
            param3 = uVar5;
            ++j;
        }
    }

    void blend(int i, int k, int x, int y, int j, int d)
    {
        const HpRun &runI = runs[size_t(i)];
        const HpRun &rk = runs[size_t(k)];
        const float fa = float((runI.x - rk.x) + 1);
        const float fb = float(j + 1);
        const float fc = float(d - j);
        const float fd = float(float(rk.len) - fa) + 1.0f;
        const float w1 = (fb * fa) * fc;
        const float t = fd * fa;
        const float w3 = (fb * fd) * fc;
        const float w4 = t * fc;            // ⚠️ 含 a 因子
        const float w5 = t * fb;            // ⚠️ 含 a 因子
        const float tot = ((w1 + w3) + w4) + w5;
        if (tot == 0.0f)
            return;
        const quint8 *c1i = rk.c1, *c0i = rk.c0, *c0o = runI.c0, *c2o = runI.c2;
        quint8 *dst = pxAt(x, y);
        for (int ch = 0; ch < 4; ++ch) {
            float num = (float(c1i[ch]) * w1 + float(c0i[ch]) * w3) + float(c0o[ch]) * w4;
            num = num + float(c2o[ch]) * w5;
            dst[ch] = quint8(int(num / tot) & 0xFF);
        }
    }

    void diffuse()
    {
        if (runCount == 0)
            return;
        edgeProbe(0, 0);
        edgeProbe(w - 1, 0);
        edgeProbe(w - 1, h - 1);
        edgeProbe(0, h - 1);
        if (bbox.x0 == 0)
            spread(0, 0, 0);
        if (bbox.x1 == w - 1)
            spread(w - 1, 0, 0);
        if (bbox.y0 == 0)
            spread(0, 0, 1);
        if (bbox.y1 == h - 1)
            spread(0, h - 1, 1);
        for (int i = 0; i < runCount; ++i) {
            const int x = runs[size_t(i)].x, y = runs[size_t(i)].y;
            if ((st(x, y) & 0x10) != 0)
                continue;
            const int d = runs[size_t(i)].dir;
            if (d + y == h) {
                const int k = imgIdx(x, y + d - 1);
                if (!(0 <= k && k < runCount))
                    continue;
                std::memcpy(runs[size_t(i)].c2, runs[size_t(k)].c0, 4);
            }
            int cur = 0;
            for (int j = 0; j < d;) {
                if ((st(x, y + cur) & 0x10) == 0) {
                    const int k = imgIdx(x, y + cur);
                    if (0 <= k && k < runCount) {
                        blend(i, k, x, y + cur, j, d);
                        orst(x, y + cur, 0x10);
                        ++cur;
                        ++j;
                        continue;
                    }
                } else {
                    ++cur;
                }
                ++j;
            }
        }
    }

    std::vector<HpNode> growRegion(int px, int py)
    {
        std::vector<HpNode> nodes = grow(px, py);
        runCount = 0;
        for (HpNode &node : nodes) {
            if (node.xmax > node.xmin && node.ymax > node.ymin) {
                if (simplify(node) != 0) {
                    hpSort(node.pts.data(), 0, int(node.pts.size()),
                                    int(node.pts.size()), HpPtYxLess());
                    scan1(node);
                    hpSort(node.pts.data(), 0, int(node.pts.size()),
                                    int(node.pts.size()), HpPtXyLess());
                    scan2(node);
                }
            }
        }
        if (runCount != 0)
            diffuse();
        return nodes;
    }


    void validBlock(int r, int tx, int ty, bool valid[15][15], int *cntOut) const
    {
        int cnt = 0;
        for (int j = -r; j <= r; ++j)
            for (int i = -r; i <= r; ++i) {
                const quint8 s =
                    stp[size_t(ty + kPad + 1 + j) * size_t(stpStride) + size_t(tx + kPad + 1 + i)];
                const bool ok = ((s & 0xC0) == 0) || ((s & 0x10) != 0) || (r <= (s & 0x0F));
                valid[j + r][i + r] = ok;
                if (ok)
                    ++cnt;
            }
        *cntOut = cnt;
    }

    void templateBlock(int r, int tx, int ty, int t[15][15][4]) const
    {
        for (int j = -r; j <= r; ++j)
            for (int i = -r; i <= r; ++i) {
                const quint8 *p = pxAt(tx + i, ty + j);
                for (int c = 0; c < 4; ++c)
                    t[j + r][i + r][c] = p[c];
            }
    }

    qint64 mseAt(int r, int px, int py, const bool valid[15][15], const int t[15][15][4]) const
    {
        qint64 s = 0;
        for (int j = -r; j <= r; ++j)
            for (int i = -r; i <= r; ++i) {
                if (!valid[j + r][i + r])
                    continue;
                const quint8 *p = pxAt(px + i, py + j);
                for (int c = 0; c < 4; ++c) {
                    const qint64 d = qint64(p[c]) - t[j + r][i + r][c];
                    s += d * d;
                }
            }
        return s;
    }

    int search(int r, HpCand &rect)
    {
        const int tx = rect.x, ty = rect.y;
        const int x0 = std::max(tx + rect.dx - 0x32, safe1.x0);
        const int y0 = std::max(ty + rect.dy - 0x32, safe1.y0);
        const int x1 = std::min(tx + rect.dx + 0x32, safe1.x1);
        const int y1 = std::min(ty + rect.dy + 0x32, safe1.y1);
        int best = 0x7FFFFFFF;

        bool valid[15][15] = {};
        int t[15][15][4] = {};
        int cnt = 0;
        // 模板的有效性掩码与模板像素与搜索窗口无关，先算一次（随机回退也要用）
        validBlock(r, tx, ty, valid, &cnt);
        templateBlock(r, tx, ty, t);
        if (y0 <= y1 && x0 <= x1) {
            const int nx = x1 - x0 + 1;
            const int ny = y1 - y0 + 1;
            std::vector<qint64> acc(size_t(nx) * size_t(ny), 0);
            for (int j = -r; j <= r; ++j) {
                for (int i = -r; i <= r; ++i) {
                    if (!valid[j + r][i + r])
                        continue;
                    const int *tc = t[j + r][i + r];
                    for (int yy = y0; yy <= y1; ++yy) {
                        const quint8 *sp = pxAt(x0 + i, yy + j);
                        qint64 *a = acc.data() + size_t(yy - y0) * size_t(nx);
                        for (int xx = 0; xx < nx; ++xx) {
                            const quint8 *p = sp + size_t(xx) * 4;
                            const qint64 d0 = qint64(p[0]) - tc[0];
                            const qint64 d1 = qint64(p[1]) - tc[1];
                            const qint64 d2 = qint64(p[2]) - tc[2];
                            const qint64 d3 = qint64(p[3]) - tc[3];
                            a[xx] += d0 * d0 + d1 * d1 + d2 * d2 + d3 * d3;
                        }
                    }
                }
            }
            int f = -1;
            int fv = 0;
            for (int yy = 0; yy < ny && f < 0; ++yy) {
                for (int xx = 0; xx < nx; ++xx) {
                    if ((st(x0 + xx, y0 + yy) & 0xCF) != 0)
                        continue;
                    const int v =
                        cnt > 0 ? int(acc[size_t(yy) * size_t(nx) + size_t(xx)] / cnt) : 0;
                    if (v < 0x11) {
                        f = yy * nx + xx;
                        fv = v;
                        break;
                    }
                }
            }
            if (f >= 0) {
                rect.dx = x0 + f % nx;
                rect.dy = y0 + f / nx;
                return fv;
            }
            // 否则取最小值（**相等时取最后一个**）
            int mn = 0x7FFFFFFF;
            int last = -1;
            for (int yy = 0; yy < ny; ++yy)
                for (int xx = 0; xx < nx; ++xx) {
                    if ((st(x0 + xx, y0 + yy) & 0xCF) != 0)
                        continue;
                    const int v =
                        cnt > 0 ? int(acc[size_t(yy) * size_t(nx) + size_t(xx)] / cnt) : 0;
                    if (v < mn) {
                        mn = v;
                        last = yy * nx + xx;
                    } else if (v == mn) {
                        last = yy * nx + xx;
                    }
                }
            if (mn < 0x7FFFFFFF && last >= 0) {
                rect.dx = x0 + last % nx;
                rect.dy = y0 + last / nx;
                best = mn;
            }
        }
        if (best < 0x81)
            return best;

        const int rx = safe1.x1 - safe1.x0 + 1;
        const int ry = safe1.y1 - safe1.y0 + 1;
        const int nIt = (ry / 7) * (rx / 7);
        for (int it = 0; it < nIt; ++it) {
            const int px = (rx * rand15()) / 32768 + safe1.x0;
            const int py = (ry * rand15()) / 32768 + safe1.y0;
            if ((st(px, py) & 0xCF) != 0)
                continue;
            const qint64 mse = mseAt(r, px, py, valid, t);
            const int vv = cnt > 0 ? int(mse / cnt) : 0;
            if (vv <= best) {
                rect.dx = px;
                rect.dy = py;
                best = vv;
                if (vv < 0x11)
                    return vv;
            }
        }
        return best;
    }

    void fillBlock(int r, const HpCand &rect)
    {
        const int x = rect.x, y = rect.y, dx = rect.dx, dy = rect.dy;
        for (int j = -r; j <= r; ++j)
            for (int k = -r; k <= r; ++k) {
                const int px = x + k, py = y + j;
                const int s = st(px, py);
                if ((s & 0x40) != 0 && (s & 0x0F) != r) {
                    std::memcpy(pxAt(px, py), pxAt(dx + k, dy + j), 4);
                    setst(px, py, quint8((s & 0xF0) | r));
                }
            }
    }

    // FUN_1400224a0
    void copyBlock(int r, int x, int y, int sx, int sy)
    {
        for (int j = -r; j <= r; ++j)
            for (int k = -r; k <= r; ++k) {
                const int px = x + k, py = y + j;
                const int s = st(px, py);
                if ((s & 0x40) != 0 && (s & 0x0F) != r) {
                    std::memcpy(pxAt(px, py), pxAt(sx + k, sy + j), 4);
                    setst(px, py, quint8((s & 0xF0) | r));
                }
            }
    }

    qint64 blockMse(int r, int x, int y, int sx, int sy, int *cntOut) const
    {
        bool valid[15][15] = {};
        int t[15][15][4] = {};
        int cnt = 0;
        validBlock(r, x, y, valid, &cnt);
        templateBlock(r, x, y, t);
        *cntOut = cnt;
        return mseAt(r, sx, sy, valid, t);
    }

    void synth()
    {
        rnd = 1;
        int r = 7;
        while (r >= 1) {
            const size_t n0 = cands.size();
            const HpRect bounds{ r, r, w - 2 - r, h - 2 - r };
            size_t processed = 0;
            while (processed < cands.size()) {
                const size_t live = cands.size();
                hpSort(cands.data(), int(processed), int(cands.size()),
                                int(cands.size() - processed), HpCandLess());
                for (size_t i = processed; i < cands.size(); ++i) {
                    if (!hpPointInRect(bounds, cands[i].x, cands[i].y))
                        continue;
                    const int s = st(cands[i].x, cands[i].y);
                    if ((s & 0x40) == 0 || (s & 0x0F) == r)
                        continue;
                    HpCand rect = cands[i];
                    const int best = search(r, rect);
                    if (best >= 0x7FFFFFFF)
                        continue;
                    rect.key = 0;
                    fillBlock(r, rect);
                    rect.dx -= rect.x;
                    rect.dy -= rect.y;
                    cands[i] = rect;
                    for (size_t k = i; k < cands.size(); ++k) {
                        const HpCand rj = cands[k];
                        const int lx = rect.dx + rj.x;
                        const int ly = rect.dy + rj.y;
                        if (!hpPointInRect(bounds, rj.x, rj.y) || !hpPointInRect(safe1, lx, ly))
                            continue;
                        const int sj = st(rj.x, rj.y);
                        if ((sj & 0x40) == 0 || (sj & 0x0F) == r)
                            continue;
                        if ((st(lx, ly) & 0xCF) != 0)
                            continue;
                        int cnt = 0;
                        const qint64 mse = blockMse(r, rj.x, rj.y, lx, ly, &cnt);
                        if (cnt != 0 && mse / cnt < 0x80) {
                            copyBlock(r, rj.x, rj.y, lx, ly);
                            HpCand nr = rj;
                            nr.key = 0;
                            nr.dx = rect.dx;
                            nr.dy = rect.dy;
                            cands[k] = nr;
                        }
                    }
                }
                if (processed < live) {
                    for (size_t k = processed; k < live; ++k) {
                        const HpCand c = cands[k];
                        if (c.key != 0)
                            continue;
                        const int ux = c.dx, uy = c.dy;
                        auto regExpand = [&](int qx, int qy) {
                            if (reg(qx, qy, r) != 0) {
                                cands.back().dx = ux;
                                cands.back().dy = uy;
                            }
                        };
                        // ⚠️⚠️ 必须是两个循环（见文件头 ③）：先两条竖边，再两条横边
                        for (int t = -r; t < r; ++t) {
                            regExpand(c.x - r - 1, c.y + t);
                            regExpand(c.x + r + 1, c.y + t);
                        }
                        for (int t = -r; t < r; ++t) {
                            regExpand(c.x + t, c.y - r - 1);
                            regExpand(c.x + t, c.y + r + 1);
                        }
                    }
                }
                processed = live;
            }
            cands.resize(n0);
            r /= 2;
        }
    }
};

// 纹理修补(2) 主流程。`bits` = 掩码（1 = 洞），与另外四档同口径。
void fillTexture2(QImage &img, const std::vector<quint8> &bits, int w, int h)
{
    const std::vector<HpRect> rects = hpMaskToHoleRects(bits, w, h);
    if (rects.empty())
        return;
    HpEng e;
    e.w = w;
    e.h = h;
    e.init(img, rects);
    (void)e.prep();
    e.flood();
    const std::vector<HpPt> seeds = e.seeds;
    for (const HpPt &s : seeds)
        e.growRegion(s.x, s.y);
    e.synth();
    e.store(img);
}

} // namespace detail
} // namespace algo
