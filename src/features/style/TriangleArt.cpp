#include "features/style/TriangleArt.h"
#include "features/style/TriangleTriangulate.h"

#include <QColor>
#include <QPainter>
#include <QPen>
#include <QPointF>
#include <QPolygonF>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstddef>
#include <random>
#include <vector>

namespace triangleart {
namespace {

const uint32_t kMulTable[] = {
    512, 512, 456, 512, 328, 456, 335, 512, 405, 328, 271, 456, 388, 335, 292, 512,
    454, 405, 364, 328, 298, 271, 496, 456, 420, 388, 360, 335, 312, 292, 273, 512,
    482, 454, 428, 405, 383, 364, 345, 328, 312, 298, 284, 271, 259, 496, 475, 456,
    437, 420, 404, 388, 374, 360, 347, 335, 323, 312, 302, 292, 282, 273, 265, 512,
    497, 482, 468, 454, 441, 428, 417, 405, 394, 383, 373, 364, 354, 345, 337, 328,
    320, 312, 305, 298, 291, 284, 278, 271, 265, 259, 507, 496, 485, 475, 465, 456,
    446, 437, 428, 420, 412, 404, 396, 388, 381, 374, 367, 360, 354, 347, 341, 335,
    329, 323, 318, 312, 307, 302, 297, 292, 287, 282, 278, 273, 269, 265, 261, 512,
    505, 497, 489, 482, 475, 468, 461, 454, 447, 441, 435, 428, 422, 417, 411, 405,
    399, 394, 389, 383, 378, 373, 368, 364, 359, 354, 350, 345, 341, 337, 332, 328,
    324, 320, 316, 312, 309, 305, 301, 298, 294, 291, 287, 284, 281, 278, 274, 271,
    268, 265, 262, 259, 257, 507, 501, 496, 491, 485, 480, 475, 470, 465, 460, 456,
    451, 446, 442, 437, 433, 428, 424, 420, 416, 412, 408, 404, 400, 396, 392, 388,
    385, 381, 377, 374, 370, 367, 363, 360, 357, 354, 350, 347, 344, 341, 338, 335,
    332, 329, 326, 323, 320, 318, 315, 312, 310, 307, 304, 302, 299, 297, 294, 292,
    289, 287, 285, 282, 280, 278, 275, 273, 271, 269, 267, 265, 263, 261, 259,
};
const uint32_t kShgTable[] = {
    9, 11, 12, 13, 13, 14, 14, 15, 15, 15, 15, 16, 16, 16, 16, 17,
    17, 17, 17, 17, 17, 17, 18, 18, 18, 18, 18, 18, 18, 18, 18, 19,
    19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 20, 20, 20,
    20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 21,
    21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 21,
    21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 22, 22, 22, 22, 22, 22,
    22, 22, 22, 22, 22, 22, 22, 22, 22, 22, 22, 22, 22, 22, 22, 22,
    22, 22, 22, 22, 22, 22, 22, 22, 22, 22, 22, 22, 22, 22, 22, 23,
    23, 23, 23, 23, 23, 23, 23, 23, 23, 23, 23, 23, 23, 23, 23, 23,
    23, 23, 23, 23, 23, 23, 23, 23, 23, 23, 23, 23, 23, 23, 23, 23,
    23, 23, 23, 23, 23, 23, 23, 23, 23, 23, 23, 23, 23, 23, 23, 23,
    23, 23, 23, 23, 23, 23, 23, 23, 23, 23, 23, 23, 23, 24, 24, 24,
    24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24,
    24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24,
    24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24,
    24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24,
};
constexpr int kBlurTableSize = int(sizeof(kMulTable) / sizeof(kMulTable[0]));
static_assert(sizeof(kShgTable) == sizeof(kMulTable), "stack blur tables mismatch");

struct BlurStack {
    uint32_t r = 0, g = 0, b = 0, a = 0;
};

void stackBlur(QImage &img, int radius)
{
    const int w = img.width(), h = img.height();
    if (w < 1 || h < 1 || radius < 1)
        return;
    radius = std::min(radius, kBlurTableSize - 1);
    uchar *pix = img.bits();
    const uint32_t div = uint32_t(radius + radius + 1);
    const uint32_t radiusPlus1 = uint32_t(radius + 1);
    const uint32_t wMinus1 = uint32_t(w - 1), hMinus1 = uint32_t(h - 1);
    const uint32_t sumFactor = radiusPlus1 * (radiusPlus1 + 1) / 2;
    const uint32_t mulSum = kMulTable[radius], shgSum = kShgTable[radius];
    std::vector<BlurStack> stack(size_t(div), BlurStack{});
    auto load = [&](uint32_t p, BlurStack &s) {
        s.r = pix[p]; s.g = pix[p + 1]; s.b = pix[p + 2]; s.a = pix[p + 3];
    };

    for (uint32_t y = 0; y < uint32_t(h); ++y) {
        uint32_t rIn = 0, gIn = 0, bIn = 0, aIn = 0;
        uint32_t rSum = 0, gSum = 0, bSum = 0, aSum = 0;
        uint32_t yi = y * uint32_t(w) * 4;
        BlurStack s;
        load(yi, s);
        uint32_t rOut = radiusPlus1 * s.r, gOut = radiusPlus1 * s.g;
        uint32_t bOut = radiusPlus1 * s.b, aOut = radiusPlus1 * s.a;
        rSum += sumFactor * s.r; gSum += sumFactor * s.g;
        bSum += sumFactor * s.b; aSum += sumFactor * s.a;
        for (uint32_t i = 0; i < radiusPlus1; ++i)
            stack[i] = s;
        uint32_t idx = radiusPlus1;
        for (uint32_t i = 1; i < radiusPlus1; ++i) {
            BlurStack v;
            load(yi + std::min(wMinus1, i) * 4, v);
            stack[idx] = v;
            idx = (idx + 1) % div;
            const uint32_t weight = radiusPlus1 - i;
            rSum += v.r * weight; gSum += v.g * weight;
            bSum += v.b * weight; aSum += v.a * weight;
            rIn += v.r; gIn += v.g; bIn += v.b; aIn += v.a;
        }
        uint32_t stackIn = 0, stackOut = radiusPlus1;
        for (uint32_t x = 0; x < uint32_t(w); ++x) {
            const uint32_t pa = (aSum * mulSum) >> shgSum;
            pix[yi + 3] = uchar(pa);
            if (pa != 0) {
                pix[yi] = uchar((rSum * mulSum) >> shgSum);
                pix[yi + 1] = uchar((gSum * mulSum) >> shgSum);
                pix[yi + 2] = uchar((bSum * mulSum) >> shgSum);
            } else {
                pix[yi] = pix[yi + 1] = pix[yi + 2] = 0;
            }
            rSum -= rOut; gSum -= gOut; bSum -= bOut; aSum -= aOut;
            rOut -= stack[stackIn].r; gOut -= stack[stackIn].g;
            bOut -= stack[stackIn].b; aOut -= stack[stackIn].a;
            BlurStack v;
            load(y * uint32_t(w) * 4 + std::min(wMinus1, x + radiusPlus1) * 4, v);
            stack[stackIn] = v;
            rIn += v.r; gIn += v.g; bIn += v.b; aIn += v.a;
            rSum += rIn; gSum += gIn; bSum += bIn; aSum += aIn;
            stackIn = (stackIn + 1) % div;
            const BlurStack old = stack[stackOut];
            rOut += old.r; gOut += old.g; bOut += old.b; aOut += old.a;
            rIn -= old.r; gIn -= old.g; bIn -= old.b; aIn -= old.a;
            stackOut = (stackOut + 1) % div;
            yi += 4;
        }
    }

    for (uint32_t x = 0; x < uint32_t(w); ++x) {
        uint32_t rIn = 0, gIn = 0, bIn = 0, aIn = 0;
        uint32_t rSum = 0, gSum = 0, bSum = 0, aSum = 0;
        uint32_t yi = x * 4;
        BlurStack s;
        load(yi, s);
        uint32_t rOut = radiusPlus1 * s.r, gOut = radiusPlus1 * s.g;
        uint32_t bOut = radiusPlus1 * s.b, aOut = radiusPlus1 * s.a;
        rSum += sumFactor * s.r; gSum += sumFactor * s.g;
        bSum += sumFactor * s.b; aSum += sumFactor * s.a;
        for (uint32_t i = 0; i < radiusPlus1; ++i)
            stack[i] = s;
        uint32_t idx = radiusPlus1;
        uint32_t yp = uint32_t(w);
        for (uint32_t i = 1; i <= uint32_t(radius); ++i) {
            BlurStack v;
            load((yp + x) * 4, v);
            stack[idx] = v;
            idx = (idx + 1) % div;
            const uint32_t weight = radiusPlus1 - i;
            rSum += v.r * weight; gSum += v.g * weight;
            bSum += v.b * weight; aSum += v.a * weight;
            rIn += v.r; gIn += v.g; bIn += v.b; aIn += v.a;
            if (i < hMinus1)
                yp += uint32_t(w);
        }
        uint32_t stackIn = 0, stackOut = radiusPlus1;
        for (uint32_t y = 0; y < uint32_t(h); ++y) {
            const uint32_t p = yi;
            const uint32_t pa = (aSum * mulSum) >> shgSum;
            pix[p + 3] = uchar(pa);
            if (pa > 0) {
                pix[p] = uchar((rSum * mulSum) >> shgSum);
                pix[p + 1] = uchar((gSum * mulSum) >> shgSum);
                pix[p + 2] = uchar((bSum * mulSum) >> shgSum);
            } else {
                pix[p] = pix[p + 1] = pix[p + 2] = 0;
            }
            rSum -= rOut; gSum -= gOut; bSum -= bOut; aSum -= aOut;
            rOut -= stack[stackIn].r; gOut -= stack[stackIn].g;
            bOut -= stack[stackIn].b; aOut -= stack[stackIn].a;
            BlurStack v;
            load((x + std::min(hMinus1, y + radiusPlus1) * uint32_t(w)) * 4, v);
            stack[stackIn] = v;
            rIn += v.r; gIn += v.g; bIn += v.b; aIn += v.a;
            rSum += rIn; gSum += gIn; bSum += bIn; aSum += aIn;
            stackIn = (stackIn + 1) % div;
            const BlurStack old = stack[stackOut];
            rOut += old.r; gOut += old.g; bOut += old.b; aOut += old.a;
            rIn -= old.r; gIn -= old.g; bIn -= old.b; aIn -= old.a;
            stackOut = (stackOut + 1) % div;
            yi += uint32_t(w) * 4;
        }
    }
}

QImage grayscaleOf(const QImage &src)
{
    QImage dst(src.size(), QImage::Format_RGBA8888);
    const int count = src.width() * src.height();
    for (int i = 0; i < count; ++i) {
        const uchar *p = src.constBits() + size_t(i) * 4;
        uchar *q = dst.bits() + size_t(i) * 4;
        const int a16 = p[3] * 257;
        int r16 = p[0] * p[3] * 257 / 255;
        int g16 = p[1] * p[3] * 257 / 255;
        int b16 = p[2] * p[3] * 257 / 255;
        if (r16 == 0)
            r16 = a16;
        const int lum = std::clamp(int((r16 * 0.299f + g16 * 0.587f + b16 * 0.114f) / 256.0f),
                                   0, 255);
        q[0] = q[1] = q[2] = uchar(lum);
        q[3] = 255;
    }
    return dst;
}

QImage sobelFilter(const QImage &gray, int threshold)
{
    const int w = gray.width(), h = gray.height();
    QImage dst(gray.size(), QImage::Format_RGBA8888);
    if (w < 1 || h < 1)
        return dst;
    const int count = w * h;
    const uchar *in = gray.constBits();
    uchar *out = dst.bits();
    constexpr int kx[3][3] = {{-1, 0, 1}, {-2, 0, 2}, {-1, 0, 1}};
    constexpr int ky[3][3] = {{-1, -2, -1}, {0, 0, 0}, {1, 2, 1}};
    for (int i = 0; i < count; ++i) {
        int sumX = 0, sumY = 0;
        for (int row = 0; row < 3; ++row) {
            for (int col = 0; col < 3; ++col) {
                const int idx = i + w * row + col;
                if (idx >= count)
                    continue;
                const int v = in[size_t(idx) * 4];
                sumX += v * kx[row][col];
                sumY += v * ky[row][col];
            }
        }
        const double magnitude = std::sqrt(double(sumX * sumX + sumY * sumY));
        const int value = magnitude > 255.0 ? 255 : int(magnitude);
        const uchar m = value > threshold ? uchar(value) : uchar(0);
        out[size_t(i) * 4] = m;
        out[size_t(i) * 4 + 1] = m;
        out[size_t(i) * 4 + 2] = m;
        out[size_t(i) * 4 + 3] = 255;
    }
    return dst;
}

void convolveRed(QImage &img, int factor, bool edgeMode)
{
    const int w = img.width(), h = img.height();
    if (factor < 1 || w < 1 || h < 1)
        return;
    const int side = factor * 2 + 1;
    const int len = side * side;
    const int dim = factor;
    std::vector<double> matrix(size_t(len), 1.0);
    if (edgeMode)
        matrix[size_t(len / 2)] = -double(len);
    const double divisor = edgeMode ? double(factor) : double(len);
    for (double &v : matrix)
        v /= divisor;

    uchar *bits = img.bits();
    std::vector<int> red(size_t(w * h));
    for (int i = 0; i < w * h; ++i)
        red[size_t(i)] = bits[size_t(i) * 4];

    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            int r = 0;
            for (int row = -dim; row <= dim; ++row) {
                const int sy = y + row;
                if (sy < 0 || sy >= h)
                    continue;
                for (int col = -dim; col <= dim; ++col) {
                    const int sx = x + col;
                    if (sx < 0 || sx >= w)
                        continue;
                    r += int(double(red[size_t(sx + sy * w)])
                             * matrix[size_t((col + dim) + (row + dim) * side)]);
                }
            }
            bits[size_t((x + y * w) * 4)] = uchar(std::clamp(r, 0, 255));
        }
    }
}

std::vector<TriPoint> getPoints(const QImage &img, int threshold, double rate, int maxPoints)
{
    const int w = img.width(), h = img.height();
    const uchar *bits = img.constBits();
    std::vector<TriPoint> all;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            uchar sum = 0, total = 0;
            for (int row = -1; row <= 1; ++row) {
                const int sy = y + row;
                if (sy < 0 || sy >= h)
                    continue;
                for (int col = -1; col <= 1; ++col) {
                    const int sx = x + col;
                    if (sx < 0 || sx >= w)
                        continue;
                    sum += bits[size_t((sx + sy * w) * 4)];
                    ++total;
                }
            }
            if (total > 0)
                sum /= total;
            if (sum > uchar(std::clamp(threshold, 0, 255)))
                all.push_back({double(x), double(y)});
        }
    }
    long limit = long(double(all.size()) * rate);
    limit = std::min(limit, long(std::max(1, maxPoints)));
    std::vector<TriPoint> out;
    out.reserve(size_t(limit));
    std::mt19937 rng(20261201u);
    std::uniform_real_distribution<double> dist(0.0, 1.0);
    for (long i = 0; i < limit && i < long(all.size()); ++i) {
        const size_t j = size_t(double(all.size()) * dist(rng));
        out.push_back(all[qMin(j, all.size() - 1)]);
    }
    return out;
}

void addNoise(QImage &img, int amount)
{
    const int m = 0x7fffffff;
    int randomNum = 1;
    auto next = [&] {
        const int lo0 = 16807 * (randomNum & 0xffff);
        const int hi = 16807 * (randomNum >> 16);
        int lo = lo0 + ((hi & 0x7fff) << 16);
        if (lo > m) { lo &= m; ++lo; }
        lo += hi >> 15;
        if (lo > m) { lo &= m; ++lo; }
        randomNum = lo;
        return lo;
    };
    uchar *bits = img.bits();
    for (int i = 0; i < img.width() * img.height(); ++i) {
        uchar *p = bits + size_t(i) * 4;
        const double noise = (double(next()) / m - 0.01) * double(amount);
        double rf = p[0], gf = p[1], bf = p[2];
        if (std::abs(rf + noise) < 255.0 && std::abs(gf + noise) < 255.0
            && std::abs(bf + noise) < 255.0) {
            rf += noise; gf += noise; bf += noise;
        }
        p[0] = uchar(std::clamp(int(rf), 0, 255));
        p[1] = uchar(std::clamp(int(gf), 0, 255));
        p[2] = uchar(std::clamp(int(bf), 0, 255));
    }
}

} // namespace

Result render(const QImage &source, const Params &p)
{
    Result out;
    if (source.isNull() || source.width() <= 1 || source.height() <= 1)
        return out;

    const QImage src = source.convertToFormat(QImage::Format_RGBA8888);
    QImage blurred = src.copy();
    stackBlur(blurred, p.blurRadius);
    if (p.maxPoints < 1) {
        out.image = blurred;
        return out;
    }
    const QImage gray = grayscaleOf(blurred);
    const QImage colorSrc = p.grayscale ? gray : src;

    QImage work = sobelFilter(gray, p.sobelThreshold);
    convolveRed(work, p.blurFactor, false);
    convolveRed(work, p.edgeFactor, true);
    const std::vector<TriPoint> points =
        getPoints(work, p.pointsThreshold, p.pointRate, p.maxPoints);
    const std::vector<TriIndex> tris =
        triangulateDelaunator(points, src.width(), src.height());
    std::vector<TriPoint> mesh;
    mesh.reserve(points.size() + 4);
    mesh.push_back({0.0, 0.0});
    mesh.push_back({double(src.width()), 0.0});
    mesh.push_back({double(src.width()), double(src.height())});
    mesh.push_back({0.0, double(src.height())});
    mesh.insert(mesh.end(), points.begin(), points.end());

    QImage image(src.size(), QImage::Format_RGBA8888);
    image.fill(QColor(0, 0, 0, 0));
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing, true);
    for (const TriIndex &tri : tris) {
        const TriPoint &p0 = mesh[size_t(tri.a)];
        const TriPoint &p1 = mesh[size_t(tri.b)];
        const TriPoint &p2 = mesh[size_t(tri.c)];
        QPolygonF poly;
        poly << QPointF(p0.x, p0.y) << QPointF(p1.x, p1.y) << QPointF(p2.x, p2.y);
        const int cx = std::clamp(int((p0.x + p1.x + p2.x) * 0.33333),
                                  0, src.width() - 1);
        const int cy = std::clamp(int((p0.y + p1.y + p2.y) * 0.33333),
                                  0, src.height() - 1);
        const QColor sample = colorSrc.pixelColor(cx, cy);
        if (sample.alpha() == 0 && p.wireframe == Wireframe::None)
            continue;
        const QColor fill(sample.red(), sample.green(), sample.blue(), 255);
        const QColor stroke = p.solidStroke ? QColor(Qt::black) : fill;

        painter.setBrush(p.wireframe == Wireframe::Only ? QBrush(Qt::NoBrush) : QBrush(fill));
        if (p.wireframe == Wireframe::None) {
            painter.setPen(Qt::NoPen);
        } else {
            const QColor pen = p.wireframe == Wireframe::With
                                   ? QColor(0, 0, 0, 20) : stroke;
            painter.setPen(QPen(pen, p.strokeWidth, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        }
        painter.drawPolygon(poly);
    }
    painter.end();

    if (p.noise > 0)
        addNoise(image, p.noise);

    out.image = image;
    out.triangles = int(tris.size());
    out.points = int(points.size());
    return out;
}

} // namespace triangleart
