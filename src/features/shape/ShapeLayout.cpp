// 形状拼图 · 排布内核：从 ShapeCollage.cpp 匿名 ns 拆出的松弛内核（源码级复刻原版引擎）。
// ⚠️ 搬迁为**逐字**：常量 / struct / 函数体原样搬来，行为不变由 shapegate 引擎层门禁护航。
#include "features/shape/ShapeLayout.h"
#include "features/shape/ShapeMath.h"

#include <QRandomGenerator>
#include <QtMath>

#include <cmath>
#include <limits>

namespace shapecollage {
namespace {

// 「观赏布局动画」记多少帧。原版引擎上限 150 轮但收敛退出，实测重画 75 次 —— 按实测步数取 76（75 中间帧 + 1 终帧）。
// ⚠️ 这保证动画段把帧预算**填满**，松弛/收尾里的 record() 全部落空（那些帧与终态逐字节相同，放进去就是静止尾巴）。
constexpr int kMaxFrames = 76;
// 每轮「朝平衡位置推进的比例」的初始值与衰减。原版只给衰减因子 0.975 与「初始 = 误差/5」
constexpr double kAnimStep0 = 0.115;
constexpr double kAnimStepDecay = 0.975;

// ⚠️ 排布内核**直接用公开的 Placement** 承载几何，照片本体放平行的 QVector<QImage>
//    别再立一个内部 Item 结构（「同一概念两份表示」：条目下标 vs 源下标，读取失败时会错位）。

// 每张照片的几何量 —— 原版 `_engine.c:419–498` 初始化出来的那一组
struct KernGeo {
    double hx = 0.0;       // 旋转后 AABB 半宽（写进原版 +0x94 的第 0 个 double）
    double hy = 0.0;
    double A = 0.0;        // 占位框宽（含边框）—— 门控要用（原版传的是整数）
    double B = 0.0;
    double inv00 = 1.0;
    double inv01 = 0.0;
    double inv11 = 1.0;
    double logNorm = 0.0;
};

// 标准正态样本（Box–Muller 极坐标法）。原版 `FUN_004684f4` 就是这个写法：
double gaussSample(QRandomGenerator &rng)
{
    double a = 0.0;
    double b = 0.0;
    double r2 = 0.0;
    do {
        a = rng.generateDouble() * 2.0 - 1.0;
        b = rng.generateDouble() * 2.0 - 1.0;
        r2 = a * a + b * b;
    } while (r2 >= 1.0 || r2 <= 0.0);
    return a * std::sqrt(-2.0 * std::log(r2) / r2);
}

} // namespace

// 口径出处：Ghidra 反编译 FUN_00447e28 + 活体内存取样交叉验证（model+0x68 时间序列）。
//    初值口径：花式斜排沿斜线取值、长方形/格 = 画布均匀随机。**别再**照 _engine.c:475–495 那条斜线公式实现初值。
void layoutItems(QVector<Placement> &items, const MaskImg &geom,
                 const Params &p, const QSize &canvas, quint64 seed,
                 QVector<QVector<QPointF>> *frames, QVector<QVector<double>> *angFrames,
                 QVector<int> *pctFrames, const std::atomic_bool *cancel,
                 const FrameSink *onFrame)
{
    const int W = canvas.width();
    const int H = canvas.height();
    const int n = items.size();
    if (n <= 0)
        return;
    QRandomGenerator rng(quint32(seed ^ 0x9e3779b97f4a7c15ull));

    // 「观赏布局动画」记帧。⚠️ 原版的帧**就是求解器每轮的真实中间态**（循环头渲染并 emit），
    //    不是事后插值 —— 所以「开 / 关动画」对最终排布没有影响，这条不变量天然成立。
    auto record = [&] {
        if (!frames || frames->size() >= kMaxFrames)
            return;
        QVector<QPointF> pos(n);
        QVector<double> ang(n);
        for (int i = 0; i < n; ++i) {
            pos[i] = items[i].center;
            ang[i] = items[i].angle;
        }
        frames->append(pos);
        if (angFrames)
            angFrames->append(ang);
        if (pctFrames)
            pctFrames->append(0);
        // 「边算边播」：同一帧顺手推给界面。pct 按**帧号对预算**线性归一（0..99，松弛可能提前收敛），
        // 界面等成品落地再补 100。⚠️ items 此刻已是本帧状态且源下标已定 ⇒ 直接抛出（与 Result::frames 同源同序）。
        if (onFrame && *onFrame) {
            const int pct = qMin(99, int(std::lround(
                                          100.0 * double(frames->size() - 1)
                                          / double(kMaxFrames - 1))));
            (*onFrame)(items, pct);
        }
    };

    // 逐帧进度百分比。原版是内核自己 emit 的 `progress(int)`，口径见 Result::framePct 注释：
    // 原版按收敛误差算，本实现按**帧号线性**归一化 —— 只增不减、0 起 100 止。
    auto finalizePct = [&] {
        if (!pctFrames || pctFrames->size() < 2)
            return;
        const int last = pctFrames->size() - 1;
        for (int f = 0; f <= last; ++f)
            (*pctFrames)[f] = int(std::lround(100.0 * double(f) / double(last)));
    };

    // 落位动画照旧：从随机起点插值到网格点，用独立 RNG ⇒ 开/关动画结果逐字节相同。
    if (p.shape == ShapeKind::Grid) {
        QVector<QPointF> target(n);
        int cols = qMax(1, int(std::round(std::sqrt(double(n) * W / qMax(1, H)))));
        cols = qMin(cols, n);
        const int rows = (n + cols - 1) / cols;
        for (int i = 0; i < n; ++i)
            target[i] = QPointF((i % cols + 0.5) * W / cols, (i / cols + 0.5) * H / rows);
        if (frames) {
            QRandomGenerator arng(quint32(seed ^ 0xa5a5c3c3ull));
            const int animFrames = kMaxFrames - 1;
            QVector<QPointF> startPos(n);
            for (int i = 0; i < n; ++i)
                startPos[i] = QPointF(arng.generateDouble() * W, arng.generateDouble() * H);
            double t = 0.0;
            for (int f = 0; f < animFrames; ++f) {
                const double st = kAnimStep0 * std::pow(kAnimStepDecay, double(f));
                t += st * (1.0 - t);
                for (int i = 0; i < n; ++i)
                    items[i].center = startPos[i] * (1.0 - t) + target[i] * t;
                record();
            }
        }
        for (int i = 0; i < n; ++i)
            items[i].center = target[i];
        record();
        finalizePct();
        return;
    }

    const double twoPi = 6.283185307179586476925286766559;
    QVector<KernGeo> geo(n);
    double boxW = 0.0;
    double boxH = 0.0;
    double longEdge = 0.0;
    for (int i = 0; i < n; ++i) {
        const double w = items[i].size.width();
        const double h = items[i].size.height();
        const double le = qMax(w, h);
        // 原版 pad = max(1, floor(长边·border% + 0.5))
        const double pad = p.borderPct <= 0.0
                               ? 0.0
                               : qMax(1.0, std::floor(le * p.borderPct / 100.0 + 0.5));
        const double A = w + 2.0 * pad;
        const double B = h + 2.0 * pad;
        const double a = std::ceil(0.5 * A);   // 半宽（原版 `_engine.c:430` 的 ceil）
        const double b = std::ceil(0.5 * B);
        const double th = qDegreesToRadians(items[i].angle);
        const double ct = std::cos(th);
        const double st = std::sin(th);
        // M = R·diag(a²,b²)·Rᵀ（原版 `:449–455`）
        const double m00 = a * a * ct * ct + b * b * st * st;
        const double m01 = (a * a - b * b) * st * ct;
        const double m11 = a * a * st * st + b * b * ct * ct;
        const double det = qMax(1e-9, m00 * m11 - m01 * m01);
        KernGeo g;
        g.inv00 = m11 / det;
        g.inv01 = -m01 / det;
        g.inv11 = m00 / det;
        g.logNorm = std::log(twoPi * std::sqrt(det));
        // 旋转后外接半尺寸（原版 `:459–474` 的 max(|a·cosθ+b·sinθ|, |a·cosθ−b·sinθ|)）
        g.hx = std::abs(a * ct) + std::abs(b * st);
        g.hy = std::abs(a * st) + std::abs(b * ct);
        g.A = A;
        g.B = B;
        geo[i] = g;
        boxW = qMax(boxW, A);
        boxH = qMax(boxH, B);
        longEdge = qMax(longEdge, le);
    }

    // 出处：形状对象虚表 slot5 = FUN_0046bc1c（vtable 0x5c33e8 + 0x14，由解算器在调内核前调用）。
    //    「全 0 / 斜线」起步会先被 clamp 顶到同一条下界、再被吸到同一个最优墨点（原版 12 张全可见）。
    QVector<QPointF> pos(n);
    if (!geom.valid()) {
        // 长方形 / 格：原版这两支的掩膜就是**整块画布** ⇒ 槽位 = 每个画布像素，等价于「画布内均匀随机」。
        const quint32 wq = quint32(qMax(1, W));
        const quint32 hq = quint32(qMax(1, H));
        for (int i = 0; i < n; ++i)
            pos[i] = QPointF(double(rng.bounded(wq)), double(rng.bounded(hq)));
    } else {
        // ⚠️ 变量名别叫 `slots` —— Qt 的 qobjectdefs.h 里 `slots` 是**空宏**，会被预处理成空（声明直接编译错）。
        QVector<int> inkIdx;
        inkIdx.reserve(geom.ink > 0 ? geom.ink : 1);
        for (int y = 0; y < geom.h; ++y)
            for (int x = 0; x < geom.w; ++x)
                if (geom.bits[size_t(y) * size_t(geom.w) + size_t(x)])
                    inkIdx.append(y * geom.w + x);
        if (inkIdx.isEmpty()) {
            // 原版兜底支：一个墨点都没有时**造一个**槽位 = `+0x44 / 2`（像素数组正中间那一格，即 w·h/2）。
            inkIdx.append((geom.w * geom.h) / 2);
        }
        for (int i = 0; i < n; ++i) {
            const int idx = inkIdx[int(rng.bounded(quint32(inkIdx.size())))];
            pos[i] = QPointF(geom.ox + double(idx % geom.w) * geom.scale,
                             geom.oy + double(idx / geom.w) * geom.scale);
        }
    }
    for (int i = 0; i < n; ++i)
        items[i].center = pos[i];

    double jitterAmp = 0.5 * qMax(boxW, boxH);
    double step = double(qMin(W, H)) / (5.0 * qMax(1.0, longEdge));
    // 空间哈希格子边长（`:531–538`）：N < 26 ⇒ max(W,H)（等价于全体互为邻居，O(n²)）
    const double cell = (n < 26) ? double(qMax(W, H))
                                 : qMax(1.0, std::round(std::sqrt(double(W) * double(H) / n)));

    // ⚠️⚠️ 勾上「锯齿边界」= **形状有效区整个不参与**（原版内核 +0xf0），所以门控也要一起关掉 —— 不只是「照片不被裁」。
    //    取证（原版心形 + Jagged on/off 对照）：不勾 12 张**摆成心形**；勾上**散满整张画布**（像素差 29.5%）；两种情况照片都完整不裁。
    const bool hasMask = geom.valid() && p.shape != ShapeKind::Rect && !p.jagged;
    const double kMaxRounds = 150.0;

    // 排斥用的暂存（每张照片一趟，复用同一块内存，避免 n² 次分配）
    QVector<double> repW(n, 0.0);
    QVector<double> repX(n, 0.0);
    QVector<double> repY(n, 0.0);
    QVector<char> repOk(n, 0);

    for (int round = 0; round < int(kMaxRounds); ++round) {
        if (cancel && cancel->load(std::memory_order_relaxed))
            return;
        record();   // 原版在循环头渲染并 emit 一帧

        for (int i = 0; i < n; ++i) {
            //    照片比画布还大时退化成「钉在下界」（原版 `:857–862` 的 max/min 写法）。
            const double loX = geo[i].hx;
            const double hiX = qMax(loX, double(W - 1) - geo[i].hx);
            const double loY = geo[i].hy;
            const double hiY = qMax(loY, double(H - 1) - geo[i].hy);
            pos[i].setX(clampd(pos[i].x() + gaussSample(rng) * jitterAmp, loX, hiX));
            pos[i].setY(clampd(pos[i].y() + gaussSample(rng) * jitterAmp, loY, hiY));

            //    按 softmax(w) 加权平均（原版的平移量在比值里约掉，这里用数值稳定的 maxW 平移，等价）。
            if (n >= 2) {
                double maxW = -std::numeric_limits<double>::max();
                double sp = 0.0;
                double spx = 0.0;
                double spy = 0.0;
                // 候选邻居 = 自己所在格 + 3×3 邻域（原版 `:616–649` 建表、`:782–838` 取表）。
                // N < 26 时 cell = max(W,H) ⇒ 全体都在 {0,1}² 内 ⇒ 等价 O(n²)。
                const int ci = int(std::round(pos[i].x() / cell));
                const int cj = int(std::round(pos[i].y() / cell));
                repOk.fill(0);
                // 两趟：原版先求 max（`:997–1112`）再求和（`:1118–1168`）
                for (int j = 0; j < n; ++j) {
                    if (j == i)
                        continue;
                    if (qAbs(int(std::round(pos[j].x() / cell)) - ci) > 1
                        || qAbs(int(std::round(pos[j].y() / cell)) - cj) > 1)
                        continue;
                    const double dx = pos[i].x() - pos[j].x();
                    const double dy = pos[i].y() - pos[j].y();
                    if (dx == 0.0 && dy == 0.0)
                        continue;
                    const KernGeo &G = geo[j];
                    const double q = G.inv00 * dx * dx + 2.0 * G.inv01 * dx * dy
                                     + G.inv11 * dy * dy;
                    if (!(q > 0.0))
                        continue;
                    const double w = -0.5 * q - G.logNorm;
                    if (w > maxW)
                        maxW = w;
                    repW[j] = w;
                    const double gx = G.inv00 * dx + G.inv01 * dy;
                    const double gy = G.inv01 * dx + G.inv11 * dy;
                    const double gl = std::hypot(gx, gy);
                    const double dl = std::hypot(dx, dy);
                    if (gl <= 0.0 || dl <= 0.0)
                        continue;
                    const double kk = (dl / std::sqrt(q)) / gl;
                    repX[j] = gx * kk;
                    repY[j] = gy * kk;
                    repOk[j] = 1;
                }
                for (int j = 0; j < n; ++j) {
                    if (!repOk[j])
                        continue;
                    const double e = std::exp(repW[j] - maxW);
                    sp += e;
                    spx += e * repX[j];
                    spy += e * repY[j];
                }
                if (sp > 0.0) {
                    pos[i].rx() += (spx / sp) * step;
                    pos[i].ry() += (spy / sp) * step;
                }
            }

            //    ⚠️ 它**恒返回 0**（「重置画布中心」分支从不触发）；⚠️ A/B 传**整数**（实测 555/413），hx/hy 是旋转后 AABB 半尺寸。
            if (hasMask) {
                shapeGate(pos[i].rx(), pos[i].ry(), geo[i].hx, geo[i].hy,
                          double(roundHalfUp(geo[i].A)), double(roundHalfUp(geo[i].B)),
                          0.0, 0.0, double(W - 1), double(H - 1), 0.0, 0.0,
                          double(W), double(H), geom.ox, geom.oy, geom.scale, geom);
            }
        }

        for (int i = 0; i < n; ++i)
            items[i].center = pos[i];

        step *= 0.975;
        jitterAmp *= 0.9;
        // 收敛退出：原版用「每张的能量」判据（能量定义未逆出），实测心形 64 轮、长方形 ≈77 轮收工；
        // ⚠️ 原版**没有**任何收尾阶段：门控就是唯一的形状约束。
        if (round >= 10 && jitterAmp < 0.5)
            break;
    }
    record();
    finalizePct();
}

} // namespace shapecollage
