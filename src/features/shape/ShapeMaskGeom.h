#pragma once

// 形状拼图 · 掩膜几何：MaskImg（二值掩膜 + 前缀和 + 摆放参数）、fillPrefixSum、buildMaskImg、
// scaleMaskImg、abfc、shapeScale、shapePlace、maskToCanvas、shapeGate（FUN_0046a364 等一族）。
// ⚠️ 本块是**叶子**（只用 QImage/QSize/QVector + ShapeMath.h，不碰 Params/字体/RNG/IO）⇒
#include "features/shape/ShapeMath.h"

#include <QImage>
#include <QSize>
#include <QVector>

namespace shapecollage {

struct MaskImg
{
    QVector<quint8> bits;
    QVector<qint64> sum;
    int w = 0;
    int h = 0;
    int ink = 0;
    double scale = 1.0;
    double ox = 0.0;
    double oy = 0.0;

    bool valid() const
    {
        return w > 0 && h > 0 && quint64(bits.size()) == quint64(w) * quint64(h);
    }

    // 前缀和取值，下标允许 -1（越界 = 0），与原版 flat 读法一致（_maskcal.py 的 A_()）
    qint64 at(int y, int x) const
    {
        if (y < -1 || x < -1 || y >= h || x >= w)
            return 0;
        return sum[(size_t(y) + 1) * size_t(w + 1) + size_t(x) + 1];
    }

    qint64 win(int y1, int x1, int y0m1, int x0m1) const
    {
        return at(y1, x1) - at(y0m1, x1) - at(y1, x0m1) + at(y0m1, x0m1);
    }
};

void fillPrefixSum(MaskImg &m);
void buildMaskImg(const QImage &src, MaskImg &out);
MaskImg scaleMaskImg(const QImage &src, int mw, int mh);
qint64 abfc(const MaskImg &m, int tw, int th);
double shapeScale(const MaskImg &m, double W, double H, double A, double B, double n, double C);
void shapePlace(const MaskImg &m, double W, double H, double A, double B,
                double &scale, double &ox, double &oy, int &mw, int &mh, double &mapScale);
QImage maskToCanvas(const MaskImg &m, const QSize &canvas);
void shapeGate(double &px, double &py, double hx, double hy, double A, double B,
               double bx0, double by0, double bx1, double by1, double C, double D,
               double W, double H, double ox, double oy, double scale, const MaskImg &m);

} // namespace shapecollage
