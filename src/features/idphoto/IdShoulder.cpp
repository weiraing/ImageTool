#include "features/idphoto/IdShoulder.h"

#include "features/idphoto/IdSkin.h"   // algo::isSkinLike（与智能裁剪/肤色优化同一条判据）

#include <QColor>
#include <QVector>

#include <algorithm>
#include <cmath>

namespace algo {

namespace {

inline int clampI(int v, int lo, int hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

// 按 y 的线性插值采样（列号取整，原码 0x5D6E90）：Floor/Ceil 两行按小数部分加权，整数行直接取。
// ⚠️ 越界行夹取（原码靠「牌子总在图内」的前提，越界读会崩）。
// 调用方逐输出像素进来（重映射区域 O(w·h) 次），行指针直读免去 pixel() 的边界检查开销；img 恒为 ARGB32。
QRgb sampleColumn(const QImage &img, int x, double y)
{
    const int w = img.width();
    const int h = img.height();
    if (w <= 0 || h <= 0)
        return qRgb(0, 0, 0);
    x = clampI(x, 0, w - 1);
    const int lo = int(std::floor(y));
    const int hi = int(std::ceil(y));
    if (lo == hi)
        return reinterpret_cast<const QRgb *>(img.constScanLine(clampI(lo, 0, h - 1)))[x];
    const double f = y - double(lo);
    const QRgb a = reinterpret_cast<const QRgb *>(img.constScanLine(clampI(lo, 0, h - 1)))[x];
    const QRgb b = reinterpret_cast<const QRgb *>(img.constScanLine(clampI(hi, 0, h - 1)))[x];
    const auto mix = [&](int shift) {
        return clampI(qRound(double((a >> shift) & 0xFF) * (1.0 - f)
                             + double((b >> shift) & 0xFF) * f),
                      0, 255);
    };
    return qRgb(mix(16), mix(8), mix(0));
}

// 横向 1-2-4-2-1 平滑（原码 0x5D72DF / 0x5D7690 段）。⚠️ 三个「常量」实为 80 位长双精度的 0.1/0.2/0.4（和恰为 1.0，故不加除法）。
// ⚠️ 就地左→右：读到的 x−2/x−1 是已改过的值、x+1/x+2 是原值（顺序敏感，必须照抄）。
void smoothRegion(QImage &img, int xFrom, int xTo, int yFrom, int yTo)
{
    const int w = img.width();
    const int h = img.height();
    if (w <= 0 || h <= 0)
        return;
    xFrom = clampI(xFrom, 0, w - 1);
    xTo = clampI(xTo, 0, w - 1);
    yFrom = clampI(yFrom, 0, h - 1);
    yTo = clampI(yTo, 0, h - 1);
    if (xFrom > xTo || yFrom > yTo)
        return;
    for (int y = yFrom; y <= yTo; ++y) {
        QRgb *row = reinterpret_cast<QRgb *>(img.scanLine(y));
        for (int x = xFrom; x <= xTo; ++x) {
            const QRgb c0 = row[clampI(x - 2, 0, w - 1)];
            const QRgb c1 = row[clampI(x - 1, 0, w - 1)];
            const QRgb c2 = row[x];
            const QRgb c3 = row[clampI(x + 1, 0, w - 1)];
            const QRgb c4 = row[clampI(x + 2, 0, w - 1)];
            const auto tap = [&](int shift) {
                return 0.1 * double((c0 >> shift) & 0xFF) + 0.2 * double((c1 >> shift) & 0xFF)
                       + 0.4 * double((c2 >> shift) & 0xFF) + 0.2 * double((c3 >> shift) & 0xFF)
                       + 0.1 * double((c4 >> shift) & 0xFF);
            };
            row[x] = qRgb(clampI(qRound(tap(16)), 0, 255),
                          clampI(qRound(tap(8)), 0, 255),
                          clampI(qRound(tap(0)), 0, 255));
        }
    }
}

void remapRegion(QImage &out, const QImage &orig, int x, int baseY, int outerTarget,
                 int innerTarget)
{
    const int w = out.width();
    const int h = out.height();
    // 本文件口径（见头注释）：越界一律夹取。baseY 来自界面上可拖的标识牌，
    // 拖出图顶时会是负数 —— scanLine(负数) 是越界写，必须夹。
    const int yStart = qMax(0, baseY);
    const int yEnd = qMin(outerTarget, h - 1);
    for (int dy = yStart; dy <= yEnd; ++dy) {
        double srcRow;
        if (outerTarget == baseY)
            srcRow = double(innerTarget);
        else
            srcRow = double(baseY)
                     + double(dy - baseY) * double(innerTarget - baseY)
                           / double(outerTarget - baseY);
        reinterpret_cast<QRgb *>(out.scanLine(dy))[clampI(x, 0, w - 1)] = sampleColumn(orig, x, srcRow);
    }
}

} // namespace

ShoulderError validateShoulderFlags(const ShoulderFlags &f)
{
    const QPoint iR = shoulderPoint(f.innerR);
    const QPoint oR = shoulderPoint(f.outerR);
    const QPoint iL = shoulderPoint(f.innerL);
    const QPoint oL = shoulderPoint(f.outerL);
    if (!(oR.y() > iR.y() && oL.y() > iL.y()))
        return ShoulderError::OuterAboveInner;
    const int midY = (oR.y() + oL.y()) / 2;
    if (!(iR.y() < midY && iL.y() < midY))
        return ShoulderError::TooSlanted;
    return ShoulderError::None;
}

int shoulderMidY(const ShoulderFlags &f)
{
    // 原码 0x5D70F3：`add` 后 `sar 1`，再对负结果 `adc 0` 修约 —— 合起来就是
    // **向零截断的 /2**（3→1、−3→−1），与 C++ 整数除法同口径。
    return (shoulderPoint(f.outerR).y() + shoulderPoint(f.outerL).y()) / 2;
}

QImage correctShoulders(const QImage &src, const ShoulderFlags &f)
{
    if (src.isNull())
        return {};
    if (validateShoulderFlags(f) != ShoulderError::None)
        return {};

    const QImage orig = src.convertToFormat(QImage::Format_ARGB32);
    QImage out = orig;
    const int w = out.width();
    const int h = out.height();
    if (w <= 0 || h <= 0)
        return {};

    const int x1 = shoulderPoint(f.innerR).x();
    const int y1 = shoulderPoint(f.innerR).y();
    const int y2 = shoulderPoint(f.outerR).y();
    const int x3 = shoulderPoint(f.innerL).x();
    const int y3 = shoulderPoint(f.innerL).y();
    const int y4 = shoulderPoint(f.outerL).y();
    const int midY = shoulderMidY(f);

    if (x1 > 0) {
        const int xEnd = qMin(x1, w - 1);
        for (int x = 0; x <= xEnd; ++x) {
            const int outerTarget =
                midY - int(std::llround(double(midY - y1) * double(x) / double(x1)));
            const int innerTarget =
                y2 - int(std::llround(double(y2 - y1) * double(x) / double(x1)));
            remapRegion(out, orig, x, y1, outerTarget, innerTarget);
        }
    }
    smoothRegion(out, 2, x1 - 2, y1, h - 1);

    const int span = w - 1 - x3;
    if (span > 0) {
        const int xStart = qMax(x3, 0);
        for (int x = xStart; x <= w - 1; ++x) {
            const int outerTarget =
                y3 + int(std::llround(double(midY - y3) * double(x - x3) / double(span)));
            const int innerTarget =
                y3 + int(std::llround(double(y4 - y3) * double(x - x3) / double(span)));
            remapRegion(out, orig, x, y3, outerTarget, innerTarget);
        }
    }
    smoothRegion(out, x3 + 2, w - 3, y3, h - 1);

    return out;
}

ShoulderFlags defaultShoulderFlags(const QSize &imageSize, int estRightY, int estLeftY)
{
    const int w = imageSize.width();
    const int h = imageSize.height();
    // 原码在估计失败（<0）时整段跳过摆放（窗体一片空白）。本实现必须有牌可拖，故回退成
    // 「3/4 高再下移 1/8 图高」—— 内侧行上限严格落在外侧行之上，默认摆位自身就通过两处校验。
    const int fallback = qMin(h - 1, h * 3 / 4 + h / 8);
    const int ry = estRightY >= 0 ? estRightY : fallback;
    const int ly = estLeftY >= 0 ? estLeftY : fallback;

    ShoulderFlags f;
    f.outerR = QPoint(-8, ry - 8);
    f.outerL = QPoint(w - 1 - 8, ly - 8);
    // 除法口径：原码 `(x + (x<0?3:0)) >> 2` == 向零截断的 /4 == C++ 整数除法。
    f.innerR = QPoint((3 * f.outerR.x() + f.outerL.x()) / 4,
                      qMin(qMin(f.outerR.y(), f.outerL.y()), h * 3 / 4));
    // ⚠️ 内侧左的 Top 取的是 **Flag1.Top**（= innerR.y），不是 Flag2/4 —— 原码 0x5D6C51
    f.innerL = QPoint((f.outerR.x() + 3 * f.outerL.x()) / 4, f.innerR.y());
    return f;
}

QPair<int, int> estimateShoulderRows(const QImage &src)
{
    if (src.isNull())
        return {-1, -1};
    const QImage img = src.convertToFormat(QImage::Format_ARGB32);
    const int w = img.width();
    const int h = img.height();
    if (w < 4 || h < 4)
        return {-1, -1};

    // 逐行统计左右两半的肤色像素数：脖子窄、肩膀宽，靠这个宽度剖面找肩线。
    QVector<int> cntL(h, 0);
    QVector<int> cntR(h, 0);
    for (int y = 0; y < h; ++y) {
        const QRgb *row = reinterpret_cast<const QRgb *>(img.constScanLine(y));
        for (int x = 0; x < w; ++x) {
            if (isSkinLike(row[x]))
                ++(x < w / 2 ? cntL[y] : cntR[y]);
        }
    }

    const auto estRow = [&](const QVector<int> &c) {
        int top = -1;
        int bottom = -1;
        for (int y = 0; y < h; ++y) {
            if (c[y] <= 0)
                continue;
            if (top < 0)
                top = y;
            bottom = y;
        }
        if (top < 0 || bottom <= top)
            return -1;

        // ① 先找脖子：肤色区**下段**最窄的一行（脸和肩都比它宽）→ 再取其上方最宽行当「脸」→
        // 脖子下方肤色重新变宽的那一行就是肩线。搜索从肤色区下段起，否则图顶那几行
        // 计数为 0 会把「最小值」钉死在起点（真实照片上就会退回 ②，估到 H−1）。
        const int from = top + (bottom - top) * 2 / 5;
        int valleyY = -1;
        int valley = 0;
        for (int y = from; y <= bottom; ++y) {
            if (valleyY < 0 || c[y] < valley) {
                valley = c[y];
                valleyY = y;
            }
        }
        if (valleyY >= 0 && valleyY < h - h / 10) {
            int peak = 0;
            for (int y = 0; y < valleyY; ++y)
                peak = std::max(peak, c[y]);
            const int need = std::max(valley * 3 / 2, peak / 2);
            if (peak >= std::max(2, w / 8) && need > valley) {
                for (int y = valleyY; y < h - h / 20; ++y) {
                    if (c[y] >= need)
                        return y;
                }
            }
        }
        // ② 回退：找不到肩线（纯肤色块 / 深色衣服把肩膀挡住）就沿用旧公式，至少给个可用位置
        return clampI(bottom + qRound(double(bottom - top) * 0.55), 0, h - 1);
    };
    return {estRow(cntL), estRow(cntR)};
}

} // namespace algo
