#include "features/mosaic/Mosaic.h"
#include "features/mosaic/MosaicInternal.h"
#include "core/io/FileScan.h"
#include "core/io/ImageIO.h"
#include <QColor>
#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QFuture>
#include <QHash>
#include <QMap>
#include <QPainter>
#include <QPair>
#include <QRandomGenerator>
#include <QRegion>
#include <QSemaphore>
#include <QSet>
#include <QSharedPointer>
#include <QThread>
#include <QTransform>
#include <QtConcurrent>
#include <QVector>
#include <algorithm>
#include <cmath>
#include <limits>

namespace algo {


// 原版手册 pp.33-39「Irregular Mosaics」：连通同色区域 = 一块镶元；白色 = 背景（边框色填）；
QVector<MaskRegion> analyzeMask(const QImage &mask, const QSize &output, int minArea)
{
    QVector<MaskRegion> regions;
    if (mask.isNull() || output.isEmpty())
        return regions;

    QSize work = output;
    if (work.width() > kMaxWorkEdge) {
        work.setHeight(qMax(1, qRound(double(work.height()) * kMaxWorkEdge / work.width())));
        work.setWidth(kMaxWorkEdge);
    }
    if (work.isEmpty())
        return regions;

    // 缩到工作分辨率并拍平成连续内存（比反复 constScanLine 快）；
    // KeepAspectRatioByExpanding + 居中裁剪，与 outputSize() 蒙板模式「裁到源图宽高比」口径一致。
    QImage small = mask.scaled(work, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
    if (small.width() > work.width() || small.height() > work.height()) {
        small = small.copy(QRect((small.width() - work.width()) / 2,
                                 (small.height() - work.height()) / 2,
                                 work.width(), work.height()));
    }
    small = small.convertToFormat(QImage::Format_RGB32);
    const int W = small.width(), H = small.height();
    if (W < 2 || H < 2)
        return regions;
    const int N = W * H;
    QVector<QRgb> pix(N);
    for (int y = 0; y < H; ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(small.constScanLine(y));
        std::copy(line, line + W, pix.begin() + y * W);
    }

    // 量化键：每通道 16 级 —— JPEG 噪点量化后同一块区域才落同一个键，否则会被切成几十个碎片。
    constexpr int kQ = 16;
    QVector<int> key(N);
    for (int i = 0; i < N; ++i) {
        const QRgb p = pix[i];
        key[i] = (qRed(p) / kQ) * 256 + (qGreen(p) / kQ) * 16 + (qBlue(p) / kQ);
    }

    struct Comp {
        QRect bounds;
        qint64 rs = 0, gs = 0, bs = 0, n = 0;
        bool white = false;
        bool black = false;
        bool valid = false;
        int ar = 0, ag = 0, ab = 0;
    };
    QVector<int> label(N, -1);
    QVector<Comp> comps;
    QVector<int> stack;
    stack.reserve(4096);

    for (int seed = 0; seed < N; ++seed) {
        if (label[seed] >= 0)
            continue;
        const int id = comps.size();
        const int k = key[seed];
        Comp c;
        int minx = W, maxx = -1, miny = H, maxy = -1;
        stack.clear();
        stack << seed;
        label[seed] = id;
        while (!stack.isEmpty()) {
            const int p = stack.takeLast();
            const int x = p % W, y = p / W;
            const QRgb px = pix[p];
            c.rs += qRed(px);
            c.gs += qGreen(px);
            c.bs += qBlue(px);
            ++c.n;
            if (x < minx) minx = x;
            if (x > maxx) maxx = x;
            if (y < miny) miny = y;
            if (y > maxy) maxy = y;
            if (x > 0 && label[p - 1] < 0 && key[p - 1] == k) {
                label[p - 1] = id;
                stack << (p - 1);
            }
            if (x + 1 < W && label[p + 1] < 0 && key[p + 1] == k) {
                label[p + 1] = id;
                stack << (p + 1);
            }
            if (y > 0 && label[p - W] < 0 && key[p - W] == k) {
                label[p - W] = id;
                stack << (p - W);
            }
            if (y + 1 < H && label[p + W] < 0 && key[p + W] == k) {
                label[p + W] = id;
                stack << (p + W);
            }
        }
        if (maxx < 0)
            continue;
        c.bounds = QRect(minx, miny, maxx - minx + 1, maxy - miny + 1);
        c.ar = int(c.rs / qMax<qint64>(1, c.n));
        c.ag = int(c.gs / qMax<qint64>(1, c.n));
        c.ab = int(c.bs / qMax<qint64>(1, c.n));
        c.white = (c.ar > 224 && c.ag > 224 && c.ab > 224);
        c.black = (c.ar < 40 && c.ag < 40 && c.ab < 40);
        c.valid = !c.white && !c.black && (c.n >= qMax(1, minArea));
        comps << c;
    }
    if (comps.isEmpty())
        return regions;

    QVector<int> queue;
    queue.reserve(qMin(N, N / 4 + 16));
    for (int i = 0; i < N; ++i) {
        const int id = label[i];
        if (id >= 0 && comps[id].valid)
            queue << i;
    }
    for (int qi = 0; qi < queue.size(); ++qi) {
        const int p = queue[qi];
        const int id = label[p];
        const int x = p % W, y = p / W;
        const auto adopt = [&](int q) {
            const int qid = label[q];
            if (qid < 0)
                return;
            if (comps[qid].valid || comps[qid].white)
                return;
            label[q] = id;
            queue << q;
        };
        if (x > 0)
            adopt(p - 1);
        if (x + 1 < W)
            adopt(p + 1);
        if (y > 0)
            adopt(p - W);
        if (y + 1 < H)
            adopt(p + W);
    }

    QVector<QRect> bounds(comps.size(), QRect());
    QVector<QVector<QRect>> runs(comps.size());
    for (int y = 0; y < H; ++y) {
        int x = 0;
        const int row = y * W;
        while (x < W) {
            const int id = label[row + x];
            if (id < 0 || !comps[id].valid) {
                ++x;
                continue;
            }
            int x1 = x;
            while (x1 + 1 < W && label[row + x1 + 1] == id)
                ++x1;
            const QRect r(x, y, x1 - x + 1, 1);
            runs[id] << r;
            bounds[id] = bounds[id].isNull() ? r : bounds[id].united(r);
            x = x1 + 1;
        }
    }

    QTransform t;
    t.scale(double(output.width()) / W, double(output.height()) / H);
    for (int id = 0; id < comps.size(); ++id) {
        if (!comps[id].valid || bounds[id].isNull() || runs[id].isEmpty())
            continue;
        MaskRegion reg;
        reg.bounds = t.mapRect(bounds[id]);
        reg.shape.setRects(runs[id].constData(), runs[id].size());
        reg.shape = t.map(reg.shape);
        reg.color = QColor(comps[id].ar, comps[id].ag, comps[id].ab);
        regions << reg;
    }
    return regions;
}


namespace {

struct Cell {
    QRect r;
    bool portrait = false;
    QRegion shape;

    // 显式构造函数：两处调用点只给 r/portrait，走聚合初始化会触发
    Cell(const QRect &rect, bool isPortrait, const QRegion &sh = {})
        : r(rect), portrait(isPortrait), shape(sh) {}
};

// 位置优先级 0..1，越大这一区域越该拿到好镶元
double areaPriority(TilePriorityArea area, double nx, double ny)
{
    const double dx = (nx - 0.5) * 2.0;
    const double dy = (ny - 0.5) * 2.0;
    const double d = qBound(0.0, std::sqrt(dx * dx + dy * dy) / 1.4142, 1.0);
    switch (area) {
    case TilePriorityArea::CenterWide: return 1.0 - d;
    case TilePriorityArea::CenterStrong: return std::pow(1.0 - d, 2.0);
    case TilePriorityArea::CenterSmall: return d < 0.35 ? 1.0 : 1.0 - d;  // 只有很小的中心区
    case TilePriorityArea::Edge: return d;
    case TilePriorityArea::All: return 1.0;
    case TilePriorityArea::None: return 0.5;
    }
    return 0.5;
}

// 规划画布上的镶元格子（**画布坐标**）。buildMosaic 与 planGridLines（预览「布局框架」）共用
QVector<Cell> planCellList(const MosaicParams &params, const QSize &out, const QImage &mask)
{
    QVector<Cell> cells;

    // 蒙板模式：一块同色区域 = 一块镶元，Tile Size / Pattern / ½·¼ 细分全部忽略（原版手册同此）。
    if (params.sizeUnit == LenUnit::MaskFile) {
        QImage maskImg = mask;
        if (maskImg.isNull() && !params.maskPath.isEmpty())
            maskImg = algo::loadImage(params.maskPath);
        if (maskImg.isNull())
            return cells;
        const QVector<MaskRegion> regs = analyzeMask(maskImg, out, 24);
        cells.reserve(regs.size());
        for (const MaskRegion &reg : regs)
            cells << Cell{reg.bounds, reg.bounds.height() > reg.bounds.width(), reg.shape};
        return cells;
    }

    const QSize tile = params.tilePixelSize();
    if (out.isEmpty() || tile.isEmpty())
        return cells;

    const int tw = qMax(2, tile.width());
    const int th = qMax(2, tile.height());
    const PatternDef &pd = patternDef(params.pattern);
    const int rowSpan = qMax(1, pd.rowSpan);

    // 画布中心 —— 只给花式的**兜底条带**排布用（斜排那支锚在画布原点，不用中心）
    const double cx = double(out.width()) / 2.0;
    const double cy = double(out.height()) / 2.0;

    if (pd.kind == 3) {
        // 花式（N横 M竖）：竖版沿斜线成串走位、横版嵌空隙；每 N 横框后跟 M 竖框、只用基准矩形及其
        // ⚠️ 斜排只对 **pu == qu + 1**（4:3/3:2）闭合 —— 16:9、1:1 无等差路链，硬走必漏铺 + 交叠，落到兜底条带。
        const QPair<int, int> pc = parquetCounts(params.pattern);
        const int nLand = pc.first;
        const int nPort = pc.second;
        // 格线一律 lround：相邻格取同一「偏移 + 整数格点」，夹到画布后边界重合，不因取整露缝/交叠。
        auto clampX = [&](double x) { return qBound(0, int(std::lround(x)), out.width()); };
        auto clampY = [&](double y) { return qBound(0, int(std::lround(y)), out.height()); };

        int pu = 4, qu = 3;
        tileAspectUnits(params.tileAspect, pu, qu);
        const bool transposed = (nLand == 1 && nPort > 1);
        const int nGroup = transposed ? nPort : nLand;
        // 斜排对任意 N:M 都闭合，但对宽高比挑：只有 pu == qu+1（4:3/3:2）才有可用路链（判据与 UI 提示共用）。
        const bool diagonal = parquetUsesDiagonal(params.pattern, params.tileAspect);

        if (diagonal) {
            // ── 格点：参考软件 4:3 成品 MaskFile.bmp 逐块量定（每块唯一颜色 ⇒ 颜色数==块数，误差 ≤0.05 格，五张实测逐块对上）。
            //    横版（恒 4×3 单位）正放 r ∈ {0,pu,…}、转置 r==0；竖版（恒 3×4）正放 r==Px−qu、转置 r∈{qu+k·pu}
            // ⚠️⚠️ 锚点在**画布原点**不是画布中心 —— 中心起排相位差 qu/2 格，预览格和成品完全对不上。
            const double Ux = transposed ? double(th) / qu : double(tw) / pu;
            const double Vy = transposed ? double(tw) / pu : double(th) / qu;
            const double e1 = transposed ? double(out.height()) / Vy : double(out.width()) / Ux;
            const double e2 = transposed ? double(out.width()) / Ux : double(out.height()) / Vy;
            const qint64 Px = qint64(qu) * pu * (nGroup + 1);
            const qint64 march = qint64(nGroup) * pu + qu;

            // 屏幕上：横版恒 4×3 单位、竖版恒 3×4 单位；在花式坐标 (c1, c2) 下两个分量随转置互换
            const int d1H = transposed ? qu : pu;
            const int d2H = transposed ? pu : qu;
            const int d1V = d2H;
            const int d2V = d1H;
            const int nResH = transposed ? 1 : nGroup;
            const int nResV = transposed ? nGroup : 1;

            const qint64 c2Min = -qint64(qMax(pu, qu)) - 1;
            const qint64 c2Max = qint64(std::ceil(e2)) + 1;
            for (qint64 c2 = c2Min; c2 <= c2Max; ++c2) {
                for (int side = 0; side < 2; ++side) {
                    const bool portrait = (side == 1);
                    const int d1 = portrait ? d1V : d1H;
                    const int d2 = portrait ? d2V : d2H;
                    if (c2 + d2 <= 0 || c2 >= e2)
                        continue;
                    const int nRes = portrait ? nResV : nResH;
                    for (int j = 0; j < nRes; ++j) {
                        const qint64 res = portrait
                            ? (transposed ? qint64(qu) + qint64(j) * pu : Px - qu)
                            : (transposed ? 0 : qint64(j) * pu);
                        const qint64 base = ((res - march * c2) % Px + Px) % Px;
                        for (qint64 c1 = base - Px; c1 <= e1; c1 += Px) {
                            if (c1 + d1 <= 0)
                                continue;
                            const double sx = transposed ? double(c2) : double(c1);
                            const double sy = transposed ? double(c1) : double(c2);
                            const int dxu = transposed ? d2 : d1;
                            const int dyu = transposed ? d1 : d2;
                            // ⚠️ 下界夹到 width/height（**不是** width−1）：端点列块要保留（块数才对上），
                            //    夹成 W 后宽 0 —— 既不交叠也不漏铺；夹成 W−1 会造 1 px 碎块压在邻块上。
                            const int x0 = qBound(0, int(std::lround(sx * Ux)), out.width());
                            const int x1 = qBound(x0, int(std::lround((sx + dxu) * Ux)), out.width());
                            const int y0 = qBound(0, int(std::lround(sy * Vy)), out.height());
                            const int y1 = qBound(y0, int(std::lround((sy + dyu) * Vy)), out.height());
                            cells << Cell{QRect(x0, y0, x1 - x0, y1 - y0), portrait};
                        }
                    }
                }
            }
        } else {
            // 兜底（斜排无解的样式/宽高比）：**竖版排成竖直条带，横版在剩下宽度里铺砖**。
            // 竖版比横版行高出 tw−th，多出部分必须还是竖版（同一条 th 宽的列上下相接）；对任意宽高比都成立。
            const double groupW = nLand * double(tw) + nPort * double(th);
            const double xOrg = cx - tw / 2.0;                       // 中心方框的左边界
            const double yLand = cy - th / 2.0;
            // 竖版行的基准顶边：让竖版块**底边**落在最近的横版行下边界上（「竖起来、底部持平」）。
            // ⚠️ 只有 tw 是 th 整数倍时**每一块**都持平（4:3 互质约每 3 块 1 块）；三条件同时成立必须整数比宽高比。
            const double rowBottom = yLand + th * std::round((cy - yLand) / th);
            const double yPort = rowBottom - tw;

            const int gMin = int(std::floor((0.0 - xOrg) / groupW)) - 1;
            const int gMax = int(std::ceil((out.width() - xOrg) / groupW)) + 1;
            for (int g = gMin; g <= gMax; ++g) {
                const double gx = xOrg + g * groupW;
                for (int i = 0; i < nLand; ++i) {
                    const int xa = clampX(gx + i * double(tw));
                    const int xb = clampX(gx + (i + 1) * double(tw));
                    if (xb - xa < 2)
                        continue;
                    const int kMin = int(std::floor((0.0 - yLand) / th)) - 1;
                    const int kMax = int(std::ceil((out.height() - yLand) / th)) + 1;
                    for (int k = kMin; k <= kMax; ++k) {
                        const int ya = clampY(yLand + k * double(th));
                        const int yb = clampY(yLand + (k + 1) * double(th));
                        if (yb - ya < 2)
                            continue;
                        cells << Cell{QRect(xa, ya, xb - xa, yb - ya), false};
                    }
                }
                // 竖版列：th × tw，同一条 th 宽的列里上下相接
                for (int j = 0; j < nPort; ++j) {
                    const int xa = clampX(gx + nLand * double(tw) + j * double(th));
                    const int xb = clampX(gx + nLand * double(tw) + (j + 1) * double(th));
                    if (xb - xa < 2)
                        continue;
                    const int mMin = int(std::floor((0.0 - yPort) / tw)) - 1;
                    const int mMax = int(std::ceil((out.height() - yPort) / tw)) + 1;
                    for (int m = mMin; m <= mMax; ++m) {
                        const int ya = clampY(yPort + m * double(tw));
                        const int yb = clampY(yPort + (m + 1) * double(tw));
                        if (yb - ya < 2)
                            continue;
                        cells << Cell{QRect(xa, ya, xb - xa, yb - ya), true};
                    }
                }
            }
        }
    } else {
        // 规则条带族（横版 / 横版(N行) / 竖版 / 竖版(N行) / 混合 / 混合2）：画布切成横向**条带**，每带一行，从**顶部**起。
        // 「（N行）」= **错缝循环长度**，第 r 条带首缝在 (r mod N)·cw/N；混合2 是奇数号带左移半格 (r mod 2)·cw/2，别统一。
        // ⚠️ 竖版带**不是「把横版格拉高」**—— 那样列数差 A 倍、块形也不是基准矩形（混合问题最突出）。
        const QPair<int, int> cyc = pd.kind >= 4 ? mixedBandCycle(params.pattern)
                                                 : qMakePair(1, 0);
        const int clen = qMax(1, cyc.first + cyc.second);
        auto bandPortrait = [&](int i) {
            if (pd.kind == 1) return true;
            if (pd.kind >= 4) return (i % clen) >= cyc.first;
            return false;
        };
        auto bandShift = [&](int i, double bw) {
            if (pd.kind == 5) return (i & 1) != 0 ? bw / 2.0 : 0.0;
            if (pd.kind >= 4) return 0.0;
            // 第 r 条带格线**右移** d = (r mod N)·cw/N（0 号带与画布左缘对齐）；bandCells 用左移，
            const double d = double(i % rowSpan) * bw / rowSpan;
            return d > 0.5 ? bw - d : 0.0;
        };
        // 带内格线：**按整数镶元尺寸从 0 累加**，最后一块裁到画布右边缘 —— 原版做法。
        // ⚠️ 别用「列数 = round(W/cw) 再均分 cw」：每块宽变实数（4876/62 = 78.6，原版 79）、62 列累积差 24 px（MaskFile 量过）。
        auto bandCells = [&](int y0, int y1, int cw, bool portrait, double shift) {
            const int W = out.width();
            for (double x = -shift; x < W - 0.5; x += cw) {
                const int xa = qBound(0, int(std::lround(x)), W - 1);
                const int xb = qBound(xa + 1, int(std::lround(x + cw)), W);
                cells << Cell{QRect(xa, y0, xb - xa, y1 - y0), portrait};
            }
        };
        // 带高/格宽一律用**取整后的镶元像素尺寸**：横版带格 tw×th、带高 th；竖版带格转 90°、格宽 th、带高 tw。
        // ⚠️ 竖版带排 **ceil(W/th)** 列（4876/79 = 61.7 → 62 列末列裁小），不是 round(W/(tw/A)) = 61（信息面板证实）。
        const int cwL = tw;
        const int cwP = tile.height();
        const int bhL = tile.height();
        const int bhP = tw;
        struct Band { int y0; int y1; int cw; bool portrait; };
        QVector<Band> bands;
        // 带从画布**顶部**起排，按整数带高往下累加，**末带裁到画布下边缘**。
        // ⚠️ 末带哪怕只剩 2 px 也要留（MaskFile 实证）——「残带丢掉、余量摊前带」是错的；横/竖版族画布本是带高整数倍（mosaicMetrics ④⑤）。
        {
            int y = 0;
            for (int i = 0; y < out.height(); ++i) {
                const bool portrait = bandPortrait(i);
                const int bh = portrait ? bhP : bhL;
                const int y0 = y;
                const int y1 = qMin(y + bh, out.height());
                y += bh;
                if (y1 <= y0)
                    break;
                bands << Band{y0, y1, portrait ? cwP : cwL, portrait};
            }
        }
        for (int i = 0; i < bands.size(); ++i) {
            const Band &b = bands[i];
            bandCells(b.y0, b.y1, b.cw, b.portrait, bandShift(i, b.cw));
        }
    }

    {
        QRandomGenerator rng(params.seed);
        const int qp = qBound(0, params.quarterTilePercent, 100);
        const int hp = qBound(0, params.halfTilePercent, 100);
        QVector<Cell> split;
        split.reserve(cells.size() * 2);
        for (const Cell &cell : cells) {
            const int roll = int(rng.bounded(100));
            const QRect &f = cell.r;
            if (qp > 0 && roll < qp) {
                const int mx = f.x() + f.width() / 2;
                const int my = f.y() + f.height() / 2;
                split << Cell{QRect(f.x(), f.y(), mx - f.x(), my - f.y()), cell.portrait};
                split << Cell{QRect(mx, f.y(), f.right() + 1 - mx, my - f.y()), cell.portrait};
                split << Cell{QRect(f.x(), my, mx - f.x(), f.bottom() + 1 - my), cell.portrait};
                split << Cell{QRect(mx, my, f.right() + 1 - mx, f.bottom() + 1 - my),
                              cell.portrait};
            } else if (hp > 0 && roll < qp + hp) {
                const int mx = f.x() + f.width() / 2;
                split << Cell{QRect(f.x(), f.y(), mx - f.x(), f.height()), cell.portrait};
                split << Cell{QRect(mx, f.y(), f.right() + 1 - mx, f.height()), cell.portrait};
            } else {
                split << cell;
            }
        }
        cells = split;
    }

    return cells;
}

} // namespace

// 叠加层肯枚举的格子数上限。40 万块 ≈ 枚举 40 ms + 去重 190 ms；再密下去每块不足 1 px，画了也看不出来。
constexpr qint64 kMaxOverlayCells = 400000;

// 布局框架：把规划出的格子转成「去重后的格线」（画布坐标）；去重 = 相邻格共边只出现一次
//    整段相等判不出来 ⇒ 同一条线画两遍，半透明笔叠出「线条粗细不一」。
QVector<QLineF> planGridLines(const MosaicParams &params, const QSize &out,
                              const QImage &mask, int maxLines)
{
    QVector<QLineF> lines;
    if (out.isEmpty() || maxLines <= 0)
        return lines;

    const QSize tile = params.tilePixelSize();
    if (params.sizeUnit != LenUnit::MaskFile && !tile.isEmpty()) {
        const qint64 cols = std::ceil(out.width() / double(tile.width()));
        const qint64 rows = std::ceil(out.height() / double(tile.height()));
        if (cols * rows > kMaxOverlayCells)
            return lines;
    }

    const QVector<Cell> cells = planCellList(params, out, mask);
    // 格子密到画布上分辨不出（预览最长边才 2400 px）就别画了 —— 只是一片黑还拖慢重绘。
    if (cells.isEmpty() || cells.size() > kMaxOverlayCells)
        return lines;

    QMap<QPair<int, int>, QVector<QPair<int, int>>> segs;
    for (const Cell &c : cells) {
        const QRect &r = c.r;
        if (r.isEmpty())
            continue;
        const int x0 = r.left();
        const int x1 = r.right() + 1;   // 右/下边界用「排他」坐标，相邻格子才共边
        const int y0 = r.top();
        const int y1 = r.bottom() + 1;
        segs[qMakePair(1, y0)] << qMakePair(x0, x1);
        segs[qMakePair(1, y1)] << qMakePair(x0, x1);
        segs[qMakePair(0, x0)] << qMakePair(y0, y1);
        segs[qMakePair(0, x1)] << qMakePair(y0, y1);
    }

    // 每组先把区间并起来（去重），再交给抽稀：并集后的段数才是真正要画的数量。
    struct Group {
        bool horiz = false;
        int coord = 0;
        QVector<QPair<int, int>> iv;
    };
    QVector<Group> groups;
    groups.reserve(segs.size());
    qint64 total = 0;
    for (auto it = segs.cbegin(); it != segs.cend(); ++it) {
        Group g;
        g.horiz = it.key().first == 1;
        g.coord = it.key().second;
        QVector<QPair<int, int>> v = it.value();
        std::sort(v.begin(), v.end());
        const auto flush = [&](int a, int b) {
            if (b > a)
                g.iv << qMakePair(a, b);
        };
        int a = v.first().first, b = v.first().second;
        for (const QPair<int, int> &s : std::as_const(v)) {
            if (s.first > b) {
                flush(a, b);
                a = s.first;
                b = s.second;
            } else if (s.second > b) {
                b = s.second;
            }
        }
        flush(a, b);
        total += g.iv.size();
        groups << g;
    }

    // 抽稀档：同方向每 step 条坐标画 1 条（QMap 按坐标序，所以取到的正是均匀采样）。
    // 横竖共用同一个 step，抽稀后的框架比例仍和真排布一致。
    const qint64 step = total > maxLines ? (total + maxLines - 1) / maxLines : 1;
    lines.reserve(int(std::min<qint64>(total, qint64(maxLines) + 1)));
    qint64 seen[2] = {0, 0};
    for (const Group &g : groups) {
        const int dir = g.horiz ? 1 : 0;
        if (seen[dir]++ % step != 0)
            continue;
        for (const QPair<int, int> &s : g.iv)
            lines << (g.horiz ? QLineF(s.first, g.coord, s.second, g.coord)
                              : QLineF(g.coord, s.first, g.coord, s.second));
    }
    return lines;
}

QVector<MosaicCell> planCells(const MosaicParams &params, const QSize &out, const QImage &mask)
{
    const QVector<Cell> cs = planCellList(params, out, mask);
    QVector<MosaicCell> res;
    res.reserve(cs.size());
    for (const Cell &c : cs)
        res << MosaicCell{c.r, c.portrait};
    return res;
}

MosaicResult buildMosaic(const QImage &source, const MosaicLibrary &lib,
                         const MosaicParams &params,
                         const std::function<bool(int, int)> &progress,
                         const std::function<bool()> &cancel,
                         const QImage &mask)
{
    MosaicResult res;
    if (source.isNull()) {
        res.error = QCoreApplication::translate("Mosaic", "源图为空");
        return res;
    }
    if (lib.count() <= 0) {
        res.error = QCoreApplication::translate("Mosaic", "素材库为空");
        return res;
    }

    const bool maskMode = (params.sizeUnit == LenUnit::MaskFile);
    QImage maskImg = mask;
    if (maskMode && maskImg.isNull() && !params.maskPath.isEmpty())
        maskImg = algo::loadImage(params.maskPath);
    if (maskMode && maskImg.isNull()) {
        res.error = QCoreApplication::translate("Mosaic", "蒙板图为空，请先在「画布尺寸」里选择蒙板图");
        return res;
    }

    const QSize out = params.outputSize();
    // 几何一律由**当前参数**推导，不用 lib.tileSize()：库的镶元尺寸只是「载入时预缩到多大」，
    const QSize tile = params.tilePixelSize();
    if (out.isEmpty() || tile.isEmpty()) {
        res.error = QCoreApplication::translate("Mosaic", "尺寸参数无效");
        return res;
    }

    const qint64 cols = qMax<qint64>(1, out.width() / qMax(1, tile.width()));
    const qint64 rows = qMax<qint64>(1, out.height() / qMax(1, tile.height()));

    // 规划逻辑与「预览图上的布局框架」共用 planCellList()，两边不会走偏。
    if (params.sizeUnit != LenUnit::MaskFile && !tile.isEmpty()) {
        const qint64 estCols = std::ceil(out.width() / double(tile.width()));
        const qint64 estRows = std::ceil(out.height() / double(tile.height()));
        if (estCols * estRows > kMaxOverlayCells) {
            res.error = QCoreApplication::translate("Mosaic", "色块数量超出上限（%1 块），请加大镶元尺寸或缩小画布")
                            .arg(kMaxOverlayCells);
            return res;
        }
    }
    QVector<Cell> cells = planCellList(params, out, maskImg);
    if (maskMode && cells.isEmpty()) {
        res.error = QCoreApplication::translate("Mosaic", "蒙板里没有可用的色块（全白或全黑？）");
        return res;
    }
    if (qint64(cells.size()) > kMaxOverlayCells) {
        res.error = QCoreApplication::translate("Mosaic", "色块数量超出上限（%1 块），请加大镶元尺寸或缩小画布")
                        .arg(kMaxOverlayCells);
        return res;
    }
    res.cells = cells.size();

    QSize work = out;
    if (work.width() > kMaxWorkEdge) {
        work.setHeight(qMax(1, qRound(double(work.height()) * kMaxWorkEdge / work.width())));
        work.setWidth(kMaxWorkEdge);
    }
    const QImage src = source.scaled(work, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                           .convertToFormat(QImage::Format_RGB32);

    const QVector<int> variants = mosaicEnabledVariants(params);
    const int tileCount = lib.count();
    const QVector<MosaicTileSource> &tiles = lib.tiles();

    // RGB 通道权值：权值开方后乘进两侧特征 → 平方距离自然带权；只在非等权时才算。
    // 等权时用单位权数组，保证距离函数拿到的 w 永远非空。
    const float unitW[3] = {1.f, 1.f, 1.f};
    float w[3] = {1.f, 1.f, 1.f};
    const bool weighted = (params.weightRed != params.weightGreen)
                          || (params.weightGreen != params.weightBlue);
    if (weighted) {
        w[0] = std::sqrt(qMax(0, params.weightRed) / 100.0f + 0.01f);
        w[1] = std::sqrt(qMax(0, params.weightGreen) / 100.0f + 0.01f);
        w[2] = std::sqrt(qMax(0, params.weightBlue) / 100.0f + 0.01f);
    }
    const float *wp = weighted ? w : unitW;

    auto scaleFeature = [&](QVector<float> f) {
        if (!weighted)
            return f;
        for (int i = 0; i + 2 < f.size(); i += 3) {
            f[i] *= wp[0];
            f[i + 1] *= wp[1];
            f[i + 2] *= wp[2];
        }
        return f;
    };

    int shortlist = imageDetailShortlist(params.imageDetail);
    if (params.mediumDetail >= 0 && params.mediumDetail <= 100) {
        shortlist = qMax(1, int(std::lround(tileCount * params.mediumDetail / 100.0)));
    }
    shortlist = qMin(shortlist, tileCount);

    double colorWeight = 1.0;
    switch (params.imageCompare) {
    case ImageCompare::Stronger: colorWeight = 2.0; break;
    case ImageCompare::Best: colorWeight = 1.0; break;
    case ImageCompare::Weaker: colorWeight = 0.4; break;
    }

    QImage canvas(out, QImage::Format_RGB32);
    // 上限守卫只挡参数，分配仍可能失败（内存不足）：null 画布会让 QPainter 起不来，
    // 循环照样逐格 scaled() 白跑几小时，最后两处收尾分支都进不去、界面零反馈。
    if (canvas.isNull()) {
        res.error = QCoreApplication::translate("Mosaic", "画布内存分配失败，请缩小输出尺寸");
        return res;
    }
    // 蒙板模式下白色区域 = 背景，不铺镶元，成品里由「边框颜色」填上（原版手册：the white will be
    // replaced with the Border color）。原版没有「无边框」这一项、默认边框色就是黑色，直接取当前边框色。
    QColor bg = Qt::white;
    if (maskMode)
        bg = borderColorResolved(params);
    canvas.fill(bg);
    QPainter painter(&canvas);
    // 镶元边框：BorderSize 按 BorderSizeUnit 换算成像素。
    // 「无边框」= BorderSizeWidth = 0（原版「边框尺寸」下拉的第一项），所以只看尺寸。
    int borderPx = 0;
    if (params.borderSize > 0.0) {
        double px = params.borderSize;
        if (params.borderUnit != LenUnit::Pixel) {
            const double cm = lenToCm(params.borderSize, params.borderUnit);
            px = cm / 2.54 * params.resolution;
        }
        borderPx = qMax(1, int(std::lround(px)));
        painter.setPen(QPen(borderColorResolved(params), borderPx));
        painter.setBrush(Qt::NoBrush);
    }

    // 原版手册 p.18 只给性质。High Quality（默认档）：每格先算候选清单并缓存（内存换质量），按「最好
    // ⚠️ 两档**打分函数完全相同**（都走 scoreOf），差别只在「谁先挑、能不能回头」。
    const bool customVariants = (params.processing == MosaicProcessing::CustomVariants);
    const bool highQuality = (params.processing != MosaicProcessing::Faster);

    // 复用约束的**计数单位**：CustomVariants 下「同一个名字的变体」算同一张图；其余档位每个
    QVector<int> unitOf(tileCount);
    int unitCount = tileCount;
    if (customVariants && tileCount > 0) {
        QHash<QString, int> gid;
        gid.reserve(tileCount);
        unitCount = 0;
        for (int t = 0; t < tileCount; ++t) {
            const QString key = tiles[t].groupKey.isEmpty() ? tiles[t].path : tiles[t].groupKey;
            auto it = gid.find(key);
            if (it == gid.end())
                it = gid.insert(key, unitCount++);
            unitOf[t] = it.value();
        }
    } else {
        for (int t = 0; t < tileCount; ++t)
            unitOf[t] = t;
    }
    QVector<int> unitRep(unitCount, -1);
    // 每个「图」包含哪些文件。非 CustomVariants 下就是 `{t}` 自己，所以下面
    // consider() 的分组扫描会自动退化成「只看这一张」，两档走同一条代码。
    QVector<QVector<int>> unitFiles(unitCount);
    for (int t = 0; t < tileCount; ++t) {
        if (unitRep[unitOf[t]] < 0)
            unitRep[unitOf[t]] = t;
        unitFiles[unitOf[t]] << t;
    }

    // 打分：特征项主判据，颜色项细化（0.15 微调）；竖版格子优先 90/270 旋转（否则压扁），×1.6 惩罚。
    // ⚠️ 用到打分的三处（Faster consider / High Quality 稀缺度 / 预选清单）必须都走这一个函数。
    auto scoreOf = [&](const QVector<float> &cf, const float cavg[3], int t, int v,
                       bool portraitCell) {
        const double pen = (variantSwapsOrientation(v) != portraitCell) ? 1.6 : 1.0;
        return float((featureDist2(cf, tiles[t].variantFeature[v], wp)
                      + colorDist2(cavg, tiles[t].avg, wp) * 0.15 * colorWeight)
                     * pen);
    };

    QVector<int> useCount(unitCount, 0);
    QVector<QVector<QPoint>> usedAt(unitCount);
    QVector<QPair<float, int>> scored(tileCount);
    QVector<bool> usedOnce(unitCount, false);
    int unusedLeft = params.useAllImages ? unitCount : 0;
    const double shiftFactor = qBound(0, params.colorChange, 100) / 100.0
                               * colorPriorityScale(params.colorPriority);

    QVector<int> order(tileCount);
    for (int i = 0; i < tileCount; ++i)
        order[i] = i;
    switch (params.tileOrder) {
    case TileOrder::Folder:
        // 目录遍历的原始返回次序。库里是按文件名排的，所以要靠载入时记下的 scanSeq 还原。
        std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
            return tiles[a].scanSeq < tiles[b].scanSeq;
        });
        break;
    case TileOrder::Sequential:
        break;
    case TileOrder::SequentialDate:
        // 按修改时间，新的在前；同一时间戳的保持文件名次序（stable_sort 保证）
        std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
            return tiles[a].mtimeMs > tiles[b].mtimeMs;
        });
        break;
    case TileOrder::Random: {
        QRandomGenerator rng(params.seed);
        for (int i = tileCount - 1; i > 0; --i)
            std::swap(order[i], order[int(rng.bounded(i + 1))]);
        break;
    }
    }

    // 素材数 ≤ 格子数时「每张都用上」才兑现：按 order 依次占用均匀分布格子（原版取舍）；素材更多时退化成「塞颜色最近的未用素材」。
    // ⚠️ 按**图**（unitCount）判断：CustomVariants 下同一张图的变体只算一张，否则会被变体数骗过。
    const bool coverAll = params.useAllImages && unitCount > 0 && unitCount <= cells.size();
    const int coverStride = coverAll ? qMax(1, int(cells.size() / unitCount)) : 0;
    int coverNext = 0;

    QVector<int> unitOrder;
    unitOrder.reserve(unitCount);
    {
        QVector<bool> seen(unitCount, false);
        for (int k = 0; k < tileCount; ++k) {
            const int u = unitOf[order[k]];
            if (!seen[u]) {
                seen[u] = true;
                unitOrder << u;
            }
        }
    }

    // 粗筛保留数（全局上限；逐格还会按「位置优先级」再收放一次）
    const int keep = qMin(shortlist, tileCount);

    auto cellFeature = [&](int ci, QVector<float> &cf, float cavg[3]) {
        cf = scaleFeature(readFeature(src.copy(mapRect(cells[ci].r, out, work))));
        avgOf(cf, cavg);
    };
    // 本格实际参与精排的候选数：位置优先级 → 中心 / 边缘区域放宽或收紧
    auto localKeepFor = [&](const QRect &cell) {
        const double pr = areaPriority(params.tileArea,
                                       double(cell.center().x()) / qMax(1, out.width()),
                                       double(cell.center().y()) / qMax(1, out.height()));
        return qBound(1, int(std::lround(keep * (0.6 + 0.8 * pr))), tileCount);
    };
    // 按平均色粗筛出前 n 张素材，按颜色距离升序写进 shortOut
    auto shortlistOf = [&](const float cavg[3], int n, QVector<int> &shortOut) {
        for (int t = 0; t < tileCount; ++t)
            scored[t] = {colorDist2(cavg, tiles[t].avg, wp), t};
        const int k = qMin(n, tileCount);
        std::partial_sort(scored.begin(), scored.begin() + k, scored.end());
        shortOut.resize(k);
        for (int i = 0; i < k; ++i)
            shortOut[i] = scored[i].second;
    };
    // 本格「理想情况下最好也只能到这个分」（**忽略**复用约束）—— High Quality 拿它当稀缺度
    auto idealScoreOf = [&](int ci, const QVector<float> &cf, const float cavg[3],
                            const QVector<int> &shortList) {
        float best = std::numeric_limits<float>::max();
        for (int t : shortList) {
            for (int v : variants) {
                const float d = scoreOf(cf, cavg, t, v, cells[ci].portrait);
                if (d < best)
                    best = d;
            }
        }
        return best;
    };

    // ⚠️ 进度按两趟报：预扫 (0,N]、逐块 (N,2N] —— 否则预扫那段界面看着像卡住。
    QVector<QVector<float>> cellFeat;
    QVector<QVector<int>> cellShort;
    QVector<int> cellOrder(cells.size());
    for (int i = 0; i < int(cells.size()); ++i)
        cellOrder[i] = i;
    if (highQuality && !cells.isEmpty()) {
        cellFeat.resize(cells.size());
        cellShort.resize(cells.size());
        QVector<float> scarcity(cells.size(), 0.f);
        for (int ci = 0; ci < int(cells.size()); ++ci) {
            if (cancel && cancel()) {
                res.error = QCoreApplication::translate("Mosaic", "已取消");
                break;
            }
            float cavg[3];
            cellFeature(ci, cellFeat[ci], cavg);
            shortlistOf(cavg, localKeepFor(cells[ci].r), cellShort[ci]);
            scarcity[ci] = idealScoreOf(ci, cellFeat[ci], cavg, cellShort[ci]);
            if (progress && (ci % 32 == 0 || ci == int(cells.size()) - 1)) {
                if (!progress(ci + 1, int(cells.size()) * 2)) {
                    res.error = QCoreApplication::translate("Mosaic", "已取消");
                    break;
                }
            }
        }
        std::stable_sort(cellOrder.begin(), cellOrder.end(), [&](int a, int b) {
            return scarcity[a] > scarcity[b];
        });
    }

    for (int oi = 0; oi < int(cellOrder.size()); ++oi) {
        const int ci = cellOrder[oi];
        if (cancel && cancel()) {
            res.error = QCoreApplication::translate("Mosaic", "已取消");
            break;
        }
        const QRect cell = cells[ci].r;
        // ⚠️ 宽/高为 0 的格子只用于**记账**（花式端点列，见 planCellList diagonal 段）——
        //    不画、不取特征，否则会在 piece.scaled(QSize(0,0)) 那条路上拿到空图。
        if (cell.isEmpty())
            continue;
        const bool portraitCell = cells[ci].portrait;

        // 目标格子的特征 + 平均色（High Quality 下直接吃预扫的缓存）
        QVector<float> cf;
        float cavg[3];
        if (ci < cellFeat.size() && !cellFeat[ci].isEmpty()) {
            cf = cellFeat[ci];
            avgOf(cf, cavg);
        } else {
            cellFeature(ci, cf, cavg);
        }

        // 候选清单（High Quality 下直接吃预扫的缓存）
        QVector<int> shortList;
        if (ci < cellShort.size() && !cellShort[ci].isEmpty())
            shortList = cellShort[ci];
        else
            shortlistOf(cavg, localKeepFor(cell), shortList);

        // 「每张都用上」的强制位：按放置顺序取**一张图**直接铺进这个格子。
        // ⚠️ 按图（unit）不按文件（变体只占一位）；⚠️ 用 oi（放置次序）不用 ci —— 格子按稀缺度重排过。
        int placed = -1;
        if (coverAll && coverNext < unitCount && oi % coverStride == 0)
            placed = unitRep[unitOrder[coverNext++]];

        // 退化的那条路：把还没用过、且颜色最接近的那张塞进候选，让它去竞争
        int forced = -1;
        if (!coverAll && params.useAllImages && unusedLeft > 0) {
            float best = std::numeric_limits<float>::max();
            QVector<bool> unitSeen(unitCount, false);
            for (int k = 0; k < tileCount; ++k) {
                const int t = order[k];
                const int u = unitOf[t];
                if (unitSeen[u] || usedOnce[u])
                    continue;
                unitSeen[u] = true;
                const float d = colorDist2(cavg, tiles[t].avg, wp);
                if (d < best) {
                    best = d;
                    forced = t;
                }
            }
        }

        const int gc = int(cell.center().x() * cols / qMax<qint64>(1, out.width()));
        const int gr = int(cell.center().y() * rows / qMax<qint64>(1, out.height()));

        // ⚠️ 「本格参与精排的候选数」不用再算第二遍：localKeepFor() 已把位置优先级折进候选清单。

        int bestTile = -1, bestVar = variants.first();
        float bestD = std::numeric_limits<float>::max();
        int anyTile = -1, anyVar = variants.first();
        float anyD = std::numeric_limits<float>::max();

        // 候选：CustomVariants 下 t 只是**组内一员**，要比的是「组内全部文件 × 全部变形」（手册 p.14：3 文件 × 8 变形 = 24 张）；
        // 复用约束（次数/间距）按**组**记，变体不扎堆；非 CustomVariants 时 unitFiles[u] == {t}，逐张比。
        auto consider = [&](int t) {
            const int u = unitOf[t];
            if (params.duplicateLimit > 0 && useCount[u] >= params.duplicateLimit)
                return;
            bool tooClose = false;
            if (params.duplicateSpacing > 0) {
                for (const QPoint &p : usedAt[u]) {
                    if (qMax(qAbs(p.x() - gc), qAbs(p.y() - gr)) <= params.duplicateSpacing) {
                        tooClose = true;
                        break;
                    }
                }
            }
            for (int f : unitFiles[u]) {
                for (int v : variants) {
                    // 竖版格子优先用旋转 90/270 的变形（否则镶元会被压扁）
                    double pen = 1.0;
                    if (variantSwapsOrientation(v) != portraitCell)
                        pen = 1.6;
                    const float d = float((featureDist2(cf, tiles[f].variantFeature[v], wp)
                                           + colorDist2(cavg, tiles[f].avg, wp) * 0.15 * colorWeight)
                                          * pen);
                    if (d < anyD) {
                        anyD = d;
                        anyTile = f;
                        anyVar = v;
                    }
                    if (!tooClose && d < bestD) {
                        bestD = d;
                        bestTile = f;
                        bestVar = v;
                    }
                }
            }
        };

        if (placed >= 0) {
            // 素材已经定死，只在这一张自己的变形（及其同组文件）里挑朝向合适的那个
            consider(placed);
        } else {
            for (int k = 0; k < shortList.size(); ++k)
                consider(shortList[k]);
            if (forced >= 0)
                consider(forced);
        }

        // 约束太紧时逐级放宽：先放弃间距约束，再放弃复用次数约束
        if (bestTile < 0) {
            bestTile = anyTile;
            bestVar = anyVar;
        }
        if (bestTile < 0) {
            bestTile = shortList.isEmpty() ? 0 : shortList.first();
            bestVar = variants.first();
        }

        // 记账一律按**图**（unit）：复用次数 / 复用位置 / 「用过没」
        const int bestUnit = unitOf[bestTile];
        ++useCount[bestUnit];
        usedAt[bestUnit] << QPoint(gc, gr);
        if (!usedOnce[bestUnit]) {
            usedOnce[bestUnit] = true;
            if (unusedLeft > 0)
                --unusedLeft;
        }

        QImage piece = tiles[bestTile].image.transformed(mosaicVariantTransform(bestVar),
                                                         Qt::FastTransformation);
        if (params.integralTiles) {
            piece = piece.scaled(cell.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        } else {
            // 铺满后居中裁剪：不变形，但会切掉边缘
            piece = piece.scaled(cell.size(), Qt::KeepAspectRatioByExpanding,
                                 Qt::SmoothTransformation);
            if (piece.width() > cell.width() || piece.height() > cell.height()) {
                piece = piece.copy(QRect((piece.width() - cell.width()) / 2,
                                         (piece.height() - cell.height()) / 2,
                                         qMin(cell.width(), piece.width()),
                                         qMin(cell.height(), piece.height())));
            }
        }

        int shift[3] = {0, 0, 0};
        if (shiftFactor > 0.0) {
            const float *ta = tiles[bestTile].avg;
            for (int c = 0; c < 3; ++c)
                shift[c] = qRound((cavg[c] - ta[c]) * shiftFactor);
            applyShift(piece, shift);
        }

        if (!cells[ci].shape.isEmpty()) {
            painter.save();
            painter.setClipRegion(cells[ci].shape);
            painter.drawImage(cell.topLeft(), piece);
            if (borderPx > 0)
                painter.drawRect(cell.adjusted(0, 0, -1, -1));
            painter.restore();
        } else {
            painter.drawImage(cell.topLeft(), piece);
            if (borderPx > 0)
                painter.drawRect(cell.adjusted(0, 0, -1, -1));
        }

        res.placements << MosaicPlacement{bestTile, bestVar, cell,
                                          {shift[0], shift[1], shift[2]}, cells[ci].shape};

        // 进度回调（每 32 块一次）。⚠️ 走两趟：预扫报过 (0,N]，这里报 (N,2N]；Faster 无预扫
        if (progress && (oi % 32 == 0 || oi == int(cells.size()) - 1)) {
            const int done = int(cells.size()) + oi + 1;
            if (!progress(done, int(cells.size()) * 2)) {
                res.error = QCoreApplication::translate("Mosaic", "已取消");
                break;
            }
        }
    }
    painter.end();

    // 花式不再有「缺口补平」：斜排两层整数格点把画布**完整分割**（coretest 断言漏铺/交叠 == 0）。

    // 「用上了几张图」—— 按**图**（unit）数：Custom Tile Variants 下同一张图的
    // 多个 `___` 变体只算一张（原版「Mosaic Information」里那个 List 计数就是这个口径）。
    int used = 0;
    for (int c : useCount)
        if (c > 0)
            ++used;
    res.usedTiles = used;
    res.image = canvas;
    return res;
}


QImage buildMaskImage(const MosaicResult &result, const MosaicParams &params)
{
    if (result.image.isNull())
        return QImage();

    // 蒙板 = 按格子平均亮度画的灰度图（每格一个色块，与原图同尺寸）；保持原版
    const QSize out = result.image.size();
    QImage mask(out, QImage::Format_Grayscale8);
    mask.fill(255);
    const QRect full(QPoint(0, 0), out);

    for (const MosaicPlacement &pl : result.placements) {
        if (pl.rect.isEmpty())
            continue;
        const QImage one = result.image.copy(pl.rect)
                               .scaled(1, 1, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                               .convertToFormat(QImage::Format_Grayscale8);
        const int v = one.isNull() ? 255 : qGray(one.pixel(0, 0));
        // 蒙板模式下格子是不规则形状 —— 蒙板也照形状填，否则和实际分块对不上
        const QRegion area = pl.shape.isEmpty() ? QRegion(pl.rect) : pl.shape;
        for (const QRect &sr : area) {
            const QRect r = sr.intersected(full);
            for (int y = r.top(); y <= r.bottom(); ++y) {
                uchar *line = mask.scanLine(y);
                for (int x = r.left(); x <= r.right(); ++x)
                    line[x] = uchar(v);
            }
        }
    }
    Q_UNUSED(params);
    return mask;
}


MosaicInfo mosaicInfo(const MosaicParams &params, int libraryCount)
{
    MosaicInfo info;
    info.limitSize = params.limitSize();
    info.outputSize = params.outputSize();
    info.tileSize = params.tilePixelSize();
    info.tileCount = libraryCount;
    info.patternName = patternName(params.pattern);

    const QSize out = info.outputSize;

    if (params.sizeUnit == LenUnit::MaskFile) {
        info.patternName = QCoreApplication::translate("Mosaic", "蒙板");
        info.cols = 0;
        info.rows = 0;
        info.baseCells = params.maskRegions;
        info.totalCells = params.maskRegions;
        info.fileSizeMB = double(out.width()) * out.height() * 3.0 / (1024.0 * 1024.0);
        return info;
    }

    // 行列数取「原版尺寸口径」的基准网格（cols/rows **向下取整**）；成品已是 cols·节距 × rows·节距，
    // 再 round 反而与画布差一列。⚠️ tileSize 保持「基准镶元（横放）」—— 竖版档也照样写 106 × 79，别换转置格。
    const MosaicMetrics met = mosaicMetrics(params);
    info.cols = qMax(1, met.cols);
    info.rows = qMax(1, met.rows);

    // ⚠️ 块数**不是** cols × rows：花式竖版条带 / 混合带高不同 / 错缝裁边块都会偏 —— 一律直接数规划结果，
    qint64 base = qint64(info.cols) * info.rows;
    // 每行上千块时规划能排出上百万格，逐个建出来只为报个数会把界面线程卡住 ——
    if (base <= 300000) {
        if (const int n = planCellList(params, out, QImage()).size(); n > 0)
            base = n;
    }
    const double q = qBound(0, params.quarterTilePercent, 100) / 100.0;
    const double h = qBound(0, params.halfTilePercent, 100) / 100.0;
    const auto toInt = [](qint64 v) { return int(qMin<qint64>(v, std::numeric_limits<int>::max())); };
    info.baseCells = toInt(base);
    info.halfCells = toInt(std::lround(base * h));
    // ⚠️ 先在 qint64 域乘 3 再钳：Windows 上 long 是 32 位，INT_MAX*3 直接 UB
    info.quarterCells = toInt(qint64(std::lround(base * q)) * 3);
    info.totalCells = toInt(base + info.halfCells + info.quarterCells);
    info.fileSizeMB = double(out.width()) * out.height() * 3.0 / (1024.0 * 1024.0);
    return info;
}

} // namespace algo
