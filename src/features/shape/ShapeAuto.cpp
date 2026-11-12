// 形状拼图 · 自动参数反解（实现）：函数体从 ShapeCollage.cpp **逐字**搬出，一个字符没改。
// 行为不变由 shapegate 引擎层证明（非文字行 0 diff + repr/* 20 键逐字节相同）。

#include "features/shape/ShapeAuto.h"

#include <QImageReader>

#include <cmath>
#include <cstdio>

namespace shapecollage {

int unitToPx(double value, Unit unit)
{
    switch (unit) {
    case Unit::Px:
        return qRound(value);
    case Unit::Inch:
        return qRound(value * kPrintDpi);
    case Unit::Cm:
        return qRound(value * kPrintDpi / 2.54);
    case Unit::Mm:
        return qRound(value * kPrintDpi / 25.4);
    }
    return qRound(value);
}

double representativePhotoAspect(const QStringList &paths)
{
    for (const QString &path : paths) {
        QImageReader rd(path);
        const QSize sz = rd.size();
        if (sz.isValid() && sz.width() > 0 && sz.height() > 0)
            return double(sz.height()) / double(sz.width());
    }
    return 1.0;
}

double representativePhotoLongEdge(const QStringList &paths)
{
    // 原版「照片尺寸 = 自动」从**照片原始像素**出发解缩放（FUN_0043f07c：K = 各照片最长边最大值），
    double best = 0.0;
    for (const QString &path : paths) {
        QImageReader rd(path);
        const QSize sz = rd.size();
        if (sz.isValid() && sz.width() > 0 && sz.height() > 0)
            best = qMax(best, double(qMax(sz.width(), sz.height())));
    }
    return best;
}

// 原版「照片尺寸 = 自动」时喂给 shapeScale 的**基准占位框** (A0, B0)（活体取样 7 组逐位吻合）：
void representativePhotoBox(const QStringList &paths, int want, bool sameSize,
                            double borderPct, double &A, double &B)
{
    struct Sz {
        int w = 0;
        int h = 0;
    };
    QVector<Sz> sizes;
    double lmax = 0.0;
    const int n = qMin(want, int(paths.size()));
    for (int i = 0; i < n; ++i) {
        QImageReader rd(paths[i]);
        const QSize sz = rd.size();
        if (sz.isValid() && sz.width() > 0 && sz.height() > 0) {
            sizes.append({sz.width(), sz.height()});
            lmax = qMax(lmax, double(qMax(sz.width(), sz.height())));
        }
    }
    if (sizes.isEmpty() || !(lmax > 0.0)) {
        A = 0.0;
        B = 0.0;
        return;
    }
    double sw = 0.0;
    double sh = 0.0;
    for (const Sz &s : sizes) {
        double w = double(s.w);
        double h = double(s.h);
        const double le = qMax(w, h);
        const double base = sameSize ? lmax : le;
        const double pad = borderPct <= 0.0
                               ? 0.0
                               : double(qMax(1, roundHalfUp(base * borderPct / 100.0)));
        if (sameSize) {
            w = double(roundHalfUp(w * lmax / le));
            h = double(roundHalfUp(h * lmax / le));
        }
        sw += w + 2.0 * pad;
        sh += h + 2.0 * pad;
    }
    A = sw / double(sizes.size());
    B = sh / double(sizes.size());
}

Params resolveAuto(const Params &in, int imageCount, double photoAspect, double photoLongEdgePx)
{
    Params p = in;
    const double W = double(qMax(1, unitToPx(p.collageW, p.collageUnit)));
    const double H = double(qMax(1, unitToPx(p.collageH, p.collageUnit)));
    const double aspect = (photoAspect > 0.0) ? clampd(photoAspect, 0.02, 50.0) : 1.0;
    const double border = p.borderPct;
    const double unitPx = double(qMax(1, unitToPx(1.0, p.photoUnit)));
    const double collageUnitPx = double(qMax(1, unitToPx(1.0, p.collageUnit)));
    double S = qMax(1.0, double(unitToPx(p.photoSize, p.photoUnit)));
    const double N = double(p.countAll ? qMax(1, imageCount) : qMax(1, p.count));
    const double C = p.spacingPct / 100.0;
    // ⚠️ 原版解算器统一用「每边张数」m = sqrt(N+1) − 1，**不是** sqrt(N)（解出来只装得下
    //    N + 2 − 2·sqrt(N+1) 张，N=12 时实际 7 张）。原版固有口径，见 COUNT_FORMULA.md §4。
    const double m = std::sqrt(N + 1.0) - 1.0;

    switch (p.autoParam) {
    case AutoParam::Count: {
        double A = 0.0;
        double B = 0.0;
        photoBox(S, aspect, border, A, B);
        p.count = qMax(1, int(countForward(W, H, A, B, C)));
        p.countAll = false;   // 自动张数就是「手动张数」这一支，别让 create() 又回落到「列表全部」
        break;
    }
    case AutoParam::Spacing: {
        // A/B 与 spacing **无关** ⇒ 可闭式解。⚠️ 原版这里**不解算**（C 初始化成 -1 哨兵，
        //    排布引擎完全不读 C，「间距自动」是空转项）；按同一套 m 口径反解（COUNT_FORMULA.md §4.2）。
        double A = 0.0;
        double B = 0.0;
        photoBox(S, aspect, border, A, B);
        double c = 5.0;                                   // 兜底：spacing 硬上限 500% ⇒ C = 5
        if (N > 1.0 && W > A && H > B && m > 0.0)
            c = std::sqrt((W - A) * (H - B) / (A * B)) / m;
        p.spacingPct = clampd(100.0 * c, 0.0, double(limits::kSpacingMax));
        break;
    }
    case AutoParam::PhotoSize: {
        // 原版 vtable slot0 = FUN_00467e50：返回作用在「照片原始尺寸」上的**缩放系数 s**，约束
        const double P0 = (photoLongEdgePx > 0.0) ? photoLongEdgePx : S;
        double A0 = 0.0;
        double B0 = 0.0;
        photoBox(P0, aspect, border, A0, B0);
        double s = 1.0;
        double f4 = 0.0;
        double f6 = 0.0;
        double wh = 0.0;
        if (N <= 1.0) {
            // 原版 N == 1 的专门一支：照片撑到**刚好铺满**画布 s = min(W/wi0, H/hi0)
            double wi0 = 0.0;
            double hi0 = 0.0;
            photoPixelSize(P0, aspect, wi0, hi0);
            s = qMin(W / qMax(1.0, wi0), H / qMax(1.0, hi0));
        } else if (A0 > 0.0 && B0 > 0.0) {
            f4 = m * m * C * C - 1.0;             // 原版：fVar4
            f6 = H / B0 + W / A0;                 // 原版：fVar6
            wh = (W * H) / (A0 * B0);
            if (f4 <= 0.0)
                s = wh / qMax(1e-9, f6);
            else
                s = (std::sqrt(qMax(0.0, f6 * f6 + 4.0 * f4 * wh)) - f6) / (2.0 * f4);
        }
        s = qMax(s, 1e-6);
        // 原版取整是**截断**（FPU 控制字 truncate）：K = floor(s·K0)（实测 P=500 时 16.5→17 是边框的 +0.5 取整）。
        S = qMax(1.0, std::floor(s * P0));
        if (qEnvironmentVariableIsSet("IMTOOL_SHAPE_DBG"))
            fprintf(stderr, "[dbg] resolveAuto photo: P0=%f aspect=%f A0=%f B0=%f N=%f C=%f "
                            "m=%f f4=%f f6=%f wh=%f s=%f S=%f\n",
                    P0, aspect, A0, B0, N, C, m, f4, f6, wh, s, S);
        p.photoSize = qMax(1.0, S / unitPx);
        break;
    }
    case AutoParam::CollageSize: {
        // 原版 vtable slot1 = FUN_00467bac：t = 1 + (sqrt(N+1)−1)·C（N==1 时 t=1）、
        double A = 0.0;
        double B = 0.0;
        photoBox(S, aspect, border, A, B);
        const double t = (N <= 1.0) ? 1.0 : (1.0 + m * C);
        const double Wn = std::floor(A * t + 0.5);
        const double Hn = std::floor(B * t + 0.5);
        p.collageW = qMax(1.0, Wn) / collageUnitPx;
        p.collageH = qMax(1.0, Hn) / collageUnitPx;
        break;
    }
    }
    return p;
}

} // namespace shapecollage
